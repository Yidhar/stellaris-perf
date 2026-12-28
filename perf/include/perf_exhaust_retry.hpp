#pragma once
#include "perf_resource_retry.hpp"
#include "perf_state.hpp"

// Policy only: no game pointers, callbacks, clocks or D3D objects are kept here.
namespace perf::exhaust::recovery {
constexpr int kMaxLayers = 8;
struct Error {
    const char* text;
    bool temporary;
    constexpr Error(const char* reason = nullptr, bool retry = false) : text(reason), temporary(retry) {}
    constexpr explicit operator bool() const { return text != nullptr; }
};
inline constexpr Error kFault{"a fault while filming it"};
inline constexpr Error kNonAdditive{"not added to the picture"};

// Structural refusals take precedence over missing runtime state.
inline Error Ready(int layers, bool instance, int states, bool forces, bool colours) {
    if (layers < 1 || layers > kMaxLayers) return "its layers";
    if (forces) return "a force that lives";
    if (!instance || states != layers) return {"instance not ready", true};
    if (!colours) return {"no order of colours", true};
    return {};
}
inline Error Rate(float rate) {
    if (rate > 0) return {};
    return {"no particles", rate == 0};
}
inline Error Beginning(int n, int most) {
    if (n >= 1 && n <= most) return {};
    return {"its beginning", n == 0};
}

struct Probe {
    resource::Retry timer;
    bool waiting() const { return timer.failures() && !timer.exhausted(); }
    bool retry(uint64_t now) const { return waiting() && timer.due(now); }
    uint64_t next() const { return waiting() ? timer.until() : 0; }
};

// Separate per-effect/event budgets. Clearing one must not hide another's refusal.
struct Group {
    state::Id id;
    unsigned waiting = 0;
    const char* refused = nullptr;

    void failure(Probe& p, Error error, uint64_t now) {
        if (p.waiting()) --waiting;
        if (error.temporary && p.timer.fail(now)) ++waiting;
        else {
            if (!error.temporary) p.timer.reset(); // no outstanding retry; negative cache stays
            refused = error.text;
        }
        state::Note(id, refused ? state::Level::Partial : state::Level::Waiting, refused ? refused : error.text);
    }
    void success(Probe& p) {
        if (!p.waiting()) return;
        p.timer.reset();
        if (--waiting == 0 && !refused) state::Clear(id);
    }
};

struct Event {
    int flame = -1;
    Probe probe;
    uint64_t filmDue = 0;  // a pending shared film has its own budget
    bool retry(uint64_t now) const { return (filmDue && now >= filmDue) || probe.retry(now); }

    template<class Learn>
    int observe(int before, int after, Group& group, uint64_t now, Learn learn) {
        filmDue = 0;
        Error issue{"event did not add one emitter", true};
        if (before >= 0 && after > before && after - before == 1) {
            issue = {};
            flame = learn(filmDue, issue);
            if (!issue) {
                group.success(probe);
                return flame;
            }
        }
        group.failure(probe, issue, now);
        return flame = -1;
    }
};

// Only available() is read outside the queue lock. An ordinary initial build does
// not block the effect. After a failed thread start, stay on the engine path until
// the replacement has actually finished the backlog. A failed start pops no job.
struct Worker {
    resource::Retry retry;
    std::atomic<bool> stalled{false};
    bool available() const { return !stalled.load(std::memory_order_acquire); }
    template<class Start>
    bool launch(uint64_t now, Start start) {
        if (!retry.due(now)) return false;
        if (!start()) {
            stalled.store(true, std::memory_order_release);
            const bool scheduled = retry.fail(now);
            state::Note(state::Id::ExhaustThread, scheduled ? state::Level::Waiting : state::Level::Locked,
                        "shader worker creation failed");
            return false;
        }
        retry.reset();
        return true;
    }
    void drained() {
        if (retry.failures() || available()) return;
        stalled.store(false, std::memory_order_release);
        state::Clear(state::Id::ExhaustThread);
    }
};
} // namespace perf::exhaust::recovery
