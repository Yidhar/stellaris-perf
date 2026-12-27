#pragma once
// The strike crafts as rows the scene thread keeps (perf_fleet.hpp). Included by perf_flock.cpp, in the middle of it.
//   The game's thread only collects, once per loop, what the simulation says of each craft (Gather) and passes it on; how
//   they fly, their trails and what the picture needs is worked out on threads of its own (Job) while the game goes on. No
//   engine code runs there and no engine memory is read. Nothing below touches g_slots while a job is under way: Finish()
//   comes first. A craft is known by its full id; its row number is its own as long as it lives.
//   The engine's objects behind the crafts get only the place (shots aim at it); all the rest when they are given back (Settle).

struct Own {   // a trail, as large as it has to be
    float last[3];
    int count = 0;
    float time = 0;
    std::vector<Vertex> v;
};
struct Input {   // of one craft and loop
    float at[3], speed, turn;
    float ship[2];           // where its carrier is in the simulation
    float from[3];           // and in the picture, while the craft comes out of it
    double burning;          // age of its flames
    uint32_t seed;
    uint16_t set;            // its flames, if they are to be drawn
    bool sees, carried, launching;
};
std::vector<Input> g_input;
bool g_resident = false;
std::vector<std::unique_ptr<fleet::Frame>> g_frames_made;
fleet::Frame* g_newest = nullptr;    // held once by this module
fleet::Frame* g_working = nullptr;   // a job is under way for it
std::vector<uint32_t> g_rows_free;
uint32_t g_rows_used = 0;
struct ClassKey { uint64_t look; int kind; bool operator==(const ClassKey&) const = default; };
struct ClassHash { size_t operator()(const ClassKey& k) const { return (size_t)(k.look ^ (uint64_t)k.kind * 0x9E3779B97F4A7C15ull); } };
std::unordered_map<ClassKey, uint16_t, ClassHash> g_class_of;
std::shared_ptr<const std::vector<std::shared_ptr<const fleet::Class>>> g_classes;
std::vector<int> g_class_slot;       // of each class: a craft of this loop, -1 = none
std::vector<int> g_set_count;        // crafts with each set of flames
int g_set_slot = -1;                 // one that has any
int g_audit = 0;
double g_aged = 0;                   // real seconds since the crafts came here

class Crew {   // one thread that runs a job, with helpers
    std::thread thread_;
    std::atomic<int> asked_{0};
    std::atomic<bool> stop_{false};
    void (*job_)() = nullptr;
public:
    Pool pool;
    bool Kick(void (*job)()) {
        if (!thread_.joinable()) {
            stop_ = false;
            pool.Start(7);
            thread_ = std::thread([this] {
                SetThreadDescription(GetCurrentThread(), L"stellaris_perf crafts");
                for (int seen = 0;;) {
                    int now;
                    while ((now = asked_.load(std::memory_order_acquire)) == seen) WaitOnAddress(&asked_, &seen, sizeof seen, INFINITE);
                    seen = now;
                    if (stop_) return;
                    job_();
                }
            });
        }
        job_ = job, asked_.fetch_add(1, std::memory_order_release), WakeByAddressAll(&asked_);
        return true;
    }
    void End() {
        if (!thread_.joinable()) return;
        stop_ = true, asked_.fetch_add(1), WakeByAddressAll(&asked_);
        thread_.join(), pool.Stop();
    }
};
Crew& g_crew = *new Crew;   // never destroyed: the process may end with the thread asleep

bool Finish() {   // the job of the last loop is done; false: it met a fault
    if (!g_working) return true;
    g_working->Wait();
    const bool ok = g_working->ok;
    g_working = nullptr;
    return ok;
}
void DropRows() {
    if (g_newest) g_newest->refs.fetch_sub(1), g_newest = nullptr;
    g_rows_free.clear(), g_rows_used = 0;
    g_class_of.clear(), g_classes.reset(), g_class_slot.clear();
    g_input.clear(), g_resident = false;
    for (size_t i = g_frames_made.size(); i--;) if (!g_frames_made[i]->refs) g_frames_made.erase(g_frames_made.begin() + i);
}
uint32_t NewRow() {
    if (g_rows_free.empty()) return g_rows_used++;
    const uint32_t r = g_rows_free.back();
    return g_rows_free.pop_back(), r;
}

// What it looks like: crafts that differ in nothing but place and age are drawn together.
void Look(Slot& s) {
    s.look = fleet::kNoClass;
    if (!s.detached || s.kind == 255) return;
    unsigned char e[fleet::kElement];
    const uint64_t look = fleet::LookOf(s.mesh, e);
    s.looks = look;
    if (!look) return;
    const auto [at, fresh] = g_class_of.try_emplace({look, s.kind}, (uint16_t)(g_classes ? g_classes->size() : 0));
    if (fresh) {
        const Kind& k = g_kinds[s.kind];
        auto c = std::make_shared<fleet::Class>();
        memcpy(c->element, e, sizeof e), memcpy(c->sphere, k.sphere, 16);
        c->reach = k.reach, c->per_age = k.custom2, c->lods = k.lods, c->lod = k.lod;
        auto all = std::make_shared<std::vector<std::shared_ptr<const fleet::Class>>>();
        if (g_classes) *all = *g_classes;
        all->push_back(std::move(c));
        g_classes = std::move(all);
    }
    s.look = at->second;
}

// What the simulation says of one craft. The simulation does not run now.
void Collect(int i, bool seen, const Sim& sim) {
    Slot& s = g_slots[i];
    Input& n = g_input[i];
    n = {};
    n.sees = seen;
    if (seen) {
        memcpy(n.at, sim.at, 12), n.speed = sim.speed, n.turn = sim.turn;
        const Address ship = Ship(sim.object);
        if (ship) {
            float at[3];
            Place(Virtual<Address>(ship + sdk::rt::FlightShip_coordinate, sdk::rt::Flight_vtCoordinate), at);
            n.carried = true, n.ship[0] = at[0], n.ship[1] = at[2];
            if (s.launched || 2.f > s.age) {
                const int p = At<int>(ship, sdk::rt::FlightShip_place);
                if (p >= 0 && p < At<int>(g_now.places, sdk::rt::FlightPlace_count)) {
                    float c[4];
                    ((Address(*)(Address, float*))(g_base + sdk::glob::Flight_ShipPlace))(At<Address>(g_now.places, sdk::rt::FlightPlace_data) + (Address)p * sdk::rt::FlightPlace_size, c);
                    n.launching = true;
                    for (int k = 0; k < 3; ++k) n.from[k] = c[k] + s.launchPos[k];
                }
            }
        }
    }
    if (s.flames && s.flames->set) {
        bool shown = s.detached;
        if (!shown && s.entity && s.mesh) shown = At<uint8_t>(s.entity, Entity::visible) && !At<uint8_t>(s.entity, Entity::hidden);
        if (shown) n.set = s.flames->set, n.seed = s.flames->seed, n.burning = exhaust::Clock() - s.flames->born;
    }
}
bool Gather() {   // Scan(), and what Job() needs
    Clock c{g_total.scan};
    for (Worker& w : g_worker) w.again = 0, w.off[0] = 0;
    g_input.resize(g_slots.size());
    const int turn = ++g_audit & 63;
    const bool ok = Threads().For((int)g_slots.size(), 256, [&](int from, int to, int worker) {
        for (int i = from; i < to; ++i) {
            if (i + 6 < to) {
                const Address next = g_shells[i + 6];
                _mm_prefetch((const char*)(next + CraftShell::entity), _MM_HINT_T0), _mm_prefetch((const char*)(next + CraftShell::pos), _MM_HINT_T0);
                _mm_prefetch((const char*)(next + CraftShell::shots + kCount), _MM_HINT_T0);
                _mm_prefetch((const char*)Craft(g_slots[i + 6].id), _MM_HINT_T0);
            }
            Slot& s = g_slots[i];
            if (At<uint32_t>(s.shell, CraftShell::id) != s.id || At<Address>(s.shell, CraftShell::entity) != s.entity || At<float>(s.shell, CraftShell::age) != s.known_age) {
                g_state[i] = 0xff;
                ++g_worker[worker].again;
                continue;
            }
            Sim sim{};
            const State state = Read(s.id, sim);
            g_state[i] = (uint8_t)(state | (At<int>(s.shell, CraftShell::shots + kCount) ? kShots : 0));
            Collect(i, state == kFly, sim);
            if (s.placed) {   // where it is shown now: it was worked out in the last loop and goes on as it went
                float* p = &At<float>(s.shell, CraftShell::pos);
                for (int k = 0; k < 3; ++k) p[k] = s.shown[k] + s.step[k];
                At<float>(s.shell, CraftShell::yaw) = s.shown_yaw;
            }
            if ((i & 63) == turn && s.detached) {
                unsigned char e[fleet::kElement];
                if (fleet::LookOf(s.mesh, e) != s.looks) s.looks = 0, ++g_worker[worker].off[0];   // it looks different by now
            }
        }
    });
    uint64_t other = 0;
    for (const Worker& w : g_worker) other += w.off[0];
    if (other) {
        for (Slot& s : g_slots) if (s.detached && !s.looks) Look(s);
        g_settled = false;
    }
    return ok;
}
void GatherOne(int i) {
    Sim sim{};
    if ((int)g_input.size() <= i) g_input.resize(i + 1);
    const bool seen = Read(g_slots[i].id, sim) == kFly;
    Collect(i, seen, sim);
}

// ---- the job

struct Task { fleet::Frame* frame; float dt, fading; bool paused; boids::Params q; } g_task;

bool FollowOwn(Own& t, const float* at, float dt, float fading) {   // Follow(), for a trail of ours
    if ((int)t.v.size() < t.count + 4) t.v.resize(std::min<size_t>(128 + 4, (size_t)t.count + 4 + t.count / 4 + 4));
    return Follow(t, at, dt, fading);
}
bool Work(fleet::Frame& f) {
    const float dt = g_task.dt, fading = g_task.fading;
    const bool paused = g_task.paused;
    const int n = (int)g_slots.size();
    Pool& pool = g_crew.pool;
    const auto live = [&](int i) { return (g_state[i] & 15) == kFly; };
    bool ok = pool.For(n, 512, [&](int from, int to, int) {
        for (int i = from; i < to; ++i) {
            if (!live(i)) continue;
            Slot& s = g_slots[i];
            const Input& x = g_input[i];
            Sim sim{{x.at[0], x.at[1], x.at[2]}, x.speed, x.turn, 0};
            if (!paused && x.sees) Fly(s, sim, dt, &atan2f);
            float leash = 1e9f;
            if (x.carried) {
                const float a = x.ship[0] - s.pos[0], b = x.ship[1] - s.pos[2];
                leash = std::max(6.f, .6f * sqrtf(a * a + b * b));
            }
            g_flock.crafts[i].leash = leash;
        }
    });
    const float before = g_flock.alpha;
    const auto anchor = [&](int i) { const float* p = g_slots[i].pos; return V3{p[0], p[1], p[2]}; };
    const auto mid = [&](int i, V3, int k, int steps) {
        if (steps < 2 || g_slots[i].age < 2.f) return;
        const boids::Craft& b = g_flock.crafts[i];
        const float at[3] = {b.p0.x, b.p0.y, b.p0.z};
        FollowOwn(*g_slots[i].trail, at, k ? dt / steps : dt / steps * (1.f - before), fading);
    };
    ok = ok && g_flock.Advance(pool, g_task.q, paused ? 0.f : dt, anchor, live, mid);
    const int steps = g_flock.stepped;
    constexpr int kChunk = 512;
    const int chunks = (n + kChunk - 1) / kChunk;
    struct Part { int rows, pieces, vertices; };
    std::vector<Part> part(chunks + 1);
    ok = ok && pool.For(n, kChunk, [&](int from, int to, int) {
        Part& p = part[from / kChunk];
        for (int i = from; i < to; ++i) {
            Slot& s = g_slots[i];
            const Input& x = g_input[i];
            if (live(i)) {
                V3 at, forward, up;
                g_flock.Pose(i, at, forward, up);
                float shown[3] = {at.x, at.y, at.z};
                if (x.launching && (s.launched || 2.f > s.age)) LaunchFrom(s, x.from, &at.x, shown);
                Heading(forward, up, shown, s.local);
                const V3 d = V3{shown[0], shown[1], shown[2]} - V3{s.shown[0], s.shown[1], s.shown[2]};
                const bool goes_on = s.placed && !paused && boids::Dot(d, d) < 200 * 200;
                s.step[0] = goes_on ? d.x : 0, s.step[1] = goes_on ? d.y : 0, s.step[2] = goes_on ? d.z : 0;
                memcpy(s.shown, shown, 12);
                s.shown_yaw = atan2f(forward.z, forward.x) - 1.57079637f, s.shown_age = s.age;
                s.placed = true, s.fresh = false;
                if (!paused) {
                    s.age = dt + s.age;
                    FollowOwn(*s.trail, shown, steps > 1 ? dt / steps * g_flock.alpha : dt, fading);
                }
            }
            const int v = s.trail->count >= 3 ? s.trail->count & ~1 : 0;
            if (!live(i) && !v) continue;
            ++p.rows, p.pieces += v != 0, p.vertices += v ? v + 2 : 0;
        }
    });
    if (!ok) return false;
    Part sum{};
    for (Part& p : part) { const Part m = p; p = sum; sum.rows += m.rows, sum.pieces += m.pieces, sum.vertices += m.vertices; }
    f.rows.resize(sum.rows), f.pieces.resize(sum.pieces), f.vertices.resize(sum.vertices);
    return pool.For(n, kChunk, [&](int from, int to, int) {
        Part p = part[from / kChunk];
        for (int i = from; i < to; ++i) {
            const Slot& s = g_slots[i];
            const Input& x = g_input[i];
            const int v = s.trail->count >= 3 ? s.trail->count & ~1 : 0;
            if (!live(i) && !v) continue;
            fleet::Row& r = f.rows[p.rows];
            r = {};
            r.id = s.id, r.at = s.row, r.cls = live(i) ? s.look : fleet::kNoClass, r.set = live(i) ? x.set : 0, r.seed = x.seed;
            Scaled(s.local, s.scale, *(M4*)r.world);
            r.age = s.shown_age, r.burning = x.burning, r.piece = -1;
            if (v) {
                r.piece = p.pieces;
                p.vertices += 2;   // what joins it to the one before
                f.pieces[p.pieces++] = {p.rows, p.vertices, v};
                static_assert(sizeof(Vertex) == sizeof(fleet::Vertex));
                memcpy(&f.vertices[p.vertices], s.trail->v.data(), (size_t)v * sizeof(Vertex));
                p.vertices += v;
            }
            ++p.rows;
        }
    });
}
void Job() {
    fleet::Frame& f = *g_task.frame;
    __try { f.ok = Work(f); } __except (EXCEPTION_EXECUTE_HANDLER) { f.ok = false; }
    f.Done();
}
void Summarize() {   // for the walk of this loop, on the game's thread
    g_class_slot.assign(g_classes ? g_classes->size() : 0, -1);
    g_set_count.assign(exhaust::Sets(), 0), g_set_slot = -1;
    for (int i = 0; i < (int)g_slots.size(); ++i) {
        if ((g_state[i] & 15) != kFly) continue;
        const Slot& s = g_slots[i];
        if (s.look != fleet::kNoClass && g_class_slot[s.look] < 0) g_class_slot[s.look] = i;
        if (const int k = g_input[i].set; k && k < (int)g_set_count.size()) { ++g_set_count[k]; if (g_set_slot < 0) g_set_slot = i; }
    }
}
void Kick(float dt, bool paused) {
    Summarize();
    if (paused && g_settled && g_newest) return;   // the same as before
    fleet::Frame* f = nullptr;
    for (auto& x : g_frames_made) if (!x->refs) { f = x.get(); break; }
    if (!f) g_frames_made.push_back(std::make_unique<fleet::Frame>()), f = g_frames_made.back().get();
    static uint64_t serial = 0;
    f->refs = 1, f->done = 0, f->ok = true, f->serial = ++serial, f->rows_at = g_rows_used, f->classes = g_classes ? g_classes : std::make_shared<std::vector<std::shared_ptr<const fleet::Class>>>();
    if (g_newest) g_newest->refs.fetch_sub(1);
    g_newest = f;
    g_task = {f, dt, At<float>(g_base + sdk::glob::Flight_TrailFading), paused, g_params};
    g_working = f;
    g_crew.Kick(&Job);
}

// ---- to and fro

void Enroll(Slot& s) {   // the slot is new here
    s.trail = std::make_shared<Own>();
    const Trail& t = At<Trail>(s.shell, CraftShell::trail);
    const int n = std::clamp(t.count, 0, 128);
    memcpy(s.trail->last, t.last, 12), s.trail->time = t.time, s.trail->count = t.count < 0 ? -1 : n;
    s.trail->v.resize((size_t)n + 4), memcpy(s.trail->v.data(), t.v, (size_t)n * sizeof(Vertex));
    s.row = NewRow();
    s.known_age = At<float>(s.shell, CraftShell::age);
    const Address asset = s.entity ? At<Address>(s.entity) : 0;
    s.scale = asset ? At<float>(asset, sdk::rt::FlightAsset_scale) : 1.f;
    memcpy(s.shown, (void*)(s.shell + CraftShell::pos), 12), s.placed = false;
    Look(s);
}
void Enter() {
    g_resident = true, g_aged = 0;
    for (int i = 0; i < (int)g_slots.size(); ++i) Enroll(g_slots[i]), GatherOne(i);
    g_settled = false;
}
void HandOne(int i) {   // into the engine's objects: all it would find there otherwise
    Slot& s = g_slots[i];
    const Address h = s.shell;
    memcpy((void*)(h + CraftShell::pos), s.pos, offsetof(Slot, launchPos) - offsetof(Slot, pos));
    if (s.placed) memcpy((void*)(h + CraftShell::pos), s.shown, 12), At<float>(h, CraftShell::yaw) = s.shown_yaw;
    s.known_age = s.age;
    if (s.trail) {
        Trail& t = At<Trail>(h, CraftShell::trail);
        memcpy(t.last, s.trail->last, 12), t.time = s.trail->time, t.count = std::min(s.trail->count, 128);
        if (t.count > 0) memcpy(t.v, s.trail->v.data(), (size_t)t.count * sizeof(Vertex));
    }
    g_world[i] = s.local;
    if (s.kind == 255 || !s.placed || !s.detached) return;
    const Kind& k = g_kinds[s.kind];
    M4& w = g_world[i];
    Scaled(s.local, k.scale, w);
    memcpy((void*)(s.entity + Entity::local), &s.local, 64), memcpy((void*)(s.mesh + sdk::rt::FlightMesh_matrix), &w, 64);
    At<uint8_t>(s.mesh, sdk::rt::FlightMesh_flags) |= sdk::rt::Flight_moved;
    At<float>(h, CraftShell::custom + 8) = At<float>(s.constants, 8) = Constant2(k, s.shown_age);
    At<float>(s.entity, Entity::age) += (float)g_aged;
    Sphere(k, w, g_placed[i]);
    Emit(k, w, &g_parts[(size_t)i * kMaxEmitters]);
    s.rate = NAN;
}
void Settle() {   // from here on as before; the slots go on
    if (!g_resident) return;
    Finish();
    const Shells l = List(g_manager);
    const bool same = l.count == (int)g_shells.size() && !memcmp(g_shells.data(), l.data, (size_t)l.count * 8);
    std::unordered_map<Address, bool> there;
    if (!same) for (int i = 0; i < l.count; ++i) there[l.data[i]] = true;
    for (int i = 0; i < (int)g_slots.size(); ++i) {
        Slot& s = g_slots[i];
        if ((same || there.count(s.shell)) && At<uint32_t>(s.shell, CraftShell::id) == s.id && At<Address>(s.shell, CraftShell::entity) == s.entity) HandOne(i);
        s.trail.reset();
    }
    DropRows();
    trails::Touched();
    g_settled = false;
}
bool Wanted() { return scene::Recording() && g_mode == 2 && g_flying && !g_broken && exhaust::On() && trails::Batched() && fleet::Usable(); }
