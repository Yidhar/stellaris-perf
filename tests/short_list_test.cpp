// The short list lent to the engine (perf_short_list.hpp): whatever is done to it meanwhile, the real list ends up as if it had
// been done there, no memory is lost or freed twice, and lists that grow come from the same allocator.
#include "perf_short_list.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>

using namespace perf::shortlist;
static std::set<void*> g_blocks;
static unsigned long long g_wrong = 0;
static bool g_empty = false;
static void* Get(size_t n) {
    if (g_empty) return nullptr;
    void* p = malloc(n);
    g_blocks.insert(p);
    return p;
}
static void Free(EngineList& l) {
    if (!g_blocks.erase((void*)l.data)) ++g_wrong;
    else free((void*)l.data);
    l.data = 0, l.capacity = 0;
}
static const Memory kMemory{&Get, &Free, [] { return 1.5f; }};
static void Append(EngineList& l, Address x) {   // as the engine does it
    if (l.count == l.capacity) {
        const int c = std::max(l.count + 1, (int)(l.capacity * 1.5f)), n = l.count;
        void* p = Get(c * sizeof(Address));
        memcpy(p, (void*)l.data, n * sizeof(Address));
        l.count = 0;
        Free(l);
        l.data = (Address)p, l.capacity = c, l.count = n;
    }
    ((Address*)l.data)[l.count++] = x;
}
static void Erase(EngineList& l, Address x, bool swap) {
    Address* p = (Address*)l.data;
    for (int i = 0; i < l.count; ++i) {
        if (p[i] != x) continue;
        --l.count;
        if (swap) p[i] = p[l.count];
        else memmove(p + i, p + i + 1, (l.count - i) * sizeof(Address));
        return;
    }
}

int main() {
    std::mt19937 g(11);
    unsigned long long rounds = 0, changed = 0, grown = 0, refused = 0;
    for (int run = 0; run < 3000; ++run) {
        EngineList real{7, 0, 0, 0};
        const int cap = 1 + g() % 700;
        real.data = (Address)Get(cap * sizeof(Address)), real.capacity = cap;
        Address next = 1;
        std::multiset<Address> want;
        for (int i = g() % (cap + 1); i > 0; --i) Append(real, next), want.insert(next++);
        {
            Short s;
            for (int k = 0; k < 12; ++k, ++rounds) {
                std::vector<Address> visible;
                for (int i = 0; i < real.count; ++i) if (g() % 8 == 0) visible.push_back(((Address*)real.data)[i]);
                g_empty = g() % 40 == 0;
                const EngineList before = real;
                const bool lent = s.Lend(real, visible, kMemory);
                g_empty = false;
                if (!lent) { ++refused, g_wrong += memcmp(&before, &real, sizeof real) != 0; continue; }
                g_wrong += real.count != (int)visible.size() || s.Lend(real, visible, kMemory);
                const Address lend = real.data;
                bool touched = false;
                for (int ops = g() % 4 ? 0 : g() % 60; ops > 0; --ops) {
                    const int op = g() % 4;
                    if (op < 2) Append(real, next), want.insert(next++), touched = true;
                    else if (op == 2 && real.count) {
                        const Address x = ((Address*)real.data)[g() % real.count];
                        if (g() % 2) s.Forget(x);   // its destructor
                        Erase(real, x, g() % 2), want.erase(x), touched = true;
                    } else if (before.count) {   // one that the engine does not see ends
                        const Address x = ((Address*)before.data)[g() % before.count];
                        if (std::find(visible.begin(), visible.end(), x) != visible.end() || !want.count(x)) continue;
                        s.Forget(x), Erase(real, x, true), want.erase(x);
                    }
                }
                grown += real.data != lend;
                const bool told = s.Return(kMemory);
                changed += told;
                g_wrong += touched && real.count != (int)want.size();
                g_wrong += s.Open() || real.vt != 7 || std::multiset<Address>((Address*)real.data, (Address*)real.data + real.count) != want;
            }
            s.Release(kMemory);
        }
        real.count = 0, Free(real);
        g_wrong += !g_blocks.empty();
    }
    printf("short lists: %llu rounds, %llu changed, %llu grown, %llu without memory, %llu wrong\n", rounds, changed, grown, refused, g_wrong);
    return g_wrong != 0;
}
