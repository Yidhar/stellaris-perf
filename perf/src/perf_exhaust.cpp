#include "perf_gpu_trace.hpp"
#include "perf_exhaust.hpp"
#include "perf_exhaust_retry.hpp"
#include "perf_scene.hpp"
#include "perf_fleet.hpp"
#include "perf_fault.hpp"
#include "perf_instances.hpp"
#include "perf_shader_cache.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include "MinHook.h"

#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <intrin.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

namespace perf::exhaust {
namespace {
Address g_base = 0;
template <typename T>
T& At(Address p, ptrdiff_t o = 0) { return *(T*)(p + o); }

// ---- the engine

constexpr ptrdiff_t kInfoSize = sdk::rt::FlameInfo_size, kLayerSize = sdk::rt::FlightLayer_size, kStateSize = sdk::rt::FlightInstance_stateSize, kAgeSize = sdk::rt::FlameAge_size,
                    kParticleSize = sdk::rt::ParticleState_stride;
// what a sample of the film takes over as one block: place, size and turn of a particle
static_assert(sdk::rt::FlameParticle_size == 12 && sdk::rt::FlameParticle_turn == 16 && sdk::rt::FlameParticle_colour >= 28);
static_assert(sdk::rt::FlameEntity_list + sdk::rt::CPdxArray_data == sdk::rt::FlightEntity_particles && sdk::rt::FlameEntity_list + sdk::rt::CPdxArray_count == sdk::rt::FlightEntity_particleCount);

struct Film {            // one effect: what its particles do
    struct Part {
        unsigned layer;  // the engine's number of it
        int first;       // in particles
        float rate;
        bool jitter;
        float life, size;
    };
    std::vector<Part> parts;
    std::vector<float> texels;   // kPool * kSamples * kTexels * 4 per part
    ID3D11Buffer* buffer = nullptr;
    ID3D11ShaderResourceView* view = nullptr;
    std::set<Address> named;     // kinds the log has told
    std::string why;             // not empty: stays the engine's
    bool again = false;          // ... until the option is switched on anew
    recovery::Probe sample;      // only incomplete *initial* samples are retried
};
struct Flame {           // one kind of flame at one node of one hull
    Address kind, mesh;
    int node, how;
    bool placed;
    Matrix at;
    uint8_t info[kInfoSize];     // as the engine attached it
    Film* film;
    float scale;
};
using Set = std::vector<int>;    // the flames of a craft
struct Group { int set, first, count; };
struct View {
    int frame = -1, serial = 0;
    bool fresh = false;
    std::vector<Record> records;
    int promised = 0;              // room for as many: the scene thread fills them (perf_fleet.hpp)
    std::vector<int> firsts;
    std::vector<Group> groups;
    std::vector<Address> kinds;
    std::vector<std::pair<Address, unsigned>> done;
};

std::atomic<int> g_mode{0};
bool g_ready = false;
std::atomic<bool> g_on{false}; // game-thread acknowledgement, observed by the settings worker
bool g_anew = false;             // the engine's shaders were made again
bool g_again = false;            // everything goes back for a frame, then the rest is taken again
ULONGLONG g_rest = 0;            // the graphics card gave nothing: tried again then
double g_clock = 0;
std::unordered_map<Address, Flames> g_crafts;
std::map<Address, std::unique_ptr<Film>> g_films;   // by effect
std::vector<Flame> g_flames;
std::vector<Set> g_sets(1);
std::unordered_map<Address, recovery::Event> g_events;
recovery::Group g_film_errors{state::Id::ExhaustFilm}, g_event_errors{state::Id::ExhaustEvent};
std::unordered_map<uint64_t, int> g_next;         // set and flame -> set
std::unordered_map<Address, Address> g_proxies;   // by kind
std::vector<Address> g_dead;                      // proxies the draw lists may still hold
constexpr int kViews = 8;
View g_views[kViews];
int g_generation = 0;

struct Total {
    std::atomic<uint64_t> spared{0}, engine{0}, taken{0}, given{0}, draws{0}, quads{0}, crafts{0}, passes{0}, cycles{0}, faults{0}, missed{0}, stale{0};
    std::atomic<int> known{0}, films{0}, refused{0}, shaders{0}, cached{0}, record_us{0};
};
Total g_total;
void Add(std::atomic<uint64_t>& a, uint64_t n) { a.store(a.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }   // one writer

bool Plain(const char* from, int n, char* to) {
    __try {
        for (int i = 0; i < n; ++i) if (!isalnum((unsigned char)(to[i] = from[i])) && !strchr("_- ", to[i])) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    to[n] = 0;
    return true;
}
std::string NameOf(Address kind) {   // for the log: the first text in it
    for (int k = 0; k + 32 <= sdk::rt::FlightFlameType_scale; k += 8) {
        const uint64_t n = At<uint64_t>(kind + k, 16), c = At<uint64_t>(kind + k, 24);
        if (n < 3 || n > 120 || c < n || c > 4096 || (c > 15 && At<Address>(kind + k) < 0x10000)) continue;
        char t[128];
        if (Plain(c > 15 ? At<const char*>(kind + k) : (const char*)(kind + k), (int)n, t)) return t;
    }
    return "flame " + std::to_string(At<int16_t>(kind, sdk::rt::FlightFlameType_bucket));
}
constexpr ULONGLONG kRest = 10000;
void Fail(const char* what) {
    Add(g_total.faults, 1);
    if (!g_rest) Log("craft_exhaust: %s; the engine's flames come back, tried again every ten seconds", what);
    state::Note(state::Id::ExhaustRest, state::Level::Waiting, what);
    g_rest = GetTickCount64() + kRest;
}
void Refuse(Film& f, Address kind, const std::string& why, bool again) {
    if (f.why.empty()) ++g_total.refused;
    f.why = why, f.again = again;
    Log("craft_exhaust: %s stays the engine's: %s", NameOf(kind).c_str(), why.c_str());
}

// ---- the flames as the engine attaches them

int Count(Address entity) { return At<int>(entity, sdk::rt::FlightEntity_particleCount); }
Address Info(Address entity, int i) { return At<Address>(At<Address>(entity, sdk::rt::FlightEntity_particles) + (Address)i * 8); }
Address NewObject(Address kind) { return ((Address(*)(Address))(g_base + sdk::fn::Flame_New))(kind); }
void Delete(Address object) { ((Address(*)(Address, int))At<Address>(At<Address>(object)))(object, 1); }   // its first virtual function

void Remove(Address entity, int i) {
    const Address info = Info(entity, i);
    Delete(At<Address>(info));
    Address* list = At<Address*>(entity, sdk::rt::FlightEntity_particles);
    int& n = At<int>(entity, sdk::rt::FlightEntity_particleCount);
    memmove(list + i, list + i + 1, (size_t)(n - i - 1) * 8), --n;
    ((void (*)(Address, size_t))(g_base + sdk::glob::Flame_Free))(info, kInfoSize);
}
void Attach(Address entity, const Flame& f, float rate) {   // as the event does it
    const Address info = ((Address(*)(size_t))(g_base + sdk::glob::Flame_Alloc))(kInfoSize);
    memcpy((void*)info, f.info, kInfoSize);
    const Address o = NewObject(f.kind);
    At<Address>(info) = o;
    At<Address>(info, sdk::rt::FlameInfo_entity) = entity;
    if (At<Address>(info, sdk::rt::FlightFlame_from)) At<Address>(info, sdk::rt::FlightFlame_from) = At<Address>(entity, sdk::rt::FlightEntity_mesh);
    At<float>(At<Address>(o, sdk::rt::FlightFlame_instance), sdk::rt::FlightInstance_rate) = rate;
    ((void (*)(Address, int, const Address*))(g_base + sdk::glob::Flame_Insert))(entity + sdk::rt::FlameEntity_list, Count(entity), &info);
}

// ---- the film of an effect

Address LayerOf(Address instance, int j) { return At<Address>(At<Address>(instance), sdk::rt::FlightEffect_layers) + (Address)j * kLayerSize; }
Address StateOf(Address instance, int j) { return At<Address>(instance, sdk::rt::FlightInstance_states) + (Address)j * kStateSize; }
constexpr Matrix kOne = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

using StepFn = void (*)(Address instance, const Matrix* m, float dt, int room, uint8_t emit, Address layer, Address state);
using ValueFn = void (*)(Address property, Address random, float time, const void* from, int from_stride, float* to, int n, int to_stride, const void* age, const void* life);
void Step(Address instance, int j, float dt, bool emit) {
    ((StepFn)(g_base + sdk::fn::Flame_Step))(instance, &kOne, dt, At<int>(At<Address>(g_base + sdk::glob::Flame_Manager), sdk::rt::FlameManager_room), emit, LayerOf(instance, j), StateOf(instance, j));
}

// Where the engine keeps the colour of a particle: Flame_ColourOrder is a POINTER to a table of four places, which the engine
// chooses by the graphics interface. Its first number is the place of BLUE, then green, red and alpha: {2, 1, 0, 3} for
// Direct3D. (Read the other way round every flame turns orange.)
enum Colour { kBlue, kGreen, kRed, kAlpha };
void ColourOf(Address particle, float* rgba) {
    const int* place = At<const int*>(g_base, sdk::glob::Flame_ColourOrder);
    const Colour want[4] = {kRed, kGreen, kBlue, kAlpha};   // the shader's sequence
    for (int c = 0; c < 4; ++c) rgba[c] = At<uint8_t>(particle, sdk::rt::FlameParticle_colour + (place[want[c]] & 3)) / 255.f;
}

recovery::Error FilmLayer(Address instance, int j, Film& film) {
    const Address d = LayerOf(instance, j), s = StateOf(instance, j);
    if (!At<uint8_t>(d, sdk::rt::FlightLayer_pulls)) return "not in local space";
    if (At<int>(d, sdk::rt::FlameLayer_slaves)) return "slave particles";
    if (At<uint8_t>(d, sdk::rt::FlameLayer_ordered)) return "a trail";
    if (At<uint8_t>(d, sdk::rt::FlameLayer_animated)) return "an animated texture";
    if (!(At<float>(s, sdk::rt::FlightInstance_stateLife) < 0)) return "ends by itself";
    if (At<float>(s, sdk::rt::FlameState_pulse) > 0 && At<float>(s, sdk::rt::FlameState_pause) > 0) return "comes in pulses";
    const int most = At<int>(d, sdk::rt::FlameLayer_most);
    if (most < 1 || most > 4096) return "its size";
    Film::Part p{At<unsigned>(d, sdk::rt::FlameLayer_number), (int)film.parts.size() * kPool, 0, false, 0, 0};
    // the rate, at two times of the emitter's life
    float least = 1e9f, greatest = -1e9f, sum[2] = {};
    for (int i = 0; i < 128; ++i) {
        float v = 0;
        const Address property = d + sdk::rt::FlameLayer_emission;
        ((ValueFn)At<Address>(property))(property, instance + sdk::rt::FlameInstance_random, i & 1 ? 2.7f : .1f, nullptr, 0, &v, 1, 4, nullptr, nullptr);
        if (!(v > 0)) v = 0;
        least = std::min(least, v), greatest = std::max(greatest, v), sum[i & 1] += v / 64;
    }
    p.rate = (sum[0] + sum[1]) / 2, p.jitter = greatest > least;
    if (auto why = recovery::Rate(p.rate)) return why;
    if (greatest == least && sum[0] != sum[1]) return "a rate that changes";
    // rounds of as many particles as it may have at once, each followed to its end
    const size_t base = film.texels.size();
    film.texels.resize(base + (size_t)kPool * kSamples * kTexels * 4);
    float* out = film.texels.data() + base;
    constexpr int kSteps = 48;
    struct Moment { float age, v[11]; };
    double life = 0;
    int& shown = At<int>(s, sdk::rt::ParticleState_n);
    float& time = At<float>(s, sdk::rt::FlameState_time);
    for (int done = 0; done < kPool;) {
        shown = At<int>(s, sdk::rt::FlameState_living) = 0;
        time = 0, At<float>(s, sdk::rt::FlameState_owed) = (float)most, At<int>(s, sdk::rt::FlameState_burning) = 1;
        Step(instance, j, 0, true);
        const int n = shown;
        if (auto why = recovery::Beginning(n, most)) return why;
        const auto age_of = [&](int i) -> Address { return At<Address>(s, sdk::rt::FlameState_ages) + (Address)i * kAgeSize; };
        const auto particle = [&](int i) -> Address { return At<Address>(s, sdk::rt::ParticleState_data) + (Address)i * kParticleSize; };
        std::vector<int> who(n);
        std::vector<std::vector<Moment>> track(n);
        std::vector<float> lives(n);
        float longest = 0;
        for (int i = 0; i < n; ++i) who[i] = i, longest = std::max(longest, lives[i] = At<float>(age_of(i), sdk::rt::FlameAge_life));
        if (!(longest > .001f) || longest > 60.f) return "its life";
        int alive = n;
        for (int k = 0;; ++k) {
            for (int i = 0; i < alive; ++i) {
                Moment m{At<float>(age_of(i))};
                memcpy(m.v, (void*)particle(i), 28);
                ColourOf(particle(i), m.v + 7);
                track[who[i]].push_back(m);
            }
            if (k == kSteps || !alive) break;
            if (!done && k % 8 == 1) {   // the same moment, had the emitter been burning for long
                const std::vector<uint8_t> before((uint8_t*)particle(0), (uint8_t*)particle(alive));
                const float at = time;
                time = at + 97.3f;
                Step(instance, j, 0, false);
                time = at;
                if (memcmp(before.data(), (void*)particle(0), before.size())) return "changes with the age of the emitter";
            }
            Step(instance, j, longest / kSteps * .9999f, false);
            alive = shown;
            // the engine puts the last one in the place of one that ended: told apart by how long they live
            std::vector<uint8_t> used(n);
            for (int i = 0; i < alive; ++i) {
                const float l = At<float>(age_of(i), sdk::rt::FlameAge_life);
                int w = who[i];
                if (used[w] || lives[w] != l) for (w = 0; w < n && (used[w] || lives[w] != l); ++w) {}
                if (w == n) return "a life that changes";
                used[w] = 1, who[i] = w;
            }
        }
        for (int i = 0; i < n && done < kPool; ++i, ++done) {
            const auto& t = track[i];
            for (int u = 0; u < kSamples; ++u) {
                const float age = lives[i] * u / (kSamples - 1);
                size_t b = 1;
                while (b + 1 < t.size() && t[b].age < age) ++b;
                const Moment &x = t[t.size() > 1 ? b - 1 : 0], &y = t[t.size() > 1 ? b : 0];
                const float f = y.age > x.age ? std::clamp((age - x.age) / (y.age - x.age), 0.f, 1.f) : 0.f;
                float v[11];
                for (int c = 0; c < 11; ++c) v[c] = x.v[c] + (y.v[c] - x.v[c]) * f;
                float* o = out + ((size_t)done * kSamples + u) * kTexels * 4;
                memcpy(o, v, 28), o[7] = lives[i], memcpy(o + 8, v + 7, 16);
                p.size = std::max(p.size, fabsf(v[3]));
            }
            life += lives[i], p.life = std::max(p.life, lives[i]);
        }
    }
    life /= kPool;
    if (p.rate > 900) return "too many particles a second";
    p.rate = std::min(p.rate, most / (float)life);   // no more of them at once than the engine allows
    film.parts.push_back(p);
    return nullptr;
}
recovery::Error FilmAll(Address kind, Film& f) {
    const int n = At<int>(At<Address>(kind, sdk::rt::FlameKind_effect), sdk::rt::FlightEffect_layerCount);
    const Address o = NewObject(kind), instance = o ? At<Address>(o, sdk::rt::FlightFlame_instance) : 0;
    auto why = recovery::Ready(n, instance != 0, instance ? At<int>(instance, sdk::rt::FlightInstance_stateCount) : 0,
                               instance && At<int>(instance, sdk::rt::FlameInstance_forces) > 0,
                               At<Address>(g_base, sdk::glob::Flame_ColourOrder) != 0);
    for (int j = 0; !why && j < n; ++j) why = FilmLayer(instance, j, f);
    if (o) Delete(o);
    return why;
}
recovery::Error Guarded(Address kind, Film& f) {
    __try { return FilmAll(kind, f); } __except (EXCEPTION_EXECUTE_HANDLER) { return recovery::kFault; }
}
Film* FilmOf(Address kind) {
    const Address effect = At<Address>(kind, sdk::rt::FlameKind_effect);
    if (!effect) return nullptr;
    auto& f = g_films[effect];
    if (f) {   // a kind is an effect in one size: many share one film
        if (f->named.insert(kind).second && f->why.empty()) Log("craft_exhaust: %s is the same effect, size %.3f", NameOf(kind).c_str(), At<float>(kind, sdk::rt::FlightFlameType_scale));
        if (!f->sample.waiting() || !f->sample.retry(GetTickCount64())) return f.get();
    } else {
        f = std::make_unique<Film>();
        f->named.insert(kind);
    }
    LARGE_INTEGER a, b, q;
    QueryPerformanceCounter(&a), QueryPerformanceFrequency(&q);
    const auto why = Guarded(kind, *f);
    QueryPerformanceCounter(&b);
    const int us = (int)((b.QuadPart - a.QuadPart) * 1000000 / q.QuadPart);
    g_total.record_us += us;
    if (why) {
        f->parts.clear(), f->texels.clear(); // never mix partial layers into the next attempt
        g_film_errors.failure(f->sample, why, GetTickCount64());
        Refuse(*f, kind, why.text, false);
        return f.get();
    }
    if (!f->why.empty()) {
        g_film_errors.success(f->sample);
        f->why.clear();
        --g_total.refused;
    }
    ++g_total.films;
    Log("craft_exhaust: %s filmed in %.1f ms, size %.3f, %d layers", NameOf(kind).c_str(), us / 1000., At<float>(kind, sdk::rt::FlightFlameType_scale), (int)f->parts.size());
    for (const auto& p : f->parts) {   // the colour can be compared with `color` in the asset file
        const float* c = &f->texels[(size_t)p.first * kSamples * kTexels * 4 + 8];
        Log("craft_exhaust:   layer %u: %.2f a second%s, life %.3f, size up to %.2f, colour at first %.0f %.0f %.0f", p.layer, p.rate, p.jitter ? " at random" : "", p.life, p.size, c[0] * 255, c[1] * 255, c[2] * 255);
    }
    return f.get();
}

// ---- which flames a craft has

bool Fits(const Flame& f) { return f.film && f.film->why.empty(); }
int FlameOf(Address entity, int i, uint64_t* pending = nullptr, recovery::Error* issue = nullptr) {
    const Address info = Info(entity, i), o = At<Address>(info), mesh = At<Address>(entity, sdk::rt::FlightEntity_mesh);
    if (!o || At<Address>(o) != g_base + sdk::glob::Flight_FlameTable || At<Address>(info, sdk::rt::FlightFlame_second) || !At<uint8_t>(info, sdk::rt::FlightFlame_active) || !mesh) return -1;
    if (!At<Address>(o, sdk::rt::FlightFlame_instance)) {
        if (issue) *issue = {"emitter instance not ready", true};
        return -1;
    }
    const Address type = At<Address>(mesh, sdk::rt::FlightMesh_type), kind = At<Address>(o, sdk::rt::FlightFlame_type), from = At<Address>(info, sdk::rt::FlightFlame_from);
    const int node = At<int>(info, sdk::rt::FlightFlame_node), how = At<int>(info, sdk::rt::FlightFlame_how);
    if (At<Address>(info, sdk::rt::FlameInfo_entity) != entity || (from && from != mesh) || (from && (how == 1 || how == 3))) return -1;
    for (size_t k = 0; k < g_flames.size(); ++k) {
        const Flame& f = g_flames[k];
        if (f.kind == kind && f.mesh == type && f.node == node && f.how == how && (*(const Address*)(f.info + sdk::rt::FlightFlame_from) != 0) == (from != 0)) {
            // Only resample on a live observation of this kind, never from the timer thread.
            if (f.film && f.film->sample.waiting() && f.film->sample.retry(GetTickCount64())) FilmOf(kind);
            if (pending && f.film) *pending = f.film->sample.next();
            return Fits(f) ? (int)k : -1;
        }
    }
    if (g_flames.size() >= 4096) return -1;
    Flame f{};
    f.kind = kind, f.mesh = type, f.node = node, f.how = how;
    memcpy(f.info, (void*)info, kInfoSize);
    if (from && how == 2 && node >= 0 && node < At<int>(type, sdk::rt::FlightType_nodeCount))
        f.placed = true, f.at = At<Matrix>(At<Address>(type, sdk::rt::FlightType_nodes) + (Address)node * sdk::rt::FlightType_nodeSize + sdk::rt::FlightType_nodeMatrix);
    f.scale = At<float>(kind, sdk::rt::FlightFlameType_scale);
    f.film = FilmOf(kind);
    if (pending && f.film) *pending = f.film->sample.next();
    g_flames.push_back(f);
    return Fits(f) ? (int)g_flames.size() - 1 : -1;
}
uint16_t With(uint16_t set, int flame) {   // 0: no room
    const uint64_t key = (uint64_t)set << 32 | (uint32_t)flame;
    const auto f = g_next.find(key);
    if (f != g_next.end()) return (uint16_t)f->second;
    if (g_sets[set].size() >= kMaxFlames || g_sets.size() >= 60000) return 0;
    Set s = g_sets[set];
    s.push_back(flame);
    int found = (int)(std::find(g_sets.begin() + 1, g_sets.end(), s) - g_sets.begin());
    if (found == (int)g_sets.size()) g_sets.push_back(std::move(s));
    g_next[key] = found;
    return (uint16_t)found;
}
bool Take(Flames& c, int flame, double age) {
    const uint16_t s = With(c.set, flame);
    if (!s) return false;
    if (!c.set) c.born = g_clock - age;
    c.set = s;
    return true;
}
void Look(Address entity, Flames& c) { c.mesh = At<Address>(entity, sdk::rt::FlightEntity_mesh), c.state = At<Address>(entity, sdk::rt::FlightEntity_state); }
// A flame taken over is burning already. The age of the craft would not say so: the engine's count of it stands still
// while the craft is moved by perf_flock, and in a pause the flames would stay empty until the game runs again.
constexpr double kBurning = 60;
uint64_t TakeAll(Address entity, Flames& c) {   // what the engine already attached
    // from the first on: given back they are in the engine's order again, and the craft is of the same kind as a new one
    uint64_t n = 0;
    for (int i = 0; i < Count(entity);) {
        const int k = FlameOf(entity, i);
        if (k >= 0 && Take(c, k, kBurning)) Remove(entity, i), ++n;
        else ++i;
    }
    return n;
}

void (*g_event)(Address, Address);
void EventDetour(Address entity, Address event) {
    if (!g_on) return g_event(entity, event);
    const auto c = g_crafts.find(entity);
    if (c == g_crafts.end()) return g_event(entity, event);
    const Address mesh = At<Address>(entity, sdk::rt::FlightEntity_mesh), state = At<Address>(entity, sdk::rt::FlightEntity_state), kind = At<Address>(event, sdk::rt::FlameEvent_kind);
    if (c->second.mesh != mesh) { c->second.mesh = 0, c->second.set = 0; return g_event(entity, event); }   // another entity at its address; the record may still be pointed to
    if (c->second.state != state) c->second.state = state, c->second.set = 0;   // a new state begins without flames
    if (!kind || At<Address>(event, sdk::rt::FlameEvent_beam) || At<Address>(event, sdk::rt::FlameEvent_sound) || At<Address>(event, sdk::rt::FlameEvent_entity) || At<Address>(event, sdk::rt::FlameEvent_call) ||
        !At<uint8_t>(event, sdk::rt::FlightEvent_once)) return g_event(entity, event);
    const auto known = g_events.find(event);
    if (known != g_events.end() && (known->second.flame >= 0 || !known->second.retry(GetTickCount64()))) {
        const int k = known->second.flame;
        if (k >= 0 && mesh && Fits(g_flames[k]) && g_flames[k].mesh == At<Address>(mesh, sdk::rt::FlightMesh_type) && g_flames[k].kind == kind && Take(c->second, k, 0)) {
            Add(g_total.spared, 1);
            return;
        }
        Add(g_total.engine, 1);
        return g_event(entity, event);
    }
    const int before = Count(entity);
    g_event(entity, event);
    auto& entry = g_events[event]; // this real event fired once; never replay an earlier one
    const int k = entry.observe(before, Count(entity), g_event_errors, GetTickCount64(),
        [&](uint64_t& due, recovery::Error& issue) { return FlameOf(entity, before, &due, &issue); });
    if (k < 0 || !Take(c->second, k, 0)) { Add(g_total.engine, 1); return; }
    Remove(entity, before);
    Add(g_total.spared, 1);
}

// ---- the emitter in whose place all are drawn

Address ProxyOf(Address kind) {
    Address& p = g_proxies[kind];
    if (p) return p;
    const Address o = NewObject(kind), instance = At<Address>(o, sdk::rt::FlightFlame_instance);
    for (int j = 0; j < At<int>(instance, sdk::rt::FlightInstance_stateCount); ++j) {   // the engine leaves out a layer without particles
        const Address s = StateOf(instance, j);
        At<float>(s, sdk::rt::FlameState_time) = 0, At<float>(s, sdk::rt::FlameState_owed) = 1;
        Step(instance, j, 0, true);
    }
    At<float>(instance, sdk::rt::FlightInstance_rate) = 0;   // time stands still for it
    Matrix& m = At<Matrix>(o, sdk::rt::FlightFlame_matrix);
    m = kOne, m.m[3][1] = -1e6f;
    At<float>(o, sdk::rt::FlightFlame_scale) = 0;
    At<float>(instance, sdk::rt::FlightInstance_pull) = 0;
    At<uint8_t>(o, sdk::rt::FlightFlame_flags) |= sdk::rt::Flight_moved | 1;
    return p = o;
}
void DropProxies() {
    for (const auto& [_, p] : g_proxies) if (p) g_dead.push_back(p);
    g_proxies.clear();
}

// ---- the shaders: compiled in the background, one after the other, and only once the option is on

struct Program {
    unsigned traced{};
    std::string text;
    std::vector<uint8_t> code;
    std::string why;
    std::atomic<int> state{0};         // 1 = there is code, 2 = not possible
    ID3D11VertexShader* shader = nullptr;   // the main thread's, for g_device
};
std::mutex g_shader_mutex;
std::unordered_map<void*, std::shared_ptr<Program>> g_programs;   // by the engine's shader
std::unordered_map<std::string, std::shared_ptr<Program>> g_texts;
std::vector<std::shared_ptr<Program>> g_waiting;
bool g_wanted = false, g_working = false;
recovery::Worker g_compiler;  // queue state under g_shader_mutex
std::atomic<int> g_workers{0};
std::atomic<bool> g_stop{false};

void Compile(Program& p) {
    gpu_trace::Step(gpu_trace::Track::Compile, "exhaust.compile.begin");
    std::string t, why;
    bool cached = false;
    const UINT flags = (UINT)At<int>(g_base, sdk::glob::Mesh_CompileFlags);
    if (fault::On(fault::kShader)) why = "refused for the test";
    else if (fault::On(fault::kText) || !Transform(p.text, t)) why = "a text of another form";
    else if (!(cached = Shaders().Load(t, false, flags, p.code))) {
        ID3DBlob *b = nullptr, *e = nullptr;
        if (SUCCEEDED(D3DCompile(t.data(), t.size(), nullptr, nullptr, nullptr, "main", "vs_5_0", flags, 0, &b, &e))) {
            p.code.assign((uint8_t*)b->GetBufferPointer(), (uint8_t*)b->GetBufferPointer() + b->GetBufferSize());
            Shaders().Store(t, false, flags, p.code.data(), p.code.size());
        } else why = e ? std::string((const char*)e->GetBufferPointer()).substr(0, 300) : "the compiler";
        if (b) b->Release();
        if (e) e->Release();
    }
    const bool ok = why.empty();
    if (ok) ++g_total.shaders, g_total.cached += cached;
    p.why = why;   // told only if a flame is drawn with it: the engine has particle shaders of other forms
    gpu_trace::Step(gpu_trace::Track::Compile, "exhaust.compile.end", ok ? S_OK : E_FAIL, cached);
    p.state.store(ok ? 1 : 2, std::memory_order_release);
}
DWORD WINAPI Work(void*) {
    for (;;) {
        std::shared_ptr<Program> p;
        {
            std::lock_guard<std::mutex> l(g_shader_mutex);
            if (g_waiting.empty() || g_stop) {
                if (!g_stop) g_compiler.drained();
                g_working = false;
                break;
            }
            p = std::move(g_waiting.back()), g_waiting.pop_back();
        }
        Compile(*p);
    }
    g_workers.fetch_sub(1, std::memory_order_release);   // the last thing done with the plugin's data
    return 0;
}
void Kick(bool service = false) {   // with the lock
    if (!g_wanted || g_working || g_waiting.empty() || g_stop) return;
    if (!service && g_compiler.retry.failures()) return; // subsequent attempts on the settings worker only
    g_compiler.launch(GetTickCount64(), [] {
        ++g_workers;
        const HANDLE h = CreateThread(nullptr, 0, &Work, nullptr, 0, nullptr);
        if (!h) { --g_workers; return false; }
        g_working = true;
        SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL), CloseHandle(h);
        return true;
    });
}

// ---- drawing

ID3D11Device* g_device = nullptr;   // held through g_context
ID3D11DeviceContext* g_context = nullptr;
ID3D11Buffer *g_records = nullptr, *g_constants = nullptr, *g_index = nullptr;
ID3D11ShaderResourceView* g_records_view = nullptr;
UINT g_records_room = 0;
int g_uploaded = 0, g_serial = 0, g_spare = 0;

template <typename T>
void Free(T*& p) { if (p) p->Release(), p = nullptr; }
void FreeRecords() { Free(g_records_view), Free(g_records), g_records_room = 0, g_uploaded = 0, g_spare = 0; }
void DropCard() {
    FreeRecords(), Free(g_constants), Free(g_index);
    for (auto& [_, f] : g_films) Free(f->view), Free(f->buffer);
    std::lock_guard<std::mutex> l(g_shader_mutex);
    for (auto& [_, p] : g_texts) Free(p->shader);
}
bool Make(const D3D11_BUFFER_DESC& b, const void* data, ID3D11Buffer** to) {
    const D3D11_SUBRESOURCE_DATA i{data};
    if (fault::On(fault::kBuffer)) return false;
    const HRESULT hr = g_device->CreateBuffer(&b, data ? &i : nullptr, to);
    gpu_trace::Step(gpu_trace::Track::Device, "exhaust.buffer", hr, b.ByteWidth);
    return SUCCEEDED(hr);
}
bool Put(ID3D11Buffer* b, const void* data, size_t bytes, bool crafts = false) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (fault::On(fault::kMap) || FAILED(g_context->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    if (uint64_t* keys = crafts ? scene::Keys(m.pData, (int)(bytes / sizeof(Record)), sizeof(Record), scene::kFlames) : nullptr)
        for (size_t i = 0; i < bytes / sizeof(Record); ++i) keys[i] = 1ull << 40 | ((const Record*)data)[i].seed;
    memcpy(m.pData, data, bytes);
    g_context->Unmap(b, 0);
    return true;
}
bool Card(ID3D11DeviceContext* c, const std::vector<Record>& records, int serial, int promised = 0, const std::vector<int>* firsts = nullptr, int view = 0) {
    if (c != g_context && g_context && scene::Real(c) == scene::Real(g_context)) Free(g_context), g_context = c, c->AddRef();   // the same one, now recorded or no longer
    if (c != g_context) {
        DropCard();
        Free(g_context);
        g_context = c, g_context->AddRef();
        g_context->GetDevice(&g_device), g_device->Release();
    }
    if (!g_constants && !Make({sizeof(Constants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}, nullptr, &g_constants)) return false;
    if (!g_index) {
        std::vector<uint16_t> x((size_t)kMaxQuads * 6);
        for (int i = 0; i < kMaxQuads; ++i) for (int k = 0; k < 6; ++k) x[(size_t)i * 6 + k] = (uint16_t)(i * 4 + "\0\1\2\0\2\3"[k]);
        if (!Make({(UINT)(x.size() * 2), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0}, x.data(), &g_index)) return false;
    }
    static uint64_t frame = 0;   // each frame handed to the scene thread brings its own
    if (g_uploaded == serial && g_records && frame == scene::Frame()) return true;
    frame = scene::Frame();
    // a buffer as large as the greatest battle would be replaced whole in every small one
    const UINT n = promised ? (UINT)promised : (UINT)records.size();
    g_spare = n < g_records_room / 8 ? g_spare + 1 : 0;
    if (g_records_room < n || g_spare > 1000) {
        FreeRecords();
        const UINT room = n + n / 4 + 1024;
        if (!Make({room * (UINT)sizeof(Record), D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Record)}, nullptr, &g_records)) return false;
        if (FAILED(g_device->CreateShaderResourceView(g_records, nullptr, &g_records_view))) return FreeRecords(), false;
        g_records_room = room;
    }
    if (promised) fleet::Records(g_records, view, *firsts, promised, g_records_room * UINT(sizeof(Record)));
    else if (!Put(g_records, records.data(), records.size() * sizeof(Record), true)) return false;
    g_uploaded = serial;
    return true;
}
bool Load(Film& f) {
    if (f.view) return true;
    Free(f.buffer);
    if (!Make({(UINT)(f.texels.size() * 4), D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0, 0}, f.texels.data(), &f.buffer)) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC w{};
    w.Format = DXGI_FORMAT_R32G32B32A32_FLOAT, w.ViewDimension = D3D11_SRV_DIMENSION_BUFFER, w.Buffer.NumElements = (UINT)(f.texels.size() / 4);
    return SUCCEEDED(g_device->CreateShaderResourceView(f.buffer, &w, &f.view));
}
bool Recovered() {   // would the card give everything now? Asked before a hundred thousand flames change hands again
    if (!g_context) return true;
    FreeRecords();
    const std::vector<Record> one(1);
    return Card(g_context, one, ++g_serial) && Put(g_constants, one.data(), sizeof(Record));
}

// What a draw of ours changes, put back as it was.
constexpr UINT kSlot = 60, kConstants = 5;   // register(t60), (t61) and (b5) in the shader's text
struct Bound {
    ID3D11DeviceContext* c;
    ID3D11VertexShader* shader = nullptr;
    ID3D11InputLayout* layout = nullptr;
    ID3D11Buffer *index = nullptr, *constants = nullptr;
    ID3D11ShaderResourceView* resources[2] = {};
    DXGI_FORMAT format{};
    UINT offset = 0;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    bool changed = false;
    explicit Bound(ID3D11DeviceContext* context) : c(context) { c->VSGetShader(&shader, nullptr, nullptr); }
    void Set(ID3D11VertexShader* ours, unsigned& traced) {
        c->IAGetInputLayout(&layout), c->IAGetIndexBuffer(&index, &format, &offset), c->IAGetPrimitiveTopology(&topology);
        c->VSGetConstantBuffers(kConstants, 1, &constants), c->VSGetShaderResources(kSlot, 2, resources);
        changed = true;
        c->IASetInputLayout(nullptr), c->IASetIndexBuffer(g_index, DXGI_FORMAT_R16_UINT, 0), c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(ours, nullptr, 0);
        scene::Rewritten(traced, true, ours);
        c->VSSetConstantBuffers(kConstants, 1, &g_constants);
    }
    ~Bound() {
        if (changed) {
            c->VSSetShaderResources(kSlot, 2, resources), c->VSSetConstantBuffers(kConstants, 1, &constants), c->VSSetShader(shader, nullptr, 0);
            c->IASetInputLayout(layout), c->IASetIndexBuffer(index, format, offset), c->IASetPrimitiveTopology(topology);
        }
        Free(shader), Free(layout), Free(index), Free(constants), Free(resources[0]), Free(resources[1]);
    }
};
bool Added(ID3D11DeviceContext* c) {   // the order of what is added to the picture does not matter
    ID3D11BlendState* blend = nullptr;
    float factor[4];
    UINT mask = 0;
    c->OMGetBlendState(&blend, factor, &mask);
    if (!blend) return false;
    D3D11_BLEND_DESC d{};
    blend->GetDesc(&d), blend->Release();
    return d.RenderTarget[0].BlendEnable && d.RenderTarget[0].DestBlend == D3D11_BLEND_ONE && d.RenderTarget[0].BlendOp == D3D11_BLEND_OP_ADD;
}

// The engine code this module replaces, calls or takes for granted, byte for byte.
struct Code {
    const char* name;
    Address rva;
    ptrdiff_t bytes;
    int64_t fingerprint;
};
const Code kCode[] = {
    {"Event", sdk::fn::Flame_Event, sdk::rt::Flame_Event_bytes, sdk::rt::Flame_Event_fingerprint},
    {"New", sdk::fn::Flame_New, sdk::rt::Flame_New_bytes, sdk::rt::Flame_New_fingerprint},
    {"Step", sdk::fn::Flame_Step, sdk::rt::Flame_Step_bytes, sdk::rt::Flame_Step_fingerprint},
    {"StepSome", sdk::fn::Flame_StepSome, sdk::rt::Flame_StepSome_bytes, sdk::rt::Flame_StepSome_fingerprint},
    {"StepAll", sdk::fn::Flame_StepAll, sdk::rt::Flame_StepAll_bytes, sdk::rt::Flame_StepAll_fingerprint},
    {"Insert", sdk::glob::Flame_Insert, sdk::rt::Flame_Insert_bytes, sdk::rt::Flame_Insert_fingerprint},
    {"Spawn", sdk::glob::Flame_Spawn, sdk::rt::Flame_Spawn_bytes, sdk::rt::Flame_Spawn_fingerprint},
    {"Forces", sdk::glob::Flame_Forces, sdk::rt::Flame_Forces_bytes, sdk::rt::Flame_Forces_fingerprint},
    {"Collect", sdk::glob::Particle_CollectOne, sdk::rt::Flame_Collect_bytes, sdk::rt::Flame_Collect_fingerprint},
};
bool Same() {
    bool same = true;
    for (const Code& c : kCode) {
        uint32_t h = 2166136261u;
        const auto* p = (const uint8_t*)(g_base + c.rva);
        for (ptrdiff_t i = 0; i < c.bytes; ++i) h = (h ^ p[i]) * 16777619u;
        if (h == (uint32_t)c.fingerprint) continue;
        Log("craft_exhaust: %s differs", c.name);
        same = false;
    }
    return same;
}

}  // namespace

void ShaderText(void* shader, const char* text) {
    if (!shader || !text) return;
    const bool particles = Particles(text);
    std::lock_guard<std::mutex> l(g_shader_mutex);
    if (!particles) { g_programs.erase(shader); return; }   // an address may be used again
    auto& p = g_texts[text];
    if (!p) p = std::make_shared<Program>(), p->text = text, g_waiting.push_back(p);
    g_programs[shader] = p;
    Kick();
}

void Install(uintptr_t base) {
    g_base = base;
    g_ready = Same() && instances::KeepsTexts() && MH_CreateHook((void*)(base + sdk::fn::Flame_Event), (void*)&EventDetour, (void**)&g_event) == MH_OK;
    if (!g_ready) state::Note(state::Id::ExhaustHook, state::Level::Locked, "layout, shader capture or event hook unavailable");
    Log("craft_exhaust: %s", g_ready ? "engine code verified" : "unavailable (engine code differs or a hook failed)");
}

void Apply(int mode, bool possible) {
    if (!g_ready || mode != 1 || fault::On(fault::kLayout)) mode = 0;
    static bool said = false;
    if (mode && !possible && !said) {
        Log("craft_exhaust: off, it needs craft_display=1 or 2 and particle_batch=1");
        state::Note(state::Id::ExhaustHook, state::Level::Partial, "requires craft display and particle batch");
    } else if (said && (!mode || possible)) state::Clear(state::Id::ExhaustHook);
    said = mode && !possible;
    if (!possible) mode = 0;
    if (mode == g_mode.load()) return;
    static bool hooked = false;
    if (mode && !hooked && !(hooked = MH_EnableHook((void*)(g_base + sdk::fn::Flame_Event)) == MH_OK)) {
        Log("craft_exhaust: the entity events could not be hooked");
        state::Note(state::Id::ExhaustHook, state::Level::Locked, "entity event hook enable failed");
        g_ready = false;
        return;
    }
    if (!mode && hooked) {
        // The game thread's next craft update calls exhaust::Switch(false),
        // which attaches every proxy flame back to its entity.  Only after
        // that acknowledgement is it safe to remove the event detour.
        g_mode.store(0);
        for (int i = 0; i < 6000 && g_on; ++i) Sleep(5);
        if (!g_on && MH_DisableHook((void*)(g_base + sdk::fn::Flame_Event)) == MH_OK) hooked = false;
        else if (g_on) {
            state::Note(state::Id::ExhaustDrain, state::Level::Waiting, "pending_game_thread_ack");
            Log("craft_exhaust: flames were not returned; hook remains installed");
        }
    }
    if (mode) {
        std::lock_guard<std::mutex> l(g_shader_mutex);
        for (auto& [_, p] : g_texts) if (p->state.load() == 2) p->state = 0, g_waiting.push_back(p);   // asked anew
        g_wanted = true;
        Kick();
    }
    if (mode) state::Clear(state::Id::ExhaustDrain);
    g_mode.store(mode);   // the game's thread takes it up at its next frame
}
void Service() {
    if (g_compiler.available() || !g_mode.load(std::memory_order_relaxed) || g_stop) return;
    std::lock_guard<std::mutex> l(g_shader_mutex);
    if (g_compiler.retry.failures() && !g_compiler.retry.exhausted()) Kick(true);
}
void Shutdown() {
    g_stop = true;
    for (int i = 0; i < 12000 && g_workers.load(std::memory_order_acquire); ++i) Sleep(5);
    Sleep(50);   // the last instructions of the compiling thread
    DropCard(), Free(g_context);
}

void AskAgain() {   // what was refused only for the graphics card's sake
    for (auto& [_, f] : g_films) if (f->again) f->why.clear(), f->again = false, --g_total.refused, ++g_total.films;
    state::Clear(state::Id::ExhaustShader);
    // A shader reload must not grant extra retries to an unrelated incomplete event.
    std::erase_if(g_events, [](const auto& e) { return !e.second.probe.timer.failures() && !e.second.filmDue; });
}
bool Asked() { return g_mode.load(std::memory_order_relaxed) != 0; }
void Anew() { g_anew = g_total.refused.load() > 0; }
bool Want() {
    static int seen = 0;
    const int m = g_mode.load(std::memory_order_relaxed);
    if (m != seen) {
        seen = m, g_rest = 0;
        state::Clear(state::Id::ExhaustRest);
        if (m) AskAgain();
    }
    // flock::Exhaust hands back every flame on this transition. Do not disturb
    // g_mode: the settings worker must still be able to restart the compiler.
    if (!m || !g_compiler.available()) return false;
    if (std::exchange(g_anew, false)) return AskAgain(), false;   // everything goes back for a frame
    if (g_again) return g_again = false;
    if (!g_rest) return true;
    if (GetTickCount64() < g_rest) return false;
    if (!Recovered()) { g_rest = GetTickCount64() + kRest; return false; }
    g_rest = 0;
    state::Clear(state::Id::ExhaustRest);
    Log("craft_exhaust: drawing again");
    return true;
}
bool On() { return g_on; }
void Advance(double dt) { g_clock += dt; }
void Known() { g_total.known.store((int)g_crafts.size(), std::memory_order_relaxed); }
Flames* Seen(Address entity) {
    if (!entity || !g_ready) return nullptr;
    Flames& f = g_crafts[entity];
    if (!f.seed || f.mesh != At<Address>(entity, sdk::rt::FlightEntity_mesh)) {
        static uint32_t n = 0;
        f = {};
        f.seed = ++n * 2654435761u | 1;
        Look(entity, f);
        if (g_on) Add(g_total.taken, TakeAll(entity, f));   // one that was made before anyone looked
        Known();
    }
    return &f;
}
void Lost(Address entity) { g_crafts.erase(entity), Known(); }
size_t Only(std::vector<Address>& alive) {
    std::sort(alive.begin(), alive.end());
    const size_t gone = std::erase_if(g_crafts, [&](const auto& c) { return !std::binary_search(alive.begin(), alive.end(), c.first); });
    Known();
    return gone;
}
void Stale(size_t n) { Add(g_total.stale, n); }
size_t Count() { return g_crafts.size(); }
int Generation() { return g_generation; }
void Clear() { ++g_generation, g_crafts.clear(), Known(); for (View& v : g_views) v = {}; }
void Sweep() {
    for (const Address p : g_dead) Delete(p);
    g_dead.clear();
}
void Release() { Clear(); DropProxies(); Sweep(); }
void Switch(bool on, float rate) {
    if (on == g_on) return;
    const uint64_t t = GetTickCount64();
    g_on = on;
    if (!on) state::Clear(state::Id::ExhaustDrain);
    uint64_t n = 0;
    for (auto& [entity, f] : g_crafts) {
        if (on) { Look(entity, f), n += TakeAll(entity, f); continue; }   // its state may have changed in the meantime
        for (const int k : g_sets[f.set]) Attach(entity, g_flames[k], rate), ++n;
        f.set = 0;
    }
    Add(on ? g_total.taken : g_total.given, n);
    for (View& v : g_views) v = {};
    if (!on) DropProxies(), DropCard();
    Log("craft_exhaust: %s, %llu flames of %zu crafts in %llu ms", on ? "taken over" : "given back", n, g_crafts.size(), GetTickCount64() - t);
}

double Clock() { return g_clock; }
int Sets() { return (int)g_sets.size(); }
Record Of(const Flames& f, const Matrix& world) { return Pack(world, g_clock - f.born, f.seed); }
Record* Open(int view, int frame, const std::vector<int>& per, std::vector<int>& first, std::vector<std::pair<int, Address>>& proxies) {
    if (view < 0 || view >= kViews || !g_on) return nullptr;
    View& v = g_views[view];
    if (v.frame != frame) v.frame = frame, v.records.clear(), v.groups.clear(), v.kinds.clear(), v.done.clear();
    int at = (int)v.records.size();
    first.assign(per.size(), 0);
    for (size_t i = 0; i < per.size(); ++i) {
        first[i] = at;
        if (!per[i]) continue;
        v.groups.push_back({(int)i, at, per[i]});
        at += per[i];
        for (const int k : g_sets[i]) {
            const Address kind = g_flames[k].kind;
            if (std::find(v.kinds.begin(), v.kinds.end(), kind) != v.kinds.end()) continue;
            v.kinds.push_back(kind);
            proxies.push_back({At<int16_t>(kind, sdk::rt::FlightFlameType_bucket), ProxyOf(kind)});
        }
    }
    v.records.resize(at), v.promised = 0;
    v.serial = ++g_serial, v.fresh = true;
    return v.records.data();
}
bool Promise(int view, int frame, const std::vector<int>& per, std::vector<std::pair<int, Address>>& proxies) {
    std::vector<int> first;
    if (view < 0 || view >= kViews || !g_on || g_views[view].frame == frame) return false;
    if (!Open(view, frame, per, first, proxies)) return false;
    View& v = g_views[view];
    v.promised = (int)v.records.size(), v.firsts = std::move(first), v.records.clear();
    return true;
}

void Layer(int view, Address kind, Address renderer, unsigned layer) {
    if (!g_on || g_rest || view < 0 || view >= kViews) return;
    View& v = g_views[view];
    if (v.records.empty() && !v.promised || std::find(v.kinds.begin(), v.kinds.end(), kind) == v.kinds.end()) return;
    const std::pair<Address, unsigned> key{kind, layer};
    if (std::find(v.done.begin(), v.done.end(), key) != v.done.end()) return;
    v.done.push_back(key);
    const uint64_t t = __rdtsc();
    auto* c = At<ID3D11DeviceContext*>(renderer, sdk::rt::Galaxy_contextAt);
    if (!c || !Card(c, v.records, v.serial, v.promised, &v.firsts, view)) return Fail("the graphics card gave no buffer");
    Film& film = *g_films[At<Address>(kind, sdk::rt::FlameKind_effect)];
    if (!film.why.empty()) return;
    Bound bound(c);
    std::shared_ptr<Program> p;
    {
        std::lock_guard<std::mutex> l(g_shader_mutex);
        const auto i = g_programs.find(bound.shader);
        if (i != g_programs.end()) p = i->second;
    }
    const int state = p ? p->state.load(std::memory_order_acquire) : 2;
    if (!state) { Add(g_total.missed, 1); return; }   // still compiling
    if (state == 1 && !p->shader) {
        const HRESULT hr = g_device->CreateVertexShader(p->code.data(), p->code.size(), nullptr, &p->shader);
        gpu_trace::Step(gpu_trace::Track::Device, "exhaust.shader", hr, p->code.size());
        if (FAILED(hr)) p->shader = nullptr;
    }
    if (!p && !instances::Seen(bound.shader)) instances::Missed();
    const bool nonAdditive = p && state == 1 && p->shader && !Added(c);
    const std::string why = !p ? "its shader is not known" : state != 1 ? "its shader: " + p->why : !p->shader ? "the driver refuses its shader" : nonAdditive ? recovery::kNonAdditive.text : "";
    if (!why.empty()) {
        --g_total.films, Refuse(film, kind, why, !nonAdditive);
        if (nonAdditive) g_film_errors.failure(film.sample, recovery::kNonAdditive, 0);
        else ::perf::state::Note(::perf::state::Id::ExhaustShader, ::perf::state::Level::Partial,
                                 !p ? "shader_unknown" : state != 1 ? "shader_compile" : "shader_create");
        g_again = true;
        return;
    }
    if (!Load(film)) return Fail("the graphics card gave no buffer");
    bound.Set(p->shader, p->traced);
    ID3D11ShaderResourceView* const both[2] = {g_records_view, film.view};
    c->VSSetShaderResources(kSlot, 2, both);
    for (const Group& g : v.groups) {
        Constants k{};
        for (const int i : g_sets[g.set]) {
            const Flame& f = g_flames[i];
            if (f.kind != kind) continue;
            const Matrix& m = f.placed ? f.at : kOne;
            const uint32_t n = k.flames++;
            for (int x = 0; x < 3; ++x) k.a[n][x] = m.m[0][x], k.b[n][x] = m.m[1][x], k.c[n][x] = m.m[2][x];
            k.a[n][3] = m.m[3][0], k.b[n][3] = m.m[3][1], k.c[n][3] = m.m[3][2];
            k.scale = f.scale;
        }
        if (!k.flames) continue;
        for (const Film::Part& q : film.parts) {
            if (q.layer != layer) continue;
            k.first = g.first, k.base = q.first, k.fixed = Fixed(q.rate), k.rate = Rate(k.fixed), k.jitter = q.jitter, k.slots = Slots(k.rate, q.life, q.jitter);
            if (!k.fixed) continue;
            const uint32_t quads = std::min<uint32_t>(k.flames * k.slots, kMaxQuads);
            if (!Put(g_constants, &k, sizeof k)) return Fail("a buffer cannot be written");
            if (v.promised) fleet::FlameDraw(view, g.set, quads * 6);
            else c->DrawIndexedInstanced(quads * 6, (UINT)g.count, 0, 0, 0);
            Add(g_total.draws, 1), Add(g_total.quads, (uint64_t)quads * g.count);
        }
    }
    Add(g_total.cycles, __rdtsc() - t);
}
void EndPass(int view) {
    if (view < 0 || view >= kViews || !g_views[view].fresh) return;
    View& v = g_views[view];
    v.fresh = false;
    Add(g_total.passes, 1), Add(g_total.crafts, v.records.size());
    size_t want = 0;
    for (const Address k : v.kinds) want += g_films[At<Address>(k, sdk::rt::FlameKind_effect)]->parts.size();
    if (v.done.size() < want) Add(g_total.missed, want - v.done.size());
    v.done.clear();
}

std::string Stats(double ms_per_cycle) {
    const Total& t = g_total;
    const double n = std::max<double>(1, (double)t.passes.load());
    char b[600];
    snprintf(b, sizeof b,
             "craft_exhaust=%d(crafts=%d spared=%llu engine=%llu taken=%llu given=%llu films=%d refused_kinds=%d record_ms=%.1f shaders=%d from_disk=%d passes=%llu drawn=%.0f draws=%.1f quads=%.0f draw_ms=%.3f missed=%llu "
             "stale=%llu faults=%llu)",
             g_ready ? g_mode.load() : -1, t.known.load(), t.spared.load(), t.engine.load(), t.taken.load(), t.given.load(), t.films.load(), t.refused.load(), t.record_us.load() / 1000., t.shaders.load(), t.cached.load(),
             t.passes.load(), t.crafts.load() / n, t.draws.load() / n, t.quads.load() / n, t.cycles.load() * ms_per_cycle / n, t.missed.load(), t.stale.load(), t.faults.load());
    return b;
}
}  // namespace perf::exhaust
