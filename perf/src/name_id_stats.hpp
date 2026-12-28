#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace perf::name_ids {
constexpr uint32_t limit = UINT16_MAX;

struct Watermarks {
    unsigned sent = 0;
    template<class Emit> void observe(uint32_t used, Emit emit) {
        constexpr unsigned levels[] = {80, 95, 100};
        if (used > limit) return;
        while (sent < 3 && used * 100 >= levels[sent] * limit) emit(levels[sent++]);
    }
};

// Only for the one full-table diagnostic. Group trailing decimal runs,
// including leading zeros, not the names used by the game.
struct Families {
    std::unordered_map<std::string, unsigned> counts;
    void add(std::string_view s) {
        if (s.empty() || s.back() < '0' || s.back() > '9') return;
        do { s.remove_suffix(1); } while (!s.empty() && s.back() >= '0' && s.back() <= '9');
        ++counts[std::string(s)];
    }
    std::string top() const {
        std::vector<std::pair<unsigned, std::string_view>> v;
        for (const auto& [prefix, n] : counts) v.emplace_back(n, prefix);
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        std::string line;
        for (size_t i = 0; i < v.size() && i < 8; ++i) {
            if (i) line += ", ";
            auto prefix = v[i].second;
            for (unsigned char c : prefix.substr(0, 96)) line += c >= 32 && c < 127 ? char(c) : '?';
            if (prefix.size() > 96) line += "...";
            line += "#:" + std::to_string(v[i].first);
        }
        return line.empty() ? "(no decimal suffixes)" : line;
    }
};
}
