#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

// A shorter list lent to the engine in place of one of its own arrays of pointers (perf_turrets.cpp). The engine may do with
// it what it does with its own: take elements out, append some, let it grow. So its memory comes from the engine's
// allocator, and when it is taken back, what was added or taken out is done to the real list. No game needed: tests\short_list_test.cpp.
namespace perf::shortlist {
using Address = uintptr_t;
struct EngineList {   // CPdxArray
    Address vt, data;
    int capacity, count;
};
struct Memory {   // the engine's
    void* (*get)(size_t bytes);
    void (*free)(EngineList& l);   // the memory of the list, with the allocator it belongs to
    float (*growth)();
};

class Short {
public:
    Short() = default;
    Short(const Short&) = delete;
    Short& operator=(const Short&) = delete;

    bool Open() const { return list_ != nullptr; }

    // false: no memory; the engine keeps its own list
    bool Lend(EngineList& real, const std::vector<Address>& visible, const Memory& m) {
        const int n = (int)visible.size();
        if (list_ || !Room(mine_, real.vt, std::max(n, 4), m)) return false;
        given_ = visible;
        removed_ = false;
        if (n) memcpy((void*)mine_.data, visible.data(), (size_t)n * sizeof(Address));
        list_ = &real, saved_ = real;
        real.data = mine_.data, real.capacity = mine_.capacity, real.count = n;
        return true;
    }
    // true: the engine has changed it
    bool Return(const Memory& m) {
        if (!list_) return false;
        EngineList& real = *list_;
        list_ = nullptr;
        const EngineList now = real;
        real = saved_;
        const Address* its = (const Address*)now.data;
        const bool same = now.count == (int)given_.size() && (!now.count || !memcmp(its, given_.data(), given_.size() * sizeof(Address)));
        mine_ = now;   // when it had to grow, the engine has freed the old memory itself; the new one serves from now on
        mine_.count = 0;
        if (same) return removed_;
        Address* all = (Address*)real.data;
        const auto in = [](const Address* p, size_t n, Address x) { return std::find(p, p + n, x) != p + n; };
        int kept = 0;
        for (int i = 0; i < real.count; ++i)
            if (!in(given_.data(), given_.size(), all[i]) || in(its, (size_t)now.count, all[i])) all[kept++] = all[i];
        real.count = kept;
        for (int i = 0; i < now.count; ++i) {
            if (in(given_.data(), given_.size(), its[i])) continue;
            if (real.count == real.capacity && !Room(real, real.vt, std::max(real.count + 1, (int)((float)real.capacity * m.growth())), m)) break;
            ((Address*)real.data)[real.count++] = its[i];
        }
        return true;
    }
    // The element ends. The engine takes it out of the list it sees; while that is the short one, the real one follows here.
    void Forget(Address e) {
        if (!list_) return;
        Address* all = (Address*)saved_.data;
        const int before = saved_.count;
        saved_.count = (int)(std::remove(all, all + saved_.count, e) - all);
        // The next occupant of this address is a new attachment. It must neither
        // pass Return's unchanged-list check nor count as an original member.
        const auto erased = std::erase(given_, e);
        removed_ = removed_ || before != saved_.count || erased != 0;
    }
    void Release(const Memory& m) {
        Return(m);
        if (mine_.data) m.free(mine_);
        mine_ = {};
    }

private:
    static bool Room(EngineList& l, Address vt, int capacity, const Memory& m) {
        if (l.data && l.capacity >= capacity) return true;
        void* p = m.get((size_t)capacity * sizeof(Address));
        if (!p) return false;
        const int n = l.count;
        if (n) memcpy(p, (void*)l.data, (size_t)n * sizeof(Address));
        l.count = 0;
        if (l.data) m.free(l);
        l.vt = vt, l.data = (Address)p, l.capacity = capacity, l.count = n;
        return true;
    }

    EngineList* list_ = nullptr;   // the engine's, while it is lent
    EngineList saved_{}, mine_{};
    std::vector<Address> given_;
    bool removed_ = false;
};
}  // namespace perf::shortlist
