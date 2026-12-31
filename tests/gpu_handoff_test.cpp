#include "perf_gpu_handoff.hpp"
#include <cstdio>

int main() {
    perf::galaxy::ContextGate gate;
    int calls = 0, errors = 0;
    bool writing = true, pending = true, stale = false;
    auto begin = [&] { if (gate.Available()) ++calls, writing = true; };
    auto draw = [&] { if (gate.Available() && writing) ++calls; };
    auto seal = [&] { if (gate.Available() && writing) ++calls, writing = false; };
    auto poll = [&] { if (gate.Available() && pending) ++calls, pending = false; };
    auto frame = [&] { poll(); begin(); draw(); seal(); };
    auto park = [&] {
        if (gate.Available()) ++errors;
        writing = false;
        stale = true;
    };
    if (gate.Take(1, 2, park) || !writing) ++errors;
    if (!gate.Take(1, 1, park) || writing || !stale) ++errors;
    if (gate.Take(1, 1, park)) ++errors;
    frame(); // before recording=true
    frame(); // includes pending GetData/Map during standby
    frame(); // recording=false but join and restoration still pending
    if (calls || writing || !pending) ++errors;
    gate.Return();
    frame();
    if (calls != 4 || writing || pending) ++errors;
    if (!gate.Take(0, 1, park)) ++errors; // map hooks installed mid-playback
    frame();
    gate.Return(); // failed start
    if (calls != 4 || !gate.Available()) ++errors;
    std::printf("context handoff: %d failures\n", errors);
    return errors;
}
