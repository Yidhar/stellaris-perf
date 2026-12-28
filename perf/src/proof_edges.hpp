#pragma once

#include "stellaris_sdk.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

// One read-only snapshot, built before dispatch and retired after the join.
// The caller must not publish a failed/partial build, or reuse it next time.
namespace perf::proof_edges {
static_assert(sdk::ent::CGalacticObject::bypasses + sdk::rt::BypassIds_count == sdk::rt::Proof_sysBypassCount);
using Id = uint32_t;
using P = void*;

struct Node {
    P system;
    Id id, head;
    bool bypass;
};
struct Edge {
    uint16_t from;
    Id ordinal, next;
};
struct Link { P source, target; };
enum Reason : Id {
    Good, SystemTable, CountryTable, PortTable, WrongSystem, BadLaneRow, BadLaneTo,
    TooManyLanes, BadPortRow, WrongPort, BadPortSystem, BadNullPort,
    BadBlockerRow, BadBlockerCountry, BadRelationTable, ReadFault,
    ConnectState, BadLocalPort, BadConnections, BadRemotePort, TooManyLinks
};

struct Index {
    static constexpr Id limit = 4096, capacity = 65536;
    Node nodes[limit];
    Edge edges[2 * capacity]; // up to 65535 lanes + 65536 links; zero ends a chain
    Link links[capacity];     // ordinal >= capacity refers to links[ordinal-capacity]
    Id n, used, blockers, minRelations, ports, portLimit, linkCount;
    Reason reason, connectReason;
    // Maximum table extent needed by ANY non-self forward candidate.
    // A disconnected new port does not make an otherwise complete table unsafe.
    Id activeLimit;

    int slot(const void* p) const noexcept {
        if (!p || reason != Good) return -1;
        const Id id = get<Id>(p, sdk::rt::CGalacticObject_id);
        const Id k = key(id);
        if (k >= n || nodes[k].system != p || nodes[k].id != id) return -1;
        return int(k);
    }

    bool build(uintptr_t image) noexcept {
        n = used = blockers = ports = portLimit = linkCount = 0;
        connectReason = ConnectState;
        activeLimit = 0;
        minRelations = ~Id(0);
#if defined(_MSC_VER) && defined(_WIN32)
        __try {
            reason = load(reinterpret_cast<const void*>(image));
        } __except (1) {
            reason = ReadFault;
        }
#else
        reason = load(reinterpret_cast<const void*>(image));
#endif
        return reason == Good;
    }

    // Optional, immediately after build and before publishing the snapshot.
    // A failed expansion leaves the lane-only view and its bypass flags intact.
    bool connect(uintptr_t image) noexcept {
        if (reason != Good || !n || connectReason != ConnectState) return false;
#if defined(_MSC_VER) && defined(_WIN32)
        __try {
            connectReason = expand(reinterpret_cast<const void*>(image));
        } __except (1) {
            connectReason = ReadFault;
        }
#else
        connectReason = expand(reinterpret_cast<const void*>(image));
#endif
        return connectReason == Good;
    }

private:
    template<class T> static T get(const void* p, ptrdiff_t offset) noexcept {
        T result;
        std::memcpy(&result, static_cast<const uint8_t*>(p) + offset, sizeof result);
        return result;
    }
    static Id key(Id id) noexcept { return id & Id(sdk::rt::TPdxRef_index_mask); }
    struct Table {
        P data;
        Id size;
        bool read(P db, Id bound) noexcept {
            if (!db) return false;
            size = get<Id>(db, sdk::rt::FleetSource_maxSystem) + 1;
            data = get<P>(db, sdk::rt::TPdxRefDatabase_slots);
            return size <= bound && size <= get<Id>(db, sdk::rt::TPdxRefDatabase_capacity) &&
                   (data || !size);
        }
        P at(Id i) const noexcept {
            return get<P>(data, i * sdk::rt::TPdxRefDatabase_slot_size +
                                  sdk::rt::TPdxRefDatabase_slot_object);
        }
        P port(Id ref) const noexcept {
            const Id i = key(ref);
            if (i >= size) return nullptr;
            P p = at(i);
            return p && get<Id>(p, sdk::rt::CBypass_id) == ref ? p : nullptr;
        }
    };

    Reason expand(const void* image) noexcept {
        Table bp;
        if (!bp.read(get<P>(image, sdk::glob::TPdxRef_CBypass_pDatabase), capacity))
            return PortTable;
        Id pending[limit], total = 0, entries = 0;
        for (Id k = 0; k < n; ++k) pending[k] = nodes[k].head;
        // Reproduce the native candidate universe, never its TLS ordinals:
        // each source system, each local endpoint, every directed connection.
        // Include duplicates and inactive sources. No reverse links are implied.
        for (Id u = 0; u < n; ++u) {
            const Node& src = nodes[u];
            if (!src.system) continue;
            const Id m = get<Id>(src.system, sdk::rt::Proof_sysBypassCount);
            if (!m) continue;
            P local = get<P>(src.system, (sdk::ent::CGalacticObject::bypasses+sdk::rt::BypassIds_data));
            if (!local || m > capacity - entries) return BadPortRow;
            entries += m;
            for (Id j = 0; j < m; ++j) {
                P source = bp.port(get<Id>(local, j * sizeof(Id)));
                if (!source || get<Id>(source, sdk::rt::BypassOnce_system) != src.id)
                    return BadLocalPort;
                constexpr auto row = sdk::ent::CBypass::active_connections;
                const Id count = get<Id>(source, row + sdk::rt::BypassIds_count);
                if (count > capacity - total) return TooManyLinks;
                P active = get<P>(source, row + sdk::rt::BypassIds_data);
                if (count && !active) return BadConnections;
                for (Id i = 0; i < count; ++i) {
                    P target = bp.port(get<Id>(active, i * sizeof(Id)));
                    if (!target) return BadRemotePort;
                    const Id id = get<Id>(target, sdk::rt::BypassOnce_system);
                    const Id v = key(id);
                    if (v >= n || !nodes[v].system || nodes[v].id != id) return BadPortSystem;
                    const Id e = used + total + 1;
                    if (u!=v) {
                        Id a=key(get<Id>(source,sdk::rt::CBypass_id));
                        Id b=key(get<Id>(target,sdk::rt::CBypass_id));
                        if (activeLimit<=a) activeLimit=a+1;
                        if (activeLimit<=b) activeLimit=b+1;
                    }
                    links[total] = {source, target};
                    edges[e] = {uint16_t(u), capacity + total, pending[v]};
                    pending[v] = e;
                    ++total;
                }
            }
        }
        // Commit only after all rows, generations and capacity checks pass.
        for (Id k = 0; k < n; ++k) {
            nodes[k].head = pending[k];
            nodes[k].bypass = false;
        }
        used += total;
        linkCount = total;
        return Good;
    }

    // All bypass destinations, including the fallback null-object destination,
    // come from this field. Do not use the local outgoing list as an inverse.
    // Native search discards negative or out-of-range signed low words first.
    bool mark(P port) noexcept {
        if (!port) return false;
        const Id id = get<Id>(port, sdk::rt::BypassOnce_system);
        const Id k = uint16_t(id);
        if (k >= n) return true;
        if (!nodes[k].system || nodes[k].id != id) return false;
        nodes[k].bypass = true;
        return true;
    }

    Reason load(const void* image) noexcept {
        Table sys, countries, bp;
        if (!sys.read(get<P>(image, sdk::glob::TPdxRef_CGalacticObject_pDatabase), limit) ||
            !sys.size) return SystemTable;
        if (!countries.read(get<P>(image, sdk::db::CCountry), Id(sdk::rt::TPdxRef_index_mask)) ||
            !countries.size) return CountryTable;
        if (!bp.read(get<P>(image, sdk::glob::TPdxRef_CBypass_pDatabase), capacity)) return PortTable;
        n = sys.size;
        for (Id k = 0; k < n; ++k) {
            P p = sys.at(k);
            const Id id = p ? get<Id>(p, sdk::rt::CGalacticObject_id) : ~Id(0);
            if (p && key(id) != k) return WrongSystem;
            nodes[k] = {p, id, 0, false};
        }
        for (Id k = 0; k < n; ++k) {
            P p = nodes[k].system;
            if (!p) continue; // holes in the database are valid
            const Id count = get<Id>(p, sdk::rt::Proof_laneCount);
            P row = get<P>(p, sdk::rt::Proof_laneData);
            if (count >= capacity || (count && !row)) return BadLaneRow;
            if (count >= capacity - used) return TooManyLanes;
            for (Id i = 0; i < count; ++i) {
                const Id id = get<Id>(row, i * sdk::rt::Proof_laneStride + sdk::rt::Proof_laneTo);
                const Id to = key(id);
                if (to >= n || !nodes[to].system || nodes[to].id != id) return BadLaneTo;
                Node& dst = nodes[to];
                edges[++used] = {uint16_t(k), i, dst.head};
                dst.head = used;
            }
            const Id local = get<Id>(p, sdk::rt::Proof_sysBypassCount);
            if (local > capacity) return BadPortRow;
            nodes[k].bypass = local != 0;

            // Each controller's relation table must cover the fleet owner's
            // slot. Do not follow the null-country or slow diplomacy branch.
            const Id m = get<Id>(p, sdk::rt::Proof_blockerCount);
            if (!m) continue;
            P list = get<P>(p, sdk::rt::Proof_blockerData);
            if (m > capacity - blockers || !list) return BadBlockerRow;
            for (Id j = 0; j < m; ++j) {
                const Id id = get<Id>(list, j * sizeof(Id));
                const Id slotID = key(id);
                if (slotID >= countries.size) return BadBlockerCountry;
                P c = countries.at(slotID);
                if (!c || get<Id>(c, sdk::rt::CCountry_id) != id) return BadBlockerCountry;
                const Id length = get<Id>(c, sdk::rt::FleetSource_relationCount);
                if (length > Id(sdk::rt::TPdxRef_index_mask) ||
                    (length && !get<P>(c, sdk::rt::FleetSource_relationData))) return BadRelationTable;
                if (length < minRelations) minRelations = length;
                ++blockers;
            }
        }
        if (!mark(get<P>(image, sdk::rt::Proof_nullBypass))) return BadNullPort;
        for (Id k = 0; k < bp.size; ++k) {
            P p = bp.at(k);
            if (!p) continue;
            if (key(get<Id>(p, sdk::rt::CBypass_id)) != k) return WrongPort;
            if (!mark(p)) return BadPortSystem;
            ++ports;
            portLimit = k + 1;
        }
        return Good;
    }
};
} // namespace perf::proof_edges
