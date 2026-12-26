#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace perf::galaxy {
// Display thread only. An offered slot remains owned (state 3) until explicitly
// retired, including a pending frame held across a moving recovery transition.
// The producer never waits for this code and never reuses the held candidate.
struct Recovery {
    int pending = -1;
    uint64_t seq = 0;
    double offered = 0, previous = -1, play = 0, last = 0, delta = 0;
    int oldHz = 0;
    int steps = 0, step = 0;
    bool finished = true;

    template <class Retire> void offer(int slot, uint64_t key, double ts, Retire retire) {
        if (pending >= 0) {
            if (key <= seq) {
                retire(slot);
                return;
            }
            retire(pending);
        }
        pending = slot;
        seq = key;
        offered = ts;
    }
    // No numeric clock predicate here: a stationary frame is already at its
    // endpoint even if the interpolator's nominal fraction is only 0.1.
    int take() {
        if (pending < 0 || !finished) return -1;
        int i = pending;
        pending = -1;
        return i;
    }
    void accept(double a, double b, int hz, double refresh, bool first) {
        double key = 1000. / hz;
        double span = first ? key : b - a;
        if (first || oldHz != hz) delta = key;
        delta += .12 * (std::clamp(span, key * .78, key * 1.65) - delta);
        oldHz = hz;
        // What counts as late follows the source's own interval: at 10 Hz two frames are 100 ms apart as a rule.
        const double limit = std::max(85., key * 1.6);
        bool late = !first && (span >= limit || (previous >= 0 && offered - previous >= limit));
        previous = offered;
        // A few *successful presents*, not a jump straight to a wall time.
        // At 60 Hz output: 2/3/4 steps at 60/30/20 Hz source respectively.
        // The caller may add steps to bound displacement for a long horizontal pan.
        steps = late ? std::clamp(int(std::lround(1.4 * key / std::max(1., refresh))), 2, 24) : 0;
        step = 0;
        finished = !late;
        if (first) {
            play = b;
            last = 0;
        } else if (late)
            play = a;
    }
    double sample(double ts, double a, double b) {
        double elapsed = last ? std::max(0., ts - last) : 0.;
        last = ts;
        if (!(b > a)) return 1.;
        if (steps) {
            if (finished) return 1.;
            double f = double(step + 1) / steps;
            play = a + (b - a) * f;
            return f;
        }
        double wanted = b - (delta - (ts - previous));
        play = std::clamp(play, a, b);
        play = std::clamp(play + std::clamp(wanted - play, 0., elapsed * 1.40), a, b);
        return std::clamp((play - a) / (b - a), 0., 1.);
    }
    void presented(bool latest, double b) {
        if (latest) {
            play = b;
            finished = true;
        } else if (steps && !finished && ++step >= steps) {
            play = b;
            finished = true;
        }
    }
};
} // namespace perf::galaxy
