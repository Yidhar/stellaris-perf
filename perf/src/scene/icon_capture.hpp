#pragma once
#include "tape.hpp"
#include "../galaxy/engine.hpp"
#include <cmath>

namespace perf::scene::icons {
namespace layout = perf::galaxy::engine;
using layout::Read;
using Addr = uintptr_t;

struct Type {
    Addr update;
    ptrdiff_t ref;
    size_t length;
    uint32_t hash;
};
constexpr Type types[] = {
    {sdk::fn::Galaxy_fleetUpdate, sdk::rt::Galaxy_fleetID,
        sdk::rt::Galaxy_fleetUpdate_bytes, sdk::rt::Galaxy_fleetUpdate_fingerprint},
    {sdk::fn::Galaxy_planetUpdate, sdk::rt::Galaxy_planetID,
        sdk::rt::Galaxy_planetUpdate_bytes, sdk::rt::Galaxy_planetUpdate_fingerprint},
    {sdk::fn::Galaxy_megaUpdate, sdk::rt::Galaxy_megaID,
        sdk::rt::Galaxy_megaUpdate_bytes, sdk::rt::Galaxy_megaUpdate_fingerprint},
    {sdk::fn::Galaxy_wormholeUpdate, sdk::rt::Galaxy_wormholeID,
        sdk::rt::Galaxy_wormholeUpdate_bytes, sdk::rt::Galaxy_wormholeUpdate_fingerprint},
    {sdk::fn::Galaxy_ambientUpdate, sdk::rt::Galaxy_ambientID,
        sdk::rt::Galaxy_ambientUpdate_bytes, sdk::rt::Galaxy_ambientUpdate_fingerprint},
    {sdk::fn::Galaxy_debrisUpdate, sdk::rt::Galaxy_debrisID,
        sdk::rt::Galaxy_debrisUpdate_bytes, sdk::rt::Galaxy_debrisUpdate_fingerprint},
    {sdk::fn::Galaxy_riftUpdate, sdk::rt::Galaxy_riftID,
        sdk::rt::Galaxy_riftUpdate_bytes, sdk::rt::Galaxy_riftUpdate_fingerprint},
};

// The last completed layout on the game thread. Store raw rows only
// during placement; several layouts can precede a single source frame.
// The member addresses are used as equality keys ONLY, never followed.
struct Columns {
    struct Box { float x, y, w, h; };
    struct Item { Addr key; Box bounds; };
    static_assert(sizeof(Item) == sdk::rt::Galaxy_stackStride);
    static_assert(sdk::rt::Galaxy_stackRect == sdk::rt::Galaxy_stackIcons + offsetof(Item, bounds));
    static_assert(sdk::rt::Galaxy_stackIcons + sdk::rt::Galaxy_stackLimit * sizeof(Item) == sdk::rt::Galaxy_stackBounds);
    Item items[Max];
    unsigned short sizes[Max];
    Box boxes[Max];
    unsigned n = 0;
    bool failed = false;
    void Begin() { n = 0; failed = false; }
    void Add(Addr stack) noexcept {
        if (failed) return;
        __try {
            const unsigned count = Read<unsigned>(stack, sdk::rt::Galaxy_stackCount);
            if (count < 2) return; // also unused slots left behind by merges
            if (count > sdk::rt::Galaxy_stackLimit || count > Max-n) { failed = true; return; }
            boxes[n] = Read<Box>(stack, sdk::rt::Galaxy_stackBounds);
            sizes[n] = static_cast<unsigned short>(count);
            memcpy(items+n, (void*)(stack+sdk::rt::Galaxy_stackIcons), count*sizeof(Item));
            n += count;
        } __except (GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
            failed = true;
        }
    }
};

// Game thread only. The main thread's short-lived hash associates a GUI
// primitive with one unambiguous root on this very tape, never across frames.
class Index {
    static constexpr unsigned slots = 16384, budget = slots/2;
    struct Position { float x, y; };
    struct Entry { Addr object; unsigned epoch; unsigned short tag; };
    Entry table[slots]{};
    unsigned epoch = 0;
    uint64_t serial = 0;
    bool tested = false, valid = false;
    struct Node { Addr ptr; unsigned short tag; } nodes[budget];
    static unsigned Bucket(Addr p) { return unsigned((p >> 4) * 2654435761u) % slots; }
    bool Verify(Addr base) {
        for (auto& type : types) {
            uint32_t hash = 2166136261u;
            for (size_t k=0; k<type.length; ++k)
                hash = (hash ^ Read<uint8_t>(base + type.update + k)) * 16777619u;
            if (hash != type.hash) return false;
        }
        return true;
    }
    // Reserve complete columns in the exact order delivered by the sort.
    // A missing/unknown/in-transition row remains zero, vetoing the entire column.
    unsigned short location[2*Max]{};
    static unsigned Hash(Addr key) { return unsigned((key>>4) * 2654435761u) % (2*Max); }
    bool Arrange(Batch& z) {
        if (columns.failed || !columns.n) return true;
        memset(location,0,sizeof location);
        for (unsigned i=0;i<columns.n;) {
            auto size = columns.sizes[i];
            auto box = columns.boxes[i];
            float x = box.x + box.w*.5f, y = box.y;
            float mx = 0, my = 0, width = 0;
            for (unsigned j=0; j<size; ++j) {
                const auto& member = columns.items[i+j];
                auto b = Hash(member.key);
                while (location[b]) {
                    if (columns.items[location[b]-1].key == member.key) return false;
                    b=(b+1)%(2*Max);
                }
                location[b]=static_cast<unsigned short>(i+j+1);
                auto& a = z.groups[i+j];
                a = {};
                a.count = size;
                a.row = static_cast<unsigned short>(j);
                a.sx=x; a.sy=y;
                auto r = member.bounds;
                a.left=r.x; a.top=r.y; a.w=r.w; a.h=r.h;
                if (!(r.w>=0 && r.h>=0 && r.w<65536 && r.h<65536)) return false;
                mx+=r.x+r.w*.5f; my+=r.y+r.h*.5f;
                width=std::max(width, r.w);
                y += r.h;
            }
            if (!(std::abs(mx/size-x)<.125f && std::abs(my/size-(box.y+box.h*.5f))<.125f &&
                  width==box.w && std::abs(y-box.y-box.h)<.125f)) return false;
            i+=size;
        }
        z.n = columns.n;
        return true;
    }
    int Row(Addr key) const {
        if (columns.failed || !columns.n) return -1;
        unsigned b=Hash(key);
        while (location[b]) {
            auto i=location[b]-1;
            if (columns.items[i].key == key) return i;
            b=(b+1)%(2*Max);
        }
        return -1;
    }
    bool Build(Addr base, Addr owner, Tape& t) {
        if (!tested) { tested = true; valid = Verify(base); }
        auto& z = t.icons;
        if (!valid || !owner || z.tagged) return false;
        z.n = 0;
        if (!Arrange(z)) return false;
        unsigned count = 0;
        if (!++epoch) { memset(table, 0, sizeof table); ++epoch; }
        const unsigned n = Read<unsigned>(owner, layout::iconsN);
        auto list = Read<Addr>(owner, layout::iconsArray);
        if (!list || n > 20000) return false;
        for (unsigned i=0; i<n; ++i) {
            auto icon = Read<Addr>(list + i*sizeof(Addr));
            if (!icon || !Read<uint8_t>(icon, layout::iconVisible)) continue;
            const auto ui = Read<Addr>(icon, layout::iconRoot);
            if (!ui || Read<Addr>(Read<Addr>(ui), layout::GuiSlot) != base + sdk::fn::Galaxy_GuiGet) continue;
            const auto root = Read<Addr>(ui, layout::GuiObject);
            if (!root) continue;
            const bool stacked = Read<uint8_t>(icon, sdk::rt::Galaxy_stackActive) != 0;
            const float weight = Read<float>(icon, sdk::rt::Galaxy_stackWeight);
            const int row = Row(icon);
            if (row>=0) {
                const auto& a = z.groups[row];
                const auto pos = Read<Position>(icon, sdk::rt::Galaxy_stackPos);
                if (!stacked || !(weight>=0 && weight<=1) || pos.x!=a.sx || pos.y!=a.sy) continue;
            } else if (stacked || !(weight>=0 && weight<=1)) continue;
            const auto update = Read<Addr>(Read<Addr>(icon), layout::iconSlot) - base;
            for (unsigned k=0; k<sizeof types/sizeof types[0]; ++k) {
                const auto& type = types[k];
                if (update != type.update) continue;
                const unsigned id = Read<unsigned>(icon, type.ref);
                if ((id & layout::idMask) == layout::idMask) break;
                if ((row<0 && z.n==Max) || count==Max) return false;
                const unsigned slot = row<0 ? z.n++ : unsigned(row);
                auto& a = z.groups[slot];
                if (row<0) a = {};
                else if (a.id) return false;
                a.id = (uint64_t(k+1)<<32) | id;
                // A row fading out of a stack now belongs to itself. Its
                // original stack position remains the engine's easing origin.
                if (row < 0 && weight != 0) {
                    const auto pos = Read<Position>(icon, sdk::rt::Galaxy_stackPos);
                    a.sx = pos.x;
                    a.sy = pos.y;
                }
                a.weight = weight;
                a.p = Read<Point>(icon, layout::iconWorld);
                memcpy(&a.x, (void*)(icon + layout::iconTarget), sizeof(float)*2);
                memcpy(&a.dx, (void*)(icon + layout::iconLocal), sizeof(int)*2);
                a.drawn = false;
                nodes[count++] = {root, static_cast<unsigned short>(slot+1)};
                break;
            }
        }
        const auto roots = count;
        for (unsigned i=0; i<count; ++i) {
            if (count+2 > budget) return false;
            const auto [x,tag] = nodes[i];
            if (i+10<count) {
                const auto ahead = nodes[i+10].ptr;
                _mm_prefetch((const char*)ahead, _MM_HINT_T0);
                _mm_prefetch((const char*)(ahead+layout::sibling), _MM_HINT_T0);
                _mm_prefetch((const char*)(ahead+layout::showByte), _MM_HINT_T0);
            }
            // Never walk the siblings of a top-level object (HUD, popups, etc.).
            if (i>=roots)
                if (auto p = Read<Addr>(x, layout::sibling)) nodes[count++] = {p, tag};
            auto v = Read<Addr>(x);
            auto child = Read<Addr>(x, sdk::rt::CGraphicalObject_first_child);
            if (Read<Addr>(v, layout::showSlot)==base+sdk::fn::Galaxy_showFn && !Read<uint8_t>(x,layout::showByte)) {
                if (!child || (Read<Addr>(v,layout::branchSlot)==base+sdk::fn::Galaxy_branchFn &&
                               !Read<uint8_t>(x,layout::branchByte))) continue;
            }
            unsigned b = Bucket(x);
            while (table[b].epoch == epoch) {
                if (table[b].object == x) return false;
                b = (b+1)%slots;
            }
            table[b] = {x,epoch,tag};
            if (child) nodes[count++] = {child,tag};
        }
        return true;
    }
public:
    Columns columns;
    void Capture(Addr base, Addr owner, Tape& t) noexcept {
        serial = 0;
        __try {
            if (Build(base, owner, t)) serial = t.serial;
            else t.icons.bad = true;
        } __except (GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
            t.icons.bad = true;
        }
    }
    unsigned short Find(Addr object, const Tape& t) const noexcept {
        if (t.serial != serial || !object || !t.icons.n || t.icons.bad) return 0;
        unsigned b = Bucket(object);
        while (table[b].epoch == epoch) {
            if (table[b].object == object) return table[b].tag;
            b = (b+1)%slots;
        }
        return 0;
    }
};
} // namespace perf::scene::icons
