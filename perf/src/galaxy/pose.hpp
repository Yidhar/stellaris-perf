#pragma once
// Value-only math on the consumer. This file neither holds resource references
// nor has access to a live world. The caller must retain a and b while using Plan.
#include "shared.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
namespace perf::galaxy {
struct Pose {
    enum : int {
        Normal = 0,
        Fresh = 1,
        Still = 2,
        Level = 3,
        Zoom = 4,
        Jump = 5,
        Hysteresis = 6,
        Invalid = 7,
        Recovery = 8
    };

  private:
    using U = uint32_t;
    static constexpr int Capacity = (AW / CX) * (AH / CY);
    // Observed world-space plane of the star centers, not an engine address.
    static constexpr double Y = 3.65056;
    struct Map {
        int at[4096]{};
        int mate[Capacity]{};
        static U hash(const Root& r) {
            U u = (r.id * 2654435761u) ^ r.type;
            return (u ^ (u >> 16)) & 4095u;
        }
        bool fill(const Frame& f) {
            if (f.roots.size() > Capacity) return false;
            bool occupied[Capacity]{};
            for (int i = 0; i < (int)f.roots.size(); ++i) {
                const auto& r = f.roots[i];
                mate[i] = -1;
                if ((r.type != System && r.type != Storm && r.type != Fleet) || r.id == ~U(0) || r.slot < 0 ||
                    r.slot >= Capacity || occupied[r.slot] || r.count < 1 || r.text < 0 || r.text > r.count ||
                    !std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z) || r.u < -900000 ||
                    r.u > 900000 || r.v < -900000 || r.v > 900000)
                    return false;
                occupied[r.slot] = true;
                if (r.wide) {
                    if ((r.slot + 1) % (AW / CX) == 0 || r.slot + 1 >= Capacity || occupied[r.slot + 1])
                        return false;
                    occupied[r.slot + 1] = true;
                }
                U h = hash(r);
                while (at[h]) {
                    const auto& x = f.roots[at[h] - 1];
                    if (x.id == r.id && x.type == r.type) return false;
                    h = (h + 1) & 4095u;
                }
                at[h] = i + 1;
            }
            return true;
        }
        int find(const Frame& f, const Root& r) const {
            U h = hash(r);
            while (at[h]) {
                const auto& v = f.roots[at[h] - 1];
                if (v.id == r.id && v.type == r.type) return at[h] - 1;
                h = (h + 1) & 4095u;
            }
            return -1;
        }
    };
    struct M {
        double x[3][3]{};
    };
    struct P {
        double x = 0, y = 0;
    };
    static M plane(const float* v) {
        M h{};
        for (int j = 0; j < 3; j++) {
            const int c = (j == 2 ? 3 : j);
            h.x[0][j] = v[c];
            h.x[1][j] = v[8 + c];
            h.x[2][j] = v[12 + c] + Y * v[4 + c];
        }
        return h;
    }
    static bool transform(const float* target, const float* key, float* h) {
        const M a = plane(target), b = plane(key);
        M inv{}, out{};
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) {
                const int p = (j + 1) % 3, q = (j + 2) % 3, s = (i + 1) % 3, t = (i + 2) % 3;
                inv.x[i][j] = a.x[p][s] * a.x[q][t] - a.x[p][t] * a.x[q][s];
            }
        const double det = a.x[0][0] * inv.x[0][0] + a.x[0][1] * inv.x[1][0] + a.x[0][2] * inv.x[2][0];
        if (!std::isfinite(det) || std::abs(det) < 1e-10) return false;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                for (int n = 0; n < 3; n++)
                    out.x[i][j] += inv.x[i][n] * b.x[n][j];
        const double div = out.x[2][2];
        if (!std::isfinite(div) || div / det < 1e-6) return false;
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                const double value = out.x[i][j] / div;
                if (!std::isfinite(value) || std::abs(value) > 100.) return false;
                h[4 * i + j] = static_cast<float>(value);
            }
            h[4 * i + 3] = 0;
        }
        return std::abs(h[2]) + std::abs(h[6]) < .999f;
    }
    static double magnification(const float* h) { return h[0] - h[8] * h[2]; }
    static bool project(const float* v, double x, double y, double z, P& ret) {
        auto dot = [&](int c) { return x * v[c] + y * v[c + 4] + z * v[c + 8] + v[c + 12]; };
        double w = dot(3);
        if (!std::isfinite(w) || w < 1e-5) return false;
        ret = {W * .5 * (1 + dot(0) / w), H * .5 * (1 - dot(1) / w)};
        return std::isfinite(ret.x) && std::isfinite(ret.y) && std::abs(ret.x) < 1e6 && std::abs(ret.y) < 1e6;
    }
    static bool project(const float* v, const Root& r, P& ret) { return project(v, r.x, r.y, r.z, ret); }
    static bool inside(double x, double y, int border = 0) {
        return x >= border && x < W - border && y >= border && y < H - border;
    }
    static void identity(float* p) {
        for (int i = 0; i < 12; i++)
            p[i] = (i % 5 == 0 && i < 11) ? 1.f : 0.f;
    }
    static double mix(double a, double b, double t) { return a + t * (b - a); }
    static void tile(Plan& p, const Root& v, const Root* z, bool src, P at) {
        at.x -= OX;
        at.y -= OY;
        if (at.x <= -(v.wide ? CX + 128 : CX) - 1 || at.y <= -CY - 1 || at.x >= W + 1 || at.y >= H + 1) return;
        Instance r{};
        r.x = (float)std::floor(at.x + .5);
        r.y = (float)std::floor(at.y + .5);
        r.source = src ? 1.f : 0.f;
        r.ax = float(v.slot % (AW / CX) * CX);
        r.ay = float(v.slot / (AW / CX) * CY);
        r.u = float(v.u - OX);
        r.v = float(v.v - OY);
        r.bx = r.by = -1;
        if (z && z->count == v.count && z->text == v.text) {
            r.hasOther = 1;
            r.bx = float(z->slot % (AW / CX) * CX);
            r.by = float(z->slot / (AW / CX) * CY);
            r.u2 = float(z->u - OX);
            r.v2 = float(z->v - OY);
        }
        p.items.push_back(r);
        if (v.wide) {
            // Only the extra 128 px can be nontransparent. The following
            // physical tile is reserved in full. Never use a neighbour's
            // continuation when resolving coverage from the other endpoint.
            r.x += CX;
            r.ax += CX;
            r.u += CX;
            if (r.hasOther && z->wide) {
                r.bx += CX;
                r.u2 += CX;
            } else {
                r.hasOther = 0;
                r.bx = r.by = -1;
            }
            p.items.push_back(r);
        }
    }
    static void latest(const Frame& b, Plan& p, int why) {
        p.useLatest = true;
        p.t = 1;
        p.reason = why;
        p.dx = p.dy = 0;
        p.scale = 1;
        identity(p.ha);
        identity(p.hb);
        p.items.clear();
        std::copy_n(b.vp, 16, p.vp);
        if (why != Invalid)
            for (const auto& r : b.roots)
                tile(p, r, nullptr, true, {double(r.u), double(r.v)});
    }
    uint64_t ea = 0, eb = 0, sa = 0, sb = 0;
    double ta = 0, tb = 0, lastScale = 1, panVelocity = 0;
    bool cached = false, history = false;
    int reason = Fresh, remain = 0;
    // All thresholds depend only on the immutable inputs. Advance state once per pair.
    int decide(const Frame& a, const Frame& b, double dx, double dy, double scale, const Map& x, const Map& y) {
        if (cached && ea == a.epoch && eb == b.epoch && sa == a.seq && sb == b.seq && ta == a.clockMs &&
            tb == b.clockMs)
            return reason;
        const double dt = b.clockMs - a.clockMs, oldT = tb - ta;
        bool contiguous = cached && eb == a.epoch && sb == a.seq && tb == a.clockMs;
        bool prior = contiguous && history && oldT > 0 && oldT >= dt * .5;
        double prev = lastScale;
        lastScale = scale;
        if (!contiguous) remain = 0;
        ea = a.epoch;
        eb = b.epoch;
        sa = a.seq;
        sb = b.seq;
        ta = a.clockMs;
        tb = b.clockMs;
        cached = true;
        history = dt > 0 && a.epoch == b.epoch;
        int common = 0, flip = 0, churn = 0, ns[2]{}, nt[2]{};
        for (int n = 0; n < 2; n++) {
            const Frame& key = n ? b : a;
            const auto& lut = n ? y : x;
            for (int i = 0; i < (int)key.roots.size(); i++) {
                const auto& r = key.roots[i];
                if (r.type != System) continue;
                if (inside(r.u, r.v)) {
                    ns[n]++;
                    if (r.text) nt[n]++;
                }
                if (lut.mate[i] < 0) {
                    // A pan can bring many roots into the interior of the new viewport
                    // in a single long step. Count a level change only if their anchors
                    // would also have been in the other viewport, not in the new strip.
                    P alt{};
                    if (inside(r.u, r.v, 64) && (!project(n ? a.vp : b.vp, r, alt) || inside(alt.x, alt.y, 64)))
                        churn++;
                    continue;
                }
                if (!n) {
                    common++;
                    flip += (r.text > 0) != (b.roots[lut.mate[i]].text > 0);
                }
            }
        }
        double ratio = double(nt[0]) / (ns[0] ? ns[0] : 1) - double(nt[1]) / (ns[1] ? ns[1] : 1);
        const double dist = std::hypot(dx, dy);
        const bool z = std::abs(scale - 1) > .005;
        bool onset = z && (!prior || (prev - 1) * (scale - 1) <= 0 ||
                           std::abs(scale - 1) * oldT > 2 * std::abs(prev - 1) * dt);
        double basis = 0;
        for (int i = 0; i < 12; i++)
            basis = (std::max)(basis, std::abs(double(a.vp[i]) - b.vp[i]));
        reason = Normal;
        if (a.epoch != b.epoch || !history || b.seq < a.seq) {
            reason = Fresh;
            remain = 0;
            history = false;
            return reason;
        }
        const bool flat = std::abs(dy) < .5 && basis < .0005 && std::abs(scale - 1) < .0002;
        const double velocity = dx / dt;
        const bool sweep = flat && contiguous && std::abs(panVelocity) > .04 && dt >= 85 && dt <= 1000 &&
                           std::abs(velocity) < 1.65 * W / 1920. && velocity / panVelocity >= .3 &&
                           velocity / panVelocity <= 1.6;
        panVelocity = flat ? velocity : 0;
        if ((dist > W * .25 && !sweep) || basis > .002 || dt > 1000)
            reason = Jump;
        else if ((flip >= 3 && 100 * flip >= 3 * common) ||
                 (!sweep && (std::abs(ratio) > .35 || (churn >= 5 && 100 * churn >= 8 * common))))
            reason = Level;
        else if (std::abs(scale - 1) > .05 || onset)
            reason = Zoom;
        if (reason != Normal) {
            remain = 2;
            return reason;
        }
        if (dist < .1 && std::abs(scale - 1) < .0001) {
            if (remain > 0) --remain;
            return reason = Still;
        }
        if (remain > 0 && --remain > 0) return reason = Hysteresis;
        if (dt > 120) return reason = Recovery;
        return reason;
    }

  public:
    static int recoverySteps(const Frame& a, const Frame& b, double refresh) {
        float h[12]{};
        if (!transform(a.vp, b.vp, h)) return 0;
        const double dx = W * .5 * h[8], dy = H * .5 * h[9];
        // Limit a continuous horizontal catch-up to about twice normal edge-pan
        // speed. This is not a promise to erase the time lag within one key.
        return (int)std::clamp(std::ceil(std::hypot(dx, dy) / (1.75 * refresh * W / 1920.)), 1., 60.);
    }
    static bool validPlane(const float* v) {
        for (int i = 0; i < 16; i++)
            if (!std::isfinite(v[i])) return false;
        float h[12]{};
        return transform(v, v, h);
    }
    void compute(const Frame& a, const Frame& b, double fraction, Plan& p, bool catching = false) {
        Map x{}, y{};
        p.items.clear();
        p.items.reserve(2 * Capacity);
        if (!y.fill(b) || !std::isfinite(fraction) || !std::isfinite(b.clockMs)) {
            latest(b, p, Invalid);
            return;
        }
        for (float v : b.vp)
            if (!std::isfinite(v)) {
                latest(b, p, Invalid);
                return;
            }
        if (&a == &b || a.epoch != b.epoch || !std::isfinite(a.clockMs) || b.clockMs <= a.clockMs) {
            latest(b, p, Fresh);
            return;
        }
        for (float v : a.vp)
            if (!std::isfinite(v)) {
                latest(b, p, Invalid);
                return;
            }
        if (!x.fill(a)) {
            latest(b, p, Invalid);
            return;
        }
        for (int i = 0; i < (int)a.roots.size(); i++) {
            int j = y.find(b, a.roots[i]);
            x.mate[i] = j;
            if (j >= 0) y.mate[j] = i;
        }
        float h[12]{};
        if (!transform(a.vp, b.vp, h)) {
            latest(b, p, Invalid);
            return;
        }
        const double dx = W * .5 * h[8], dy = H * -.5 * h[9], scale = magnification(h);
        int why = decide(a, b, dx, dy, scale, x, y);
        double t = std::clamp(fraction, 0., 1.);
        if ((why != Normal && why != Recovery) || t >= 1.) {
            latest(b, p, why);
            return;
        }
        double advance = t;
        // Pure horizontal motion only. Never use future samples or an interior ground truth.
        if (!catching && std::abs(dx) > .3 && std::abs(dy) < .3 && std::abs(scale - 1) < .001 && why != Recovery) {
            // Calibrated horizontal edge pan at the reference width. Preserve both endpoints.
            const double T = (b.clockMs - a.clockMs) * .001, D = std::abs(dx), end = (925. * W / 1920.) * T;
            const double s = std::expm1(-7.2 * t * T) / std::expm1(-7.2 * T);
            advance = std::clamp((end * t + (D - end) * s) / D, 0., 1.);
        }
        p.reason = why;
        p.t = (float)t;
        p.useLatest = false;
        for (int i = 0; i < 16; i++)
            p.vp[i] = (float)mix(a.vp[i], b.vp[i], advance);
        if (!transform(p.vp, a.vp, p.ha) || !transform(p.vp, b.vp, p.hb)) {
            latest(b, p, Invalid);
            return;
        }
        p.dx = p.hb[8] * (W * .5f);
        p.dy = p.hb[9] * (H * -.5f);
        p.scale = (float)magnification(p.hb);
        bool second = t >= .5;
        const Frame &primary = second ? b : a, &other = second ? a : b;
        const Map &pm = second ? y : x, &om = second ? x : y;
        auto single = [&](const Root& r, bool source, bool selected) {
            const float* phase = source ? b.vp : a.vp;
            P k{}, old{}, z{};
            if (!project(phase, r, k) || !project(source ? a.vp : b.vp, r, old) || !project(p.vp, r, z))
                return false;
            if (!selected && inside(old.x, old.y)) return true;
            tile(p, r, nullptr, source, {z.x + r.u - k.x, z.y + r.v - k.y});
            return true;
        };
        // Retain the chosen source's order. Insert opposite-only edge groups just
        // before the next common anchor, in that opposite endpoint's own order.
        int cursor = 0;
        auto upto = [&](int j) {
            while (cursor < j) {
                int q = cursor++;
                if (om.mate[q] < 0 && !single(other.roots[q], !second, false)) return false;
            }
            return true;
        };
        for (int i = 0; i < (int)primary.roots.size(); i++) {
            const Root& r = primary.roots[i];
            int j = pm.mate[i];
            if (j < 0) {
                if (!single(r, second, true)) {
                    latest(b, p, Invalid);
                    return;
                }
                continue;
            }
            if (!upto(j)) {
                latest(b, p, Invalid);
                return;
            }
            const Root &o = other.roots[j], &f = second ? o : r, &g = second ? r : o;
            P l{}, u{}, v{};
            if (!project(a.vp, f, l) || !project(b.vp, g, u) ||
                !project(p.vp, mix(f.x, g.x, t), mix(f.y, g.y, t), mix(f.z, g.z, t), v)) {
                latest(b, p, Invalid);
                return;
            }
            tile(p, r, &o, second, {v.x + mix(f.u - l.x, g.u - u.x, t), v.y + mix(f.v - l.y, g.v - u.y, t)});
        }
        if (!upto((int)other.roots.size())) latest(b, p, Invalid);
    }
};
} // namespace perf::galaxy
