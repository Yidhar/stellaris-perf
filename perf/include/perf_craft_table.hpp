#pragma once
// The first place of every id in the engine's list of strike craft graphics (perf_craft_lookup.hpp).
//
// The list grows in one engine function only, which appends and is hooked. What is not hooked can only make it shorter:
// the per-frame update takes out crafts that are gone, and empties the list when the view changes. So as long as the
// list is as long as the table believes, nothing has happened to it behind the table's back; if it is not, the table is
// built anew. The other hooked change, a craft that returned, removes the first entry with its id and puts the last
// entry in its place.
#include <cstdint>
#include <vector>

namespace perf {

// List: int size(); uint32_t id(int i); void ahead(int i) (a hint that id(i) comes soon; i may be past the end)
class CraftTable {
public:
    bool Fits(uintptr_t owner, int size) const { return valid_ && owner == owner_ && size == count_; }
    void Invalidate() { valid_ = false; }

    template <typename L>
    void Build(uintptr_t owner, const L& list) {
        const int n = list.size();
        size_t want = 1024;
        while (want < (size_t)n * 3) want *= 2;   // room to grow by half before the next build
        slots_.assign(want, Slot{0, -1});
        mask_ = (uint32_t)want - 1;
        owner_ = owner, count_ = 0, twice_ = false, valid_ = true;
        for (int i = 0; i < n; ++i) {
            list.ahead(i + 24);
            Append(list.id(i));
        }
    }

    // The first place of the id, -1 = nowhere. Only while Fits.
    int Find(uint32_t id) const {
        for (uint32_t s = Hash(id);; ++s) {
            const Slot& e = slots_[s & mask_];
            if (e.place < 0) return -1;
            if (e.id == id) return e.place;
        }
    }

    // The engine has added a craft: the list was `before` long.
    template <typename L>
    void Added(uintptr_t owner, int before, const L& list) {
        if (!Fits(owner, before)) return Invalidate();
        const int n = list.size();
        if (n == before) return;
        if (n != before + 1 || (size_t)n * 2 > slots_.size()) return Invalidate();
        Append(list.id(before));
    }

    // The engine has looked for the id to take it out: the list was `before` long.
    template <typename L>
    void Returned(uintptr_t owner, int before, uint32_t id, const L& list) {
        if (!Fits(owner, before)) return Invalidate();
        const int n = list.size();
        if (n == before) return;
        const int place = Find(id);
        if (n != before - 1 || place < 0 || twice_) return Invalidate();   // an id that is there twice: which one moves up?
        Erase(id);
        count_ = n;
        if (place == n) return;
        Slot* moved = Slot_(list.id(place));
        if (!moved || moved->place != n) return Invalidate();
        moved->place = place;
    }

private:
    struct Slot { uint32_t id; int32_t place; };
    static uint32_t Hash(uint32_t id) { return (id * 0x9E3779B1u) >> 7; }
    Slot* Slot_(uint32_t id) {
        for (uint32_t s = Hash(id);; ++s) {
            Slot& e = slots_[s & mask_];
            if (e.place < 0) return nullptr;
            if (e.id == id) return &e;
        }
    }
    void Append(uint32_t id) {
        uint32_t s = Hash(id);
        for (;; ++s) {
            Slot& e = slots_[s & mask_];
            if (e.place >= 0 && e.id == id) { twice_ = true; break; }   // the first one stays the answer
            if (e.place < 0) { e = {id, count_}; break; }
        }
        ++count_;
    }
    void Erase(uint32_t id) {
        uint32_t hole = Hash(id) & mask_;
        while (slots_[hole].id != id || slots_[hole].place < 0) hole = (hole + 1) & mask_;
        for (uint32_t s = (hole + 1) & mask_; slots_[s].place >= 0; s = (s + 1) & mask_) {
            const uint32_t home = Hash(slots_[s].id) & mask_;
            if (((s - home) & mask_) < ((s - hole) & mask_)) continue;   // it does not reach over the hole
            slots_[hole] = slots_[s];
            hole = s;
        }
        slots_[hole].place = -1;
    }

    std::vector<Slot> slots_;
    uint32_t mask_ = 0;
    uintptr_t owner_ = 0;
    int count_ = 0;
    bool twice_ = false, valid_ = false;
};

}  // namespace perf
