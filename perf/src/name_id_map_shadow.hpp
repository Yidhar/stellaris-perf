#pragma once
#include "name_id_map.hpp"
#include <map>
#include <string>

// Optional mode 2 oracle for ONE initialized map. No address-keyed cache:
// callers own its lifecycle, including object reuse, move and destruction.
// Callers mirror the named intent (not the result of Table::find/visit).
namespace perf::name_ids::map32 {
class Shadow {
    using Contents = std::map<std::string, Value, std::less<>>;
    Contents contents;
    bool ready = true;

    template<class Fn> bool record(Fn f) noexcept {
        if (!ready) return false;
        try {
            f();
            return true;
        } catch (...) {
            // Never report a comparison as successful if the oracle could
            // not track writes. No fallback to deriving expected values from
            // the implementation being checked.
            ready = false;
            return false;
        }
    }

public:
    enum class Result { match, presence, value, layout, name, unavailable };

    bool available() const { return ready; }
    bool set(std::string_view name, Value v) noexcept {
        return record([&] { contents.insert_or_assign(std::string(name), v); });
    }
    bool clear(std::string_view name) noexcept {
        return record([&] {
            auto it = contents.find(name);
            if (it != contents.end()) contents.erase(it);
        });
    }
    bool erase_matching(std::string_view needle) noexcept {
        return record([&] {
            std::erase_if(contents, [&](const auto& kv) { return kv.first.find(needle) != std::string::npos; });
        });
    }
    bool copy_from(const Shadow& other) noexcept {
        if (!other.ready) return ready = false;
        return record([&] { if (this != &other) contents = other.contents; });
    }
    bool merge_from(const Shadow& other) noexcept {
        if (!other.ready) return ready = false;
        return record([&] {
            if (this != &other)
                for (const auto& [name,v] : other.contents) contents.insert_or_assign(name, v);
        });
    }

    // Both Has and Get can use Table::find to obtain presence and value.
    // The requested name comes from the caller, never the returned bucket.
    Result compare(std::string_view name, bool found, Value value) const {
        if (!ready) return Result::unavailable;
        auto it = contents.find(name);
        if ((it != contents.end()) != found) return Result::presence;
        return (found ? it->second : Value{}) == value ? Result::match : Result::value;
    }

    // Consume a temporary copy one spelling at a time. Size + per-key
    // membership alone miss a duplicate name paired with an omitted name.
    template<class Resolve> Result verify(const Table& source, Resolve resolve) const noexcept {
        if (!ready) return Result::unavailable;
        if (source.size() != contents.size()) return Result::presence;
        try {
            auto pending = contents;
            Result result = Result::match;
            const bool ok = source.visit([&](Id id, Value value) {
                if (result != Result::match) return;
                const std::string_view name = resolve(id);
                const auto it = pending.find(name);
                if (name.empty() || it == pending.end()) result = Result::name;
                else if (it->second != value) result = Result::value;
                else pending.erase(it);
            });
            if (!ok) return Result::layout;
            if (result == Result::match && !pending.empty()) return Result::presence;
            return result;
        } catch (...) { return Result::unavailable; }
    }
};
} // namespace perf::name_ids::map32
