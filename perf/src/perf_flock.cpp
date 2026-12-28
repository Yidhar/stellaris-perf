#include "perf_state.hpp"
#include "perf_exhaust.hpp"
#include "perf_fleet.hpp"
#include "perf_scene.hpp"
#include "perf_flock.hpp"
#include "perf_fault.hpp"
#include "perf_trails.hpp"
#include "perf_tweaks.hpp"
#include "perf_view.hpp"
#include "stellaris_sdk.hpp"

#include "MinHook.h"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace perf::flock {
namespace {

using Address = uintptr_t;
using boids::V3;
Address g_base = 0;
template <typename T>
T& At(Address p, ptrdiff_t offset = 0) { return *(T*)(p + offset); }

// ---- the engine

constexpr ptrdiff_t kData = sdk::rt::CPdxArray_data, kCount = sdk::rt::CPdxArray_count;

struct CraftShell {   // CStrikeCraftGraphics
    enum : ptrdiff_t { launchPos = sdk::rt::FlightCraft_launchPosition, launchDir = sdk::rt::FlightCraft_launchDirection, launched = sdk::rt::FlightCraft_launched, entity = sdk::rt::FlightCraft_entity,
                       pos = sdk::rt::FlightCraft_position, target = sdk::rt::FlightCraft_target, velocity = sdk::rt::FlightCraft_velocity, last = sdk::rt::FlightCraft_last, offset = sdk::rt::FlightCraft_offset,
                       yaw = sdk::rt::FlightCraft_yaw, age = sdk::rt::FlightCraft_age, id = sdk::rt::FlightCraft_id, gone = sdk::rt::FlightCraft_gone, custom = sdk::rt::FlightCraft_constants,
                       trail = sdk::rt::FlightCraft_trail, shots = sdk::rt::FlightCraft_shots };
};
// The state from the place to the age is copied as one block, and so is the launch.
static_assert(CraftShell::target == CraftShell::pos + 12 && CraftShell::velocity == CraftShell::pos + 24 && CraftShell::last == CraftShell::pos + 36 && CraftShell::offset == CraftShell::pos + 48 &&
              CraftShell::yaw == CraftShell::pos + 60 && CraftShell::age == CraftShell::pos + 64 && CraftShell::id == CraftShell::pos + 68 && CraftShell::launchDir == CraftShell::launchPos + 12);
struct Entity {
    enum : ptrdiff_t { state = sdk::rt::FlightEntity_state, mesh = sdk::rt::FlightEntity_mesh, trees = sdk::rt::FlightEntity_trees, views = sdk::rt::FlightEntity_views, node = sdk::rt::FlightEntity_treeNode,
                       local = sdk::rt::FlightEntity_local, total = sdk::rt::FlightEntity_total, rate = sdk::rt::FlightEntity_rate, particles = sdk::rt::FlightEntity_particles, particleCount = sdk::rt::FlightEntity_particleCount,
                       parent = sdk::rt::FlightEntity_parent, attached = sdk::rt::FlightEntity_attached, children = sdk::rt::FlightEntity_children, age = sdk::rt::FlightEntity_age, fadeIn = sdk::rt::FlightEntity_fadeIn,
                       fadeOut = sdk::rt::FlightEntity_fadeOut, sounds = sdk::rt::FlightEntity_sounds, visible = sdk::rt::FlightEntity_visible, ends = sdk::rt::FlightEntity_ends, dying = sdk::rt::FlightEntity_dying,
                       hidden = sdk::rt::FlightEntity_hidden };
};
using MathFn = float (*)(float);
using Math2Fn = float (*)(float, float);
MathFn g_sin, g_cos;
Math2Fn g_atan2;

struct M4 { float m[4][4]; };
static_assert(sizeof(M4) == 64);

// ---- what a craft is made of; crafts of one design share it

constexpr int kMaxEmitters = 12;
struct Emitter {
    int16_t bucket;
    bool placed;      // at a place of its own on the hull
    bool pulls;       // the emitter's scale goes on into its instance
    float scale;
    M4 at;
};
struct Kind {
    Address asset, type, scene;
    unsigned trees, views;
    int emitters;
    Emitter emitter[kMaxEmitters];
    float scale, sphere[4], reach, custom2;   // custom2: per second of age, NaN = zero
    int lods;
    std::vector<float> lod;
    bool early;       // also in the list of the depth pass
};
std::vector<Kind> g_kinds;

struct Own;
struct Slot {
    Address shell, entity, mesh, constants;
    uint32_t id;
    uint8_t kind;        // 255: the engine updates its entity
    bool detached;       // out of the engine's trees: this module draws it
    bool launched;
    bool fresh;          // not placed yet
    float pos[3], target[3], vel[3], last[3], offset[3], yaw, age;
    float launchPos[3], launchDir[3];
    double rate;
    int wait;            // frames until it is looked at again
    exhaust::Flames* flames;   // null = the engine's
    // while the scene thread has the crafts (perf_flock_resident.hpp)
    std::shared_ptr<Own> trail;
    M4 local;
    float shown[3], step[3], shown_yaw, shown_age, scale;
    float known_age;           // what the shell has
    uint32_t row;
    uint16_t look;
    bool placed;
    uint64_t looks;
};
struct Part { Address object, instance; };
struct Placed { float centre[3], radius; };

std::vector<Slot> g_slots;
int g_generation = 0;               // of the flames the slots point to
std::vector<Address> g_shells;      // the manager's list as the slots stand for it
std::vector<Part> g_parts;          // kMaxEmitters per slot
std::vector<M4> g_world;
std::vector<Placed> g_placed;
std::vector<uint8_t> g_state;
boids::Flock g_flock;
bool g_flying = false;              // g_flock holds the crafts

std::atomic<int> g_want{0};
std::atomic<int> g_mode{0};         // of the current frame; written by the game's thread
bool g_broken = false, g_ready = false;
std::mutex g_params_mutex;
boids::Params g_params, g_new_params;
std::atomic<bool> g_params_changed{false};
Address g_manager = 0;
uint32_t g_system = 0;
bool g_settled = false;             // nothing has moved since everything was placed

struct Total {
    std::atomic<uint64_t> frames{0}, crafts{0}, still{0}, update{0}, tick{0}, scan{0}, move{0}, draw{0}, visible{0}, adopted{0}, returned{0}, engine{0}, deaths{0}, faults{0}, steps{0};
    std::atomic<uint64_t> checked{0}, mismatches{0}, lists{0}, list_mismatches{0};
    std::atomic<int> now{0}, detached{0}, kinds{0};
    std::atomic<uint64_t> off[64]{};   // distance from where the engine's way would show it, from the simulated place
    std::atomic<uint64_t> off_sim[64]{};
};
Total g_total;
void Add(std::atomic<uint64_t>& to, uint64_t n) { to.store(to.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }
struct Clock {
    std::atomic<uint64_t>& to;
    uint64_t t = __rdtsc();
    ~Clock() { Add(to, __rdtsc() - t); }
};

// ---- reading the simulation

Address Find(Address db, uint32_t id, ptrdiff_t at) {
    if (!db || (id & sdk::rt::Flight_idMask) >= At<uint32_t>(db, sdk::rt::TPdxRefDatabase_capacity)) return 0;
    const Address p = At<Address>(At<Address>(db, sdk::rt::TPdxRefDatabase_slots) + (Address)(id & sdk::rt::Flight_idMask) * sdk::rt::TPdxRefDatabase_slot_size, sdk::rt::TPdxRefDatabase_slot_object);
    return p && At<uint32_t>(p, at) == id ? p : 0;
}
Address Craft(uint32_t id);
template <typename R, typename... A>
R Virtual(Address object, int slot, A... a) { return ((R(*)(Address, A...))At<Address>(At<Address>(object), slot * 8))(object, a...); }

struct World {   // the same for every craft of a frame
    Address crafts, ships, systems, idler, system, places;
    float dt, day;   // seconds of picture per game day
    float in, out;   // coordinates to picture
    bool paused;
};
World g_now;

struct Sim { float at[3], speed, turn; Address object; };
enum State : uint8_t { kFly, kStill, kDead, kAway, kShots = 16 };

// The coordinate as the engine (Flight_ToPicture) turns it into a place.
void Place(Address coordinate, float* out) {
    const float k = At<int>(coordinate, sdk::rt::FlightCoordinate_system) != -1 ? g_now.in : g_now.out;
    out[0] = (float)At<int64_t>(coordinate, sdk::rt::FlightCoordinate_x) / 100000.f * k;
    out[1] = 0;
    out[2] = (float)At<int64_t>(coordinate, sdk::rt::FlightCoordinate_y) / 100000.f * k;
}
Address Craft(uint32_t id) { return Find(g_now.crafts, id, sdk::rt::CStrikeCraft_id); }
State Read(uint32_t id, Sim& s) {
    const Address c = Craft(id);
    if (!c || !Virtual<bool>(c, sdk::rt::Flight_vtValid)) return kDead;
    const Address coordinate = Virtual<Address>(c + sdk::rt::FlightSim_coordinate, sdk::rt::Flight_vtCoordinate);
    Address system = Find(g_now.systems, At<uint32_t>(coordinate, sdk::rt::FlightCoordinate_system), sdk::rt::Flight_systemId);
    if (!system) system = At<Address>(g_base + sdk::glob::TPdxNullObject_CGalacticObject_pInstance);
    if (system != g_now.system) return kAway;
    Place(coordinate, s.at);
    s.speed = (float)*Virtual<const int64_t*>(c + sdk::rt::FlightSim_coordinate, sdk::rt::Flight_vtSpeed) / 100000.f;
    s.turn = (float)At<int64_t>(c, sdk::rt::FlightSim_turn) / 100000.f;
    s.object = c;
    return kFly;
}
Address Ship(Address craft) {
    const Address s = Find(g_now.ships, At<uint32_t>(craft, sdk::rt::FlightSim_ship), sdk::rt::FlightShip_id);
    return s && Virtual<bool>(s, sdk::rt::Flight_vtShipValid) ? s : 0;
}

// ---- the engine's way of flying: View_CraftFrame, Flight_Place and what they call, operation by operation

float TurnStep(float from, float to, float turn, float dt) {
    float d = to - from;
    while (d > 3.14159274f) d += -6.28318548f;
    while (-3.14159274f > d) d += 6.28318548f;
    const float step = turn / g_now.day * (d * dt) * 10.f;
    return fabsf(step) > fabsf(d) ? d : step;
}
void Fly(Slot& s, const Sim& c, float dt, Math2Fn arc = g_atan2) {
    if (c.at[0] != s.last[0] || c.at[1] != s.last[1] || c.at[2] != s.last[2]) {
        for (int k = 0; k < 3; ++k) s.target[k] = c.at[k] + s.offset[k];
        const float d[3] = {s.target[0] - s.pos[0], s.target[1] - s.pos[1], s.target[2] - s.pos[2]};
        const float whole = g_now.day * 10.f;
        float reach = c.speed / whole, far2 = d[2] * d[2] + d[1] * d[1] + d[0] * d[0] + 0.f;
        if (far2 > 0) far2 = sqrtf(far2);
        if (far2 > c.speed) reach = far2 / whole;
        for (int k = 0; k < 3; ++k) s.vel[k] = far2 > 0 ? d[k] * reach / far2 : 0.f, s.last[k] = c.at[k];
    }
    const float x = s.target[0] - s.pos[0], y = s.target[1] - s.pos[1], z = s.target[2] - s.pos[2];
    const float d2 = y * y + z * z + x * x + 0.f;
    if (100.f > d2) {
        const float k = d2 / 100.f;
        for (float& v : s.vel) v *= k;
    }
    if (0.f > (s.target[2] - s.pos[2]) * s.vel[2] + (y * s.vel[1] + x * s.vel[0])) s.vel[0] = s.vel[1] = s.vel[2] = 0;
    for (int k = 0; k < 3; ++k) s.pos[k] = dt * s.vel[k] + s.pos[k];
    const float turn = c.turn > 0.157079637f ? c.turn : 0.157079637f;
    s.yaw = TurnStep(s.yaw, arc(s.vel[2], s.vel[0]) - 1.57079637f, turn, dt) + s.yaw;
}
void LaunchFrom(const Slot& s, const float* l, const float* pos, float* out);
// During the first two seconds it comes out of its carrier in a straight line.
void Launch(const Slot& s, Address craft, const float* pos, float* out) {
    memcpy(out, pos, 12);
    if (!s.launched && !(2.f > s.age)) return;
    const Address ship = craft ? Ship(craft) : 0;
    if (!ship) return;
    const int i = At<int>(ship, sdk::rt::FlightShip_place);
    if (i < 0 || i >= At<int>(g_now.places, sdk::rt::FlightPlace_count)) return;
    float c[4];
    ((Address(*)(Address, float*))(g_base + sdk::glob::Flight_ShipPlace))(At<Address>(g_now.places, sdk::rt::FlightPlace_data) + (Address)i * sdk::rt::FlightPlace_size, c);
    const float l[3] = {c[0] + s.launchPos[0], c[1] + s.launchPos[1], c[2] + s.launchPos[2]};
    LaunchFrom(s, l, pos, out);
}
void LaunchFrom(const Slot& s, const float* l, const float* pos, float* out) {
    float u[3] = {pos[0] - l[0], pos[1] - l[1], pos[2] - l[2]};
    const float d2 = u[1] * u[1] + u[2] * u[2] + u[0] * u[0] + 0.f;
    if (d2 > 0) {
        const float d = sqrtf(d2);
        for (float& v : u) v /= d;
    }
    const float t = u[2] * s.launchDir[2] + (u[0] * s.launchDir[0] + u[1] * s.launchDir[1]);
    const float a = s.age * .5f, e = 0.f > a ? 0.f : 1.f < a ? 1.f : a;
    const float k = (3.f - (e + e)) * (e * e);
    for (int n = 0; n < 3; ++n) {
        const float q = l[n] + t * s.launchDir[n];
        out[n] = (pos[n] - q) * k + q;
    }
}
void Heading(float yaw, const float* at, M4& m) {
    const float h = (yaw + 3.14159274f) * .5f, w = g_cos(h), y = g_sin(h), x = y * 0.f, z = x;
    const float x2 = x + x, y2 = y + y, z2 = z + z;
    const float xx = x * x2, yy = y * y2, zz = z * z2, xy = x * y2, xz = x * z2, yz = y * z2, wx = w * x2, wy = w * y2, wz = w * z2;
    m = {{{1.f - (zz + yy), xy - wz, xz + wy, 0}, {xy + wz, 1.f - (zz + xx), yz - wx, 0}, {xz - wy, yz + wx, 1.f - (yy + xx), 0}, {at[0], at[1], at[2], 1}}};
}
void Heading(V3 forward, V3 up, const float* at, M4& m) {   // the model looks along -z
    const V3 back = forward * -1.f, side = boids::Unit(boids::Cross(up, back), {1, 0, 0}), top = boids::Cross(back, side);
    m = {{{side.x, side.y, side.z, 0}, {top.x, top.y, top.z, 0}, {back.x, back.y, back.z, 0}, {at[0], at[1], at[2], 1}}};
}

// ---- the trail: View_TrailUpdate and Flight_TrailSegment

struct Vertex { float p[3]; uint16_t side, along; float fade; };
struct Trail {
    uint8_t head[8];
    float last[3];
    Vertex v[128];
    int count;
    float time;
    uint64_t buffer;
};
static_assert(sizeof(Vertex) == sdk::rt::ViewCraft_vertexStride && offsetof(Trail, last) == sdk::rt::FlightTrail_last && offsetof(Trail, v) == sdk::rt::ViewTrail_vertices && offsetof(Trail, count) == sdk::rt::ViewTrail_count &&
              offsetof(Trail, time) == sdk::rt::FlightTrail_time && offsetof(Trail, buffer) == sdk::rt::ViewTrail_buffer && 128 == sdk::rt::ViewCraft_vertexCount);
bool Segment(Vertex& a, Vertex& b, uint16_t along, const float* from, const float* to) {
    const float x = to[0] - from[0], y = to[1] - from[1], z = to[2] - from[2];
    const float n2 = y * y + x * x + z * z;
    if (1.f > n2) return false;
    const float n = sqrtf(n2), inverse = 1.f / n;
    along = (uint16_t)(along - (int)(n * -100.f));
    const float ny = y * inverse, nx = x * inverse, nz = -(z * inverse);
    a = {{to[0] + nz, ny + to[1], nx + to[2]}, 0, along, 1.f};
    b = {{to[0] - nz, to[1] - ny, to[2] - nx}, 1, along, 1.f};
    return true;
}
template <class T> bool Follow(T& t, const float* at, float dt, float fading) {   // true: the vertices changed
    t.time = dt + t.time;
    if (0x1.111112p-5f >= t.time) return false;
    const int n = t.count;
    int gone = 0;
    for (int i = 0; i < n; ++i) {
        Vertex& v = t.v[i];
        v.fade -= dt * fading;
        if (0.7f >= v.fade || t.count >= 0x7e) { ++gone, --t.count; continue; }
        if (gone) t.v[i - gone] = v;
    }
    if (t.count == -1) {
        memcpy(t.last, at, 12);
        t.count = 0;
        return n > 0;
    }
    if (t.count == 0) {
        const float ahead[3] = {t.last[0] - at[0] + t.last[0], t.last[1] - at[1] + t.last[1], t.last[2] - at[2] + t.last[2]};
        if (!Segment(t.v[0], t.v[1], 0, ahead, t.last)) return n > 0;
        t.count += 2;
    }
    if (t.count > 0 && Segment(t.v[t.count], t.v[t.count + 1], t.v[t.count - 1].along, t.last, at)) {
        t.count += 2;
        memcpy(t.last, at, 12);
    }
    return true;
}

// ---- into the engine's objects

float Longest(const M4& m) {   // Particle_MatrixScale
    float a[3];
    for (int r = 0; r < 3; ++r) a[r] = m.m[r][2] * m.m[r][2] + m.m[r][1] * m.m[r][1] + m.m[r][0] * m.m[r][0] + 0.f;
    float n = a[2] > a[1] ? a[2] : a[1];
    n = n > a[0] ? n : a[0];
    return sqrtf(n);
}
void Multiply(const M4& a, const M4& b, M4& to) {   // Flight_Multiply
    const __m128 b0 = _mm_loadu_ps(b.m[0]), b1 = _mm_loadu_ps(b.m[1]), b2 = _mm_loadu_ps(b.m[2]), b3 = _mm_loadu_ps(b.m[3]);
    for (int r = 0; r < 4; ++r) {
        __m128 v = _mm_add_ps(_mm_mul_ps(b0, _mm_set1_ps(a.m[r][0])), _mm_mul_ps(b1, _mm_set1_ps(a.m[r][1])));
        v = _mm_add_ps(v, _mm_mul_ps(b2, _mm_set1_ps(a.m[r][2])));
        _mm_storeu_ps(to.m[r], _mm_add_ps(v, _mm_mul_ps(b3, _mm_set1_ps(a.m[r][3]))));
    }
}
void Scaled(const M4& local, float scale, M4& world) {   // what the entity update leaves in the mesh object
    const __m128 zero = _mm_setzero_ps(), k = _mm_set1_ps(scale);
    for (int r = 0; r < 3; ++r) _mm_storeu_ps(world.m[r], _mm_mul_ps(k, _mm_add_ps(_mm_loadu_ps(local.m[r]), zero)));
    _mm_storeu_ps(world.m[3], _mm_add_ps(_mm_loadu_ps(local.m[3]), zero));
}
void Sphere(const Kind& k, const M4& w, Placed& p) {   // Flight_Sphere
    const __m128 c = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(k.sphere[1]), _mm_loadu_ps(w.m[1])), _mm_mul_ps(_mm_set1_ps(k.sphere[0]), _mm_loadu_ps(w.m[0]))),
                                           _mm_mul_ps(_mm_set1_ps(k.sphere[2]), _mm_loadu_ps(w.m[2]))), _mm_mul_ps(_mm_set1_ps(1.f), _mm_loadu_ps(w.m[3])));
    float v[4];
    _mm_storeu_ps(v, c);
    p = {{v[0], v[1], v[2]}, Longest(w) * k.sphere[3]};
}
float Constant2(const Kind& k, float age) { return k.custom2 != k.custom2 ? 0.f : k.custom2 * age; }

void Emit(const Kind& k, const M4& world, const Part* part) {
    for (int e = 0; e < k.emitters; ++e) {
        const Emitter& m = k.emitter[e];
        const Address o = part[e].object;
        M4& to = At<M4>(o, sdk::rt::FlightFlame_matrix);
        if (m.placed) Multiply(m.at, world, to);
        else to = world;
        const float s = Longest(to);
        At<float>(o, sdk::rt::FlightFlame_scale) = s;
        At<uint8_t>(o, sdk::rt::FlightFlame_flags) |= sdk::rt::Flight_moved;
        if (m.pulls) At<float>(part[e].instance, sdk::rt::FlightInstance_pull) = s * m.scale;
    }
}

// ---- which crafts can be taken over

// The engine would do more for such an entity than place it: then it stays the engine's. The reason is logged once.
struct Refused { const char* why; long long times; };
std::vector<Refused> g_refused;
int No(const Slot& s, const char* why) {
    for (Refused& r : g_refused) if (r.why == why) return ++r.times, -1;
    g_refused.push_back({why, 1});
    Log("craft_display: strike craft %u stays with the engine: %s", s.id, why);
    return -1;
}
int Classify(const Slot& s, Part* parts) {
    const Address e = s.entity, m = s.mesh;
    if (!e || !m || At<Address>(m) != g_base + sdk::glob::Flight_MeshTable) return No(s, "its model is no plain mesh");
    const Address asset = At<Address>(e), type = At<Address>(m, sdk::rt::FlightMesh_type), state = At<Address>(e, Entity::state);
    if (!asset || !type || At<int>(type, sdk::rt::FlightType_kind) != sdk::rt::FlightType_animated || At<Address>(m, sdk::rt::MeshObject_bones)) return No(s, "its model is animated");
    if (At<Address>(e, Entity::parent) || At<int>(e, Entity::attached) || At<int>(e, Entity::children) || At<int>(e, Entity::sounds)) return No(s, "something is attached to it");
    if (!At<uint8_t>(e, Entity::visible) || At<uint8_t>(e, Entity::ends) || At<uint8_t>(e, Entity::dying) || At<uint8_t>(e, Entity::hidden)) return No(s, "it is hidden or ends");
    if (At<float>(asset, sdk::rt::FlightAsset_reach) != 0) return No(s, "it has a drawing distance of its own");
    if (state && !At<uint8_t>(state, sdk::rt::FlightState_loops)) return No(s, "its state ends");
    if (At<float>(e, Entity::fadeOut) >= 0 || (At<float>(e, Entity::fadeIn) > 0 && At<float>(e, Entity::age) < At<float>(e, Entity::fadeIn))) return No(s, "it fades");
    const int events = state ? At<int>(state, sdk::rt::FlightState_eventCount) : 0;   // without a state (some craft models have none) there is no event and no loop, the clock just runs
    for (int i = 0; i < events; ++i) {   // all of them done, and only to be done once
        const Address v = At<Address>(state, sdk::rt::FlightState_events) + (Address)i * sdk::rt::FlightEvent_size;
        if (!At<uint8_t>(v, sdk::rt::FlightEvent_once) || !(At<double>(e, Entity::total) > At<float>(v))) return No(s, "its state has events to come");
    }
    if (state ? !(At<double>(e, Entity::total) > 0) : !(At<float>(e, Entity::age) > 0)) return No(s, "the engine has not been through it yet");
    if (!(At<uint8_t>(m, sdk::rt::FlightMesh_flags) & 1) || At<int>(type, sdk::rt::FlightType_levels) <= 0 || At<uint8_t>(type, sdk::rt::FlightType_always) || !At<uint8_t>(type, sdk::rt::FlightType_solid)) return No(s, "its mesh is drawn another way");
    if (!At<Address>(m, sdk::rt::FlightMesh_constants) || At<int>(m, sdk::rt::FlightMesh_constantBytes) != sdk::rt::Flight_constantBytes || At<unsigned>(e, Entity::trees) == 0) return No(s, "it has no constants or no scene");
    const int n = At<int>(e, Entity::particleCount);
    if (n > kMaxEmitters) return No(s, "it has too many flames");
    Kind k{};
    k.asset = asset, k.type = type, k.scene = At<Address>(asset), k.trees = At<unsigned>(e, Entity::trees), k.views = At<unsigned>(e, Entity::views);
    k.emitters = n;
    k.scale = At<float>(asset, sdk::rt::FlightAsset_scale);
    memcpy(k.sphere, (void*)(type + sdk::rt::FlightType_sphere), 16);
    k.reach = At<float>(type, sdk::rt::FlightType_reach);
    k.lods = At<int>(type, sdk::rt::FlightType_levels);
    if (k.lods > 254) return No(s, "it has too many levels of detail");
    k.early = !At<uint8_t>(m, sdk::rt::FlightMesh_transparent);
    const Address g = At<Address>(asset, sdk::rt::FlightAsset_shading);
    k.custom2 = g ? At<float>(g, sdk::rt::FlightShading_perAge) : NAN;
    for (int i = 0; i < n; ++i) {
        const Address info = At<Address>(At<Address>(e, Entity::particles) + i * 8), o = At<Address>(info);
        if (!o || At<Address>(o) != g_base + sdk::glob::Flight_FlameTable || At<Address>(info, sdk::rt::FlightFlame_second) || !At<uint8_t>(info, sdk::rt::FlightFlame_active)) return No(s, "a flame is no plain emitter");
        const Address instance = At<Address>(o, sdk::rt::FlightFlame_instance), kind = At<Address>(o, sdk::rt::FlightFlame_type), effect = At<Address>(instance);
        const int node = At<int>(info, sdk::rt::FlightFlame_node), how = At<int>(info, sdk::rt::FlightFlame_how);
        const Address from = At<Address>(info, sdk::rt::FlightFlame_from);
        if (from && from != m) return No(s, "a flame hangs on another mesh");
        Emitter& x = k.emitter[i];
        x.bucket = At<int16_t>(kind, sdk::rt::FlightFlameType_bucket);
        x.scale = At<float>(kind, sdk::rt::FlightFlameType_scale);
        if (from && how == 2) {
            if (node >= 0 && node < At<int>(type, sdk::rt::FlightType_nodeCount)) x.placed = true, x.at = At<M4>(At<Address>(type, sdk::rt::FlightType_nodes) + (Address)node * sdk::rt::FlightType_nodeSize + sdk::rt::FlightType_nodeMatrix);
        } else if (from && (how == 1 || how == 3)) return No(s, "a flame hangs on a bone");
        const int layers = At<int>(effect, sdk::rt::FlightEffect_layerCount);
        for (int j = 0; j < layers && !x.pulls; ++j) x.pulls = At<uint8_t>(At<Address>(effect, sdk::rt::FlightEffect_layers) + (Address)j * sdk::rt::FlightLayer_size, sdk::rt::FlightLayer_pulls) != 0;
        bool lasts = false;   // one that never ends keeps the flame
        for (int j = 0; j < At<int>(instance, sdk::rt::FlightInstance_stateCount); ++j)
            lasts |= At<float>(At<Address>(instance, sdk::rt::FlightInstance_states) + (Address)j * sdk::rt::FlightInstance_stateSize, sdk::rt::FlightInstance_stateLife) < 0;
        if (!lasts) return No(s, "a flame burns out");
        parts[i] = {o, instance};
    }
    for (int i = 0; i < At<int>(type, sdk::rt::FlightType_distanceCount); ++i) k.lod.push_back(At<float>(At<Address>(type, sdk::rt::FlightType_distances) + i * 4));
    for (size_t i = 0; i < g_kinds.size(); ++i) {
        const Kind& h = g_kinds[i];
        if (h.asset == k.asset && h.type == k.type && h.trees == k.trees && h.views == k.views && h.emitters == k.emitters && h.scale == k.scale && h.early == k.early &&
            h.lod == k.lod && !memcmp(h.emitter, k.emitter, sizeof h.emitter)) return (int)i;
    }
    if (g_kinds.size() == 254) return No(s, "too many kinds of craft");
    g_kinds.push_back(std::move(k));
    return (int)g_kinds.size() - 1;
}
int Guarded(const Slot& s, Part* parts) {
    __try { return Classify(s, parts); } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// ---- the engine's trees

struct TreeNode { float box[6]; Address vt, data; int capacity, count; };
static_assert(sizeof(TreeNode) == sdk::rt::FlightNode_size && offsetof(TreeNode, vt) == sdk::rt::FlightNode_list && offsetof(TreeNode, data) == sdk::rt::FlightNode_list + kData &&
              offsetof(TreeNode, count) == sdk::rt::FlightNode_list + kCount);
Address Tree(Address scene, int i) { return At<Address>(scene, sdk::rt::FlightScene_trees) + (Address)i * sdk::rt::FlightTree_size; }
std::vector<Address> g_detaching;

// All at once: every node that holds one of them is gone through once.
void Detach() {
    if (g_detaching.empty()) return;
    std::unordered_map<Address, bool> nodes;
    for (const Address e : g_detaching) {
        const Address scene = At<Address>(At<Address>(e));
        for (int k = 0; k + 1 < At<int>(scene, sdk::rt::FlightScene_treeCount); ++k)
            if (At<unsigned>(e, Entity::trees) & (1u << k)) nodes[At<Address>(Tree(scene, k + 1), sdk::rt::FlightTree_nodes) + (Address)At<unsigned>(e, Entity::node) * sizeof(TreeNode)] = true;
    }
    for (const Address e : g_detaching) At<unsigned>(e, Entity::node) = 0xffffffff;
    for (auto& [at, _] : nodes) {
        TreeNode& n = At<TreeNode>(at);
        Address* d = (Address*)n.data;
        int keep = 0;
        for (int i = 0; i < n.count; ++i)
            if (At<unsigned>(d[i], Entity::node) != 0xffffffff) d[keep++] = d[i];
        n.count = keep;
    }
    for (const Address e : g_detaching) At<unsigned>(e, Entity::node) = 0;   // where the engine will look for it, and not find it
    Add(g_total.adopted, g_detaching.size());
    g_detaching.clear();
}
void Attach(Slot& s) {
    if (!s.detached) return;
    s.detached = false;
    const Address e = s.entity, scene = At<Address>(At<Address>(e));
    for (int k = 0; k + 1 < At<int>(scene, sdk::rt::FlightScene_treeCount); ++k)
        if (At<unsigned>(e, Entity::trees) & (1u << k)) ((void (*)(Address, Address, float, float))(g_base + sdk::fn::Flight_TreeAdd))(Tree(scene, k + 1), e, 1e30f, -1e30f);
    Add(g_total.returned, 1);
}

// ---- the array

struct Shells { Address* data; int count; };
Shells List(Address manager) { return {At<Address*>(manager, sdk::rt::FlightManager_crafts + kData), At<int>(manager, sdk::rt::FlightManager_crafts + kCount)}; }

bool Residing();
void Enroll(Slot& s);
void HandOne(int i);
void FreeRow(const Slot& s);
void Import(int i, Address shell) {
    Slot& s = g_slots[i];
    s = {};
    s.shell = shell, s.id = At<uint32_t>(shell, CraftShell::id), s.entity = At<Address>(shell, CraftShell::entity);
    s.mesh = s.entity ? At<Address>(s.entity, Entity::mesh) : 0;
    s.kind = 255, s.fresh = true, s.launched = At<uint8_t>(shell, CraftShell::launched);
    memcpy(s.pos, (void*)(shell + CraftShell::pos), offsetof(Slot, launchPos) - offsetof(Slot, pos));
    memcpy(s.launchPos, (void*)(shell + CraftShell::launchPos), 24);
    s.flames = s.mesh && g_mode != 3 ? exhaust::Seen(s.entity) : nullptr;
    if (Residing()) Enroll(s);
}
static_assert(offsetof(Slot, launchPos) - offsetof(Slot, pos) == CraftShell::id - CraftShell::pos && offsetof(Slot, age) - offsetof(Slot, pos) == CraftShell::age - CraftShell::pos);
static_assert(sdk::rt::ViewCrafts_list == sdk::rt::FlightManager_crafts + kData && sdk::rt::ViewCrafts_count == sdk::rt::FlightManager_crafts + kCount);

bool Finish();
void Resize(int n) {
    Finish();
    g_slots.resize(n), g_shells.resize(n), g_parts.resize((size_t)n * kMaxEmitters), g_world.resize(n), g_placed.resize(n), g_state.resize(n);
    if (g_flying) g_flock.crafts.resize(n);
}
void DropRows();
void Forgotten() {
    Finish(), DropRows();
    g_detaching.clear();
    Resize(0);
    g_kinds.clear();
    g_flying = false, g_settled = false, g_manager = 0;
    g_flock.crafts.clear();
    g_total.now = 0, g_total.detached = 0;
}
void PlaceBoid(int i) {
    const Slot& s = g_slots[i];
    boids::Flock::Place(g_flock.crafts[i], {s.pos[0], s.pos[1], s.pos[2]}, {s.vel[0], s.vel[1], s.vel[2]}, s.id);
}
// The slots follow the manager's list. The engine appends, and fills a gap with the last one.
void Reconcile(const Shells& l) {
    const int had = (int)g_shells.size();
    if (had == l.count && !memcmp(g_shells.data(), l.data, (size_t)had * 8)) return;
    g_settled = false;
    struct Kept { Slot slot; Part parts[kMaxEmitters]; boids::Craft boid; };
    std::unordered_map<Address, int> old;
    std::unordered_map<Address, bool> lost;
    std::vector<Kept> kept;
    std::vector<int> fresh;
    for (int i = 0; i < had; ++i)
        if (i >= l.count || g_shells[i] != l.data[i]) {
            old[g_shells[i]] = (int)kept.size(), lost[g_shells[i]] = true;
            kept.push_back({g_slots[i], {}, g_flying ? g_flock.crafts[i] : boids::Craft{}});
            memcpy(kept.back().parts, &g_parts[(size_t)i * kMaxEmitters], sizeof kept.back().parts);
        }
    Resize(l.count);
    for (int i = 0; i < l.count; ++i) {
        if (i < had && g_shells[i] == l.data[i]) continue;
        const auto k = old.find(l.data[i]);
        g_shells[i] = l.data[i];
        if (k == old.end()) {
            fresh.push_back(i);
        } else {
            g_slots[i] = kept[k->second].slot, lost[l.data[i]] = false;
            memcpy(&g_parts[(size_t)i * kMaxEmitters], kept[k->second].parts, sizeof kept[0].parts);
            if (g_flying) g_flock.crafts[i] = kept[k->second].boid;
            g_slots[i].fresh = true;
        }
    }
    for (const Kept& k : kept) if (lost[k.slot.shell]) FreeRow(k.slot), exhaust::Lost(k.slot.entity);   // before a new one at the same address is seen
    for (const int i : fresh) {
        Import(i, l.data[i]);
        if (g_flying) PlaceBoid(i);
    }
}
void Renew(const Shells& l) {   // ... and the flames they point to
    const int now = exhaust::Generation();
    if (g_generation == now) return Reconcile(l);
    for (Slot& s : g_slots) s.flames = nullptr;
    Reconcile(l);
    for (Slot& s : g_slots) if (At<Address>(s.shell, CraftShell::entity) == s.entity && s.mesh) s.flames = exhaust::Seen(s.entity);
    g_generation = now;
}

int Bin(float d) { return d < .25f ? 0 : std::min(63, 1 + (int)(4.f * std::log2f(d * 4.f))); }
float BinEdge(int b) { return b ? .25f * std::exp2f(b / 4.f) : .25f; }
struct alignas(64) Worker { uint64_t off[64], off_sim[64]; int trails; int again; };
Worker g_worker[65];

bool Scan() {
    Clock c{g_total.scan};
    for (Worker& w : g_worker) w.again = 0;
    return Threads().For((int)g_slots.size(), 256, [&](int from, int to, int worker) {
        for (int i = from; i < to; ++i) {
            if (i + 6 < to) {
                const Address next = g_shells[i + 6];
                _mm_prefetch((const char*)(next + CraftShell::entity), _MM_HINT_T0);
                _mm_prefetch((const char*)(next + CraftShell::shots + kCount), _MM_HINT_T0);
                _mm_prefetch((const char*)Craft(g_slots[i + 6].id), _MM_HINT_T0);
            }
            Slot& s = g_slots[i];
            // another craft at the address of one that is gone
            if (At<uint32_t>(s.shell, CraftShell::id) != s.id || At<Address>(s.shell, CraftShell::entity) != s.entity || At<float>(s.shell, CraftShell::age) != s.age) {
                g_state[i] = 0xff;
                ++g_worker[worker].again;
                continue;
            }
            Sim sim;
            const State state = Read(s.id, sim);
            g_state[i] = (uint8_t)(state | (At<int>(s.shell, CraftShell::shots + kCount) ? kShots : 0));
        }
    });
}

#include "perf_flock_resident.hpp"
bool Residing() { return g_resident; }
void FreeRow(const Slot& s) { if (g_resident && s.trail) g_rows_free.push_back(s.row); }

using ShotFn = bool (*)(Address, float, Address, Address);
void Shots(Address shell, float dt, Address gc) {   // what is flying at this craft
    for (int i = At<int>(shell, CraftShell::shots + kCount) - 1; i >= 0; --i) {
        const Address p = At<Address>(shell, CraftShell::shots + kData) + (Address)i * sdk::rt::FlightShot_size;
        if (((ShotFn)(g_base + sdk::glob::Flight_Shot))(p, dt, gc, shell)) continue;
        ((void (*)(Address, Address))(g_base + sdk::glob::Flight_ShotEnd))(p, gc);
        ((void (*)(Address, int, int))(g_base + sdk::glob::Flight_ShotErase))(shell + CraftShell::shots, i, i + 1);
    }
}
void Strays(Address manager, float dt) {   // what is still flying at crafts of other systems' lists
    const Address gc = manager + sdk::rt::FlightManager_garbage;
    for (int i = At<int>(manager, sdk::rt::FlightManager_strays + kCount) - 1; i >= 0; --i) {
        const Address p = At<Address>(manager, sdk::rt::FlightManager_strays + kData) + (Address)i * sdk::rt::FlightStray_size;
        Address craft = Craft(At<uint32_t>(p, sdk::rt::FlightStray_craft));
        if (!craft) craft = At<Address>(g_base + sdk::glob::View_CraftNull);
        const Address shell = ((Address(*)(Address, Address))(g_base + sdk::fn::View_CraftFind))(manager, craft);
        if (((ShotFn)(g_base + sdk::glob::Flight_Shot))(p, dt, gc, shell)) continue;
        const Address again = At<Address>(manager, sdk::rt::FlightManager_strays + kData) + (Address)i * sdk::rt::FlightStray_size;
        ((void (*)(Address, Address))(g_base + sdk::glob::Flight_ShotEnd))(again, gc);
        ((void (*)(Address, int, int))(g_base + sdk::glob::Flight_StrayErase))(manager + sdk::rt::FlightManager_strays, i, i + 1);
    }
}
void SwapOut(int i) {
    const int last = (int)g_slots.size() - 1;
    if (i != last) {
        g_slots[i] = g_slots[last], g_shells[i] = g_shells[last], g_world[i] = g_world[last], g_placed[i] = g_placed[last], g_state[i] = g_state[last];
        memcpy(&g_parts[(size_t)i * kMaxEmitters], &g_parts[(size_t)last * kMaxEmitters], sizeof(Part) * kMaxEmitters);
        if (g_flying) g_flock.crafts[i] = g_flock.crafts[last];
        if (g_resident) g_input[i] = g_input[last];
    }
    Resize(last);
}

// The few crafts the engine has to look at: under fire, destroyed, in another system.
void Specials(Address manager, float dt, bool paused) {
    const Address gc = manager + sdk::rt::FlightManager_garbage;
    for (int i = (int)g_slots.size() - 1; i >= 0; --i) {
        const uint8_t state = g_state[i];
        if (state == kFly) continue;
        Slot& s = g_slots[i];
        if (paused || (state & 15) == kFly) {
            Shots(s.shell, dt, gc);
            continue;
        }
        if (g_resident && s.detached) HandOne(i), s.look = fleet::kNoClass;
        Attach(s);
        ((void (*)(Address, float, Address))(g_base + sdk::fn::View_CraftFrame))(s.shell, dt, gc);
        const Address before = s.entity;
        s.entity = At<Address>(s.shell, CraftShell::entity);
        const bool gone = At<uint8_t>(s.shell, CraftShell::gone) != 0;
        if (s.entity != before || gone) exhaust::Lost(before), s.flames = nullptr;   // the shell may have let go of it already
        if (!gone) {
            s.known_age = At<float>(s.shell, CraftShell::age);
            if (s.entity != before) s.mesh = s.entity ? At<Address>(s.entity, Entity::mesh) : 0, s.kind = 255, s.flames = s.mesh ? exhaust::Seen(s.entity) : nullptr;
            continue;
        }
        Add(g_total.deaths, 1);
        FreeRow(s);
        const Address shell = s.shell;
        ((void (*)(Address, Address))(g_base + sdk::glob::Flight_Drop))(shell, gc);
        Virtual<void>(shell, 0, 1);
        Address* list = At<Address*>(manager, sdk::rt::FlightManager_crafts + kData);
        int& n = At<int>(manager, sdk::rt::FlightManager_crafts + kCount);
        list[i] = list[n - 1];
        if (n) --n;
        SwapOut(i);
        g_settled = false;
    }
}

// ---- a frame

void Hand(Slot& s, const float* shown, float yaw, const M4& local, int i) {   // into the engine's objects
    const Address h = s.shell;
    memcpy((void*)(h + CraftShell::pos), s.pos, offsetof(Slot, launchPos) - offsetof(Slot, pos));
    if (g_mode == 2) memcpy((void*)(h + CraftShell::pos), shown, 12), At<float>(h, CraftShell::yaw) = yaw;
    if (s.kind == 255) { g_world[i] = local; return; }   // the main thread gives it to the engine
    const Kind& k = g_kinds[s.kind];
    M4& w = g_world[i];
    Scaled(local, k.scale, w);
    memcpy((void*)(s.entity + Entity::local), &local, 64);
    memcpy((void*)(s.mesh + sdk::rt::FlightMesh_matrix), &w, 64);
    At<uint8_t>(s.mesh, sdk::rt::FlightMesh_flags) |= sdk::rt::Flight_moved;
    At<float>(h, CraftShell::custom + 8) = At<float>(s.constants, 8) = Constant2(k, At<float>(h, CraftShell::age));
    Sphere(k, w, g_placed[i]);
    Emit(k, w, &g_parts[(size_t)i * kMaxEmitters]);
}

bool Move(float dt, bool paused, float rate) {
    Clock c{g_total.move};
    const float fading = At<float>(g_base + sdk::glob::Flight_TrailFading);
    const boids::Params q = g_params;
    const bool flock = g_mode == 2, count = !paused && g_total.frames.load(std::memory_order_relaxed) % 8 == 0;
    const int n = (int)g_slots.size();
    for (Worker& w : g_worker) memset(&w, 0, sizeof w);
    std::atomic<int> engine{0};
    // the engine's way; in mode 2 this is where each craft is drawn to
    if (!Threads().For(n, 256, [&](int from, int to, int worker) {
        if (fault::On(fault::kChunk) && !from) RaiseException(0xE0000001, 0, 0, nullptr);
            for (int i = from; i < to; ++i) {
                if (i + 4 < to) {
                    const Slot& a = g_slots[i + 4];
                    for (int b = 0; b < 192; b += 64) _mm_prefetch((const char*)&a + b, _MM_HINT_T0);
                    _mm_prefetch((const char*)a.shell, _MM_HINT_T0), _mm_prefetch((const char*)(a.shell + 64), _MM_HINT_T0);
                    _mm_prefetch((const char*)(a.shell + CraftShell::trail), _MM_HINT_T0), _mm_prefetch((const char*)(a.shell + CraftShell::trail + sdk::rt::ViewTrail_count), _MM_HINT_T0);
                    if (!flock && a.kind != 255) {
                        _mm_prefetch((const char*)(a.entity + Entity::local), _MM_HINT_T0), _mm_prefetch((const char*)(a.mesh + sdk::rt::FlightMesh_matrix), _MM_HINT_T0), _mm_prefetch((const char*)(a.mesh + sdk::rt::FlightMesh_flags), _MM_HINT_T0);
                        const Part* p = &g_parts[(size_t)(i + 4) * kMaxEmitters];
                        for (int e = 0; e < g_kinds[a.kind].emitters; ++e) _mm_prefetch((const char*)p[e].object, _MM_HINT_T0), _mm_prefetch((const char*)(p[e].object + 64), _MM_HINT_T0), _mm_prefetch((const char*)p[e].instance + 64, _MM_HINT_T0);
                    }
                }
                if ((g_state[i] & 15) != kFly) continue;
                Slot& s = g_slots[i];
                Sim sim{};
                const bool sees = Read(s.id, sim) == kFly;
                if (!paused && sees) Fly(s, sim, dt);
                if (s.kind != 255 && s.rate != rate) {   // the clock of its flames: stops with the game
                    s.rate = rate;
                    At<double>(s.entity, Entity::rate) = rate;
                    const Part* p = &g_parts[(size_t)i * kMaxEmitters];
                    for (int e = 0; e < g_kinds[s.kind].emitters; ++e) At<float>(p[e].instance, sdk::rt::FlightInstance_rate) = rate;
                }
                if (flock) {
                    // nearer to its carrier it may stray less: it lands where it should
                    float leash = 1e9f;
                    if (sees) {
                        const Address ship = Ship(sim.object);
                        if (ship) {
                            float at[3];
                            Place(Virtual<Address>(ship + sdk::rt::FlightShip_coordinate, sdk::rt::Flight_vtCoordinate), at);
                            const float x = at[0] - s.pos[0], z = at[2] - s.pos[2];
                            leash = std::max(6.f, .6f * sqrtf(x * x + z * z));
                        }
                    }
                    g_flock.crafts[i].leash = leash;
                    continue;
                }
                float shown[3];
                Launch(s, sees ? sim.object : 0, s.pos, shown);
                M4 local;
                Heading(s.yaw, shown, local);
                At<float>(s.shell, CraftShell::age) = s.age;   // as the engine: the constants still see the old age
                Hand(s, shown, s.yaw, local, i);
                if (!paused) {
                    s.age = dt + s.age;
                    At<float>(s.shell, CraftShell::age) = s.age;
                    if (Follow(At<Trail>(s.shell, CraftShell::trail), shown, dt, fading)) g_worker[worker].trails = 1;
                    if (count && sees && s.age >= 2.f) {
                        const float x = shown[0] - s.target[0], y = shown[1] - s.target[1], z = shown[2] - s.target[2];
                        ++g_worker[worker].off_sim[Bin(sqrtf(x * x + y * y + z * z))];
                    }
                }
                s.fresh = false;
                if (s.kind == 255) engine.fetch_add(1, std::memory_order_relaxed);
            }
        })) return false;
    if (flock) {
        const float before = g_flock.alpha;
        const auto anchor = [&](int i) { const float* p = g_slots[i].pos; return V3{p[0], p[1], p[2]}; };
        const auto live = [&](int i) { return (g_state[i] & 15) == kFly; };
        // At low frame rates several steps make one frame: the trail bends with them.
        const auto mid = [&](int i, V3, int k, int steps) {
            if (steps < 2 || g_slots[i].age < 2.f) return;
            const boids::Craft& b = g_flock.crafts[i];
            const float at[3] = {b.p0.x, b.p0.y, b.p0.z};
            Follow(At<Trail>(g_slots[i].shell, CraftShell::trail), at, k ? dt / steps : dt / steps * (1.f - before), fading);
        };
        if (!g_flock.Advance(Threads(), q, paused ? 0.f : dt, anchor, live, mid)) return false;
        Add(g_total.steps, g_flock.stepped);
        const int steps = g_flock.stepped;
        if (!Threads().For(n, 256, [&](int from, int to, int worker) {
                for (int i = from; i < to; ++i) {
                    if (i + 4 < to) {
                        const Slot& a = g_slots[i + 4];
                        _mm_prefetch((const char*)&a, _MM_HINT_T0), _mm_prefetch((const char*)&g_flock.crafts[i + 4], _MM_HINT_T0), _mm_prefetch((const char*)&g_flock.crafts[i + 4] + 64, _MM_HINT_T0);
                        _mm_prefetch((const char*)(a.shell + 64), _MM_HINT_T0);
                        if (a.kind != 255) {
                            _mm_prefetch((const char*)(a.entity + Entity::local), _MM_HINT_T0), _mm_prefetch((const char*)(a.mesh + sdk::rt::FlightMesh_matrix), _MM_HINT_T0), _mm_prefetch((const char*)(a.mesh + sdk::rt::FlightMesh_flags), _MM_HINT_T0);
                            const Part* p = &g_parts[(size_t)(i + 4) * kMaxEmitters];
                            for (int e = 0; e < g_kinds[a.kind].emitters; ++e) _mm_prefetch((const char*)p[e].object, _MM_HINT_T0), _mm_prefetch((const char*)(p[e].object + 64), _MM_HINT_T0), _mm_prefetch((const char*)p[e].instance + 64, _MM_HINT_T0);
                        }
                    }
                    if ((g_state[i] & 15) != kFly) continue;
                    Slot& s = g_slots[i];
                    V3 p, f, u;
                    g_flock.Pose(i, p, f, u);
                    const float at[3] = {p.x, p.y, p.z};
                    float shown[3];
                    Launch(s, s.launched || 2.f > s.age ? Craft(s.id) : 0, at, shown);
                    M4 local;
                    Heading(f, u, shown, local);
                    Hand(s, shown, atan2f(f.z, f.x) - 1.57079637f, local, i);
                    if (!paused) {
                        s.age = dt + s.age;
                        At<float>(s.shell, CraftShell::age) = s.age;
                        if (Follow(At<Trail>(s.shell, CraftShell::trail), shown, steps > 1 ? dt / steps * g_flock.alpha : dt, fading) || steps > 1) g_worker[worker].trails = 1;
                        if (count && s.age >= 2.f) {   // the first two seconds are the launch from the carrier, as the game has it
                            float x = shown[0] - s.pos[0], y = shown[1] - s.pos[1], z = shown[2] - s.pos[2];
                            ++g_worker[worker].off[Bin(sqrtf(x * x + y * y + z * z))];
                            x = shown[0] - s.target[0], y = shown[1] - s.target[1], z = shown[2] - s.target[2];
                            ++g_worker[worker].off_sim[Bin(sqrtf(x * x + y * y + z * z))];
                        }
                    }
                    s.fresh = false;
                    if (s.kind == 255) engine.fetch_add(1, std::memory_order_relaxed);
                }
            })) return false;
    }
    bool trails = false;
    for (const Worker& w : g_worker) {
        trails |= w.trails != 0;
        if (count) for (int b = 0; b < 64; ++b) Add(g_total.off[b], w.off[b]), Add(g_total.off_sim[b], w.off_sim[b]);
    }
    if (trails) trails::Touched();
    if (engine) {   // entities that stay the engine's: it places them
        Add(g_total.engine, engine.load());
        for (int i = 0; i < n; ++i) {
            const Slot& s = g_slots[i];
            if (s.kind != 255 || !s.entity || (g_state[i] & 15) != kFly) continue;
            ((void (*)(Address, const M4*))(g_base + sdk::glob::Flight_SetTransform))(s.entity, &g_world[i]);
            const Address g = At<Address>(At<Address>(s.entity), sdk::rt::FlightAsset_shading);
            float* d = &At<float>(s.shell, CraftShell::custom);
            const float age = paused ? s.age : s.age - dt;
            if (g) d[0] = At<float>(g, sdk::rt::FlightShading_first), d[1] = At<float>(g, sdk::rt::FlightShading_first + 4), d[2] = At<float>(g, sdk::rt::FlightShading_perAge) * age, d[3] = At<float>(g, sdk::rt::FlightShading_fourth);
            else d[0] = 0, d[1] = 1, d[2] = 0, d[3] = 1;
            ((void (*)(Address, const void*, int))(g_base + sdk::glob::Flight_SetConstants))(s.entity, d, (int)sdk::rt::Flight_constantBytes);
        }
    }
    return true;
}

void Adopt() {
    int looked = 0, changed = 0;
    for (int i = 0; i < (int)g_slots.size(); ++i) {
        Slot& s = g_slots[i];
        if (s.kind != 255 || (g_state[i] & 15) != kFly) continue;
        if (s.wait > 0) { --s.wait; continue; }
        s.wait = 8 + (int)(s.id % 8);
        ++looked;
        const int k = Guarded(s, &g_parts[(size_t)i * kMaxEmitters]);
        if (k < 0) continue;
        s.kind = (uint8_t)k, s.detached = true, s.rate = At<double>(s.entity, Entity::rate), s.constants = At<Address>(s.mesh, sdk::rt::FlightMesh_constants), s.fresh = true;
        memcpy((void*)s.constants, (void*)(s.shell + CraftShell::custom), sdk::rt::Flight_constantBytes);
        g_detaching.push_back(s.entity);
        if (g_resident) Look(s);
        ++changed;
    }
    Detach();
    if (changed) g_settled = false;
    g_total.kinds = (int)g_kinds.size();
}

// The entities the engine keeps are placed by it, where the last loop put them.
void ByEngine(bool paused) {
    for (int i = 0; i < (int)g_slots.size(); ++i) {
        const Slot& s = g_slots[i];
        if (s.kind != 255 || !s.entity || !s.placed || (g_state[i] & 15) != kFly) continue;
        ((void (*)(Address, const M4*))(g_base + sdk::glob::Flight_SetTransform))(s.entity, &s.local);
        const Address g = At<Address>(At<Address>(s.entity), sdk::rt::FlightAsset_shading);
        float* d = &At<float>(s.shell, CraftShell::custom);
        if (g) d[0] = At<float>(g, sdk::rt::FlightShading_first), d[1] = At<float>(g, sdk::rt::FlightShading_first + 4), d[2] = At<float>(g, sdk::rt::FlightShading_perAge) * s.shown_age, d[3] = At<float>(g, sdk::rt::FlightShading_fourth);
        else d[0] = 0, d[1] = 1, d[2] = 0, d[3] = 1;
        ((void (*)(Address, const void*, int))(g_base + sdk::glob::Flight_SetConstants))(s.entity, d, (int)sdk::rt::Flight_constantBytes);
    }
}
void Release() {   // the engine takes over from here; the shells hold everything it needs
    for (Slot& s : g_slots)
        if (At<uint32_t>(s.shell, CraftShell::id) == s.id && At<Address>(s.shell, CraftShell::entity) == s.entity) Attach(s);
    if (!g_slots.empty()) Log("craft_display: %d crafts given back", (int)g_slots.size());
    Forgotten();
}
void Exhaust(bool allowed, float rate);
void Fail(const char* what) {
    ::perf::state::Note(::perf::state::Id::Flock, ::perf::state::Level::Locked, "worker_or_integrity");
    Add(g_total.faults, 1);
    g_broken = true;
    Settle();
    Log("craft_display: %s; off until the next start", what);
    Exhaust(false, 1.f);
    Release();
}

// In its first frame here every craft of the engine's list is made known, and it is taken into the slots in the next one. What
// has left the list by then was never in a slot: what is known of its flames goes as well.
void Prune() {
    if (exhaust::Count() <= g_slots.size()) return;
    std::vector<Address> alive;
    for (const Slot& s : g_slots) if (s.flames) alive.push_back(s.entity);
    exhaust::Only(alive);
}
// Flames change hands: what a craft is made of changes with them.
void Exhaust(bool allowed, float rate) {
    exhaust::Sweep();
    const bool want = allowed && exhaust::Want();
    if (want == exhaust::On()) return;
    Settle();
    for (Slot& s : g_slots) {   // the engine may have put another craft in the place of one since the last frame
        if (At<uint32_t>(s.shell, CraftShell::id) == s.id && At<Address>(s.shell, CraftShell::entity) == s.entity) continue;
        exhaust::Lost(s.entity);
        s.flames = nullptr, s.mesh = 0, s.kind = 255, s.detached = false;
    }
    std::vector<Address> alive;
    for (const Slot& s : g_slots) if (s.flames) alive.push_back(s.entity);
    exhaust::Stale(exhaust::Only(alive));
    exhaust::Switch(want, rate);
    for (int i = 0; i < (int)g_slots.size(); ++i) {
        Slot& s = g_slots[i];
        if (s.kind == 255) { s.wait = 0; continue; }
        const int k = Guarded(s, &g_parts[(size_t)i * kMaxEmitters]);
        if (k >= 0) { s.kind = (uint8_t)k, s.rate = NAN; continue; }
        Attach(s);
        s.kind = 255, s.wait = 0;
    }
    g_settled = false;
}

bool Now(Address manager, float dt) {
    World& w = g_now;
    w.idler = At<Address>(g_base + sdk::glob::g_CurrentInGameIdler);
    if (!w.idler) return false;
    w.crafts = At<Address>(g_base + sdk::db::CStrikeCraft), w.ships = At<Address>(g_base + sdk::db::CShip), w.systems = At<Address>(g_base + sdk::db::CGalacticObject);
    w.system = Find(w.systems, At<uint32_t>(w.idler, sdk::rt::Flight_idlerSystem), sdk::rt::Flight_systemId);
    if (!w.system) w.system = At<Address>(g_base + sdk::glob::TPdxNullObject_CGalacticObject_pInstance);
    w.places = At<Address>(At<Address>(w.idler, sdk::rt::Flight_idlerView), sdk::rt::FlightView_places);
    w.paused = At<uint8_t>(w.idler, sdk::rt::Flight_idlerPaused) != 0;
    w.dt = w.paused ? 0.f : dt;
    w.day = At<float>(w.idler, sdk::rt::Flight_idlerDay);
    w.in = At<float>(g_base + sdk::glob::Flight_SystemScale), w.out = At<float>(g_base + sdk::glob::Flight_GalaxyScale);
    return At<uint32_t>(manager) == At<uint32_t>(w.system, sdk::rt::Flight_systemId);
}

// ---- for the picture

struct EngineList { Address vt, data; int capacity, count; };
static_assert(sizeof(EngineList) == sdk::rt::MeshList_size && offsetof(EngineList, data) == kData && offsetof(EngineList, count) == kCount);
template <typename T>
T* Room(EngineList& l, int more) {   // as the engine's own append, for many at a time
    const int need = l.count + more;
    if (need > l.capacity) {
        const int capacity = std::max(need, (int)((float)l.capacity * At<float>(g_base + sdk::glob::Flight_Growth)));
        const Address data = ((Address(*)(size_t))(g_base + sdk::glob::Flight_New))((size_t)capacity * sizeof(T));
        if (!data) return nullptr;
        memcpy((void*)data, (void*)l.data, (size_t)l.count * sizeof(T));
        const int count = l.count;
        l.count = 0;
        Virtual<void>((Address)&l, sdk::rt::Flight_vtArrayFree);
        l.data = data, l.capacity = capacity, l.count = count;
    }
    return (T*)l.data + l.count;
}
struct MeshItem { int lod, pad; Address mesh; M4 world; };
static_assert(sizeof(MeshItem) == sdk::rt::MeshItem_size && offsetof(MeshItem, lod) == sdk::rt::MeshItem_level && offsetof(MeshItem, mesh) == sdk::rt::MeshItem_mesh && offsetof(MeshItem, world) == sdk::rt::MeshItem_world);

constexpr int kDrawChunk = 512;
struct Chunk { int visible; int first; };
std::vector<Chunk> g_chunks;
std::vector<uint8_t> g_seen;        // per slot: 0 = not in view, otherwise 1 + LOD
std::vector<int> g_offsets;
std::vector<int> g_frames;          // per tree: the frame it was last gone through

// The flames of the crafts in view, also of those whose hull the engine still draws.
std::vector<int> g_group, g_sums, g_per, g_firsts;
bool Own(const Slot& s, Address scene, int tree, unsigned views, const float* eye, const float* plane, M4& world, const M4& local) {   // as the engine decides it
    const Address e = s.entity, asset = At<Address>(e), type = At<Address>(s.mesh, sdk::rt::FlightMesh_type);
    if (!asset || !type || At<Address>(asset) != scene || !(At<unsigned>(e, Entity::trees) & (1u << (tree - 1)))) return false;
    const unsigned v = At<unsigned>(e, Entity::views);
    if ((v && !(v & views)) || !At<uint8_t>(e, Entity::visible) || At<uint8_t>(e, Entity::hidden)) return false;
    Kind k{};
    memcpy(k.sphere, (void*)(type + sdk::rt::FlightType_sphere), 16);
    Scaled(local, At<float>(asset, sdk::rt::FlightAsset_scale), world);
    Placed p;
    Sphere(k, world, p);
    const float x = p.centre[0] - eye[0], y = p.centre[1] - eye[1], z = p.centre[2] - eye[2];
    bool in = At<float>(type, sdk::rt::FlightType_reach) > y * y + z * z + x * x;
    for (int a = 0; in && a < 4; ++a) in = !(p.centre[1] * plane[a * 4 + 1] + p.centre[0] * plane[a * 4] + p.centre[2] * plane[a * 4 + 2] + plane[a * 4 + 3] > p.radius);
    return in;
}
bool Flames(Address scene, int view, int frame, int tree, unsigned views, const float* eye, const float* plane) {   // false: everything has been given back
    const int n = (int)g_slots.size(), chunks = (n + kDrawChunk - 1) / kDrawChunk, sets = exhaust::Sets();
    g_group.resize(n), g_sums.assign((size_t)chunks * sets, 0), g_per.assign(sets, 0);
    if (!Threads().For(n, kDrawChunk, [&](int from, int to, int) {
            int* sums = &g_sums[(size_t)(from / kDrawChunk) * sets];
            for (int i = from; i < to; ++i) {
                g_group[i] = 0;
                const Slot& s = g_slots[i];
                if (!s.flames || !s.flames->set || s.fresh) continue;
                M4 w;
                if (s.detached ? !g_seen[i] : (g_state[i] & 15) != kFly || !Own(s, scene, tree, views, eye, plane, w, g_world[i])) continue;
                ++sums[g_group[i] = s.flames->set];
            }
        })) return Fail("a fault while looking for the visible flames"), false;
    for (int ch = 0; ch < chunks; ++ch) for (int g = 0; g < sets; ++g) { int& o = g_sums[(size_t)ch * sets + g]; const int m = o; o = g_per[g]; g_per[g] += m; }
    std::vector<std::pair<int, Address>> proxies;
    exhaust::Record* const to = exhaust::Open(view, frame, g_per, g_firsts, proxies);
    if (!to) return true;
    const Address buckets = At<Address>(g_base + sdk::glob::Flight_Buckets + view * sdk::rt::MeshList_size);
    EngineList& used = At<EngineList>(g_base + sdk::glob::Flight_UsedBuckets + view * sdk::rt::MeshList_size);
    for (const auto& [t, object] : proxies) {
        EngineList& l = At<EngineList>(buckets + ((Address)t << sdk::rt::FlightBucket_shift) + sdk::rt::FlightBucket_list);
        if (!l.count) if (int16_t* u = Room<int16_t>(used, 1)) *u = (int16_t)t, ++used.count;
        if (Address* r = Room<Address>(l, 1)) *r = object, ++l.count;
    }
    if (!Threads().For(n, kDrawChunk, [&](int from, int end, int) {
            int* at = &g_sums[(size_t)(from / kDrawChunk) * sets];
            for (int i = from; i < end; ++i) {
                const int g = g_group[i];
                if (!g) continue;
                const Slot& s = g_slots[i];
                M4 w;
                if (s.detached) w = g_world[i];
                else Scaled(g_world[i], At<float>(At<Address>(s.entity), sdk::rt::FlightAsset_scale), w);
                to[g_firsts[g] + at[g]++] = exhaust::Of(*s.flames, (const exhaust::Matrix&)w);
            }
        })) return Fail("a fault while writing the flames"), false;
    return true;
}

#include "perf_flock_picture.hpp"

void Draw(Address scene, double dt, Address camera, int view, int frame, int tree) {
    const int n = (int)g_slots.size();
    if (!n || (!g_total.detached.load(std::memory_order_relaxed) && !exhaust::On())) return;
    Clock c{g_total.draw};
    if (g_resident && !Wanted()) Settle();
    if (g_resident) return DrawResident(scene, dt, camera, view, frame, tree);
    const unsigned views = At<unsigned>(scene, sdk::rt::FlightScene_views);
    if ((int)g_frames.size() <= tree) g_frames.resize(tree + 1, -1);
    const bool first = frame != g_frames[tree], flames = At<uint8_t>(scene, sdk::rt::FlightScene_flames) != 0;
    g_frames[tree] = frame;
    const int chunks = (n + kDrawChunk - 1) / kDrawChunk, kinds = (int)g_kinds.size();
    g_chunks.assign(chunks, {}), g_seen.resize(n), g_offsets.assign((size_t)chunks * kinds, 0);
    const uint32_t counter = At<uint32_t>(g_base + sdk::glob::Flight_Frame);
    const float* eye = &At<float>(camera, sdk::rt::FlightCamera_position);
    const float* plane = &At<float>(camera, sdk::rt::FlightCamera_planes);
    const float real = (float)dt;
    if (!Threads().For(n, kDrawChunk, [&](int from, int to, int) {
        if (fault::On(fault::kChunk) && !from) RaiseException(0xE0000001, 0, 0, nullptr);
            const int chunk = from / kDrawChunk;
            for (int i = from; i < to; ++i) {
                g_seen[i] = 0;
                const Slot& s = g_slots[i];
                if (!s.detached) continue;
                const Kind& k = g_kinds[s.kind];
                if (k.scene != scene || !(k.trees & (1u << (tree - 1)))) continue;
                if (k.views && !(k.views & views)) continue;
                if (first && !(k.trees & ((1u << (tree - 1)) - 1))) At<float>(s.entity, Entity::age) += real;
                const Placed& p = g_placed[i];
                const float x = p.centre[0] - eye[0], y = p.centre[1] - eye[1], z = p.centre[2] - eye[2];
                bool in = k.reach > y * y + z * z + x * x + 0.f;
                for (int a = 0; in && a < 4; ++a) in = !(p.centre[1] * plane[a * 4 + 1] + p.centre[0] * plane[a * 4] + p.centre[2] * plane[a * 4 + 2] + plane[a * 4 + 3] > p.radius);
                if (in) At<uint32_t>(s.mesh, sdk::rt::FlightMesh_frame) = counter;
                else if (At<uint32_t>(s.mesh, sdk::rt::FlightMesh_frame) != counter) continue;   // the engine: seen by an earlier camera of this frame counts
                int lod = k.lods - 1;
                if (!k.lod.empty()) {
                    const float* at = g_world[i].m[3];
                    const float u = at[0] - eye[0], v = at[1] - eye[1], w = at[2] - eye[2], d = v * v + u * u + w * w;
                    for (int l = (int)k.lod.size() - 1; l >= 0; --l)
                        if (d >= k.lod[l]) { lod = l; break; }
                }
                g_seen[i] = (uint8_t)(1 + lod);
                ++g_chunks[chunk].visible;
                ++g_offsets[(size_t)chunk * kinds + s.kind];
            }
        })) return Fail("a fault while looking for the visible crafts");
    if (flames && exhaust::On() && !Flames(scene, view, frame, tree, views, eye, plane)) return;
    int visible = 0;
    std::vector<int> per(kinds, 0);
    for (int ch = 0; ch < chunks; ++ch) {
        g_chunks[ch].first = visible, visible += g_chunks[ch].visible;
        for (int k = 0; k < kinds; ++k) { int& o = g_offsets[(size_t)ch * kinds + k]; const int m = o; o = per[k]; per[k] += m; }
    }
    if (!visible) return;
    Add(g_total.visible, visible);
    int early = 0;
    for (int k = 0; k < kinds; ++k) if (g_kinds[k].early) early += per[k];
    const bool all = early == visible;
    EngineList& late = At<EngineList>(g_base + sdk::glob::Flight_SolidLists + view * sdk::rt::MeshList_size);
    EngineList& depth = At<EngineList>(g_base + sdk::glob::Mesh_Lists + view * sdk::rt::MeshList_size);
    MeshItem* a = Room<MeshItem>(late, visible);
    MeshItem* b = early ? Room<MeshItem>(depth, early) : nullptr;
    if (!a || (early && !b)) return;
    // the flames: a list per kind of flame, and the list of those that are not empty
    std::vector<Address*> room((size_t)kinds * kMaxEmitters, nullptr);
    const Address buckets = At<Address>(g_base + sdk::glob::Flight_Buckets + view * sdk::rt::MeshList_size);
    EngineList& used = At<EngineList>(g_base + sdk::glob::Flight_UsedBuckets + view * sdk::rt::MeshList_size);
    struct Spot { int slot; EngineList* list; int first; };   // two kinds can share a list, and it moves when it grows: addresses only once all have their room
    std::vector<Spot> places;
    if (flames)
        for (int k = 0; k < kinds; ++k)
            for (int e = 0; per[k] && e < g_kinds[k].emitters; ++e) {
                const int16_t t = g_kinds[k].emitter[e].bucket;
                EngineList& l = At<EngineList>(buckets + ((Address)t << sdk::rt::FlightBucket_shift) + sdk::rt::FlightBucket_list);
                if (!l.count) if (int16_t* u = Room<int16_t>(used, 1)) *u = t, ++used.count;
                // several flames of one kind of craft can share a list: craft by craft, as the engine fills it
                int same = 0, before = 0;
                for (int o = 0; o < g_kinds[k].emitters; ++o) if (g_kinds[k].emitter[o].bucket == t) { if (o < e) ++before; ++same; }
                if (before) continue;
                if (!Room<Address>(l, per[k] * same)) continue;   // no memory: these flames are left out
                for (int o = 0, at = 0; o < g_kinds[k].emitters; ++o) if (g_kinds[k].emitter[o].bucket == t) places.push_back({k * kMaxEmitters + o, &l, l.count + at++});
                l.count += per[k] * same;
            }
    for (const Spot& p : places) room[p.slot] = (Address*)p.list->data + p.first;
    std::vector<int> stride((size_t)kinds * kMaxEmitters, 0);
    for (int k = 0; k < kinds; ++k)
        for (int e = 0; e < g_kinds[k].emitters; ++e)
            for (int o = 0; o < g_kinds[k].emitters; ++o) stride[(size_t)k * kMaxEmitters + e] += g_kinds[k].emitter[o].bucket == g_kinds[k].emitter[e].bucket;
    if (!Threads().For(n, kDrawChunk, [&](int from, int to, int) {
            const int chunk = from / kDrawChunk;
            int at = g_chunks[chunk].first;
            int of[256];
            for (int k = 0; k < kinds; ++k) of[k] = g_offsets[(size_t)chunk * kinds + k];
            for (int i = from; i < to; ++i) {
                if (!g_seen[i]) continue;
                const Slot& s = g_slots[i];
                const Kind& k = g_kinds[s.kind];
                MeshItem item{g_seen[i] - 1, 0, s.mesh, g_world[i]};
                a[at] = item;
                if (b && all) b[at] = item;
                ++at;
                const int nth = of[s.kind]++;
                if (!flames) continue;
                const Part* p = &g_parts[(size_t)i * kMaxEmitters];
                for (int e = 0; e < k.emitters; ++e) {
                    const size_t r = (size_t)s.kind * kMaxEmitters + e;
                    if (!room[r]) continue;
                    room[r][(size_t)nth * stride[r]] = p[e].object;
                    At<uint8_t>(p[e].instance, sdk::rt::FlightInstance_shown) = 1;
                }
            }
        })) return Fail("a fault while filling the draw lists");
    if (b && !all) for (int i = 0; i < visible; ++i) if (!At<uint8_t>(a[i].mesh, sdk::rt::FlightMesh_transparent)) *b++ = a[i];
    late.count += visible, depth.count += early;
}

// ---- verify: the engine's results against this module's

struct Check {
    Slot slot;
    Part parts[kMaxEmitters];
    M4 local, world;
    int kind;
    bool fly;
};
std::vector<Check> g_checks;
std::vector<Trail> g_trails;
int g_check_turn = 0;
void Mismatch(const char* what, uint32_t id, const void* mine, const void* engine, int floats) {
    if (g_total.mismatches.fetch_add(1) >= 24) return;
    char t[400];
    int at = 0;
    for (int i = 0; i < floats && at < 360; ++i) at += snprintf(t + at, sizeof t - at, " %.9g/%.9g", ((const float*)mine)[i], ((const float*)engine)[i]);
    Log("craft_display: MISMATCH %s of craft %u, mine/engine:%s", what, id, t);
}
void Before(Address manager) {
    const Shells l = List(manager);
    Resize(l.count);
    ++g_check_turn;
    g_checks.assign(l.count, {}), g_trails.resize(l.count / 16 + 1);
    const float fading = At<float>(g_base + sdk::glob::Flight_TrailFading);
    for (int i = 0; i < l.count; ++i) Import(i, l.data[i]), g_shells[i] = l.data[i];
    for (int i = 0; i < l.count; ++i) g_checks[i].kind = Guarded(g_slots[i], g_checks[i].parts);
    Threads().For(l.count, 256, [&](int from, int to, int) {
        for (int i = from; i < to; ++i) {
            Check& c = g_checks[i];
            c.slot = g_slots[i];
            Slot& s = c.slot;
            Sim sim{};
            const State state = Read(s.id, sim);
            c.fly = (state == kFly || (g_now.paused && state == kDead)) && s.entity;
            if (!c.fly) continue;
            if (!g_now.paused) Fly(s, sim, g_now.dt);
            float shown[3];
            Launch(s, state == kFly ? sim.object : 0, s.pos, shown);
            Heading(s.yaw, shown, c.local);
            if (c.kind >= 0) Scaled(c.local, g_kinds[c.kind].scale, c.world);
            if (!g_now.paused) s.age = g_now.dt + s.age;
            if ((i + g_check_turn) % 16 == 0) {
                Trail& t = g_trails[i / 16];
                t = At<Trail>(s.shell, CraftShell::trail);
                if (!g_now.paused) Follow(t, shown, g_now.dt, fading);
            }
        }
    });
}
void AfterUpdate(Address manager) {
    const Shells l = List(manager);
    std::unordered_map<Address, int> now;
    for (int i = 0; i < l.count; ++i) now[l.data[i]] = i;
    for (size_t i = 0; i < g_checks.size(); ++i) {
        Check& c = g_checks[i];
        const Address h = c.slot.shell;
        if (!c.fly) continue;
        if (!now.count(h)) { c.fly = false; continue; }
        Add(g_total.checked, 1);
        if (memcmp(c.slot.pos, (void*)(h + CraftShell::pos), offsetof(Slot, launchPos) - offsetof(Slot, pos))) Mismatch("the state", c.slot.id, c.slot.pos, (void*)(h + CraftShell::pos), 17);
        if (memcmp(&c.local, (void*)(c.slot.entity + Entity::local), 64)) Mismatch("the transform", c.slot.id, &c.local, (void*)(c.slot.entity + Entity::local), 16);
        if (c.kind >= 0) {
            const float want = Constant2(g_kinds[c.kind], g_now.paused ? c.slot.age : g_slots[i].age);
            const Address b = At<Address>(c.slot.mesh, sdk::rt::FlightMesh_constants);
            if (want != At<float>(b, 8)) Mismatch("a constant", c.slot.id, &want, (void*)(b + 8), 1);
            if (memcmp((void*)b, (void*)(h + CraftShell::custom), sdk::rt::Flight_constantBytes)) Mismatch("the constants", c.slot.id, (void*)(h + CraftShell::custom), (void*)b, 8);
        }
        if ((i + g_check_turn) % 16 == 0) {
            const Trail &t = g_trails[i / 16], &e = At<Trail>(h, CraftShell::trail);
            if (t.count != e.count || t.time != e.time || memcmp(t.last, e.last, 12) || memcmp(t.v, e.v, std::max(0, e.count) * sizeof(Vertex))) {
                const float m[4] = {(float)t.count, t.time, t.last[0], t.last[2]}, n[4] = {(float)e.count, e.time, e.last[0], e.last[2]};
                Mismatch("the trail", c.slot.id, m, n, 4);
            }
        }
    }
}
// After the engine's walk through one camera's tree: matrices, flames, and who is in the lists.
void AfterDraw(Address scene, Address camera, int view, int tree, int late0, int depth0) {
    if (g_checks.empty()) return;
    const EngineList& late = At<EngineList>(g_base + sdk::glob::Flight_SolidLists + view * sdk::rt::MeshList_size);
    const EngineList& depth = At<EngineList>(g_base + sdk::glob::Mesh_Lists + view * sdk::rt::MeshList_size);
    std::unordered_map<Address, const MeshItem*> in;
    std::unordered_map<Address, int> early, flames;
    for (int i = late0; i < late.count; ++i) in[((MeshItem*)late.data)[i].mesh] = (MeshItem*)late.data + i;
    for (int i = depth0; i < depth.count; ++i) ++early[((MeshItem*)depth.data)[i].mesh];
    const Address buckets = At<Address>(g_base + sdk::glob::Flight_Buckets + view * sdk::rt::MeshList_size);
    for (const Kind& k : g_kinds)
        for (int e = 0; e < k.emitters; ++e) {
            const EngineList& l = At<EngineList>(buckets + ((Address)k.emitter[e].bucket << sdk::rt::FlightBucket_shift) + sdk::rt::FlightBucket_list);
            if (!l.count || flames.count(((Address*)l.data)[0])) continue;
            for (int i = 0; i < l.count; ++i) ++flames[((Address*)l.data)[i]];
        }
    const float* eye = &At<float>(camera, sdk::rt::FlightCamera_position);
    const float* plane = &At<float>(camera, sdk::rt::FlightCamera_planes);
    for (Check& c : g_checks) {
        if (!c.fly || c.kind < 0) continue;
        const Kind& k = g_kinds[c.kind];
        if (k.scene != scene || !(k.trees & (1u << (tree - 1)))) continue;
        const Address m = c.slot.mesh;
        Add(g_total.lists, 1);
        if (memcmp(&c.world, (void*)(m + sdk::rt::FlightMesh_matrix), 64)) Mismatch("the mesh matrix", c.slot.id, &c.world, (void*)(m + sdk::rt::FlightMesh_matrix), 16);
        // the engine fades with the first and the third; the second and the fourth are whatever was on its stack
        const float* fading = &At<float>(m, sdk::rt::MeshObject_values);
        if (fading[0] != 1.f || fading[2] != 0.f) Mismatch("the fading", c.slot.id, (void*)(c.slot.entity + Entity::age), fading, 1);
        for (int e = 0; e < k.emitters; ++e) {
            const Emitter& x = k.emitter[e];
            M4 to = c.world;
            if (x.placed) Multiply(x.at, c.world, to);
            const float s = Longest(to);
            const Address o = c.parts[e].object;
            if (memcmp(&to, (void*)(o + sdk::rt::FlightFlame_matrix), 64)) Mismatch("a flame's matrix", c.slot.id, &to, (void*)(o + sdk::rt::FlightFlame_matrix), 16);
            if (s != At<float>(o, sdk::rt::FlightFlame_scale)) Mismatch("a flame's scale", c.slot.id, &s, (void*)(o + sdk::rt::FlightFlame_scale), 1);
            const float v = s * x.scale;
            if (x.pulls && v != At<float>(c.parts[e].instance, sdk::rt::FlightInstance_pull)) Mismatch("a flame's pull", c.slot.id, &v, (void*)(c.parts[e].instance + sdk::rt::FlightInstance_pull), 1);
        }
        Placed p;
        Sphere(k, c.world, p);
        const float x = p.centre[0] - eye[0], y = p.centre[1] - eye[1], z = p.centre[2] - eye[2];
        bool see = k.reach > y * y + z * z + x * x + 0.f;
        for (int a = 0; see && a < 4; ++a) see = !(p.centre[1] * plane[a * 4 + 1] + p.centre[0] * plane[a * 4] + p.centre[2] * plane[a * 4 + 2] + plane[a * 4 + 3] > p.radius);
        const auto f = in.find(m);
        bool same = see == (f != in.end());
        if (same && see) {
            const float* at = c.world.m[3];
            int lod = k.lods - 1;
            const float u = at[0] - eye[0], v = at[1] - eye[1], w = at[2] - eye[2], d = v * v + u * u + w * w;
            for (int l = (int)k.lod.size() - 1; l >= 0; --l) if (d >= k.lod[l]) { lod = l; break; }
            same = f->second->lod == lod && !memcmp(&f->second->world, &c.world, 64) && (early.count(m) != 0) == k.early;
            for (int e = 0; e < k.emitters; ++e) same = same && flames.count(c.parts[e].object) && At<uint8_t>(c.parts[e].instance, sdk::rt::FlightInstance_shown);
        }
        if (!same && g_total.list_mismatches.fetch_add(1) < 12) Log("craft_display: MISMATCH craft %u in view: mine %d, engine %d", c.slot.id, see, f != in.end());
    }
}

void (*g_entities)(int, int, Address, bool, Address, double, Address, int, int);
void EntitiesDetour(int node, int depth, Address tree, bool visible, Address scene, double dt, Address camera, int view, int frame) {
    if (depth || !camera || !g_mode) return g_entities(node, depth, tree, visible, scene, dt, camera, view, frame);
    const int index = (int)((tree - At<Address>(scene, sdk::rt::FlightScene_trees)) / sdk::rt::FlightTree_size);
    const int late = At<EngineList>(g_base + sdk::glob::Flight_SolidLists + view * sdk::rt::MeshList_size).count, early = At<EngineList>(g_base + sdk::glob::Mesh_Lists + view * sdk::rt::MeshList_size).count;
    g_entities(node, depth, tree, visible, scene, dt, camera, view, frame);
    if (index < 1) return;
    if (g_mode == 3) AfterDraw(scene, camera, view, index, late, early);
    else Draw(scene, dt, camera, view, frame, index);
}
bool g_on = false;

// The engine code this module replaces, calls or takes for granted, byte for byte.
struct Code {
    const char* name;
    Address rva;
    ptrdiff_t bytes;
    int64_t fingerprint;
};
const Code kCode[] = {
    {"Update", sdk::fn::View_CraftUpdate, sdk::rt::Flight_Update_bytes, sdk::rt::Flight_Update_fingerprint},
    {"Frame", sdk::fn::View_CraftFrame, sdk::rt::Flight_Frame_bytes, sdk::rt::Flight_Frame_fingerprint},
    {"Trail", sdk::fn::View_TrailUpdate, sdk::rt::Flight_Trail_bytes, sdk::rt::Flight_Trail_fingerprint},
    {"Entities", sdk::fn::Particle_EntityUpdate, sdk::rt::Flight_Entities_bytes, sdk::rt::Flight_Entities_fingerprint},
    {"LongestAxis", sdk::fn::Particle_MatrixScale, sdk::rt::Flight_LongestAxis_bytes, sdk::rt::Flight_LongestAxis_fingerprint},
    {"DrawMesh", sdk::fn::Flight_DrawMesh, sdk::rt::Flight_DrawMesh_bytes, sdk::rt::Flight_DrawMesh_fingerprint},
    {"DrawFlame", sdk::fn::Flight_DrawFlame, sdk::rt::Flight_DrawFlame_bytes, sdk::rt::Flight_DrawFlame_fingerprint},
    {"TreeAdd", sdk::fn::Flight_TreeAdd, sdk::rt::Flight_TreeAdd_bytes, sdk::rt::Flight_TreeAdd_fingerprint},
    {"Join", sdk::fn::Flight_Join, sdk::rt::Flight_Join_bytes, sdk::rt::Flight_Join_fingerprint},
    {"SetRate", sdk::fn::Flight_SetRate, sdk::rt::Flight_SetRate_bytes, sdk::rt::Flight_SetRate_fingerprint},
    {"PictureRate", sdk::fn::Flight_PictureRate, sdk::rt::Flight_PictureRate_bytes, sdk::rt::Flight_PictureRate_fingerprint},
    {"Drop", sdk::glob::Flight_Drop, sdk::rt::Flight_Drop_bytes, sdk::rt::Flight_Drop_fingerprint},
    {"Shot", sdk::glob::Flight_Shot, sdk::rt::Flight_Shot_bytes, sdk::rt::Flight_Shot_fingerprint},
    {"ShotEnd", sdk::glob::Flight_ShotEnd, sdk::rt::Flight_ShotEnd_bytes, sdk::rt::Flight_ShotEnd_fingerprint},
    {"ShotErase", sdk::glob::Flight_ShotErase, sdk::rt::Flight_ShotErase_bytes, sdk::rt::Flight_ShotErase_fingerprint},
    {"StrayErase", sdk::glob::Flight_StrayErase, sdk::rt::Flight_StrayErase_bytes, sdk::rt::Flight_StrayErase_fingerprint},
    {"Place", sdk::glob::Flight_Place, sdk::rt::Flight_Place_bytes, sdk::rt::Flight_Place_fingerprint},
    {"TrailSegment", sdk::glob::Flight_TrailSegment, sdk::rt::Flight_TrailSegment_bytes, sdk::rt::Flight_TrailSegment_fingerprint},
    {"ShipPlace", sdk::glob::Flight_ShipPlace, sdk::rt::Flight_ShipPlace_bytes, sdk::rt::Flight_ShipPlace_fingerprint},
    {"ToPicture", sdk::glob::Flight_ToPicture, sdk::rt::Flight_ToPicture_bytes, sdk::rt::Flight_ToPicture_fingerprint},
    {"SpeedStep", sdk::glob::Flight_SpeedStep, sdk::rt::Flight_SpeedStep_bytes, sdk::rt::Flight_SpeedStep_fingerprint},
    {"TurnStep", sdk::glob::Flight_TurnStep, sdk::rt::Flight_TurnStep_bytes, sdk::rt::Flight_TurnStep_fingerprint},
    {"SetTransform", sdk::glob::Flight_SetTransform, sdk::rt::Flight_SetTransform_bytes, sdk::rt::Flight_SetTransform_fingerprint},
    {"Shade", sdk::glob::Flight_Shade, sdk::rt::Flight_Shade_bytes, sdk::rt::Flight_Shade_fingerprint},
    {"SetConstants", sdk::glob::Flight_SetConstants, sdk::rt::Flight_SetConstants_bytes, sdk::rt::Flight_SetConstants_fingerprint},
    {"NodeMatrix", sdk::glob::Flight_NodeMatrix, sdk::rt::Flight_NodeMatrix_bytes, sdk::rt::Flight_NodeMatrix_fingerprint},
    {"Multiply", sdk::glob::Flight_Multiply, sdk::rt::Flight_Multiply_bytes, sdk::rt::Flight_Multiply_fingerprint},
    {"Fade", sdk::glob::Flight_Fade, sdk::rt::Flight_Fade_bytes, sdk::rt::Flight_Fade_fingerprint},
    {"PullFlame", sdk::glob::Flight_PullFlame, sdk::rt::Flight_PullFlame_bytes, sdk::rt::Flight_PullFlame_fingerprint},
    {"Finished", sdk::glob::Flight_Finished, sdk::rt::Flight_Finished_bytes, sdk::rt::Flight_Finished_fingerprint},
    {"Seen", sdk::glob::Flight_Seen, sdk::rt::Flight_Seen_bytes, sdk::rt::Flight_Seen_fingerprint},
    {"Sphere", sdk::glob::Flight_Sphere, sdk::rt::Flight_Sphere_bytes, sdk::rt::Flight_Sphere_fingerprint},
};
bool Same() {
    bool same = true;
    for (const Code& c : kCode) {
        uint32_t h = 2166136261u;
        const auto* p = (const uint8_t*)(g_base + c.rva);
        for (ptrdiff_t i = 0; i < c.bytes; ++i) h = (h ^ p[i]) * 16777619u;
        if (h == (uint32_t)c.fingerprint) continue;
        Log("craft_display: %s differs", c.name);
        same = false;
    }
    return same;
}

}  // namespace

void Install(uintptr_t base) {
    g_base = base;
    g_sin = (MathFn)(base + sdk::glob::Flight_Sin), g_cos = (MathFn)(base + sdk::glob::Flight_Cos), g_atan2 = (Math2Fn)(base + sdk::glob::Flight_Atan2);
    g_ready = Same() && MH_CreateHook((void*)(base + sdk::fn::Particle_EntityUpdate), (void*)&EntitiesDetour, (void**)&g_entities) == MH_OK;
    state::Check(state::Id::Flock, g_ready);
    Log("craft_display: %s", g_ready ? "engine code verified" : "unavailable (engine code differs or a hook failed)");
}

void Apply(int mode, const boids::Params& params) {
    if (!g_ready || mode < 0 || mode > 3 || fault::On(fault::kLayout)) mode = 0;
    {
        std::lock_guard<std::mutex> lock(g_params_mutex);
        if (!(params == g_new_params)) g_new_params = params, g_params_changed = true;
    }
    if (mode && !g_on) {
        g_on = view::ShareCrafts() && MH_EnableHook((void*)(g_base + sdk::fn::Particle_EntityUpdate)) == MH_OK;
        if (!g_on) ::perf::state::Note(::perf::state::Id::FlockEnable, ::perf::state::Level::Locked, "enable");
        else state::Clear(state::Id::FlockEnable);
        if (!g_on) Log("craft_display: the hooks could not be enabled"), mode = 0;
    }
    if (!mode && g_on) {
        // The next game-thread update runs Release(), gives the engine its
        // shells back, and transitions g_mode to zero.  Only then is it safe
        // to remove the detour; stopping it here strands plugin-owned crafts.
        Drain();
        if (!g_mode && !view::ExitBatchOn()) view::StopCrafts();
        if (!g_mode && MH_DisableHook((void*)(g_base + sdk::fn::Particle_EntityUpdate)) == MH_OK) g_on = false;
        else if (g_mode) Log("craft_display: state was not returned; hook remains installed");
    }
    g_want.store(mode);   // the game's thread takes it up at its next update
}

bool Update(uintptr_t manager, float dt, void (*engine)(uintptr_t, float)) {
    const int want = g_broken ? 0 : g_want.load(std::memory_order_relaxed);
    if (!want && !g_mode) return false;
    if (g_params_changed.exchange(false)) {
        std::lock_guard<std::mutex> lock(g_params_mutex);
        g_params = g_new_params;
    }
    const bool whole = Finish();
    if (g_resident && (want != g_mode || !whole)) {
        if (g_manager == manager && Now(manager, dt) && g_system == At<uint32_t>(manager)) Renew(List(manager)), Settle();
        else Forgotten(), exhaust::Clear();
        if (!whole) ::perf::state::Note(::perf::state::Id::Flock, ::perf::state::Level::Locked, "worker_fault");
        if (!whole) g_broken = true, Log("craft_display: a fault while flying the crafts; off until the next start");
    }
    if (!whole) return Update(manager, dt, engine);
    if (want != g_mode) {
        if (!want || want == 3 || g_mode == 3) {
            if (g_manager == manager && Now(manager, dt) && g_system == At<uint32_t>(manager)) {
                Renew(List(manager));
                Exhaust(false, g_now.paused ? 0.f : 1.f);
                Release();
            } else {   // the engine makes the crafts anew
                Forgotten();
                exhaust::Clear();
                Exhaust(false, 1.f);
            }
            g_checks.clear();
        }
        if (g_mode == 2 && want == 1) {   // from where it is seen
            for (Slot& s : g_slots) memcpy(s.pos, (void*)(s.shell + CraftShell::pos), 12), s.yaw = At<float>(s.shell, CraftShell::yaw), memset(s.last, 0x7f, 12);
            g_flying = false, g_flock.crafts.clear();
        }
        g_mode = want, g_settled = false;
        if (!want) return false;
    }
    Clock c{g_total.update};
    Add(g_total.frames, 1);
    if (!Now(manager, dt) || g_manager != manager || g_system != At<uint32_t>(manager)) {
        // another system: everything in the list goes and is made anew by the engine
        Forgotten();
        g_checks.clear();
        g_manager = manager;
        exhaust::Clear();
        Exhaust(g_now.idler && g_mode != 3, 1.f);
        if (!g_now.idler) return false;
        engine(manager, dt);
        g_system = At<uint32_t>(manager);
        g_generation = exhaust::Generation();
        if (g_mode != 3) {   // known before their entities start their flames
            const Shells l = List(manager);
            for (int i = 0; i < l.count; ++i) {
                const Address e = At<Address>(l.data[i], CraftShell::entity);
                if (e && At<Address>(e, Entity::mesh)) exhaust::Seen(e);
            }
        }
        return true;
    }
    g_manager = manager;
    if (g_mode == 3) {
        Before(manager);
        engine(manager, dt);
        AfterUpdate(manager);
        return true;
    }
    if (g_mode == 2 && !g_flying) {
        g_flock.crafts.resize(g_slots.size());
        for (size_t i = 0; i < g_slots.size(); ++i) PlaceBoid((int)i);
        g_flying = true, g_flock.ahead = 0, g_flock.alpha = 1;
    }
    const Shells l = List(manager);
    Renew(l);
    g_total.now = l.count;
    Add(g_total.crafts, l.count);
    const bool paused = g_now.paused;
    const float rate = paused ? 0.f : ((float (*)(Address))(g_base + sdk::fn::Flight_PictureRate))(g_now.idler);
    exhaust::Advance((double)dt * rate);
    if (!l.count) {
        if (g_resident) DropRows();
        Prune();
        // Acknowledge an off request only after Finish/Renew, resident teardown and pruning
        // (the first frame in a system can know entities not yet in slots).
        if (exhaust::On() && !exhaust::Asked() && !g_resident && !g_working && !g_newest && !g_rows_used &&
            g_slots.empty() && g_shells.empty() && g_detaching.empty() && !exhaust::Count())
            Exhaust(true, rate);
        Strays(manager, g_now.dt);
        return true;
    }
    if (g_resident && !Wanted()) Settle();
    if (!(g_resident ? Gather() : Scan())) { Fail("a fault while reading the crafts"); engine(manager, dt); return true; }
    int again = 0;
    for (const Worker& w : g_worker) again += w.again;
    if (again)
        for (int i = 0; i < l.count; ++i)
            if (g_state[i] == 0xff) {
                FreeRow(g_slots[i]);
                exhaust::Lost(g_slots[i].entity);
                Import(i, l.data[i]);
                if (g_flying) PlaceBoid(i);
                Sim sim;
                g_state[i] = (uint8_t)(Read(g_slots[i].id, sim) | (At<int>(l.data[i], CraftShell::shots + kCount) ? kShots : 0));
                if (g_resident) GatherOne(i);
                g_settled = false;
            }
    Specials(manager, g_now.dt, paused);
    Prune();
    Exhaust(true, rate);
    if (paused)   // the engine still shows what is gone from the simulation, where it is
        for (uint8_t& s : g_state) if ((s & 15) == kDead || (s & 15) == kAway) s = kFly;
    Adopt();
    if (!g_resident && Wanted()) Enter();
    if (g_resident) {
        if (paused && g_settled) Add(g_total.still, 1);
        ByEngine(paused);
        Kick(g_now.dt, paused);
    } else if (paused && g_settled) Add(g_total.still, 1);
    else if (!Move(g_now.dt, paused, rate)) { Fail("a fault while moving the crafts"); return true; }
    g_settled = paused;
    int detached = 0;
    for (const Slot& s : g_slots) detached += s.detached;
    g_total.detached = detached;
    Strays(manager, g_now.dt);
    return true;
}

void Forget() { Forgotten(); g_checks.clear(); }
bool Resident() {
    if (g_resident && !Wanted()) Settle();
    return g_resident && g_newest;
}
void Shutdown() { g_crew.End(); }

void Drain() {   // the game's thread gives everything back at its next frame
    g_want.store(0);
    for (int i = 0; i < 6000 && g_mode; ++i) Sleep(5);
}

std::string Stats(double ms_per_cycle) {
    const Total& t = g_total;
    const auto percentile = [&](const std::atomic<uint64_t>* h, double p) {
        uint64_t n = 0, sum = 0;
        for (int b = 0; b < 64; ++b) n += h[b].load();
        for (int b = 0; b < 64; ++b)
            if ((sum += h[b].load()) >= p * n && n) return BinEdge(b);
        return 0.f;
    };
    char b[1200];
    const double frames = std::max<double>(1, (double)t.frames.load());
    snprintf(b, sizeof b,
             "craft_display=%d(frames=%llu still=%llu crafts=%d detached=%d kinds=%d threads=%d update_ms=%.2f scan_ms=%.2f move_ms=%.2f draw_ms=%.2f visible=%.0f steps=%.2f adopted=%llu "
             "returned=%llu engine=%llu deaths=%llu faults=%llu checked=%llu mismatches=%llu lists=%llu list_mismatches=%llu | off anchor p50=%.1f p95=%.1f p99=%.1f max=%.1f | off simulated p50=%.1f "
             "p95=%.1f p99=%.1f max=%.1f",
             g_ready && !g_broken ? g_want.load() : -1, t.frames.load(), t.still.load(), t.now.load(), t.detached.load(), t.kinds.load(), Threads().Workers(), t.update.load() * ms_per_cycle / frames, t.scan.load() * ms_per_cycle / frames,
             t.move.load() * ms_per_cycle / frames, t.draw.load() * ms_per_cycle / frames, t.visible.load() / frames, t.steps.load() / frames, t.adopted.load(), t.returned.load(), t.engine.load(), t.deaths.load(),
             t.faults.load(), t.checked.load(), t.mismatches.load(), t.lists.load(), t.list_mismatches.load(), percentile(t.off, .5), percentile(t.off, .95), percentile(t.off, .99), percentile(t.off, 1),
             percentile(t.off_sim, .5), percentile(t.off_sim, .95), percentile(t.off_sim, .99), percentile(t.off_sim, 1));
    return std::string(b) + " resident=" + std::to_string(g_resident);
}

}  // namespace perf::flock
