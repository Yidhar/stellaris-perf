// The strike craft table against the engine's search from the front, under every change the engine's list goes through:
// appended crafts (hooked), returned ones (hooked: the first with the id goes, the last takes its place), and what
// nobody reports: crafts taken out by the frame update, a list emptied for another view, a list object made anew.
#include "perf_craft_table.hpp"

#include <cstdio>
#include <random>
#include <vector>

struct Craft { uint32_t id; };
struct Engine {
    std::vector<Craft> list;
    int size() const { return (int)list.size(); }
    uint32_t id(int i) const { return list[i].id; }
    void ahead(int) const {}
    int find(uint32_t id) const {
        for (int i = 0; i < size(); ++i) if (list[i].id == id) return i;
        return -1;
    }
    void take(int i) { list[i] = list.back(), list.pop_back(); }
};

int main() {
    std::mt19937_64 g(7);
    unsigned long long asked = 0, wrong = 0, builds = 0, absent = 0, twice = 0, changes = 0;
    for (int run = 0; run < 600; ++run) {
        Engine e;
        perf::CraftTable table;
        uintptr_t owner = 0x1000;
        std::vector<uint32_t> known;           // ids seen so far, gone ones too
        const int span = run % 3 ? 5000 : 40;  // a small span: the same database slot again and again
        const bool doubles = run % 5 == 0;     // an id twice in the list
        auto fresh = [&] {
            if (doubles && !e.list.empty() && g() % 4 == 0) return ++twice, e.list[g() % e.list.size()].id;
            return (uint32_t)(g() % span) | (uint32_t)(g() % 200) << 24;
        };
        auto add = [&] {
            uint32_t id = fresh();
            if (!doubles) while (e.find(id) >= 0) id = fresh();
            const int before = e.size();
            if (g() % 50) e.list.push_back({id});   // the engine can also refuse a craft
            known.push_back(id);
            table.Added(owner, before, e);
        };
        auto returned = [&](uint32_t id) {
            const int before = e.size(), at = e.find(id);
            if (at >= 0) e.take(at);
            table.Returned(owner, before, id, e);
        };
        for (int i = 0, n = (int)(g() % (run % 10 ? 300 : 9000)); i < n && (doubles || e.size() < span * 100); ++i) add();
        for (int step = 0; step < 1500; ++step) {
            ++changes;
            switch (g() % 24) {
            case 0: case 1: case 2: case 3: case 4: add(); break;
            case 5: case 6: case 7: case 8: if (!known.empty()) returned(known[g() % known.size()]); break;
            case 9: if (!e.list.empty()) returned(e.list.back().id); break;
            case 10:   // the frame update, back to front
                for (int i = e.size() - 1; i >= 0; --i) if (g() % 200 == 0) e.take(i);
                break;
            case 11:   // another view, whose crafts are added one by one
                if (g() % 8 == 0) {
                    const int n = e.size();
                    e.list.clear();
                    for (int i = 0; i < n; ++i) add();   // as many as before
                }
                break;
            case 12:   // the map is destroyed; the new list object may get the old one's address
                if (g() % 20 == 0) {
                    e.list.clear();
                    if (g() % 2) owner += 0x60;
                }
                break;
            case 13: if (g() % 10 == 0) table.Invalidate(); break;
            default: break;
            }
            for (int q = 0; q < 4; ++q) {
                const uint32_t id = !known.empty() && g() % 8 ? known[g() % known.size()] : (uint32_t)g();
                if (!table.Fits(owner, e.size())) table.Build(owner, e), ++builds;
                const int a = table.Find(id), b = e.find(id);
                ++asked, wrong += a != b, absent += b < 0;
            }
        }
    }
    printf("asked=%llu wrong=%llu absent=%llu builds=%llu changes=%llu doubles=%llu\n", asked, wrong, absent, builds, changes, twice);
    return wrong || !twice || !absent || asked < 1000000;
}
