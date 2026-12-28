#pragma once
#include "name_id_map_io.hpp"
#include <memory>
#include <shared_mutex>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <atomic>

// Stable CString headers: the engine may borrow them for sorting or text.
// The registry owns the bytes. Neither the headers nor the spellings move.
namespace perf::name_ids::wide {
using namespace map32;
inline constexpr Id invalid = UINT16_MAX;
struct Symbol {
    alignas(8) Byte header[sdk::rt::CString_size]{};
    std::string owned;
    explicit Symbol(std::string_view text) : owned(text) {
        store(header, sdk::rt::NameId_length, text.size());
        if (text.size() < sdk::rt::NameId_small) {
            store(header,sdk::rt::NameId_capacity,size_t(sdk::rt::NameId_small-1));
            std::memcpy(header+sdk::rt::CString_text,text.data(),text.size());
        } else {
            store(header,sdk::rt::NameId_capacity,text.size());
            store(header,sdk::rt::CString_text,owned.c_str());
        }
    }
    Symbol(const Symbol&) = delete;
};
using Page = const void**;
struct Registry {
    std::shared_mutex access;
    std::unordered_map<std::string_view,Id> names;
    std::vector<std::unique_ptr<Symbol>> storage;
    std::unique_ptr<const void*[]> blocks[65536];
    std::atomic<Id> alias[65536]{};
    std::atomic<uint32_t> exhausted{};
    // IDs > UINT16_MAX. The high word selects a page. Pages remain alive
    // for the process. A new ID is published only after its slot is ready.
    Page pages[65536]{};
    std::atomic<Id> next{0x10000};
    Id lookup(std::string_view s,bool create) noexcept {
        if(s.empty() || (create && s.find_first_not_of(' ')==s.npos))return invalid;
        try {
            {
                std::shared_lock lock(access);
                auto it=names.find(s);
                if(it!=names.end())return it->second;
            }
            if(!create)return invalid;
            std::unique_lock lock(access);
            if(auto it=names.find(s);it!=names.end())return it->second;
            const auto id=next.load(std::memory_order_relaxed);
            if(id==UINT32_MAX){++exhausted;return invalid;}
            const auto high=id>>16;
            if(!pages[high]){
                blocks[high]=std::make_unique<const void*[]>(65536);
                pages[high]=blocks[high].get();
            }
            storage.push_back(std::make_unique<Symbol>(s));
            const auto& sym=*storage.back();
            try { names.emplace(sym.owned,id); }
            catch(...){storage.pop_back();throw;}
            pages[high][id&UINT16_MAX]=sym.header;
            next.store(id+1,std::memory_order_release);
            return id;
        }catch(...){++exhausted;return invalid;}
    }
    const void* spelling(Id id) const noexcept {
        if(id<=invalid || id>=next.load(std::memory_order_acquire))return nullptr;
        return pages[id>>16][id&UINT16_MAX];
    }
    std::string_view text(Id id)const noexcept {return IO::text(spelling(id));}
    template<class Decode> Id normalize(Id id,bool create,Decode decode) noexcept {
        if(id>invalid)return spelling(id)?id:invalid;
        if(id==invalid)return invalid;
        Id previous=alias[id].load(std::memory_order_acquire);
        if(previous)return previous;
        Id result=lookup(decode(id),create);
        // Misses are not permanent. A later assignment can make the key live.
        if(result!=invalid)alias[id].store(result,std::memory_order_release);
        return result;
    }
};
} // namespace perf::name_ids::wide
