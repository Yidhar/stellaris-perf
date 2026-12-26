#pragma once
// Many order-preserving removals from an unsorted engine array in one pass (perf_view.hpp).
// Inside a region a removal only clears the element's slot; the region's end closes the gaps in one pass. Appends stay
// the engine's own. Every removal is resolved to an index when it happens, so an address that is freed and handed out
// again inside the region cannot be confused with the old one.
#include <cstdint>
#include <exception>
#include <vector>

namespace perf {

struct PointerElement {
    static constexpr int kStride = 8, kDirect = 128;   // so many removals per region take the engine's own way first
    static void Clear(uintptr_t e) { *(uintptr_t*)e = 0; }
    static void Move(uintptr_t to, uintptr_t from) { *(uintptr_t*)to = *(uintptr_t*)from; }
};
// E: an element whose first 8 bytes are the key; a cleared element has key 0 and owns nothing.
template <typename E>
struct Bulk {
    using P = uintptr_t;

    P* data_slot = nullptr;   // address of the array's data pointer
    int* count = nullptr;
    int depth = 0;
    int removed = 0;          // removals seen in this region
    int holes = 0;
    int indexed = 0;          // elements [0, indexed) are in the table
    bool active = false;      // the table is built: removals clear slots
    bool failed = false;
    bool found = false;       // the last batched removal had an element to remove
    std::vector<P> keys;
    std::vector<int> index;
    size_t mask = 0, used = 0;
    // of the region under way, from Begin on
    unsigned long long batched = 0, direct = 0, fallbacks = 0, checked = 0, mismatches = 0, reused = 0;
    // check mode: the array as the engine's own code would have left it
    bool check = false;
    std::vector<P> shadow;
    int shadowed = 0;         // array elements already mirrored

    P element(int i) const { return *data_slot + (P)i * E::kStride; }
    P key(int i) const { return *(const P*)element(i); }
    static size_t Hash(P p) { return (size_t)((p >> 4) * 0x9E3779B97F4A7C15ull >> 20); }
    size_t Find(P p) const {
        size_t i = Hash(p) & mask;
        while (keys[i] && keys[i] != p) i = (i + 1) & mask;
        return i;
    }
    bool Insert(P p, int at) {
        if ((used + 1) * 2 > keys.size()) {
            std::vector<P> k(keys.size() * 2, 0);
            std::vector<int> v(keys.size() * 2);
            k.swap(keys), v.swap(index);
            mask = keys.size() - 1;
            for (size_t i = 0; i < k.size(); ++i)
                if (k[i]) { size_t j = Find(k[i]); keys[j] = k[i]; index[j] = v[i]; }
        }
        size_t i = Find(p);
        if (keys[i]) {
            if (index[i] >= 0) return false;   // in the array twice
            ++reused;                          // freed and handed out again
        } else { keys[i] = p; ++used; }
        index[i] = at;
        return true;
    }
    bool IndexTail() try {
        const int n = *count;
        for (; indexed < n; ++indexed)
            if (!key(indexed) || !Insert(key(indexed), indexed)) return false;
        return true;
    } catch (const std::exception&) {   // no memory for the table: the engine's own way
        return false;
    }
    bool Build() try {
        size_t size = 1024;
        while (size < (size_t)*count * 2 + 1024) size *= 2;
        keys.assign(size, 0);
        index.resize(size);
        mask = size - 1, used = 0, indexed = 0;
        return IndexTail();
    } catch (const std::exception&) {
        return false;
    }
    void Close() {
        if (!holes) return;
        const int n = *count;
        int to = 0;
        for (int i = 0; i < n; ++i) {
            if (!key(i)) continue;
            if (to != i) E::Move(element(to), element(i));
            ++to;
        }
        if (n - to != holes) ++fallbacks;
        *count = to;
        holes = 0;
    }
    void Mirror() {   // appended since
        const int n = *count;
        for (; shadowed < n; ++shadowed) shadow.push_back(key(shadowed));
    }
    void Begin(P* slot, int* n, bool verify) {
        if (depth++) return;
        data_slot = slot, count = n;
        removed = holes = 0;
        batched = direct = fallbacks = checked = mismatches = reused = 0;
        active = failed = false;
        check = verify;
        if (check) { shadow.clear(); shadowed = 0; Mirror(); }
    }
    // true: the element's slot is cleared, the engine must not search for it (or it is not in the array at all)
    bool Remove(P p) {
        ++removed;
        if (check) {
            Mirror();
            size_t to = 0;   // the engine's loop: the first match goes, and every equal one after it
            for (size_t i = 0; i < shadow.size(); ++i) if (shadow[i] != p) shadow[to++] = shadow[i];
            shadow.resize(to);
        }
        if (failed || removed <= E::kDirect) { ++direct; return false; }
        if (!active) {
            if (!Build()) { failed = true; ++fallbacks; ++direct; return false; }
            active = true;
        }
        found = false;
        size_t i = Find(p);
        if (!keys[i] || index[i] < 0) {
            if (!IndexTail()) { Fail(); ++direct; return false; }
            i = Find(p);
            if (!keys[i] || index[i] < 0) { ++batched; return true; }   // not in the array: the engine would find nothing
        }
        if (key(index[i]) != p) { Fail(); ++direct; return false; }
        E::Clear(element(index[i]));
        index[i] = -1;
        found = true;
        ++holes, ++batched;
        return true;
    }
    void AfterDirect() { if (check) shadowed = *count; }
    void Fail() {
        if (failed) return;
        if (check) Mirror();
        ++fallbacks; failed = true; active = false;
        Close();
        if (check) shadowed = *count;
    }
    void End() {
        if (--depth) return;
        if (check) Mirror();
        if (active) Close();
        active = false;
        if (keys.capacity() > (1u << 22)) { keys = {}; index = {}; }
        if (check) {
            ++checked;
            bool same = (int)shadow.size() == *count;
            for (int i = 0; same && i < *count; ++i) same = shadow[i] == key(i);
            mismatches += !same;
            shadow = {};
        }
    }
};
using BulkArray = Bulk<PointerElement>;

}  // namespace perf
