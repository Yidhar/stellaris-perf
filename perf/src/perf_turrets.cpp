#include "perf_state.hpp"
#include "perf_turrets.hpp"
#include "perf_fault.hpp"
#include "perf_instances.hpp"
#include "perf_pool.hpp"
#include "perf_short_list.hpp"
#include "perf_scene.hpp"
#include "perf_tweaks.hpp"
#include "stellaris_sdk.hpp"

#include "MinHook.h"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <string>
#include <vector>

namespace perf::turrets {
namespace {

using Address = uintptr_t;
using Count = uint64_t;
Address g_base = 0;
template <typename T>
T& At(Address p, ptrdiff_t offset = 0) { return *(T*)(p + offset); }
template <typename R, typename... A>
R Virtual(Address object, int slot, A... a) { return ((R(*)(Address, A...))At<Address>(At<Address>(object), slot * 8))(object, a...); }
template <typename F>
F Engine(Address rva) { return (F)(g_base + rva); }
inline void Fetch(Address a) { _mm_prefetch((const char*)a, _MM_HINT_T0); }

// ---- the engine's layouts

constexpr ptrdiff_t kData = sdk::rt::CPdxArray_data, kCount = sdk::rt::CPdxArray_count;
struct Entity {
    enum : ptrdiff_t { asset = 0, state = sdk::rt::FlightEntity_state, mesh = sdk::rt::FlightEntity_mesh, local = sdk::rt::FlightEntity_local, particles = sdk::rt::FlightEntity_particleCount,
                       parent = sdk::rt::FlightEntity_parent, node = sdk::rt::TurretEntity_node, how = sdk::rt::TurretEntity_how, list = sdk::rt::TurretEntity_list - kData,
                       second = sdk::rt::FlightEntity_children, left = sdk::rt::TurretEntity_left, age = sdk::rt::FlightEntity_age, fadeIn = sdk::rt::FlightEntity_fadeIn,
                       fading = sdk::rt::TurretEntity_fading, fadeOut = sdk::rt::FlightEntity_fadeOut, sounds = sdk::rt::FlightEntity_sounds, visible = sdk::rt::FlightEntity_visible,
                       ends = sdk::rt::FlightEntity_ends, follows = sdk::rt::TurretEntity_follows, hidden = sdk::rt::FlightEntity_hidden, dying = sdk::rt::FlightEntity_dying };
};
struct Mesh {
    enum : ptrdiff_t { matrix = sdk::rt::FlightMesh_matrix, values = sdk::rt::MeshObject_values, type = sdk::rt::MeshObject_asset, flags = sdk::rt::FlightMesh_flags, bones = sdk::rt::MeshObject_bones,
                       constants = sdk::rt::MeshObject_constants, constantBytes = sdk::rt::MeshObject_constantBytes, levels = sdk::rt::MeshObject_levels, levelCount = sdk::rt::MeshObject_levelCount,
                       textures = sdk::rt::MeshObject_textures, textureSlot = sdk::rt::MeshObject_textureSlot };
};
struct Part {   // a turret of a section, as the engine keeps it
    enum : ptrdiff_t { ship = sdk::rt::TurretPart_ship, shots = sdk::rt::TurretPart_shots, section = sdk::rt::TurretPart_section, weapon = sdk::rt::TurretPart_weapon,
                       entityIndex = sdk::rt::TurretPart_entityIndex, side = sdk::rt::TurretPart_side, entity = sdk::rt::TurretPart_entity, second = sdk::rt::TurretPart_second,
                       effect = sdk::rt::TurretPart_effect, angle = sdk::rt::TurretPart_angle, size = sdk::rt::TurretPart_size };
};
struct Weapon {   // the simulation's component behind it; only read
    enum : ptrdiff_t { targetType = sdk::rt::TurretWeapon_target + sdk::rt::TurretReference_type, targetId = sdk::rt::TurretWeapon_target + sdk::rt::TurretReference_id,
                       charge = sdk::rt::TurretWeapon_charge, id = sdk::rt::TurretWeapon_id, shots = sdk::rt::TurretWeapon_shots, templ = sdk::rt::TurretWeapon_template,
                       slot = sdk::rt::TurretWeapon_slot, fixed = sdk::rt::TurretWeapon_fixed };
};
struct SectionData {
    enum : ptrdiff_t { parts = sdk::rt::TurretSection_parts, partCount = sdk::rt::TurretSection_partCount, entities = sdk::rt::TurretSection_entities, entityCount = sdk::rt::TurretSection_entityCount };
};

using shortlist::EngineList;
static_assert(offsetof(EngineList, data) == kData && offsetof(EngineList, count) == kCount && sdk::rt::FlightEntity_attached == Entity::list + kCount);
const shortlist::Memory& Memory() {   // the engine's own: it may grow or free a list we lent it
    static const shortlist::Memory m = {
        [](size_t n) { return ((void* (*)(size_t))(g_base + sdk::glob::Flight_New))(n); },
        [](EngineList& l) { Virtual<void>((Address)&l, sdk::rt::Flight_vtArrayFree); },
        [] { return At<float>(g_base + sdk::glob::Flight_Growth); },
    };
    return m;
}

// ---- matrices, as the engine keeps them: four rows, points are multiplied from the left

struct M4 { __m128 r[4]; };
inline M4 Load(Address a) { return {{_mm_loadu_ps((float*)a), _mm_loadu_ps((float*)(a + 16)), _mm_loadu_ps((float*)(a + 32)), _mm_loadu_ps((float*)(a + 48))}}; }
inline void Store(Address a, const M4& m) { for (int i = 0; i < 4; ++i) _mm_storeu_ps((float*)(a + i * 16), m.r[i]); }
inline M4 Multiply(const M4& a, const M4& b) {
    M4 o;
    for (int i = 0; i < 4; ++i) {
        const __m128 v = a.r[i];
        __m128 s = _mm_mul_ps(b.r[0], _mm_shuffle_ps(v, v, 0));
        s = _mm_add_ps(s, _mm_mul_ps(b.r[1], _mm_shuffle_ps(v, v, 0x55)));
        s = _mm_add_ps(s, _mm_mul_ps(b.r[2], _mm_shuffle_ps(v, v, 0xaa)));
        o.r[i] = _mm_add_ps(s, _mm_mul_ps(b.r[3], _mm_shuffle_ps(v, v, 0xff)));
    }
    return o;
}
inline __m128 Transform(const __m128 p, const M4& m) {   // a point
    __m128 v = _mm_mul_ps(m.r[0], _mm_shuffle_ps(p, p, 0));
    v = _mm_add_ps(v, _mm_mul_ps(m.r[1], _mm_shuffle_ps(p, p, 0x55)));
    return _mm_add_ps(_mm_add_ps(v, _mm_mul_ps(m.r[2], _mm_shuffle_ps(p, p, 0xaa))), m.r[3]);
}

// ---- the table

struct alignas(64) Turret {
    __m128 place[4];                       // where it stands on the ship
    float c, s, angle, scale;              // cosine and sine against the ship; the engine's angle; the size of its asset
    Address weapon, entity;
    int shots, targetType, targetId, target, spot;
    short kind;                            // -1: always the engine's
    unsigned char quiet;                   // only here: not in the engine's short list
    unsigned char turned;                  // c and s are older than the angle
    unsigned char charging, chargeEffect, stateful;
    unsigned char ours;                    // turned here (the engine's object is written when needed)
    unsigned char event;                   // this frame the engine's function runs for it
};
static_assert(sizeof(Turret) == 128);
struct Kind {
    Address stand = 0;                     // the mesh object that stands for all of the kind in the draw lists
    int standIndex = 0, start = 0, count = 0;
    bool gone = false;
};
struct FreeTable { void operator()(Turret* t) const { _aligned_free(t); } };
struct Section {
    Address entity = 0, data = 0, components = 0;
    Address* weapons = nullptr;
    int n = 0, weaponCount = 0, ship = 0, part = 0, seen = 0, missing = 0, known = -1;
    bool bad = false;                      // to be thrown away at the next frame
    bool reorder = true;                   // the short list and the order of drawing are out of date
    bool detached = false;                 // the ship is gone or refitted, its picture is still fading: drawn from here to the end
    M4 world;
    float heading = 0;
    std::unique_ptr<Turret[], FreeTable> t;
    std::vector<Address> other;            // what else is attached to the entity
    std::vector<Address> visible;          // the short list
    std::vector<Address> assets;           // of its turrets, each once
    uint32_t number = 0;                   // its own: another section can come to lie at the same address
    std::vector<int> order, events, newTargets;
    std::vector<float> before;             // comparing: the angles of the last frame
    std::vector<Kind> kinds;
    shortlist::Short lent;
    ~Section() { lent.Release(Memory()); }
};
struct Place { Section* s = nullptr; int i = 0; };
std::vector<std::unique_ptr<Section>> g_sections;
std::unordered_map<Address, Section*> g_by_entity, g_by_data;
std::unordered_map<Address, Place> g_turrets;   // entity of a turret
std::unordered_map<Address, Place> g_stands;    // mesh object -> kind
struct Wait { int until, step; };
std::unordered_map<Address, Wait> g_wait;       // sections that could not get a table are not looked at again every frame

struct Target {
    int type, id;
    Address object = 0, key = 0;
    bool there = false, moved = false;
};
struct Spot {
    int target;
    __m128i where;
    float x, z;
};
std::vector<Target> g_targets;
std::vector<Spot> g_spots;
std::unordered_map<Count, int> g_target_index, g_spot_index;

std::atomic<int> g_want{0}, g_least{kLeastDefault};
std::atomic<int> g_live{0};                     // tables; the game's thread writes it
int g_mode = 0, g_frame = -1, g_tick = 0, g_idle = 0;
unsigned g_attempts = 0;                        // tables tried this frame
DWORD g_thread = 0;                             // the game's
bool g_ready = false, g_on = false;
std::atomic<bool> g_broken{false};
float g_side = 1;                               // the sign of the sine in the engine's rotation

enum Reason { kSwitched, kOtherWeapons, kNewState, kEntityGone, kFault, kNoMemory, kEntityElsewhere, kNoWeapon, kNotPlain, kManyParts, kTooFew, kReasons };
const char* const kReasonText[kReasons] = {"switched", "other_weapons", "new_state", "entity_gone", "fault", "no_memory", "entity_elsewhere", "no_weapon", "not_plain", "many_parts", "too_few"};
struct Total {
    std::atomic<Count> frames{0}, events{0}, walked{0}, built{0}, dropped{0}, detached{0}, lost{0}, turned{0}, replaced{0};
    std::atomic<Count> frame{0}, aim{0}, build{0}, arm{0};
    std::atomic<Count> why[kReasons]{}, compared{0}, off[5]{}, matrices{0};
    std::atomic<int> turrets{0}, quiet{0}, targets{0}, spots{0};
};
Total g_total;
void Add(std::atomic<Count>& a, Count n) { a.store(a.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }   // one writer
struct Clock {
    std::atomic<Count>& to;
    Count t = __rdtsc();
    ~Clock() { Add(to, __rdtsc() - t); }
};
bool Mine() { return GetCurrentThreadId() == g_thread; }

// ---- the engine's objects

using AimFn = void (*)(Address section, float dt, float rotation, Address graphics);
using OneFn = void (*)(Address part, float dt, float heading, Address graphics);
using MakeFn = Address (*)(Address section, int index, int view);
using UpdateFn = bool (*)(Address scene, Address entity, double dt, double now, Address m, float volume);
using TreeFn = void (*)(Address entity, Address at);
using ConstantsFn = void (*)(Address entity, Address data, int n);
using SlotFn = void (*)(Address entity, int slot);
using TexturesFn = void (*)(Address entity, Address textures, int n, int z);
using ActiveFn = void (*)(Address entity, bool on);
using ListsFn = void (*)(Address scene, Address entity, int pass, Address camera, char f);
using PickFn = bool (*)(Address entity, Address from, Address to, int how, float* where);
using DestroyFn = void (*)(Address entity);
using StateFn = Address (*)(Address entity, Address name, Address, Address);
using MuzzleFn = Address (*)(Address part, Address, Address, Address);
AimFn g_aim;
MakeFn g_make;
UpdateFn g_update;
TreeFn g_tree;
ConstantsFn g_constants;
SlotFn g_slot;
TexturesFn g_textures;
ActiveFn g_active;
ListsFn g_lists;
PickFn g_pick;
DestroyFn g_destroy;
StateFn g_state;
MuzzleFn g_muzzle;

Address Ship(int id) {
    const Address d = At<Address>(g_base + sdk::db::CShip);
    const unsigned i = (unsigned)id & (unsigned)sdk::rt::Flight_idMask;
    if (!d || i >= At<unsigned>(d, sdk::rt::TPdxRefDatabase_capacity)) return 0;
    const Address s = At<Address>(At<Address>(d, sdk::rt::TPdxRefDatabase_slots) + (Address)i * sdk::rt::TPdxRefDatabase_slot_size, sdk::rt::TPdxRefDatabase_slot_object);
    return s && At<int>(s, sdk::rt::FlightShip_id) == id ? s : 0;
}
Address Graphics(int index) {   // of a ship
    Address o = At<Address>(g_base + sdk::glob::g_CurrentInGameIdler);
    if (!o || !(o = At<Address>(o, sdk::rt::Flight_idlerView)) || !(o = At<Address>(o, sdk::rt::FlightView_places))) return 0;
    return index >= 0 && index < At<int>(o, sdk::rt::FlightPlace_count) ? At<Address>(o, sdk::rt::FlightPlace_data) + (Address)index * sdk::rt::FlightPlace_size : 0;
}
bool Leaf(Address e) { return !At<int>(e, Entity::list + kCount) && !At<int>(e, Entity::second); }
bool Skinned(Address mesh) { return At<int>(At<Address>(mesh, Mesh::type), sdk::rt::FlightType_kind) == sdk::rt::FlightType_animated; }
// nothing plays, sounds, burns or ends on it: it only stands there and turns
bool Still(Address e) {
    const Address m = At<Address>(e, Entity::mesh);
    return Leaf(e) && At<uint8_t>(e, Entity::visible) && !At<uint8_t>(e, Entity::ends) && !At<uint8_t>(e, Entity::dying) && !At<int>(e, Entity::particles) && !At<int>(e, Entity::sounds) &&
           At<float>(e, Entity::left) < 0 && !(Skinned(m) && At<Address>(m, Mesh::bones));
}
bool Dying(Address e) {
    for (int i = 0; e && i < 4; ++i, e = At<Address>(e, Entity::parent))
        if (At<uint8_t>(e, Entity::dying)) return true;
    return false;
}
float HeadingOf(Address e) {
    const Address w = At<Address>(e, Entity::mesh) + Mesh::matrix;
    return Engine<float (*)(float, float)>(sdk::glob::Flight_Atan2)(-At<float>(w, 0x28), -At<float>(w, 0x20)) - At<float>(g_base + sdk::glob::Turret_QuarterTurn);
}
EngineList& ListOf(Address e) { return *(EngineList*)(e + Entity::list); }

inline M4 Rotation(const Turret& t) { return {{_mm_setr_ps(t.c, 0, t.s, 0), _mm_setr_ps(0, 1, 0, 0), _mm_setr_ps(-t.s, 0, t.c, 0), _mm_setr_ps(0, 0, 0, 1)}}; }
inline M4 WorldOf(const Turret& t, const M4& ship) {
    const __m128 c = _mm_set1_ps(t.c * t.scale), s = _mm_set1_ps(t.s * t.scale), k = _mm_set1_ps(t.scale);   // the rotation and the size change the first three rows only
    const M4 m{{_mm_add_ps(_mm_mul_ps(c, t.place[0]), _mm_mul_ps(s, t.place[2])), _mm_mul_ps(k, t.place[1]), _mm_sub_ps(_mm_mul_ps(c, t.place[2]), _mm_mul_ps(s, t.place[0])), t.place[3]}};
    return Multiply(m, ship);
}
inline void Settle(Turret& t, float heading) {
    if (!t.turned) return;
    t.turned = 0;
    const float a = t.angle - heading;
    t.c = cosf(a), t.s = g_side * sinf(a);
}
void Read(Turret& t) { t.c = At<float>(t.entity, Entity::local), t.s = At<float>(t.entity, Entity::local + 8), t.turned = 0; }
// The engine's objects of one turret, as they would be by now.
void Write(Section& s, int i) {
    Turret& t = s.t[i];
    if (!t.entity) return;
    Settle(t, HeadingOf(s.entity));
    Store(t.entity + Entity::local, Rotation(t));
    const Address m = At<Address>(t.entity, Entity::mesh);
    At<uint8_t>(m, Mesh::flags) |= (uint8_t)sdk::rt::Flight_moved;
    Store(m + Mesh::matrix, WorldOf(t, Load(At<Address>(s.entity, Entity::mesh) + Mesh::matrix)));
}
// It returns to the engine's list: what the engine has set on the one that stood for it, in the meantime, goes to it as well.
void Rejoin(Section& s, int i) {
    Turret& t = s.t[i];
    if (!t.quiet) return;
    Write(s, i);
    t.quiet = 0;
    s.reorder = true;
    const Kind& k = s.kinds[t.kind];
    if (!k.stand) return;
    const Address to = At<Address>(t.entity, Entity::mesh), from = k.stand;
    memcpy((void*)(to + Mesh::values), (void*)(from + Mesh::values), 16);
    memcpy((void*)(to + Mesh::textures), (void*)(from + Mesh::textures), sdk::rt::MeshObject_textureCount * sizeof(void*));
    At<int>(to, Mesh::textureSlot) = At<int>(from, Mesh::textureSlot);
    const int n = At<int>(to, Mesh::constantBytes);
    if (n > 0 && n == At<int>(from, Mesh::constantBytes)) memcpy(At<void*>(to, Mesh::constants), At<void*>(from, Mesh::constants), (size_t)n);
    if (k.standIndex >= 0 && s.t[k.standIndex].entity) At<uint8_t>(t.entity, Entity::visible) = At<uint8_t>(s.t[k.standIndex].entity, Entity::visible);
}

// Is everything the table points at still what it was? A ship that is blown up loses its sections before its entities.
bool Whole(const Section& s) {
    if (s.detached || At<uint8_t>(g_base + sdk::glob::Turret_ShowMuzzles)) return false;
    const Address ship = Ship(s.ship);
    if (!ship || !Virtual<bool>(ship, sdk::rt::Flight_vtShipValid)) return false;
    const Address g = Graphics(At<int>(ship, sdk::rt::FlightShip_place));
    if (!g) return false;
    const Address states = Engine<Address (*)(Address)>(sdk::glob::Turret_States)(g);
    if (s.part >= At<int>(states, sdk::rt::TurretState_sectionCount) || At<Address>(states, sdk::rt::TurretState_sections) + (Address)s.part * sdk::rt::TurretSection_size != s.data) return false;
    return Engine<Address (*)(Address)>(sdk::glob::Turret_Components)(s.data) == s.components && At<Address*>(s.components, sdk::rt::TurretComponents_list) == s.weapons &&
           At<int>(s.components, sdk::rt::TurretComponents_count) == s.weaponCount && At<int>(s.data, SectionData::partCount) == s.n && At<int>(s.data, SectionData::entityCount) == 1 &&
           At<Address*>(s.data, SectionData::entities)[0] == s.entity;
}
void Later(Address section, int first) {
    Wait& w = g_wait[section];
    w.step = w.step ? std::min(w.step * 2, 1200) : first;
    w.until = g_tick + w.step;
}
// The engine takes the whole section over again.
void GiveBack(Section& s, Reason why) {
    if (s.bad) return;
    s.bad = true;
    Add(g_total.dropped, 1), Add(g_total.why[why], 1);
    if (g_mode == 2) return;
    const Address parts = Whole(s) ? At<Address>(s.data, SectionData::parts) : 0;
    if (parts) Later(s.data, 120);
    for (int i = 0; i < s.n; ++i) {
        if (parts && s.t[i].entity && s.t[i].ours) At<float>(parts + (Address)i * Part::size, Part::angle) = s.t[i].angle;
        Rejoin(s, i);
    }
}

// ---- the short list, and the order the turrets are drawn in

void Order(Section& s) {
    s.reorder = false;
    s.visible.clear();
    const EngineList& l = ListOf(s.entity);
    const Address* all = (const Address*)l.data;
    if (l.count != s.known) {
        s.known = l.count;
        s.other.clear();
        for (int i = 0; i < l.count; ++i) {
            const auto f = g_turrets.find(all[i]);
            if (f == g_turrets.end() || f->second.s != &s) s.other.push_back(all[i]);
        }
    }
    for (size_t k = 0; k < s.kinds.size(); ++k) {
        Kind& kind = s.kinds[k];
        kind.count = 0;
        if (kind.stand || kind.gone) continue;
        for (int i = 0; i < s.n && !kind.stand; ++i) {   // the one that stood for the others is gone: the next one
            Turret& t = s.t[i];
            if (t.kind != (int)k || !t.quiet) continue;
            Write(s, i);
            t.quiet = 0;
            kind.stand = At<Address>(t.entity, Entity::mesh), kind.standIndex = i;
            g_stands[kind.stand] = {&s, (int)k};
            Add(g_total.replaced, 1);
        }
        kind.gone = !kind.stand;
    }
    const auto drawn = [&](int i) { const Turret& t = s.t[i]; return t.kind >= 0 && !s.kinds[t.kind].gone && (t.quiet || s.kinds[t.kind].standIndex == i); };
    for (int i = 0; i < s.n; ++i) if (drawn(i)) ++s.kinds[s.t[i].kind].count;
    int n = 0;
    for (Kind& k : s.kinds) k.start = n, n += k.count;
    s.order.resize(n);
    std::vector<int> next(s.kinds.size());
    for (size_t k = 0; k < next.size(); ++k) next[k] = s.kinds[k].start;
    s.visible = s.other;
    for (int i = 0; i < s.n; ++i) {
        const Turret& t = s.t[i];
        if (drawn(i)) s.order[next[t.kind]++] = i;
        if (t.entity && !t.quiet && At<Address>(t.entity, Entity::parent) == s.entity) s.visible.push_back(t.entity);
    }
}

// While it lives, the engine sees the short list of the section.
class Lend {
public:
    explicit Lend(Section& s) : s_(s) {
        if (s.lent.Open()) return;   // an inner walk over the same entity
        if (ListOf(s.entity).count != s.known) s.reorder = true;   // something was attached or taken off
        if (s.reorder) Order(s);
        mine_ = s.lent.Lend(ListOf(s.entity), s.visible, Memory());
        if (!mine_) GiveBack(s, kNoMemory);
    }
    ~Lend() { if (mine_) Return(s_); }
    static void Return(Section& s) { if (s.lent.Return(Memory())) s.reorder = true, s.known = -1; }

private:
    Section& s_;
    bool mine_ = false;
};
Section* SectionOf(Address e) {
    if (g_mode != 1 || g_sections.empty() || !Mine()) return nullptr;
    const auto f = g_by_entity.find(e);
    return f == g_by_entity.end() || f->second->bad ? nullptr : f->second;
}
template <typename F>
void Shortly(Address e, F&& f) {
    if (At<int>(e, Entity::list + kCount) >= 1)
        if (Section* s = SectionOf(e)) { Lend l(*s); f(); return; }
    f();
}

// ---- making a table

struct Pose {   // what the entity gives to what is attached to it
    Address pose = 0, nodes = 0, own = 0;
    int nodeCount = 0;
    bool skinned = false;
    explicit Pose(Address e) {
        const Address m = At<Address>(e, Entity::mesh), type = At<Address>(m, Mesh::type), bones = At<Address>(m, Mesh::bones);
        skinned = Skinned(m), own = At<Address>(At<Address>(e, Entity::asset), sdk::rt::TurretAsset_nodes);
        if (!skinned) return;
        if (bones && (At<Address>(bones, sdk::rt::TurretBones_clip) || At<int>(bones, sdk::rt::TurretBones_mixed))) pose = At<Address>(bones, sdk::rt::TurretBones_pose);
        nodes = At<Address>(type, sdk::rt::FlightType_nodes), nodeCount = At<int>(type, sdk::rt::FlightType_nodeCount);
    }
};
Reason Why(Address e, Address parent, const Pose& from, Address& node) {   // may this turret be in the table? kReasons = yes
    const Address m = At<Address>(e, Entity::mesh), state = At<Address>(e, Entity::state);
    if (!m || !Skinned(m) || !Still(e) || At<uint8_t>(e, Entity::follows) || At<uint8_t>(e, Entity::hidden) || At<Address>(e, Entity::parent) != parent) return kNotPlain;
    if (state && (At<uint8_t>(state, sdk::rt::FlightState_loops) || At<int>(state, sdk::rt::FlightState_eventCount) || At<Address>(state, sdk::rt::TurretState_next))) return kNotPlain;
    if (At<float>(e, Entity::age) < At<float>(e, Entity::fadeIn) || (At<float>(e, Entity::fadeOut) > 0 && At<float>(e, Entity::fading) > 0)) return kNotPlain;
    const int how = At<int>(e, Entity::how), index = At<int>(e, Entity::node);
    node = how == 2 && from.skinned && index >= 0 && index < from.nodeCount ? from.nodes + (Address)index * sdk::rt::FlightType_nodeSize
         : how == 3 && index >= 0 ? from.own + (Address)index * sdk::rt::FlightType_nodeSize : 0;
    if (!node || (At<int>(node, sdk::rt::TurretNode_bone) != -1 && from.pose)) return kNotPlain;   // it hangs on a moving part of the ship
    float l[16];
    memcpy(l, (void*)(e + Entity::local), 64);
    const auto near0 = [](float x, float to) { return fabsf(x) < to; };
    if (!near0(l[5] - 1, 1e-4f) || !near0(l[0] - l[10], 1e-4f) || !near0(l[2] + l[8], 1e-4f) || !near0(fabsf(l[12]) + fabsf(l[13]) + fabsf(l[14]), 1e-6f) || !near0(l[0] * l[0] + l[2] * l[2] - 1, 1e-3f)) return kNotPlain;
    const Address type = At<Address>(m, Mesh::type), levels = At<Address>(type, sdk::rt::MeshAsset_levels);
    const int n = At<int>(m, Mesh::levelCount), typeLevels = At<int>(type, sdk::rt::FlightType_levels);
    if (!At<Address>(m, Mesh::constants) || !levels || !At<Address>(m, Mesh::levels) || n < 1) return kNotPlain;
    for (int i = 0; i < n && i < typeLevels; ++i)
        if (At<int>(levels, i * sdk::rt::MeshLevel_size + sdk::rt::MeshLevel_count) != 1) return kManyParts;
    return kReasons;
}
bool Refuse(Address section, Reason why) {
    Add(g_total.why[why], 1);
    Later(section, 15);
    return false;
}
bool Build(Address section) {
    const Clock clock{g_total.build};
    const Address parts = At<Address>(section, SectionData::parts), entity = At<Address*>(section, SectionData::entities)[0];
    const int n = At<int>(section, SectionData::partCount), least = g_least.load(std::memory_order_relaxed);
    if (!entity || Dying(entity) || At<int>(entity, Entity::second) || g_by_entity.count(entity) || At<uint8_t>(g_base + sdk::glob::Turret_ShowMuzzles)) return Refuse(section, kNotPlain);
    if (At<int>(entity, Entity::list + kCount) < least) return Refuse(section, kTooFew);
    const int id = At<int>(parts, Part::ship);
    const Address ship = Ship(id);
    if (!ship || !Virtual<bool>(ship, sdk::rt::Flight_vtShipValid)) return Refuse(section, kNotPlain);
    const Address components = Engine<Address (*)(Address)>(sdk::glob::Turret_Components)(section);
    const int weapons = At<int>(components, sdk::rt::TurretComponents_count);
    Address* weapon = At<Address*>(components, sdk::rt::TurretComponents_list);
    if (weapons <= 0) return Refuse(section, kNoWeapon);
    const Address culture = Engine<Address (*)(Address)>(sdk::glob::Turret_Culture)(ship);

    static uint32_t sections = 0;
    auto s = std::make_unique<Section>();
    s->number = ++sections;
    s->entity = entity, s->data = section, s->components = components, s->weapons = weapon, s->weaponCount = weapons, s->n = n, s->ship = id, s->part = At<int>(parts, Part::section);
    s->t.reset((Turret*)_aligned_malloc((size_t)n * sizeof(Turret), 64));
    if (!s->t) return Refuse(section, kNoMemory);
    memset((void*)s->t.get(), 0, (size_t)n * sizeof(Turret));
    if (!Whole(*s)) return Refuse(section, kNotPlain);
    const Pose from(entity);
    struct Look { Address type, settings; };
    std::vector<Look> looks;
    int guess = 0, plain = 0;
    for (int i = 0; i < n; ++i) {
        Turret& t = s->t[i];
        const Address p = parts + (Address)i * Part::size;
        t.kind = -1, t.target = t.spot = -1, t.targetType = t.targetId = -1, t.scale = 1, t.c = 1;
        if (At<int>(p, Part::entityIndex) != 0 || At<int>(p, Part::section) != s->part || At<int>(p, Part::ship) != id) return Refuse(section, kEntityElsewhere);
        const int want = At<int>(p, Part::weapon);   // the parts are nearly always in the order of the weapons
        if (guess >= weapons || At<int>(weapon[guess], Weapon::id) != want) for (guess = 0; guess < weapons && At<int>(weapon[guess], Weapon::id) != want; ++guess) {}
        if (guess == weapons) return Refuse(section, kNoWeapon);
        t.weapon = weapon[guess++], t.shots = At<int>(p, Part::shots), t.angle = At<float>(p, Part::angle);
        const Address effects = Engine<Address (*)(Address, Address)>(sdk::glob::Turret_Effects)(At<Address>(t.weapon, Weapon::templ), culture);
        if (effects && Virtual<bool>(effects, sdk::rt::Turret_vtEffectsValid)) {
            const Address type = At<Address>(At<Address>(t.weapon, Weapon::slot), sdk::rt::TurretSlot_type);
            t.chargeEffect = Engine<Address (*)(Address, Address, Address)>(sdk::glob::Turret_EffectOf)(effects + sdk::rt::TurretEffects_charging, type, culture) != 0;
            t.stateful = At<int>(effects, sdk::rt::TurretEffects_stateA) || At<int>(effects, sdk::rt::TurretEffects_stateB) || At<int>(effects, sdk::rt::TurretEffects_stateC);
        }
        const Address e = At<Address>(p, Part::entity);
        if (!e) { ++s->missing; continue; }
        if (At<int>(p, Part::side) || At<Address>(p, Part::second)) { Add(g_total.why[kNotPlain], 1); continue; }   // two entities in turn
        Address node = 0;
        const Reason why = Why(e, entity, from, node);
        t.entity = At<Address>(e, Entity::parent) == entity ? e : 0;
        if (const Address a = At<Address>(e, Entity::asset); std::find(s->assets.begin(), s->assets.end(), a) == s->assets.end()) s->assets.push_back(a);
        if (why != kReasons) { Add(g_total.why[why], 1); continue; }
        const Address m = At<Address>(e, Entity::mesh), type = At<Address>(m, Mesh::type), settings = At<Address>(At<Address>(m, Mesh::levels), sdk::rt::MeshLevel_parts);
        const M4 place = Load(node + sdk::rt::FlightType_nodeMatrix);
        memcpy(t.place, &place, 64);
        t.scale = At<float>(At<Address>(e, Entity::asset), sdk::rt::FlightAsset_scale);
        t.ours = 1;
        Read(t);
        size_t k = 0;
        while (k < looks.size() && !(looks[k].type == type && (looks[k].settings == settings || !memcmp((void*)looks[k].settings, (void*)settings, sdk::rt::MeshPart_size)))) ++k;
        if (k == looks.size()) {
            looks.push_back({type, settings});
            Kind kind;
            kind.stand = m, kind.standIndex = i;
            s->kinds.push_back(kind);
        } else t.quiet = 1;
        t.kind = (short)k;
        ++plain;
    }
    if (plain < least) return Refuse(section, kTooFew);
    Section* p = s.get();
    for (int i = 0; i < n; ++i) if (p->t[i].entity) g_turrets[p->t[i].entity] = {p, i};
    for (size_t k = 0; k < p->kinds.size(); ++k) g_stands[p->kinds[k].stand] = {p, (int)k};
    g_by_entity[entity] = p, g_by_data[section] = p;
    p->world = Load(At<Address>(entity, Entity::mesh) + Mesh::matrix), p->heading = HeadingOf(entity), p->seen = g_tick;
    Order(*p);
    g_sections.push_back(std::move(s));
    g_live.store((int)g_sections.size(), std::memory_order_release);
    g_wait.erase(section);
    Add(g_total.built, 1);
    return true;
}
void Sweep() {
    for (size_t i = 0; i < g_sections.size();) {
        Section* s = g_sections[i].get();
        if (!s->bad || s->lent.Open()) { ++i; continue; }
        const auto drop = [&](auto& map, Address key, auto mine) { const auto f = map.find(key); if (f != map.end() && mine(f->second)) map.erase(f); };
        const auto place = [&](const Place& p) { return p.s == s; };
        const auto same = [&](Section* q) { return q == s; };
        for (int k = 0; k < s->n; ++k) if (s->t[k].entity) drop(g_turrets, s->t[k].entity, place);
        for (const Kind& k : s->kinds) if (k.stand) drop(g_stands, k.stand, place);
        drop(g_by_entity, s->entity, same), drop(g_by_data, s->data, same);
        g_sections[i] = std::move(g_sections.back());
        g_sections.pop_back();
    }
    g_live.store((int)g_sections.size(), std::memory_order_release);
}
Count KeyOf(int type, int id) { return (Count)(unsigned)type << 32 | (unsigned)id; }
Count KeyOf(const __m128i& where, int target) {
    return (Count)_mm_cvtsi128_si64(where) * 0x9E3779B97F4A7C15ull ^ (Count)_mm_extract_epi64(where, 1) * 0xC2B2AE3D27D4EB4Full ^ (Count)target * 0x165667B19E3779F9ull;
}
void TidyTargets() {   // those that nobody aims at any more go
    std::vector<int> target(g_targets.size(), -1), spot(g_spots.size(), -1);
    for (auto& s : g_sections)
        for (int i = 0; i < s->n; ++i) {
            const Turret& t = s->t[i];
            if (t.target >= 0) target[t.target] = 0;
            if (t.spot >= 0) spot[t.spot] = 0, target[g_spots[t.spot].target] = 0;
        }
    int n = 0;
    g_target_index.clear(), g_spot_index.clear();
    for (size_t i = 0; i < target.size(); ++i)
        if (!target[i]) target[i] = n, g_targets[n] = g_targets[i], g_target_index[KeyOf(g_targets[n].type, g_targets[n].id)] = n, ++n;
    g_targets.erase(g_targets.begin() + n, g_targets.end());
    n = 0;
    for (size_t i = 0; i < spot.size(); ++i) {
        if (spot[i]) continue;
        Spot p = g_spots[i];
        p.target = target[p.target], spot[i] = n;
        g_spots[n] = p, g_spot_index[KeyOf(p.where, p.target)] = n, ++n;
    }
    g_spots.erase(g_spots.begin() + n, g_spots.end());
    for (auto& s : g_sections)
        for (int i = 0; i < s->n; ++i) {
            Turret& t = s->t[i];
            if (t.target >= 0) t.target = target[t.target];
            if (t.spot >= 0) t.spot = spot[t.spot];
        }
}
void ForgetTargets() {
    g_targets.clear(), g_spots.clear(), g_target_index.clear(), g_spot_index.clear();
    for (auto& s : g_sections) for (int i = 0; i < s->n; ++i) s->t[i].target = s->t[i].spot = -1, s->t[i].targetType = -1;
}
void Broken(const char* what) {
    state::Note(state::Id::Turret, state::Level::Locked, "walk_fault");
    Log("turret_store: %s; the engine takes the turrets over, off until the game starts again", what);
    g_broken = true;
    for (auto& s : g_sections) GiveBack(*s, kFault);
}

// ---- once per frame, for all sections

void Look(Target& t) {
    alignas(16) unsigned char ref[64] = {};
    static_assert(sdk::rt::TurretReference_id + 4 <= sizeof ref);
    memcpy(ref + sdk::rt::TurretReference_type, &t.type, 4), memcpy(ref + sdk::rt::TurretReference_id, &t.id, 4);
    t.object = Engine<Address (*)(Address)>(sdk::glob::Turret_Target)((Address)ref);
    t.there = Virtual<bool>(t.object, sdk::rt::Turret_vtTargetValid) && Virtual<bool>(t.object, sdk::rt::Turret_vtTargetThere);
    const Address was = t.key;
    t.key = 0;
    if (t.there && At<int>(t.object, sdk::rt::TurretTarget_kind) == 0)
        if (const Address g = Graphics(At<int>(t.object, sdk::rt::TurretTarget_graphics))) t.key = Virtual<Address>(g, sdk::rt::Turret_vtSpotKey);
    t.moved = t.there && was != t.key;
}
void Find(const Target& t, Spot& p) {
    float o[4] = {};
    alignas(16) __m128i where = p.where;
    Engine<Address (*)(float*, Address, const __m128i*)>(sdk::glob::Turret_SpotPosition)(o, t.object, &where);
    p.x = o[0], p.z = o[2];
}
int Chunk() { return std::max(1, (int)(1024 * g_sections.size() / (size_t)std::max(1, g_total.turrets.load(std::memory_order_relaxed)))); }

unsigned g_spotting = 0;   // not 0: Frame() is asking the engine for spots
void Frame(float dt) {
    ++g_tick, g_attempts = 0;
    Add(g_total.frames, 1);
    int all = 0, quiet = 0;
    bool bad = false;
    for (auto& s : g_sections) bad |= s->bad;
    if (bad) Sweep();
    if ((g_tick & 1023) == 0) std::erase_if(g_wait, [](const auto& w) { return g_tick - w.second.until > 2000; });
    for (auto& q : g_sections) {
        Section& s = *q;
        all += s.n;
        if (s.detached || s.seen < g_tick - 3) continue;
        if (Whole(s)) { s.world = Load(At<Address>(s.entity, Entity::mesh) + Mesh::matrix); continue; }
        s.detached = true;   // blown up or refitted; its picture lives as long as the engine keeps the entity
        Add(g_total.detached, 1);
        if (const auto f = g_by_data.find(s.data); f != g_by_data.end() && f->second == &s) g_by_data.erase(f);
    }
    g_total.turrets = all;
    if (!all) g_total.quiet = 0;
    if (g_sections.empty()) return;
    if ((g_tick & 255) == 0 && g_spots.size() + g_targets.size() > 32) TidyTargets();
    for (Target& t : g_targets) Look(t);
    for (Spot& p : g_spots) if (g_targets[p.target].there) Find(g_targets[p.target], p);
    g_total.targets = (int)g_targets.size(), g_total.spots = (int)g_spots.size();

    const int n = (int)g_sections.size(), chunk = Chunk(), turn = g_tick & 7;
    const auto active = [](const Section& s) { return !s.bad && !s.detached && s.seen >= g_tick - 3; };
    const bool read = Threads().For(n, chunk, [&](int from, int to, int) {   // what the simulation wants of each turret
        if (fault::On(fault::kChunk) && !from) RaiseException(0xE0000001, 0, 0, nullptr);
        for (int k = from; k < to; ++k) {
            Section& s = *g_sections[k];
            s.events.clear(), s.newTargets.clear();
            if (!active(s)) continue;
            for (int i = 0; i < s.n; ++i) {
                if (i + 10 < s.n) { const Address w = s.t[i + 10].weapon; Fetch(w), Fetch(w + 0x40), Fetch(w + 0xc0); }
                Turret& t = s.t[i];
                const Address w = t.weapon;
                const bool charging = At<int64_t>(w, Weapon::charge) > 0;
                t.event = At<int>(w, Weapon::shots) != t.shots || (charging != (t.charging != 0) && (t.chargeEffect || t.stateful)) || (charging && t.stateful && ((i ^ turn) & 7) == 0) || !t.entity;
                if (t.event) s.events.push_back(i);
                t.charging = charging;
                if (At<uint8_t>(w, Weapon::fixed)) { t.target = -2, t.targetType = -1, t.targetId = -2; continue; }
                const int type = At<int>(w, Weapon::targetType), id = At<int>(w, Weapon::targetId);
                if (type != t.targetType || id != t.targetId || (t.target >= 0 && g_targets[t.target].moved)) t.targetType = type, t.targetId = id, t.target = -1, s.newTargets.push_back(i);
            }
        }
    });
    if (!read) return Broken("a weapon could not be read");
    static unsigned stamp = 0;
    struct Spotting { Spotting() { g_spotting = ++stamp ? stamp : ++stamp; } ~Spotting() { g_spotting = 0; } };
    { const Spotting spotting;
    for (auto& q : g_sections) {   // new targets: the engine picks the spot
        Section& s = *q;
        if (!active(s) || s.newTargets.empty()) continue;
        const Address parts = At<Address>(s.data, SectionData::parts);
        for (const int i : s.newTargets) {
            Turret& t = s.t[i];
            const Count key = KeyOf(t.targetType, t.targetId);
            auto f = g_target_index.find(key);
            if (f == g_target_index.end()) {
                Target a{t.targetType, t.targetId};
                Look(a);
                f = g_target_index.emplace(key, (int)g_targets.size()).first;
                g_targets.push_back(a);
            }
            t.target = f->second, t.spot = -1;
            const Target& a = g_targets[t.target];
            if (!a.there) { t.targetType = -3; continue; }   // asked again in the next frame
            alignas(16) __m128i where{};
            Engine<Address (*)(Address, __m128i*, Address)>(sdk::glob::Turret_Spot)(parts + (Address)i * Part::size, &where, a.object);
            const Count h = KeyOf(where, t.target);
            auto p = g_spot_index.find(h);
            if (p == g_spot_index.end()) {
                Spot spot{t.target, where};
                Find(a, spot);
                p = g_spot_index.emplace(h, (int)g_spots.size()).first;
                g_spots.push_back(spot);
            }
            t.spot = p->second;
        }
    }
    }
    const float quarter = At<float>(g_base + sdk::glob::Turret_QuarterTurn), half = At<float>(g_base + sdk::glob::Turret_HalfTurn), back = At<float>(g_base + sdk::glob::Turret_TurnBack);
    const float halfBack = At<float>(g_base + sdk::glob::Turret_HalfTurnBack), on = At<float>(g_base + sdk::glob::Turret_TurnOn), point = At<float>(g_base + sdk::glob::Turret_FixedPoint);
    const float step = std::min(dt * At<float>(g_base + sdk::glob::Turret_Speed), 1.f);
    struct alignas(64) Sum { Count turned = 0, quiet = 0; } sums[16];
    const bool turnedAll = Threads().For(n, chunk, [&](int from, int to, int worker) {   // and turn them
        Sum& sum = sums[worker & 15];
        for (int k = from; k < to; ++k) {
            Section& s = *g_sections[k];
            if (!active(s)) continue;
            if (g_mode == 2) s.before.resize(s.n);
            for (int i = 0; i < s.n; ++i) {
                Turret& t = s.t[i];
                sum.quiet += t.quiet;
                if (g_mode == 2) s.before[i] = t.angle;
                if (t.event || !t.ours) continue;
                float now = t.angle;
                if (t.target == -2) now = (float)At<int64_t>(At<Address>(t.weapon, Weapon::slot), sdk::rt::TurretSlot_angle) / point;
                else if (t.spot >= 0 && t.target >= 0 && g_targets[t.target].there) {
                    const __m128 v = Transform(t.place[3], s.world);
                    const Spot& p = g_spots[t.spot];
                    float d = atan2f(p.z - _mm_cvtss_f32(_mm_movehl_ps(v, v)), p.x - _mm_cvtss_f32(v)) - quarter - t.angle;
                    if (!(fabsf(d) < 1000.f)) continue;   // no number: it stays
                    while (d > half) d += back;
                    while (halfBack > d) d += on;
                    now = d * step + t.angle;
                }
                if (now != t.angle) t.angle = now, t.turned = 1, ++sum.turned;
            }
        }
    });
    if (!turnedAll) return Broken("a turret could not be turned");
    Count turned = 0;
    for (const Sum& x : sums) turned += x.turned, quiet += (int)x.quiet;
    Add(g_total.turned, turned);
    g_total.quiet = quiet;
}

// ---- the engine's walks

bool AheadOn();
struct Walk { Address rva; void* detour; void** original; };
extern const Walk kWalks[];
// They are put in place and taken out by a thread of their own: MinHook goes through all threads of the system for that, which takes
// a tenth of a second. Until it is done there are no tables, and it is started only when there are none.
enum Armed { kOut, kGoingIn, kIn, kGoingOut };
std::atomic<int> g_armed{kOut};
DWORD WINAPI ArmThread(void* p) {
    const bool in = p != nullptr;
    const Clock clock{g_total.arm};
    bool ok = true;
    for (const Walk* w = kWalks; w->rva; ++w) ok = (in ? MH_QueueEnableHook((void*)(g_base + w->rva)) : MH_QueueDisableHook((void*)(g_base + w->rva))) == MH_OK && ok;
    ok = MH_ApplyQueued() == MH_OK && ok;
    if (!ok) {
        state::Note(state::Id::Turret, state::Level::Locked, "walk_switch");
        Log("turret_store: the hooks could not be %s; off until the game starts again", in ? "enabled" : "disabled");
        g_broken = true;
    }
    g_armed.store(in ? kIn : kOut, std::memory_order_release);
    return 0;
}
bool Arm(bool in) {   // true: it is so
    const int now = g_armed.load(std::memory_order_acquire);
    if (now == (in ? kIn : kOut)) return true;
    if (now != (in ? kOut : kIn)) return false;   // on the way
    g_armed.store(in ? kGoingIn : kGoingOut, std::memory_order_release);
    const HANDLE h = CreateThread(nullptr, 0, &ArmThread, in ? (void*)1 : nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    else g_armed.store(now);
    return false;
}

void Compare(Section& s, Address parts) {   // the engine has done its work
    const M4 world = Load(At<Address>(s.entity, Entity::mesh) + Mesh::matrix);
    for (int i = 0; i < s.n; ++i) {
        Turret& t = s.t[i];
        if (!t.ours) continue;
        const Address p = parts + (Address)i * Part::size;
        const float angle = At<float>(p, Part::angle);
        if (!t.event && Leaf(t.entity)) {
            const float d = fabsf(angle - t.angle);
            Add(g_total.compared, 1), Add(g_total.off[d < 1e-5f ? 0 : d < 1e-3f ? 1 : d < 1e-2f ? 2 : d < .1f ? 3 : 4], 1);
        }
        t.angle = angle, t.shots = At<int>(p, Part::shots);
        Read(t);
        const M4 mine = WorldOf(t, world), its = Load(At<Address>(t.entity, Entity::mesh) + Mesh::matrix);
        float a[16], b[16];
        memcpy(a, &mine, 64), memcpy(b, &its, 64);
        for (int k = 0; k < 16; ++k) if (fabsf(a[k] - b[k]) > 1e-3f * (1.f + fabsf(b[k]))) { Add(g_total.matrices, 1); break; }
    }
}

void AimDetour(Address section, float dt, float rotation, Address graphics) {
    const int want = g_broken ? 0 : g_want.load(std::memory_order_relaxed);
    if (g_thread && !Mine()) return g_aim(section, dt, rotation, graphics);
    if (!want && !g_mode) {
        if (g_thread && g_armed.load(std::memory_order_relaxed) == kIn && !AheadOn()) Arm(false);
        return g_aim(section, dt, rotation, graphics);
    }
    g_thread = GetCurrentThreadId();
    const int frame = At<int>(g_base + sdk::glob::Flight_Frame);
    if (frame != g_frame) {   // the first section of this frame
        g_frame = frame;
        const Clock clock{g_total.frame};
        if (want != g_mode) {
            Count sections = 0, turrets = 0;
            for (auto& s : g_sections) {
                if (g_mode == 1 && !s->bad) {
                    ++sections;
                    for (int i = 0; i < s->n; ++i) if (s->t[i].ours) ++turrets;
                }
                GiveBack(*s, kSwitched);
            }
            if (sections) Log("turret_store: %llu sections, %llu turrets given back", sections, turrets);
            Sweep(), ForgetTargets(), g_wait.clear();
            g_mode = want;
            g_idle = 0;
            if (!g_mode) {
                // Frame normally publishes the gauges, but is skipped on shutdown.
                if (g_sections.empty()) {
                    g_total.turrets = 0;
                    g_total.quiet = 0;
                    g_total.targets = 0;
                    g_total.spots = 0;
                }
                return g_aim(section, dt, rotation, graphics);
            }
        }
        Frame(dt);
        g_idle = g_sections.empty() ? g_idle + 1 : 0;
        if (g_idle > 3000 && !AheadOn() && Arm(false)) g_idle = 0;
    }
    if (g_broken) return g_aim(section, dt, rotation, graphics);
    const int n = At<int>(section, SectionData::partCount);
    const auto f = g_sections.empty() ? g_by_data.end() : g_by_data.find(section);
    if (f == g_by_data.end()) {
        g_aim(section, dt, rotation, graphics);
        if (n < g_least.load(std::memory_order_relaxed) || At<int>(section, SectionData::entityCount) != 1 || g_attempts >= 60) return;
        if (Section* old = SectionOf(At<Address*>(section, SectionData::entities)[0])) return GiveBack(*old, kOtherWeapons);
        if (const auto w = g_wait.find(section); w != g_wait.end() && w->second.until > g_tick) return;
        if (!Arm(true)) return;
        ++g_attempts;
        Build(section);
        return;
    }
    Section& s = *f->second;
    if (s.bad) return g_aim(section, dt, rotation, graphics);
    const Clock clock{g_total.aim};
    if (s.seen < g_tick - 3 && !Whole(s)) {   // out of sight for a while, and the frame's check has passed it over
        GiveBack(s, kEntityElsewhere);
        return g_aim(section, dt, rotation, graphics);
    }
    if (s.n < g_least.load(std::memory_order_relaxed)) {   // the option was raised
        GiveBack(s, kTooFew);
        return g_aim(section, dt, rotation, graphics);
    }
    s.seen = g_tick;
    const Address parts = At<Address>(section, SectionData::parts);
    if (g_mode == 2) {
        g_aim(section, dt, rotation, graphics);
        return Compare(s, parts);
    }
    const OneFn one = Engine<OneFn>(sdk::glob::Turret_One);
    const float heading = HeadingOf(s.entity);
    for (const int i : s.events) {   // it fires, starts to charge or stops
        Turret& t = s.t[i];
        const Address p = parts + (Address)i * Part::size;
        if (t.ours) Write(s, i), At<float>(p, Part::angle) = t.angle;
        one(p, dt, heading, graphics);
        t.shots = At<int>(p, Part::shots), t.angle = At<float>(p, Part::angle);
        if (!t.ours) continue;
        Read(t);
        if (t.quiet && (!Leaf(t.entity) || At<Address>(p, Part::effect))) Rejoin(s, i);
    }
    Add(g_total.events, s.events.size());
    for (int i = 0; i < s.n; ++i) {
        Turret& t = s.t[i];
        if (t.quiet || t.event) continue;
        const Address p = parts + (Address)i * Part::size;
        if (!t.ours) { one(p, dt, heading, graphics), t.shots = At<int>(p, Part::shots); continue; }
        if (At<Address>(p, Part::effect) && !t.charging) At<float>(p, Part::angle) = t.angle, one(p, dt, heading, graphics), t.angle = At<float>(p, Part::angle), Read(t);
        if (s.kinds[t.kind].standIndex != i && !s.kinds[t.kind].gone && Leaf(t.entity) && !At<Address>(p, Part::effect)) { t.quiet = 1, s.reorder = true; continue; }
        if (t.turned) Write(s, i);
        At<float>(p, Part::angle) = t.angle;
    }
    if (s.reorder) Order(s);
    Add(g_total.walked, s.visible.size());
}
Address MakeDetour(Address section, int index, int view) {   // every frame the engine asks every turret whether it has an entity
    if (g_mode == 1 && !index && !g_sections.empty() && Mine()) {
        const auto f = g_by_data.find(section);
        if (f != g_by_data.end() && !f->second->bad && !f->second->missing) {
            const Section& s = *f->second;
            if (At<int>(section, SectionData::partCount) == s.n && At<int>(section, SectionData::entityCount) == 1 && At<Address*>(section, SectionData::entities)[0] == s.entity) return s.entity;
        }
    }
    return g_make(section, index, view);
}
int g_ahead_clock = 0;
#include "perf_turret_ahead.hpp"
bool UpdateDetour(Address scene, Address e, double dt, double now, Address m, float volume) {
    bool r = false;
    if (!g_walk_depth && AheadOn() && Mine()) WalkAhead(e);
    ++g_walk_depth;
    Shortly(e, [&] { r = g_update(scene, e, dt, now, m, volume); });
    --g_walk_depth;
    return r;
}
void TreeDetour(Address e, Address at) { Shortly(e, [&] { g_tree(e, at); }); }
void ConstantsDetour(Address e, Address data, int n) { Shortly(e, [&] { g_constants(e, data, n); }); }
void SlotDetour(Address e, int slot) { Shortly(e, [&] { g_slot(e, slot); }); }
void TexturesDetour(Address e, Address t, int n, int z) { Shortly(e, [&] { g_textures(e, t, n, z); }); }
void ActiveDetour(Address e, bool on) { Shortly(e, [&] { g_active(e, on); }); }
void ListsDetour(Address scene, Address e, int pass, Address camera, char f) { Shortly(e, [&] { g_lists(scene, e, pass, camera, f); }); }

// The mouse: a sphere around each turret sorts nearly all of them out.
bool PickDetour(Address e, Address from, Address to, int how, float* where) {
    Section* s = SectionOf(e);
    if (!s) return g_pick(e, from, to, how, where);
    bool hit;
    { Lend l(*s); hit = g_pick(e, from, to, how, where); }
    if (s->bad) return hit;
    const float a[3] = {At<float>(from, 0), At<float>(from, 4), At<float>(from, 8)};
    float v[3] = {At<float>(to, 0), At<float>(to, 4), At<float>(to, 8)}, q = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (fabsf(q - 1) > 1e-2f) {   // not a direction but a second point
        for (int i = 0; i < 3; ++i) v[i] -= a[i];
        q = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    }
    if (!(q > 0)) return hit;
    const M4 w = Load(At<Address>(s->entity, Entity::mesh) + Mesh::matrix);
    const float grow = sqrtf(_mm_cvtss_f32(_mm_dp_ps(w.r[0], w.r[0], 0x71)));
    for (const Kind& k : s->kinds) {
        if (!k.stand || !k.count) continue;
        const float* ball = &At<float>(At<Address>(k.stand, Mesh::type), sdk::rt::FlightType_sphere);
        const float reach = ball[3] + sqrtf(ball[0] * ball[0] + ball[1] * ball[1] + ball[2] * ball[2]);
        for (int z = k.start; z < k.start + k.count; ++z) {
            const int i = s->order[z];
            const Turret& t = s->t[i];
            if (!t.quiet) continue;
            alignas(16) float c[4];
            _mm_store_ps(c, Transform(t.place[3], w));
            const float x = c[0] - a[0], y = c[1] - a[1], u = c[2] - a[2], f = x * v[0] + y * v[1] + u * v[2], r = reach * grow * t.scale * 1.8f + .01f;
            if (x * x + y * y + u * u - f * f / q > r * r) continue;
            Write(*s, i);
            float at = 0;
            if (g_pick(t.entity, from, to, how, &at)) *where = hit && *where < at ? *where : at, hit = true;
        }
    }
    return hit;
}
void DestroyDetour(Address e) {
    if (!g_sections.empty() && Mine()) {
        if (const auto f = g_turrets.find(e); f != g_turrets.end()) {
            Section& s = *f->second.s;
            const int i = f->second.i;
            g_turrets.erase(f);
            s.lent.Forget(e);
            Turret& t = s.t[i];
            if (!s.bad && t.entity == e) {
                Add(g_total.lost, 1);
                t.entity = 0, t.quiet = 0, t.ours = 0, ++s.missing;
                s.reorder = true, s.known = -1;
                if (t.kind >= 0 && s.kinds[t.kind].standIndex == i && s.kinds[t.kind].stand) {
                    Kind& k = s.kinds[t.kind];
                    g_stands.erase(k.stand);
                    k.stand = 0, k.standIndex = -1;
                    k.gone = s.detached || Dying(s.entity);   // it has faded out, and the others of its kind with it
                }
            }
        } else if (const auto g = g_by_entity.find(e); g != g_by_entity.end()) {
            Section& s = *g->second;
            Lend::Return(s);   // the engine frees the list now: its own must be there
            if (!s.bad) {
                s.bad = true;
                Add(g_total.dropped, 1), Add(g_total.why[kEntityGone], 1);
            }
            for (int i = 0; i < s.n; ++i) s.t[i].quiet = 0;
            g_by_entity.erase(g);
        } else if (const auto h = g_by_entity.find(At<Address>(e, Entity::parent)); h != g_by_entity.end()) {   // something else on a section
            h->second->lent.Forget(e);
            h->second->reorder = true, h->second->known = -1;
        }
    }
    g_destroy(e);
}
Address StateDetour(Address e, Address name, Address b, Address c) {
    if (g_mode == 1 && !g_sections.empty() && Mine())
        if (const auto f = g_turrets.find(e); f != g_turrets.end() && !f->second.s->bad && f->second.s->t[f->second.i].quiet) GiveBack(*f->second.s, kNewState);
    return g_state(e, name, b, c);
}
Address MuzzleDetour(Address part, Address a, Address b, Address c) {   // where a shot leaves the turret
    if (g_mode == 1 && !g_sections.empty() && Mine())
        if (const Address e = At<Address>(part, Part::entity))
            if (const auto f = g_turrets.find(e); f != g_turrets.end() && !f->second.s->bad && f->second.s->t[f->second.i].quiet) Write(*f->second.s, f->second.i);
    return g_muzzle(part, a, b, c);
}

const Walk kWalks[] = {
    {sdk::fn::Turret_MakeEntity, (void*)&MakeDetour, (void**)&g_make},
    {sdk::fn::Particle_SubEntityUpdate, (void*)&UpdateDetour, (void**)&g_update},
    {sdk::glob::Turret_Tree, (void*)&TreeDetour, (void**)&g_tree},
    {sdk::glob::Flight_SetConstants, (void*)&ConstantsDetour, (void**)&g_constants},
    {sdk::fn::Turret_SetTextureSlot, (void*)&SlotDetour, (void**)&g_slot},
    {sdk::fn::Turret_SetTextures, (void*)&TexturesDetour, (void**)&g_textures},
    {sdk::fn::Turret_SetActive, (void*)&ActiveDetour, (void**)&g_active},
    {sdk::glob::Turret_Lists, (void*)&ListsDetour, (void**)&g_lists},
    {sdk::fn::Turret_Pick, (void*)&PickDetour, (void**)&g_pick},
    {sdk::glob::Turret_EntityDtor, (void*)&DestroyDetour, (void**)&g_destroy},
    {sdk::fn::Turret_SetState, (void*)&StateDetour, (void**)&g_state},
    {sdk::glob::Turret_Muzzle, (void*)&MuzzleDetour, (void**)&g_muzzle},
    {0, nullptr, nullptr},
};

struct Code {
    const char* name;
    Address rva;
    ptrdiff_t bytes;
    int64_t fingerprint;
};
const Code kCode[] = {
    {"Aim", sdk::fn::Turret_Aim, sdk::rt::Turret_Aim_bytes, sdk::rt::Turret_Aim_fingerprint},
    {"One", sdk::glob::Turret_One, sdk::rt::Turret_One_bytes, sdk::rt::Turret_One_fingerprint},
    {"MakeEntity", sdk::fn::Turret_MakeEntity, sdk::rt::Turret_MakeEntity_bytes, sdk::rt::Turret_MakeEntity_fingerprint},
    {"SetActive", sdk::fn::Turret_SetActive, sdk::rt::Turret_SetActive_bytes, sdk::rt::Turret_SetActive_fingerprint},
    {"SetTextureSlot", sdk::fn::Turret_SetTextureSlot, sdk::rt::Turret_SetTextureSlot_bytes, sdk::rt::Turret_SetTextureSlot_fingerprint},
    {"SetTextures", sdk::fn::Turret_SetTextures, sdk::rt::Turret_SetTextures_bytes, sdk::rt::Turret_SetTextures_fingerprint},
    {"SetConstants", sdk::glob::Flight_SetConstants, sdk::rt::Turret_SetConstants_bytes, sdk::rt::Turret_SetConstants_fingerprint},
    {"Pick", sdk::fn::Turret_Pick, sdk::rt::Turret_Pick_bytes, sdk::rt::Turret_Pick_fingerprint},
    {"SetState", sdk::fn::Turret_SetState, sdk::rt::Turret_SetState_bytes, sdk::rt::Turret_SetState_fingerprint},
    {"SubEntityUpdate", sdk::fn::Particle_SubEntityUpdate, sdk::rt::Turret_SubEntityUpdate_bytes, sdk::rt::Turret_SubEntityUpdate_fingerprint},
    {"Tree", sdk::glob::Turret_Tree, sdk::rt::Turret_Tree_bytes, sdk::rt::Turret_Tree_fingerprint},
    {"Lists", sdk::glob::Turret_Lists, sdk::rt::Turret_Lists_bytes, sdk::rt::Turret_Lists_fingerprint},
    {"EntityDtor", sdk::glob::Turret_EntityDtor, sdk::rt::Turret_EntityDtor_bytes, sdk::rt::Turret_EntityDtor_fingerprint},
    {"Muzzle", sdk::glob::Turret_Muzzle, sdk::rt::Turret_Muzzle_bytes, sdk::rt::Turret_Muzzle_fingerprint},
    {"States", sdk::glob::Turret_States, sdk::rt::Turret_States_bytes, sdk::rt::Turret_States_fingerprint},
    {"Components", sdk::glob::Turret_Components, sdk::rt::Turret_Components_bytes, sdk::rt::Turret_Components_fingerprint},
    {"Target", sdk::glob::Turret_Target, sdk::rt::Turret_Target_bytes, sdk::rt::Turret_Target_fingerprint},
    {"Spot", sdk::glob::Turret_Spot, sdk::rt::Turret_Spot_bytes, sdk::rt::Turret_Spot_fingerprint},
    {"SpotPosition", sdk::glob::Turret_SpotPosition, sdk::rt::Turret_SpotPosition_bytes, sdk::rt::Turret_SpotPosition_fingerprint},
    {"Culture", sdk::glob::Turret_Culture, sdk::rt::Turret_Culture_bytes, sdk::rt::Turret_Culture_fingerprint},
    {"Effects", sdk::glob::Turret_Effects, sdk::rt::Turret_Effects_bytes, sdk::rt::Turret_Effects_fingerprint},
    {"EffectOf", sdk::glob::Turret_EffectOf, sdk::rt::Turret_EffectOf_bytes, sdk::rt::Turret_EffectOf_fingerprint},
    {"Rotate", sdk::glob::Turret_Rotate, sdk::rt::Turret_Rotate_bytes, sdk::rt::Turret_Rotate_fingerprint},
};
const Code kAheadCode[] = {
    {"PlaceFind", sdk::glob::Scene_PlaceFind, sdk::rt::Scene_PlaceFind_bytes, sdk::rt::Scene_PlaceFind_fingerprint},
    {"PlaceOf", sdk::glob::Scene_PlaceOf, sdk::rt::Scene_PlaceOf_bytes, sdk::rt::Scene_PlaceOf_fingerprint},
    {"ShipUpdate", sdk::glob::Scene_ShipUpdate, sdk::rt::Scene_ShipUpdate_bytes, sdk::rt::Scene_ShipUpdate_fingerprint},
};
template <size_t N>
bool Same(const Code (&code)[N]) {
    bool same = true;
    for (const Code& c : code) {
        uint32_t h = 2166136261u;
        const auto* p = (const uint8_t*)(g_base + c.rva);
        for (ptrdiff_t i = 0; i < c.bytes; ++i) h = (h ^ p[i]) * 16777619u;
        if (h == (uint32_t)c.fingerprint) continue;
        Log("turret_store: %s differs", c.name);
        same = false;
    }
    return same;
}

}  // namespace

void Install(uintptr_t base) {
    g_base = base;
    g_ready = Same(kCode) && MH_CreateHook((void*)(base + sdk::fn::Turret_Aim), (void*)&AimDetour, (void**)&g_aim) == MH_OK;
    for (const Walk* w = kWalks; g_ready && w->rva; ++w) g_ready = MH_CreateHook((void*)(base + w->rva), w->detour, w->original) == MH_OK;
    if (g_ready) {   // plain arithmetic: which way round the engine turns
        alignas(16) float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        Engine<Address (*)(float*, float)>(sdk::glob::Turret_Rotate)(m, .3f);
        g_side = m[2] > 0 ? 1.f : -1.f;
        const float c = cosf(.3f), s = g_side * sinf(.3f), want[16] = {c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0, 0, 0, 0, 1};
        for (int i = 0; i < 16; ++i) g_ready = g_ready && fabsf(m[i] - want[i]) < 1e-5f;
    }
    g_ahead_ready = g_ready && Same(kAheadCode) && MH_CreateHook((void*)(base + sdk::glob::Scene_PlaceFind), (void*)&PlaceFindDetour, (void**)&g_place_find) == MH_OK &&
                    MH_CreateHook((void*)(base + sdk::glob::Scene_ShipUpdate), (void*)&ShipUpdateDetour, (void**)&g_ship_update) == MH_OK;
    state::Check(state::Id::Turret, g_ready);
    if (g_ready) state::Check(state::Id::TurretAhead, g_ahead_ready, "ahead_hook_or_layout", state::Level::Partial);
    Log("turret_store: %s", g_ready ? "engine code verified" : "unavailable (engine code differs or a hook failed)");
}

void Ahead_(bool on) {   // the two hooks of perf_turret_ahead.hpp
    if (on == g_ahead_on) return;
    for (const Address at : {sdk::glob::Scene_PlaceFind, sdk::glob::Scene_ShipUpdate}) on ? MH_QueueEnableHook((void*)(g_base + at)) : MH_QueueDisableHook((void*)(g_base + at));
    if (MH_ApplyQueued() == MH_OK) {
        g_ahead_on = on;
        if (on) state::Clear(state::Id::TurretAheadSwitch);
    } else {
        if (on) state::Note(state::Id::TurretAheadSwitch, state::Level::Partial, "ahead_switch_unconfirmed");
        Log("turret_store: reading ahead could not be switched");
    }
}

bool UsesPass() { return g_on; }
void Apply(int mode, int least, bool ahead) {
    if (!g_ready || mode < 0 || mode > 2 || fault::On(fault::kLayout)) mode = 0;
    g_least = std::clamp(least, 4, 1000);
    if (mode && !instances::WatchPass()) {
        state::Note(state::Id::TurretEnable, state::Level::Locked, "mesh_pass");
        Log("turret_store: left off, the mesh pass could not be hooked");
        mode = 0;
    }
    if (mode && !g_on) {
        g_on = MH_EnableHook((void*)(g_base + sdk::fn::Turret_Aim)) == MH_OK;
        state::Check(state::Id::TurretEnable, g_on, "aim_switch");
        if (!g_on) Log("turret_store: the hook could not be enabled"), mode = 0;
    }
    if (mode && g_on) state::Clear(state::Id::TurretEnable);
    Ahead_(ahead && g_ahead_ready && g_on && mode == 1);
    if (!mode && g_on) {
        // AimDetour performs GiveBack() on the game thread when g_want becomes
        // zero.  Do not stop the hook before that transition has completed.
        Drain();
        if (!g_live.load(std::memory_order_acquire)) {
            Arm(false);
            if (MH_DisableHook((void*)(g_base + sdk::fn::Turret_Aim)) == MH_OK) g_on = false;
            else Log("turret_store: the aim hook could not be disabled");
        }
        else if (g_live.load(std::memory_order_relaxed)) Log("turret_store: state was not returned; hook remains installed");
    }
    g_want.store(mode);   // the game's thread takes it up with the next frame that shows ships
}

void Forget() { g_names.clear(), ForgetAhead(); }
void Drain() {   // the game's thread gives everything back at its next frame
    g_want.store(0);
    for (int i = 0; i < 6000 && g_live.load(std::memory_order_acquire); ++i) Sleep(5);
}

std::string Stats(double ms_per_cycle) {
    const Total& t = g_total;
    const double frames = std::max<double>(1, (double)t.frames.load());
    char b[900];
    snprintf(b, sizeof b,
             "turret_store=%d(sections=%d turrets=%d quiet=%d targets=%d spots=%d frames=%llu frame_ms=%.3f aim_ms=%.3f events=%.1f walked=%.0f turned=%.0f built=%llu build_ms=%.1f arm_ms=%.1f dropped=%llu "
             "detached=%llu lost=%llu replaced=%llu compared=%llu off_1e-5=%llu off_1e-3=%llu off_1e-2=%llu off_1e-1=%llu off_more=%llu matrices_off=%llu threads=%d",
             g_ready && !g_broken ? g_want.load() : -1, g_live.load(), t.turrets.load(), t.quiet.load(), t.targets.load(), t.spots.load(), t.frames.load(), t.frame.load() * ms_per_cycle / frames,
             t.aim.load() * ms_per_cycle / frames, t.events.load() / frames, t.walked.load() / frames, t.turned.load() / frames, t.built.load(), t.build.load() * ms_per_cycle, t.arm.load() * ms_per_cycle, t.dropped.load(),
             t.detached.load(), t.lost.load(), t.replaced.load(), t.compared.load(), t.off[0].load(), t.off[1].load(), t.off[2].load(), t.off[3].load(), t.off[4].load(), t.matrices.load(), Threads().Workers());
    std::string r = b;
    for (int i = 0; i < kReasons; ++i) if (const Count n = t.why[i].load()) r += std::string(" ") + kReasonText[i] + "=" + std::to_string(n);
    return r + ")";
}

// ---- for the mesh pass

bool Any() { return g_mode == 1 && !g_sections.empty(); }
Group Of(uintptr_t mesh) {
    const auto f = g_stands.find(mesh);
    if (f == g_stands.end() || f->second.s->bad) return {};
    if (f->second.s->reorder) Order(*f->second.s);
    return {f->second.s, f->second.i, f->second.s->kinds[f->second.i].count};
}
void Look(const Group& g) {
    Section& s = *(Section*)g.section;
    s.world = Load(At<Address>(s.entity, Entity::mesh) + Mesh::matrix), s.heading = HeadingOf(s.entity);
}
void Names(const Group& g, int from, int n, uint64_t* to) {
    const Section& s = *(Section*)g.section;
    const int first = s.kinds[g.kind].start + from;
    for (int i = 0; i < n; ++i) to[i] = 1ull << 63 | (uint64_t)s.number << 24 | (uint32_t)s.order[first + i];
}
void Worlds(const Group& g, int from, int n, char* to, int stride, const void* rest) {
    Section& s = *(Section*)g.section;
    const M4 world = s.world;
    const int first = s.kinds[g.kind].start + from, more = (stride - 64) / 16;
    const __m128i* r = (const __m128i*)rest;
    for (int i = 0; i < n; ++i, to += stride) {
        if (i + 4 < n) Fetch((Address)&s.t[s.order[first + i + 4]]);
        Turret& t = s.t[s.order[first + i]];
        Settle(t, s.heading);
        const M4 m = WorldOf(t, world);
        for (int k = 0; k < 4; ++k) _mm_stream_ps((float*)to + k * 4, m.r[k]);
        for (int k = 0; k < more; ++k) _mm_stream_si128((__m128i*)to + 4 + k, r[k]);
    }
    _mm_sfence();
}

}  // namespace perf::turrets
