#pragma once
#include "name_width.hpp"
#include <atomic>
#include <map>
#include <mutex>
namespace perf::name_ids::wide {
enum class Operation { Has, Get, Set, Clear, Insert, Copy };
constexpr const char* label(Operation op) noexcept {
    constexpr const char* names[]{"Has","Get","Set","Clear","Insert","Copy"};
    return names[unsigned(op)];
}
// The detector never derives eligibility from the value of a key or its
// resolved spelling. The SDK checks the actual producer and return PC.
constexpr bool permitted(Operation op, uintptr_t pc, bool dual) noexcept {
    if (op == Operation::Set) {
        constexpr uintptr_t legacy[]{
            sdk::site::NameNarrow_Set00,sdk::site::NameNarrow_Set01,sdk::site::NameNarrow_Set02,sdk::site::NameNarrow_Set03,sdk::site::NameNarrow_Set04,
            sdk::site::NameNarrow_Set05,sdk::site::NameNarrow_Set06,sdk::site::NameNarrow_Set07,sdk::site::NameNarrow_Set08,sdk::site::NameNarrow_Set09,
            sdk::site::NameNarrow_Set10,sdk::site::NameNarrow_Set11,sdk::site::NameNarrow_Set12,sdk::site::NameNarrow_Set13,sdk::site::NameNarrow_Set14,
            sdk::site::NameNarrow_Set15,sdk::site::NameNarrow_Set16,sdk::site::NameNarrow_Set17,sdk::site::NameNarrow_Set18,sdk::site::NameNarrow_Set19
        };
        for(auto p:legacy)if(p==pc)return true;
    }
    if (op == Operation::Insert) return pc==sdk::site::NameNarrow_Local;
    if (dual && (op==Operation::Has || op==Operation::Get)) {
        for(const auto& m:name_width::mixed)
            if(pc==(op==Operation::Has?m.has:m.get))return true;
    }
    return false;
}

struct Narrow {
    struct Counts { uint64_t events{},unrecognized{}; };
    std::mutex mutex;
    std::map<std::pair<uintptr_t,Operation>, Counts> sites;
    std::atomic<uint64_t> total{},unknown{};
    void check(Operation op, uintptr_t pc, uint32_t key, bool dual=false) noexcept {
        if(key>=UINT16_MAX)return;
        const bool good=permitted(op,pc,dual);
        ++total;
        if(!good)++unknown;
        try {
            bool first=false;
            {
                std::lock_guard lock(mutex);
                auto& rec=sites[{pc,op}];
                ++rec.events;
                first=!good && ++rec.unrecognized==1;
            }
            if(first)Log("variable_names: UNEXPECTED narrow %s return=+%llX key=%u",label(op),pc,key);
        }catch(...){
            if(good)++unknown; // a missing counter cannot count as a successful check
        }
    }
    void report() {
        std::lock_guard lock(mutex);
        for(const auto& [key,rec]:sites)if(!rec.unrecognized)
            Log("variable_names: narrow %s return=+%llX count=%llu",label(key.second),key.first,rec.events);
    }
};
} // namespace perf::name_ids::wide
