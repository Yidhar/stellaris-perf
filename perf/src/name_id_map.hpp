#pragma once
#include "stellaris_sdk.hpp"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>

// Non-owning view. Only normalized private IDs reach this layer. The enclosing
// object and its storage remain engine-owned (including after the final write).
// The caller serializes mutations and keeps borrowed name views stable.
namespace perf::name_ids::map32 {
using Id = uint32_t;
using Value = int64_t;
using Byte = unsigned char;

struct Memory {
    void* (*allocate)(size_t);
    void (*release)(void*);
    void* empty;  // shared empty sentinel; never allocate, free or write it
};

inline bool valid(Id id) { return id >= 0x10000u && id != UINT32_MAX; }

// Hash all four bytes. Never reuse the caller's two-byte FNV result.
inline uint32_t hash(Id id) {
    uint32_t h = 2166136261u;
    for (unsigned n = 0; n < 32; n += 8)
        h = (h ^ uint8_t(id >> n)) * 16777619u;
    return h;
}

template<class T> inline T load(const void* p, size_t offset) {
    T v;
    std::memcpy(&v, static_cast<const Byte*>(p) + offset, sizeof v);
    return v;
}
template<class T> inline void store(void* p, size_t offset, T v) {
    std::memcpy(static_cast<Byte*>(p) + offset, &v, sizeof v);
}

inline void* map_of(void* variables) {
    return variables ? static_cast<Byte*>(variables) + sdk::rt::VMap_map : nullptr;
}

class Table {
    static constexpr size_t stride = sdk::rt::VMap_stride;
    static constexpr auto end = uint8_t(255);
    static constexpr uint32_t maxCapacity = 1u << sdk::rt::VMap_maxPower;
    static_assert(sdk::rt::VMap_hash + sizeof(uint32_t) <= sdk::rt::VMap_dist);
    static_assert(sdk::rt::VMap_dist + sizeof(uint8_t) <= sdk::rt::VMap_key);
    static_assert(sdk::rt::VMap_key + sizeof(Id) <= sdk::rt::VMap_value);
    static_assert(sdk::rt::VMap_value + sizeof(Value) == stride);
    static_assert(sdk::rt::VMap_maxPower < 31 && sizeof(size_t) == 8);

    struct Row {
        uint32_t h;
        Id id;
        Value value;
    };
    struct Release {
        Memory memory;
        void* p;
        ~Release() { memory.release(p); }
    };

    // Capacity is a power of two. Probes do NOT wrap: extra slots precede
    // a permanent end marker. Distances are one-based, zero means unused.
    struct State {
        Byte* p;
        uint32_t count, mask;
        uint8_t limit;
        uint32_t slots() const { return mask + 1 + limit; }
        Byte* at(uint32_t i) const { return p + size_t(i) * stride; }
        uint8_t dist(uint32_t i) const { return at(i)[sdk::rt::VMap_dist]; }
        Id key(uint32_t i) const { return load<Id>(at(i), sdk::rt::VMap_key); }
        Value value(uint32_t i) const { return load<Value>(at(i), sdk::rt::VMap_value); }
        Row row(uint32_t i) const {
            return {load<uint32_t>(at(i), sdk::rt::VMap_hash), key(i), value(i)};
        }
        void put(uint32_t i, Row r, uint8_t d) {
            auto* b = at(i);
            store(b, sdk::rt::VMap_hash, r.h);
            store(b, sdk::rt::VMap_key, r.id);
            store(b, sdk::rt::VMap_value, r.value);
            b[sdk::rt::VMap_dist] = d;
        }
        uint32_t index(Id id) const {
            const auto start = hash(id) & mask;
            for (uint32_t d = 1; d <= limit; ++d) {
                const auto i = start + d - 1;
                if (dist(i) < d) break;
                if (key(i) == id) return i;
            }
            return slots();
        }
        // Simulate all displacements first. If the probe bound is hit, no
        // bucket in the live map has moved; growth can still fail safely.
        bool room(uint32_t h) const {
            uint32_t d = 1;
            for (uint32_t i = h & mask; d <= limit && i < slots(); ++i) {
                const auto old = dist(i);
                if (!old) return true;
                if (old == end) return false;
                d = (old < d ? old : d) + 1;
            }
            return false;
        }
        void insert(Row pending) {
            uint8_t d = 1;
            for (uint32_t i = pending.h & mask; ; ++i, ++d) {
                const auto old = dist(i);
                if (!old) {
                    put(i, pending, d);
                    ++count;
                    return;
                }
                if (old < d) {
                    const Row displaced = row(i);
                    put(i, pending, d);
                    pending = displaced;
                    d = old;
                }
            }
        }
        bool upsert(Row r) {
            const auto pos = index(r.id);
            if (pos < slots()) {
                store(at(pos), sdk::rt::VMap_value, r.value);
                return true;
            }
            if (!room(r.h)) return false;
            insert(r);
            return true;
        }
        void erase(uint32_t i) {
            while (dist(i + 1) != end && dist(i + 1) > 1) {
                put(i, row(i + 1), uint8_t(dist(i + 1) - 1));
                ++i;
            }
            at(i)[sdk::rt::VMap_dist] = 0;
            --count;
        }
        bool audit() const {
            uint32_t seen = 0;
            for (uint32_t i = 0; i < slots(); ++i) {
                if (!dist(i)) continue;
                const Row r = row(i);
                if (!valid(r.id) || hash(r.id) != r.h || dist(i) > limit ||
                    (r.h & mask) + dist(i) - 1 != i || index(r.id) != i)
                    return false;
                ++seen;
            }
            return seen == count;
        }
        bool import(const State& source) {
            for (uint32_t i = 0; i < source.slots(); ++i)
                if (source.dist(i) && !upsert(source.row(i))) return false;
            return true;
        }
    };

    void* map;
    Memory memory;

    State state() const {
        if (!map) return {};
        return {data(), size(), load<uint32_t>(map, sdk::rt::VMap_mask),
                load<uint8_t>(map, sdk::rt::VMap_limit)};
    }
    bool sane(const State& s) const {
        if (!s.p || !memory.empty || !memory.allocate || !memory.release) return false;
        if (s.p == memory.empty) return !s.mask && !s.count && !s.limit;
        return s.mask && s.mask < maxCapacity && std::has_single_bit(s.mask + 1) &&
               s.limit == std::bit_width(s.mask) + sdk::rt::VMap_extra &&
               s.count <= s.mask && s.dist(s.slots()) == end;
    }
    bool fits(uint32_t mask, uint32_t count) const {
        const auto loadFactor = load<float>(map, sdk::rt::VMap_load);
        return mask && count <= mask && float(count) / float(mask) <= loadFactor;
    }
    void publish(const State& s) {
        auto* old = data();
        store(map, sdk::rt::VMap_data, s.p);
        store(map, sdk::rt::VMap_mask, s.mask);
        store(map, sdk::rt::VMap_limit, s.limit);
        store(map, sdk::rt::VMap_count, s.count);
        if (old != memory.empty) memory.release(old);
    }
    // transaction = original (optional) + source (optional) + new key
    // (optional). Allocation failure and probe overflow leave both inputs
    // intact. No container/header pointer survives a publication.
    bool rebuild(const State& current, bool preserve, const State* source, const Row* add) {
        const float factor = load<float>(map, sdk::rt::VMap_load);
        if (!(factor > 0 && factor <= 1)) return false;
        const uint32_t n = (preserve ? current.count : 0) +
                           (source ? source->count : 0) + (add != nullptr);
        if (!n) {
            publish({static_cast<Byte*>(memory.empty), 0, 0, 0});
            return true;
        }
        uint32_t cap = preserve ? current.mask + 1 : 1;
        for (; cap <= maxCapacity; cap *= 2) {
            if (!fits(cap - 1, n)) continue;
            State tmp{nullptr, 0, cap - 1,
                      uint8_t(std::bit_width(cap - 1) + sdk::rt::VMap_extra)};
            const size_t bytes = size_t(tmp.slots() + 1) * stride;
            tmp.p = static_cast<Byte*>(memory.allocate(bytes));
            if (!tmp.p) return false;
            std::memset(tmp.p, 0, bytes);
            tmp.at(tmp.slots())[sdk::rt::VMap_dist] = end;
            if ((!preserve || tmp.import(current)) && (!source || tmp.import(*source)) &&
                (!add || tmp.upsert(*add))) {
                publish(tmp);
                return true;
            }
            memory.release(tmp.p);
        }
        return false;
    }
    bool copy(const Table& src, bool merge) {
        auto a = state(), b = src.state();
        if (!sane(a) || !src.sane(b)) return false;
        if (map == src.map) return true;
        if (a.p == b.p && a.p != memory.empty) return false;
        if (!b.audit() || (merge && !a.audit())) return false;
        if (merge && !b.count) return true;
        return rebuild(a, merge, &b, nullptr);
    }

public:
    Table(void* address, Memory mem) : map(address), memory(mem) {}
    Byte* data() const { return map ? load<Byte*>(map, sdk::rt::VMap_data) : nullptr; }
    uint32_t size() const { return map ? load<uint32_t>(map, sdk::rt::VMap_count) : 0; }
    // Before Copy: a truncated source would be rejected by audit() before
    // its narrow key could be diagnosed. Inspect bounded occupied slots only.
    template<class Fn> void inspectKeys(Fn visitKey) const {
        auto s=state();
        if (!sane(s) || !s.count) return;
        for (uint32_t i=0;i<s.slots();++i) if (s.dist(i)) visitKey(s.key(i));
    }
    bool audit() const {
        auto s = state();
        return sane(s) && s.audit();
    }
    bool find(Id id, Value& value) const {
        value = 0;
        if (!valid(id)) return false;
        auto s = state();
        if (!sane(s) || !s.count) return false;
        const auto pos = s.index(id);
        if (pos >= s.slots()) return false;
        value = s.value(pos);
        return true;
    }
    bool set(Id id, Value value) {
        if (!valid(id)) return false;
        auto s = state();
        if (!sane(s)) return false;
        const auto pos = s.index(id);
        if (pos < s.slots()) {
            store(s.at(pos), sdk::rt::VMap_value, value);
            return true;
        }
        const Row r{hash(id), id, value};
        if (!fits(s.mask, s.count + 1) || !s.room(r.h))
            return s.audit() && rebuild(s, true, nullptr, &r);
        s.insert(r);
        store(map, sdk::rt::VMap_count, s.count);
        return true;
    }
    bool clear(Id id) {
        if (!valid(id)) return false;
        auto s = state();
        if (!sane(s)) return false;
        const auto pos = s.index(id);
        if (pos < s.slots()) {
            s.erase(pos);
            store(map, sdk::rt::VMap_count, s.count);
        }
        return true;
    }
    bool copy_from(const Table& source) { return copy(source, false); }
    bool merge_from(const Table& source) { return copy(source, true); }

    template<class Predicate> bool erase_if(Predicate remove) {
        auto s = state();
        if (!sane(s) || !s.audit()) return false;
        if (!s.count) return true;
        auto* selected = static_cast<Id*>(memory.allocate(size_t(s.count) * sizeof(Id)));
        if (!selected) return false;
        Release cleanup{memory, selected};
        // No mutation until all callbacks succeeded. Keep keys, not bucket
        // addresses: backward shifts can invalidate every following pointer.
        uint32_t n = 0;
        for (uint32_t i = 0; i < s.slots(); ++i)
            if (s.dist(i) && remove(s.key(i), s.value(i))) selected[n++] = s.key(i);
        for (uint32_t i = 0; i < n; ++i) s.erase(s.index(selected[i]));
        store(map, sdk::rt::VMap_count, s.count);
        return true;
    }
    template<class Visitor> bool visit(Visitor fn) const {
        auto s = state();
        if (!sane(s) || !s.audit()) return false;
        for (uint32_t i = 0; i < s.slots(); ++i)
            if (s.dist(i)) fn(s.key(i), s.value(i));
        return true;
    }

    // Names are immutable throughout sorting and emission. Empty names mean
    // resolution failed. Preflight *all* names before the first writer call.
    struct Name { std::string_view name; const void* spelling; };
    template<class Resolve, class Emit> bool ordered(Resolve resolve, Emit emit) const {
        struct Record { Name entry; Id id; Value value; };
        auto s = state();
        if (!sane(s) || !s.audit()) return false;
        if (!s.count) return true;
        auto* list = static_cast<Record*>(memory.allocate(sizeof(Record) * s.count));
        if (!list) {
            // Allocation-free fallback. Validate everything BEFORE starting a
            // stream that cannot be rewound. Distinct private IDs have unique names.
            for (uint32_t i=0; i<s.slots(); ++i)
                if (s.dist(i) && resolve(s.key(i)).name.empty()) return false;
            std::string_view last;
            for (uint32_t step=0; step<s.count; ++step) {
                uint32_t best=s.slots();
                Name chosen{};
                for(uint32_t i=0;i<s.slots();++i)if(s.dist(i)){
                    const Name q=resolve(s.key(i));
                    if(q.name>last && (best==s.slots()||q.name<chosen.name)) {
                        best=i;chosen=q;
                    }
                }
                if(best==s.slots())return false;
                emit(s.key(best),s.value(best),chosen.spelling);
                last=chosen.name;
            }
            return true;
        }
        Release cleanup{memory, list};
        uint32_t n = 0;
        for (uint32_t i = 0; i < s.slots(); ++i) {
            if (!s.dist(i)) continue;
            const Name entry = resolve(s.key(i));
            if (entry.name.empty() || entry.name.find('\0') != std::string_view::npos) return false;
            list[n++] = {entry, s.key(i), s.value(i)};
        }
        std::sort(list, list+n, [](const Record& a, const Record& b) { return a.entry.name < b.entry.name; });
        for (uint32_t i = 1; i < n; ++i)
            if (list[i-1].entry.name == list[i].entry.name) return false;
        for (uint32_t i = 0; i < n; ++i) emit(list[i].id, list[i].value, list[i].entry.spelling);
        return true;
    }
    template<class Resolve, class Emit> bool write(Resolve resolve, Emit emit) const {
        return ordered([&](Id id) { return Name{resolve(id), nullptr}; },
                       [&](Id id, Value value, const void*) { emit(id, value); });
    }
};
} // namespace perf::name_ids::map32
