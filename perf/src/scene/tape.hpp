#pragma once
// One frame of the engine's Direct3D calls as plain data: what the main thread hands over. The scene thread plays it, as
// often as it likes, with another camera and other matrices.
#include <d3d11_1.h>
#include <dxgi.h>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>
#include "../../include/perf_fleet.hpp"
#include "../../include/perf_scene.hpp"

namespace perf::scene {
double Now();   // seconds

enum Op : uint16_t {
    kClearState, kLayout, kVertex, kIndex, kTopology, kShader, kConstants, kConstants1, kResources, kSamplers, kTargets, kBlend, kDepth, kRaster, kViewports, kScissors,
    kDraw, kDrawIndexed, kDrawInstanced, kDrawIndexedInstanced, kDrawAuto, kDispatch,
    kClearTarget, kClearDepth, kUavs, kWrite, kUpdate, kCopy, kCopyRegion, kResolve, kMips, kBegin, kEnd, kCraftHulls, kCraftRecords, kCraftFlames, kCraftTrails, kNothing
};
enum : uint16_t { kCameraIn = 1, kBodiesIn = 2, kRewritten = 4, kBoxed = 8 };   // of kWrite and kUpdate, in `stage`
struct Cmd {
    uint16_t op, stage;
    uint32_t a, b, c, d, e;
    void* p;
    void* q;
};
static_assert(sizeof(Cmd) == 40);

// Memory a frame's data lives in: one piece of address space, used from the front, with memory behind it as far as it is
// needed. A buffer is mapped in its whole size and mostly turns out much smaller; what follows then takes the rest. It is
// kept for the next frame, but not much more than the last ones needed.
class Arena {
    static constexpr size_t kRoom = size_t(4) << 30, kStep = 1 << 20, kSpare = 4 << 20;
    static constexpr int kPatience = 200;   // frames
    uint8_t* data_ = nullptr;
    size_t used_ = 0, top_ = 0, most_ = 0, backed_ = 0;   // top_: the furthest this frame came
    int frames_ = 0;
    static size_t Whole(size_t n) { return (n + 63) & ~size_t(63); }
    static size_t Steps(size_t n) { return (n + kStep - 1) & ~(kStep - 1); }
public:
    Arena() = default;
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;
    ~Arena() { if (data_) VirtualFree(data_, 0, MEM_RELEASE); }
    void* Get(size_t n) {
        n = Whole(n);
        if (!data_ && !(data_ = (uint8_t*)VirtualAlloc(nullptr, kRoom, MEM_RESERVE, PAGE_READWRITE))) throw std::bad_alloc();
        if (used_ + n > backed_) {
            const size_t to = Steps(used_ + n);
            if (to > kRoom || !VirtualAlloc(data_ + backed_, to - backed_, MEM_COMMIT, PAGE_READWRITE)) throw std::bad_alloc();
            backed_ = to;
        }
        void* r = data_ + used_;
        used_ += n, top_ = std::max(top_, used_);
        return r;
    }
    void Shrink(void* p, size_t from, size_t to) {   // the piece got last turned out smaller
        if ((uint8_t*)p + Whole(from) == data_ + used_) used_ -= Whole(from) - Whole(to);
    }
    void Reset() {
        most_ = std::max(most_, top_), used_ = top_ = 0;
        if (++frames_ < kPatience) return;
        const size_t keep = Steps(most_) + kSpare;
        if (backed_ > keep && VirtualFree(data_ + keep, backed_ - keep, MEM_DECOMMIT)) backed_ = keep;
        frames_ = 0, most_ = 0;
    }
    size_t Backed() const { return backed_; }
    size_t Used() const { return used_; }
};

// Every object a frame names, held once.
class Held {
    struct Slot { IUnknown* p; uint32_t stamp, bytes, written; bool constant; uint8_t binds; uint16_t first; };
    std::vector<Slot> slots_ = std::vector<Slot>(1 << 12);
    std::vector<IUnknown*> list_;
    uint32_t stamp_ = 1;
    template <class V> static auto* At(V& v, IUnknown* p, uint32_t stamp) {
        const size_t mask = v.size() - 1;
        for (size_t i = ((uintptr_t)p >> 4) * 0x9E3779B97F4A7C15ull >> 20 & mask;; i = (i + 1) & mask)
            if (v[i].stamp != stamp || v[i].p == p) return &v[i];
    }
    void Grow() {
        std::vector<Slot> old(slots_.size() * 2);
        old.swap(slots_);
        for (IUnknown* p : list_) *At(slots_, p, stamp_) = *At(old, p, stamp_);
    }
    Slot& Of(IUnknown* p) {
        Slot* s = At(slots_, p, stamp_);
        if (s->stamp != stamp_) {
            if (list_.size() * 2 > slots_.size()) Grow(), s = At(slots_, p, stamp_);
            p->AddRef();
            list_.push_back(p);
            *s = {p, stamp_, 0, 0, false};
        }
        return *s;
    }
public:
    bool Constant(IUnknown* p) const {
        const auto* s = At(slots_, p, stamp_);
        return s->stamp == stamp_ && s->constant;
    }
    void Constant(IUnknown* p, bool flag) { Of(p).constant = flag; }
    // A conservative lower bound on the first bind/copy command, in
    // existing slot padding. Zero if the first contact was a Map/Update.
    void Bound(IUnknown* p, const std::vector<Cmd>& commands) {
        auto& s = Of(p);
        if (!s.bytes && s.binds != UINT8_MAX) {
            if (!s.binds) s.first = uint16_t(std::min<size_t>(commands.size()+1, UINT16_MAX));
            ++s.binds;
        }
    }
    uint16_t TakeFirst(IUnknown* p, unsigned& binds) {
        auto& s = Of(p);
        binds = s.binds;
        const auto first = s.first;
        s.first = 0;
        return first;
    }
    uint32_t& Add(IUnknown* p) { return Of(p).bytes; }           // a buffer's size, looked up once per frame
    uint32_t& Written(IUnknown* p) { return Of(p).written; }     // 1 + the command that wrote it last
    void Drop() {
        for (IUnknown* p : list_) p->Release();
        list_.clear();
        if (!++stamp_) slots_.assign(slots_.size(), {}), stamp_ = 1;
    }
    ~Held() { Drop(); }
};

struct Camera {
    float view[16], proj[16], vp[16], inv_view[16], position[3];
    int system = -1;
    bool good = false;
};

struct Bodies {          // a buffer of many objects whose places the scene thread moves
    void* data;          // in the frame's memory: n elements of `stride` bytes
    int n, stride;
    uint64_t* keys;      // which object; 0 = none
    Kind kind = kMatrices;   // kStrips: trails, one strip behind the other: pieces [n, n + stride) of the frame
};
struct Piece { uint64_t key; int start, n; };   // a craft's trail: n vertices from `start` on, the newest last

struct CraftDraw { int view, cls, level, stages; uint32_t indices; bool instanced; };
struct FlameSets { int view; std::vector<int> first; int room; };   // where each set's records begin in the buffer

namespace icons {
constexpr unsigned Max = 512;
struct Point { float x, y, z; };
struct Anchor {
    uint64_t id;
    Point p;
    float x, y;
    int dx, dy;
    bool drawn;
    unsigned short row = 0, count = 1;
    float left = 0, top = 0, w = 0, h = 0; // engine's own row bounds, not a GUI bounding-box guess
    float weight = 0;
    float sx = 0, sy = 0; // centre X and row Y from the unrounded stack placement
};
struct Batch {
    Anchor groups[Max];
    unsigned n = 0, revision = 0;
    float w = 0, h = 0;
    bool bad = false, tagged = false;
    void Clear() { n = 0; w = h = 0; bad = tagged = false; }
};
}

struct Tape {
    icons::Batch icons;
    fleet::Frame* crafts = nullptr;
    fleet::Look looks[8];
    std::vector<CraftDraw> craft_draws;
    std::vector<FlameSets> flame_sets;
    std::vector<Cmd> cmds;
    std::vector<Bodies> bodies;
    std::vector<Piece> pieces;
    Arena memory;
    Held held;
    Camera camera;
    uint64_t serial = 0;
    size_t played = 0;
    int direct = 0;       // calls that had to be made at once
    bool present = false, vsync = false;
    void Clear() {
        if (crafts) crafts->refs.fetch_sub(1), crafts = nullptr;
        craft_draws.clear(), flame_sets.clear();
        icons.Clear();
        cmds.clear(), bodies.clear(), pieces.clear(), memory.Reset(), held.Drop();
        camera = {}, played = 0, direct = 0, present = false;
    }
    ~Tape() { Clear(); }
};
}  // namespace perf::scene
