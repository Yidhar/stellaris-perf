
#pragma once
// While the scene thread draws. Included by perf_turrets.cpp, in the middle of it. Two things that make the engine's own walks over the ships cheaper without
// changing what they do: the search for a named place that passes over turrets which cannot have it, and reading ahead.

// ---- a named place ("locator") on an entity or on what hangs on it. Whether a name is found on one entity depends only on
// its asset (PlaceOf reads the asset's own list and the mesh's nodes); the engine compares the texts for every entity, every time.

using PlaceFindFn = Address (*)(Address entity, const char* name, int* out);
using PlaceOfFn = bool (*)(Address asset, const char* name, int* out);
PlaceFindFn g_place_find;

struct Found { bool there = false; int out[2] = {}; };
struct NameTable { std::string name; std::unordered_map<Address, Found> of; };
std::vector<std::unique_ptr<NameTable>> g_names;
int g_names_since = 0;

NameTable& TableOf(const char* name) {
    for (auto& t : g_names) if (t->name == name) return *t;
    if (g_names.size() >= 64) g_names.clear();
    g_names.push_back(std::make_unique<NameTable>());
    g_names.back()->name = name;
    return *g_names.back();
}
const Found& On(NameTable& t, Address asset) {
    const auto [f, fresh] = t.of.try_emplace(asset);
    if (fresh) f->second.there = Engine<PlaceOfFn>(sdk::glob::Scene_PlaceOf)(asset, t.name.c_str(), f->second.out);
    return f->second;
}
// the engine's order: the entity itself, then what is attached to it, one after the other, each to the bottom
Address Search(Address e, NameTable& t, int* out) {
    const Address asset = At<Address>(e, Entity::asset);
    if (!asset) return g_place_find(e, t.name.c_str(), out);
    if (const Found& f = On(t, asset); f.there) { out[0] = f.out[0], out[1] = f.out[1]; return e; }
    const EngineList& l = ListOf(e);
    if (l.count < 1) return 0;
    if (Section* s = SectionOf(e); s && !s->lent.Open()) {
        if (l.count != s->known) s->reorder = true;
        if (s->reorder) Order(*s);
        bool none = true;
        for (const Address a : s->assets) none = none && a && !On(t, a).there;
        if (none) {   // no turret has it: only what else hangs here, in the engine's order
            for (const Address o : s->other) if (const Address r = Search(o, t, out)) return r;
            return 0;
        }
    }
    const Address* all = (const Address*)l.data;
    for (int i = 0, n = l.count; i < n; ++i) if (const Address r = Search(all[i], t, out)) return r;
    return 0;
}
// While Frame() asks for the spots of all new targets nothing is built or taken down: the same name on the same ship is the same place.
struct Spotted { Address e = 0, r = 0; unsigned stamp = 0; int out[2] = {}; char name[28] = {}; };
Spotted g_spotted[4096];
Address PlaceFindDetour(Address e, const char* name, int* out) {
    if (g_mode != 1 || g_sections.empty() || !Mine() || !e || !name || !scene::Recording()) return g_place_find(e, name, out);
    if (g_names_since != g_tick >> 6) g_names_since = g_tick >> 6, g_names.clear();   // assets come and go only with the game's data; asked again now and then all the same
    if (g_spotting) {
        Count h = e * 0x9E3779B97F4A7C15ull;
        size_t n = 0;
        for (; name[n] && n < sizeof Spotted::name; ++n) h = (h ^ (unsigned char)name[n]) * 1099511628211ull;
        if (n < sizeof Spotted::name) {
            Spotted& x = g_spotted[h >> 40 & 4095];
            if (x.stamp == g_spotting && x.e == e && !memcmp(x.name, name, n + 1)) {
                if (x.r) out[0] = x.out[0], out[1] = x.out[1];
                return x.r;
            }
            int o[2] = {};
            const Address r = Search(e, TableOf(name), o);
            if (r) out[0] = o[0], out[1] = o[1];
            x.e = e, x.r = r, x.stamp = g_spotting, x.out[0] = o[0], x.out[1] = o[1];
            memcpy(x.name, name, n + 1);
            return r;
        }
    }
    return Search(e, TableOf(name), out);
}

// ---- reading ahead. The engine goes over all ships one after the other, and what it touches lies all over the memory: most of the
// time is waiting. The addresses it will need are the same as last time, so the next ones are asked for in good time. Nothing is read
// or written here, an address that is no longer good does no harm.

// one ship's picture
using ShipUpdateFn = bool (*)(Address graphics, float a, float b, Address c, Address d);
ShipUpdateFn g_ship_update;
constexpr size_t kAheadShips = 48;   // with fewer it is all in the caches anyway
bool g_ahead_ready = false, g_ahead_on = false;   // the hooks can be had, and are
bool g_ahead_broken = false, g_ahead_many = false;
size_t g_ahead_ships = 0;

struct Ahead { std::vector<Address> lines; int until = 0; };   // address of the first line | lines - 1
std::unordered_map<Address, Ahead> g_ahead;
struct Route {
    struct Stop { Address key; Ahead* list; };
    std::vector<Stop> now, last;
    size_t at = 0;
    int frame = -1;
    void Clear() { now.clear(), last.clear(), at = 0; }
};
Route g_ships_route, g_walk_route;
int g_walk_depth = 0;
void ForgetAhead() { g_ships_route.Clear(), g_walk_route.Clear(), g_ahead.clear(); }

void Line(std::vector<Address>& to, Address p, int lines) { if (p) to.push_back((p & ~(Address)63) | (Address)(lines - 1)); }
void Gather(std::vector<Address>& to, Address e, int deep) {
    if (!e || to.size() > 600) return;
    Line(to, e, 6);
    if (const Address m = At<Address>(e, Entity::mesh)) {
        // an entity that has only particles carries another, smaller object here
        if (At<Address>(m) == g_base + sdk::glob::Flight_MeshTable) Line(to, m, 4), Line(to, At<Address>(m, Mesh::levels), 1);
        else Line(to, m, 2);
    }
    if (const int n = At<int>(e, Entity::particles)) {
        const Address* p = (const Address*)At<Address>(e, sdk::rt::FlightEntity_particles);
        Line(to, (Address)p, 1);
        for (int i = 0; i < n && i < 8; ++i) Line(to, p[i], 1);
    }
    if (deep > 6) return;
    if (Section* s = SectionOf(e); s && !s->lent.Open()) {
        for (const Address c : s->visible) Gather(to, c, deep + 1);
        return;
    }
    const EngineList& l = ListOf(e);
    if (l.count > 0) Line(to, (Address)l.data, std::min(64, (l.count + 7) / 8 + 1));
    for (int i = 0; i < l.count; ++i) Gather(to, ((const Address*)l.data)[i], deep + 1);
}
void GatherShip(std::vector<Address>& to, Address g) {
    Line(to, g, 12);
    const Address ship = Ship(At<int>(g, sdk::rt::ScenePicture_ship));
    if (ship) Line(to, ship, 5), Line(to, ship + sdk::rt::FlightShip_place, 1);
    const Address states = At<int>(g, sdk::rt::ScenePicture_stateCount) > 0 ? Engine<Address (*)(Address)>(sdk::glob::Turret_States)(g) : 0;
    if (!states) return;
    Line(to, states, 1);
    Gather(to, At<Address>(states, sdk::rt::TurretState_entity), 0);
    if (!ship || !Virtual<bool>(ship, sdk::rt::Flight_vtShipValid)) return;
    const int parts = At<int>(states, sdk::rt::TurretState_sectionCount);
    for (int k = 0; k < parts && k < 8; ++k) {
        const Address d = At<Address>(states, sdk::rt::TurretState_sections) + (Address)k * sdk::rt::TurretSection_size;
        Line(to, d, 2);
        const int t = At<int>(d, SectionData::partCount);
        if (t <= 0 || g_by_data.count(d)) continue;
        Line(to, At<Address>(d, SectionData::parts), std::min<int>(64, (int)(((Address)t * Part::size + 63) / 64)));
        const Address c = Engine<Address (*)(Address)>(sdk::glob::Turret_Components)(d);
        const int w = c ? At<int>(c, sdk::rt::TurretComponents_count) : 0;
        const Address* weapon = w > 0 ? At<const Address*>(c, sdk::rt::TurretComponents_list) : nullptr;
        for (int q = 0; q < w && q < 64; ++q) Line(to, weapon[q], 4);
    }
}
// it is only a hint: if the addresses cannot be collected the game goes on without it
template <typename G>
bool Collect(G& gather, std::vector<Address>& to, Address key) {
    __try {
        if (fault::On(fault::kAhead)) to.push_back(At<Address>(64));
        gather(to, key);
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}
template <typename G>
void ReadAhead(Route& r, Address key, int ahead, int far_, G&& gather) {
    const int frame = At<int>(g_base + sdk::glob::Flight_Frame);
    if (frame != r.frame) r.frame = frame, std::swap(r.now, r.last), r.now.clear(), r.at = 0;
    if (r.now.size() > 100000) return;
    Ahead* mine = nullptr;
    if (r.at < r.last.size() && r.last[r.at].key == key) mine = r.last[r.at].list;
    else {
        size_t k = r.at;
        const size_t end = std::min(r.last.size(), r.at + 48);
        while (k < end && r.last[k].key != key) ++k;
        if (k < end) mine = r.last[k].list, r.at = k;
    }
    if (!mine) mine = &g_ahead[key];
    r.now.push_back({key, mine});
    ++r.at;
    if (mine->until <= g_ahead_clock) {   // what hangs on it changes now and then
        mine->lines.clear();
        if (!Collect(gather, mine->lines, key)) {
            g_ahead_broken = true, mine->lines.clear();
            state::Note(state::Id::TurretAhead, state::Level::Partial, "ahead_read_fault");
            Log("turret_store: reading ahead met a bad address; off until the game starts again");
            return;
        }
        mine->until = g_ahead_clock + 48 + (int)(key >> 6 & 31);
    }
    for (size_t k = r.at + ahead; k < r.at + ahead + far_ && k < r.last.size(); ++k) {
        if (far_ > 1 && k != r.at + ahead + far_ - 1 && r.at != 1) continue;   // only the first call of a frame asks for several
        for (const Address v : r.last[k].list->lines) {
            const char* p = (const char*)(v & ~(Address)63);
            for (int n = (int)(v & 63); n >= 0; --n) _mm_prefetch(p + n * 64, _MM_HINT_T1);
        }
    }
}
bool AheadOn() { return g_ahead_many && scene::Recording() && !g_ahead_broken; }
bool ShipUpdateDetour(Address g, float a, float b, Address c, Address d) {
    if (scene::Recording() && !g_ahead_broken) {
        g_thread = GetCurrentThreadId();
        static int seen = -1;
        if (const int frame = At<int>(g_base + sdk::glob::Flight_Frame); frame != seen) {
            seen = frame, ++g_ahead_clock;
            g_ahead_many = g_ahead_ships >= kAheadShips, g_ahead_ships = 0;
            if (g_ahead.size() > 60000 || !g_ahead_many && !g_ahead.empty()) ForgetAhead();
            if (g_ahead_many && g_armed.load(std::memory_order_acquire) == kOut) Arm(true);
        }
        ++g_ahead_ships;
        if (g_ahead_many) ReadAhead(g_ships_route, g, 0, 2, GatherShip);
    } else if (!g_ahead.empty()) ForgetAhead();
    return g_ship_update(g, a, b, c, d);
}
void WalkAhead(Address e) {   // an entity that hangs directly on a root
    ReadAhead(g_walk_route, e, 2, 4, [](std::vector<Address>& to, Address x) {
        if (const Address p = At<Address>(x, Entity::parent)) Line(to, p, 6), Line(to, At<Address>(p, Entity::mesh), 4);
        Gather(to, x, 0);
    });
}
