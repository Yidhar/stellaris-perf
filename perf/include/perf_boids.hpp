#pragma once
#include "perf_pool.hpp"

#include <immintrin.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// Flocking for the strike crafts' display. Every craft chases a point of its own, the anchor, which follows the game's
// simulated coordinate; separation, alignment and cohesion with the crafts around it, and limits on turning and
// acceleration, make the paths. Nothing here knows the engine: tests/boids_test.cpp runs it alone.
//
// The motion advances in fixed steps, whatever the frame rate; the picture interpolates between the last two. A step
// reads only the state before it, so the result does not depend on the threads.
namespace perf::boids {

struct Params {
    float spacing = 5.f;       // distance the crafts try to keep, world units (a craft is about 4 long)
    float separation = 1.f;    // how hard they push apart
    float alignment = 1.f;     // how much they take over their neighbours' direction
    float cohesion = 0.4f;     // how much they pull together
    float chase = 1.f;         // how hard they follow their own anchor
    float turn = 200.f;        // most degrees per second
    float accel = 160.f;       // most world units per second, per second, of change in speed
    float cruise = 26.f;       // speed they never go below: they circle a resting anchor
    float orbit = 14.f;        // radius of that circle
    float leash = 45.f;        // most distance from the anchor
    float bank = 1.f;          // how far they roll in a turn
    int neighbours = 12;       // most neighbours looked at
    int steps = 10;            // most steps per frame; beyond that the steps get longer
    bool operator==(const Params&) const = default;
};

struct V3 {
    float x, y, z;
    V3 operator+(V3 b) const { return {x + b.x, y + b.y, z + b.z}; }
    V3 operator-(V3 b) const { return {x - b.x, y - b.y, z - b.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
};
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(V3 a) { return std::sqrt(Dot(a, a)); }
inline V3 Unit(V3 a, V3 otherwise) {
    const float n = Dot(a, a);
    return n > 1e-12f ? a * (1.f / std::sqrt(n)) : otherwise;
}
inline V3 Mix(V3 a, V3 b, float t) { return a + (b - a) * t; }

constexpr float kStep = 1.f / 30.f;

struct Craft {   // 128 bytes
    V3 p, v, up;          // now
    V3 p0, v0, up0;       // one step ago
    V3 a0;                // the anchor at the end of the last frame
    V3 av;                // the anchor's velocity, smoothed
    float leash;          // this craft's own limit: less near its carrier
    uint32_t seed;
    V3 crowd;             // what its neighbours ask of it, smoothed
    float pad[3];
};

class Flock {
public:
    std::vector<Craft> crafts;
    float ahead = 0;     // time not yet stepped
    int stepped = 0;     // steps of the last Advance
    float alpha = 1;

    static void Place(Craft& c, V3 at, V3 velocity, uint32_t seed) {
        c.p = c.p0 = c.a0 = at;
        c.v = c.v0 = c.av = velocity;
        c.up = c.up0 = {0, 1, 0};
        c.leash = 1e9f;
        c.crowd = {0, 0, 0};
        c.seed = seed * 2654435761u;
    }

    // anchor(i): where the anchor of craft i is now. live(i): false for a place that holds nothing.
    // mid(i, p, k, n): called after every step k of n with the craft's position, for its trail.
    template <typename Anchor, typename Live, typename Mid>
    bool Advance(Pool& pool, const Params& q, float dt, Anchor&& anchor, Live&& live, Mid&& mid) {
        const int n = (int)crafts.size();
        stepped = 0;
        if (!n || dt <= 0) return true;
        float time = ahead + dt, h = kStep;
        int steps = (int)(time / h);
        if (steps > q.steps) steps = q.steps, h = time / steps, ahead = 0;   // too much for one frame: longer steps
        else ahead = time - steps * h;
        bool ok = true;
        const float before = dt > 0 ? (time - dt) / dt : 0;   // part of the first step that lies in the last frame
        for (int s = 0; s < steps && ok; ++s) {
            const float t = std::clamp(((s + 1) * h) / dt - before, 0.f, 1.f);
            if (s == 0 || h * kGridEvery < kStep * 1.01f || s % kGridEvery == 0) ok = Grid(pool, q);
            ok = ok && pool.For(n, 512, [&](int from, int to, int) {
                for (int i = from; i < to; ++i)
                    if (live(i)) {
                        Craft& c = crafts[i];
                        const V3 now = anchor(i);
                        Step(q, c, i, Mix(c.a0, now, t), (now - c.a0) * (1.f / dt), h);
                        mid(i, c.p, s, steps);
                    }
            });
            if (ok) ok = Snapshot(pool);
        }
        stepped = steps;
        alpha = std::clamp(ahead / kStep, 0.f, 1.f);
        ok = ok && pool.For(n, 2048, [&](int from, int to, int) {
            for (int i = from; i < to; ++i)
                if (live(i)) crafts[i].a0 = anchor(i);
        });
        return ok;
    }

    // What to draw: position, flight direction and up.
    void Pose(int i, V3& p, V3& forward, V3& up) const {
        const Craft& c = crafts[i];
        p = Mix(c.p0, c.p, alpha);
        forward = Unit(Mix(c.v0, c.v, alpha), {1, 0, 0});
        up = Mix(c.up0, c.up, alpha);
    }

private:
    static constexpr int kGridEvery = 1;
    static constexpr int kBits = 16, kCells = 1 << kBits;
    std::vector<uint32_t> cell_, start_, order_, place_;
    std::vector<float> px_, py_, pz_, vx_, vy_, vz_;   // the state before the step, sorted by cell
    float inverse_ = 1;

    static uint32_t Hash(int x, int y, int z) { return ((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u) * 2654435761u >> (32 - kBits); }

    bool Grid(Pool& pool, const Params& q) {
        const int n = (int)crafts.size();
        cell_.resize(n), order_.resize(n), place_.resize(n), start_.assign(kCells + 1, 0);
        for (auto* v : {&px_, &py_, &pz_, &vx_, &vy_, &vz_}) v->resize(n);
        inverse_ = 1.f / std::max(q.spacing * 2.f, .5f);
        if (!pool.For(n, 2048, [&](int from, int to, int) {
                for (int i = from; i < to; ++i) {
                    const V3 p = crafts[i].p;
                    cell_[i] = Hash((int)std::floor(p.x * inverse_), (int)std::floor(p.y * inverse_), (int)std::floor(p.z * inverse_));
                }
            })) return false;
        for (int i = 0; i < n; ++i) ++start_[cell_[i] + 1];
        for (int c = 0; c < kCells; ++c) start_[c + 1] += start_[c];
        for (int i = 0; i < n; ++i) order_[place_[i] = start_[cell_[i]]++] = i;
        for (int c = kCells; c > 0; --c) start_[c] = start_[c - 1];
        start_[0] = 0;
        return Snapshot(pool);
    }
    bool Snapshot(Pool& pool) {
        return pool.For((int)crafts.size(), 2048, [&](int from, int to, int) {
            for (int k = from; k < to; ++k) {
                if (k + 8 < to) _mm_prefetch((const char*)&crafts[order_[k + 8]], _MM_HINT_T0);
                const Craft& c = crafts[order_[k]];
                px_[k] = c.p.x, py_[k] = c.p.y, pz_[k] = c.p.z, vx_[k] = c.v.x, vy_[k] = c.v.y, vz_[k] = c.v.z;
            }
        });
    }

    void Step(const Params& q, Craft& c, int self, V3 a, V3 anchorVelocity, float h) {
        const float speed = Length(c.v);
        const V3 heading = Unit(c.v, {1, 0, 0});
        c.av = Mix(c.av, anchorVelocity, std::min(1.f, 14.f * h));

        // the crafts around it: the eight cells its own corner touches, a few from each
        V3 push{}, mean{}, centre{};
        int seen = 0;
        const float range = q.spacing * 2.f, range2 = range * range, near2 = q.spacing * q.spacing;
        const float fx = c.p.x * inverse_ - .5f, fy = c.p.y * inverse_ - .5f, fz = c.p.z * inverse_ - .5f;
        const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy), z0 = (int)std::floor(fz);
        const int each = std::max(1, (q.neighbours + 3) / 4), me = (int)place_[self];
        for (int k = 0; k < 8 && seen < q.neighbours; ++k) {
            const uint32_t cell = Hash(x0 + (k & 1), y0 + (k >> 1 & 1), z0 + (k >> 2));
            const int from = (int)start_[cell], count = (int)start_[cell + 1] - from;
            if (count <= 0) continue;
            const int look = std::min(count, each * 2);
            int j = count > look ? (me >= from && me < from + count ? me - from + 1 : (int)(c.seed % (uint32_t)count)) : 0;
            for (int m = 0; m < look && seen < q.neighbours; ++m, ++j) {
                if (j >= count) j -= count;
                const int o = from + j;
                if (o == me) continue;
                const V3 d{c.p.x - px_[o], c.p.y - py_[o], c.p.z - pz_[o]};
                const float d2 = Dot(d, d);
                if (d2 >= range2) continue;
                ++seen;
                mean = mean + V3{vx_[o], vy_[o], vz_[o]};
                centre = centre - d;
                if (d2 < near2) {
                    const float l = std::sqrt(d2);
                    // two crafts in one place part along a direction of their own
                    const V3 away = l > 1e-3f ? d * (1.f / l) : Unit(V3{(float)(int)(c.seed & 255) - 127.5f, (float)(int)(c.seed >> 8 & 255) - 127.5f, (float)(int)(c.seed >> 16 & 255) - 127.5f}, {0, 1, 0});
                    push = push + away * (1.f - l / q.spacing);
                }
            }
        }

        const V3 to = a - c.p;
        const float distance = Length(to), cruise = q.cruise;
        const float most = std::max(cruise, Length(c.av)) * 1.6f, pace = std::max(1.f, Length(c.av) / 80.f);   // the game's speed 5 is five times faster

        // the speed it wants: the anchor's, and what closes the gap
        V3 want = c.av + to * (1.4f * q.chase);
        const float w = Length(want);
        if (w < cruise) {
            // the anchor rests or creeps: a circle round it, each craft at its own height and its own way round
            const float side = c.seed & 1 ? 1.f : -1.f, r = q.orbit * (.55f + .9f * (float)(c.seed >> 4 & 1023) / 1023.f);
            const V3 out = Unit({-to.x, 0, -to.z}, heading);
            const float flat = std::sqrt(to.x * to.x + to.z * to.z), lift = ((float)(c.seed >> 14 & 1023) / 1023.f - .5f) * q.orbit;
            const V3 round = V3{-out.z * side, 0, out.x * side} * cruise + out * ((r - flat) * 1.8f) + V3{0, (to.y + lift) * 1.2f, 0};
            want = Mix(round, want, w / cruise);
        }
        V3 crowd = push * (24.f * q.separation);
        if (seen) {
            const float k = 1.f / seen;
            crowd = crowd + (mean * k - c.v) * (.35f * q.alignment) + centre * (k * 1.1f * q.cohesion);
        }
        c.crowd = Mix(c.crowd, crowd, std::min(1.f, 4.f * h));   // neighbours come and go: without this the paths tremble
        want = want + c.crowd;
        float goal = Length(want);
        const V3 dir = goal > 1e-4f ? want * (1.f / goal) : heading;
        goal = std::clamp(goal, cruise * .75f, most);

        // turn towards it, no faster than allowed; harder when it is about to leave its limit
        const float leash = std::min(q.leash, c.leash), strain = std::clamp(distance / std::max(leash, 1.f), 0.f, 1.f);
        const float angle = std::acos(std::clamp(Dot(heading, dir), -1.f, 1.f));
        const float most_turn = q.turn * (3.14159265f / 180.f) * h * (1.f + strain * strain) * std::min(pace, 2.5f);
        const float allowed = std::min(most_turn, angle * std::min(1.f, 18.f * h));   // eased, so that it does not overshoot and come back
        V3 now = dir;
        if (angle > allowed && angle > 1e-4f) {
            V3 axis = Cross(heading, dir);
            if (Dot(axis, axis) < 1e-8f) axis = {0, c.seed & 1 ? 1.f : -1.f, 0};
            axis = Unit(axis, {0, 1, 0});
            const V3 side = Cross(axis, heading);
            now = Unit(heading * std::cos(allowed) + side * std::sin(allowed), dir);
        }
        // a sharp turn costs speed
        if (angle > .8f) goal = std::max(cruise * .75f, goal * (1.f - .35f * std::min(1.f, (angle - .8f) / 2.f)));
        const float change = std::clamp(goal - speed, -q.accel * pace * h, q.accel * pace * h);
        const float fast = std::max(0.f, speed + change);

        c.p0 = c.p, c.v0 = c.v, c.up0 = c.up;
        c.v = now * fast;
        c.p = c.p + c.v * h;
        // the limit: a pull that grows from three quarters of it on, and never beyond it
        const V3 off = c.p - a;
        const float gone = Length(off);
        if (gone > leash * .75f && gone > 1e-4f) {
            const float soft = leash * .75f, over = gone - soft, room = leash * .25f;
            const float kept = soft + room * over / (over + room);   // approaches the limit, never passes it
            c.p = a + off * ((gone + (kept - gone) * std::min(1.f, 10.f * h)) / gone);
            const float hard = Length(c.p - a);
            if (hard > leash) c.p = a + (c.p - a) * (leash / hard);
        }

        // roll: up leans into the turn like an aircraft's, further the harder it turns, never onto its side
        const V3 pull = (c.v - c.v0) * (1.f / h);
        V3 lateral = pull - now * Dot(pull, now);
        lateral.y = 0;
        const float force = Length(lateral);
        const float roll = force > 1e-3f ? std::min(1.3f, .75f * q.bank) * force / (force + 80.f) : 0.f;
        const V3 lean = V3{0, std::cos(roll), 0} + Unit(lateral, {0, 0, 0}) * std::sin(roll);
        c.up = Unit(Mix(c.up, lean, std::min(1.f, 5.f * h)), {0, 1, 0});
    }
};
}  // namespace perf::boids
