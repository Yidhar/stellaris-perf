// Same failure policy and status slots as the plugin, with a fake monotonic clock,
// engine observations and thread creator. No device, game, threads or real sleeps.
#include "perf_exhaust_retry.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
using namespace perf::exhaust::recovery;
using perf::state::Id;
using perf::state::Level;
using perf::state::Read;
constexpr uint64_t times[] = {100, 2100, 10100, 40100};
void check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "exhaust retry failed at line %d\n", line);
        std::exit(1);
    }
}
#define REQUIRE(x) check((x), __LINE__)

void status(Id id, Level expected, uint64_t count, const char* reason = nullptr) {
    const auto s = Read(id);
    REQUIRE(s.level == expected && s.count == count);
    if (reason) REQUIRE(s.reason && !std::strcmp(s.reason, reason));
}

void film(Error error, bool recover) {
    REQUIRE(error.temporary);
    Group group{Id::ExhaustFilm};
    Probe p;
    const auto base = Read(group.id).count;
    for (unsigned i = 0; i < 3; ++i) {
        group.failure(p, error, times[i]);
        status(group.id, Level::Waiting, base + i + 1, error.text);
        REQUIRE(group.waiting == 1 && p.next() == times[i+1]);
        REQUIRE(!p.retry(times[i+1]-1) && p.retry(times[i+1]));
    }
    if (recover) {
        group.success(p);
        status(group.id, Level::Normal, base + 3);
    } else {
        group.failure(p, error, times[3]);
        REQUIRE(p.timer.exhausted());
        status(group.id, Level::Partial, base + 4, error.text);
    }
    REQUIRE(!group.waiting && !p.next() && !p.retry(UINT64_MAX));
}

void permanent(Error error) {
    REQUIRE(error && !error.temporary);
    Group group{Id::ExhaustFilm};
    Probe a, b;
    const auto base = Read(group.id).count;
    group.failure(a, Rate(0), 0);
    group.failure(b, Beginning(0, 4), 0);
    group.failure(a, error, 2000);
    group.success(b);
    REQUIRE(!a.retry(UINT64_MAX) && group.waiting == 0);
    status(group.id, Level::Partial, base + 3, error.text); // another success cannot unlock a hard failure
}

void event(int delta, bool recover) {
    Group group{Id::ExhaustEvent};
    Event entry;
    const auto base = Read(group.id).count;
    int probes = 0;
    auto learn = [&](uint64_t&, Error& issue) {
        ++probes;
        if (delta == 1) issue = {"emitter instance not ready", true};
        return -1;
    };
    for (unsigned i = 0; i < 3; ++i) {
        REQUIRE(entry.observe(4, 4+delta, group, times[i], learn) == -1);
        status(group.id, Level::Waiting, base+i+1, delta == 1 ? "emitter instance not ready" : "event did not add one emitter");
        REQUIRE(!entry.retry(times[i+1]-1) && entry.retry(times[i+1]));
    }
    REQUIRE(probes == (delta == 1 ? 3 : 0)); // never look up a nonexistent or ambiguous new emitter
    if (recover) {
        REQUIRE(entry.observe(4, 5, group, times[3], [](uint64_t&, Error&) { return 7; }) == 7);
        status(group.id, Level::Normal, base+3);
    } else {
        REQUIRE(entry.observe(4, 4+delta, group, times[3], learn) == -1);
        status(group.id, Level::Partial, base+4);
    }
    REQUIRE(!entry.retry(UINT64_MAX));
}

void sharedFilm() {
    Group events{Id::ExhaustEvent}, films{Id::ExhaustFilm};
    Event event;
    Probe probe;
    for (unsigned i = 0; i < 4; ++i) {
        const auto t = times[i];
        REQUIRE(!i || (event.retry(t) && probe.retry(t)));
        REQUIRE(event.observe(1, 2, events, t, [&](uint64_t& due, Error&) {
            films.failure(probe, Ready(1, true, 1, false, false), t);
            due = probe.next();
            return -1;
        }) == -1);
        REQUIRE(!event.probe.timer.failures()); // only one budget per shared film
    }
    REQUIRE(!event.retry(UINT64_MAX) && !probe.retry(UINT64_MAX));
}

void worker(bool recover) {
    Worker queue;
    const auto id = Id::ExhaustThread;
    perf::state::Clear(id);
    const auto base = Read(id).count;
    REQUIRE(queue.launch(0, [] { return true; }) && queue.available()); // ordinary compile in progress
    queue.drained();
    status(id, Level::Normal, base);
    unsigned starts = 0;
    auto start = [&] { return ++starts == 4 && recover; };
    for (unsigned i = 0; i < 3; ++i) {
        REQUIRE(!queue.launch(times[i], start));
        REQUIRE(!queue.launch(times[i+1]-1, start));
        REQUIRE(!queue.available()); // Want() must keep the engine's emitters
        status(id, Level::Waiting, base+i+1, "shader worker creation failed");
        REQUIRE(starts == i+1);
    }
    REQUIRE(queue.launch(times[3], start) == recover);
    REQUIRE(!queue.available());
    if (recover) {
        status(id, Level::Waiting, base+3);
        queue.drained();
        REQUIRE(queue.available());
        status(id, Level::Normal, base+3);
    }
    else {
        REQUIRE(!queue.launch(UINT64_MAX, start));
        queue.drained();
        REQUIRE(!queue.available());
        status(id, Level::Locked, base+4);
    }
    REQUIRE(starts == 4);
}
}

int main() {
    REQUIRE(!Ready(8, true, 8, false, true) && !Beginning(1, 4) && !Rate(1));
    for (bool recover : {true, false}) {
        film(Ready(2, true, 2, false, false), recover);
        film(Ready(2, false, 0, false, true), recover);
        film(Ready(2, true, 1, false, true), recover);
        film(Rate(0), recover);
        film(Beginning(0, 8), recover);
        for (int delta : {0, 1, 2}) event(delta, recover);
        worker(recover);
    }
    permanent(Ready(9, false, 0, false, false));
    permanent(Ready(0, true, 0, false, true));
    permanent(Ready(1, true, 1, true, false));
    permanent(Beginning(-1, 8));
    permanent(Beginning(9, 8));
    permanent(kFault);
    permanent(kNonAdditive);
    sharedFilm();
    std::puts("exhaust_retry: film, event, worker, state and permanent refusals OK");
}
