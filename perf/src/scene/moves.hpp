#pragma once
// What the scene thread changes of a frame each time it plays it: where the objects are and where the camera is.
#include "tape.hpp"
#include "../../include/perf_exhaust_math.hpp"
#include "../../include/perf_pool.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <xmmintrin.h>

namespace perf::scene {

inline void Multiply(const float* a, const float* b, float* o) {   // rows of a times b
    for (int r = 0; r < 4; ++r) {
        __m128 s = _mm_mul_ps(_mm_set1_ps(a[r * 4]), _mm_loadu_ps(b));
        for (int k = 1; k < 4; ++k) s = _mm_add_ps(s, _mm_mul_ps(_mm_set1_ps(a[r * 4 + k]), _mm_loadu_ps(b + k * 4)));
        _mm_storeu_ps(o + r * 4, s);
    }
}
inline bool Invert(const float* m, float* o) {
    double a[4][8];
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 8; ++c) a[r][c] = c < 4 ? m[r * 4 + c] : c - 4 == r;
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r) if (std::abs(a[r][c]) > std::abs(a[p][c])) p = r;
        if (a[p][c] == 0) return false;
        if (p != c) for (int k = 0; k < 8; ++k) std::swap(a[p][k], a[c][k]);
        const double d = 1 / a[c][c];
        for (double& x : a[c]) x *= d;
        for (int r = 0; r < 4; ++r) if (r != c) { const double f = a[r][c]; if (f) for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k]; }
    }
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) o[r * 4 + c] = (float)a[r][c + 4];
    return true;
}
inline float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// A matrix between two: the place goes straight, the axes turn and keep the length they should have.
inline void Between(const float* a, const float* b, float t, float* o) {
    const __m128 k = _mm_set1_ps(t);
    for (int r = 0; r < 4; ++r) {
        const __m128 x = _mm_loadu_ps(a + r * 4), y = _mm_loadu_ps(b + r * 4);
        _mm_storeu_ps(o + r * 4, _mm_add_ps(x, _mm_mul_ps(_mm_sub_ps(y, x), k)));
    }
    for (int r = 0; r < 3; ++r) {
        const float have = Dot(o + r * 4, o + r * 4);
        const float la = Dot(a + r * 4, a + r * 4), lb = Dot(b + r * 4, b + r * 4);
        const float want = std::sqrt(la) + (std::sqrt(lb) - std::sqrt(la)) * t;
        if (have > 1e-20f) { const float f = want / std::sqrt(have); o[r * 4] *= f, o[r * 4 + 1] *= f, o[r * 4 + 2] *= f; }
    }
}

class Moves {
    struct alignas(16) Pose { float from[16], to[16]; double age_from, age_to; bool moves; };
    struct Slot { uint64_t key; uint32_t at, stamp; };
    struct Index {
        std::vector<Slot> slots = std::vector<Slot>(1 << 10);
        uint32_t stamp = 1;
        size_t n = 0;
        Slot* Find(uint64_t key) {
            const size_t mask = slots.size() - 1;
            for (size_t i = (key ^ key >> 32) * 0x9E3779B97F4A7C15ull >> 20 & mask;; i = (i + 1) & mask)
                if (slots[i].stamp != stamp || slots[i].key == key) return &slots[i];
        }
        void Start(size_t expected) {
            size_t want = slots.size();
            while (want < expected * 2 + 16) want *= 2;
            if (want != slots.size()) slots.assign(want, {}), stamp = 0;
            ++stamp;
        }
    } index_[2];
    std::vector<Pose> poses_[2];
    // of a trail: how many of its cross sections are out yet. Those behind stay where they are, the newest come out as the craft gets there
    struct Tail { float last[3]; int sections; float from, to; };
    std::vector<Tail> tails_[2];
    Index tail_index_[2];
    struct Vertex { float p[3]; uint32_t rest[2]; };
    int now_ = 0;
    std::vector<std::vector<uint32_t>> which_;   // per buffer of the frame: 1 + the pose of each element, 0 = as handed over
    const Tape* tape_ = nullptr;
    static void Read(const Bodies& b, const uint8_t* e, float* m, double& age) {
        if (b.kind == kMatrices) { memcpy(m, e, 64), age = 0; return; }
        const auto& r = *(const exhaust::Record*)e;
        const float* rows[3] = {r.a, r.b, r.c};
        for (int k = 0; k < 3; ++k) memcpy(m + k * 4, rows[k], 12), m[k * 4 + 3] = 0, m[12 + k] = rows[k][3];
        m[15] = 1, age = r.whole + (double)r.part;
    }
    static float Share(float v, float to) { return v < 0 ? 0 : v > to ? to : v; }
    void NextTails(const Tape& t, float a) {
        const int now = now_, old = now ^ 1;
        auto& tails = tails_[now];
        tails.resize(t.pieces.size());
        tail_index_[now].Start(t.pieces.size());
        for (const Bodies& b : t.bodies) {
            if (b.kind != kStrips) continue;
            const auto* v = (const Vertex*)b.data;
            for (int i = b.n; i < b.n + b.stride; ++i) {
                const Piece& p = t.pieces[i];
                Tail& x = tails[i];
                x.sections = p.n / 2;
                memcpy(x.last, v[p.start + p.n - 1].p, 12);
                x.to = x.from = (float)(x.sections - 1);
                Slot* s = tail_index_[now].Find(p.key);
                *s = {p.key, (uint32_t)i, tail_index_[now].stamp};
                const Slot* o = tail_index_[old].Find(p.key);
                if (o->stamp != tail_index_[old].stamp) continue;
                const Tail& y = tails_[old][o->at];
                int fresh = 0;   // the sections that came since: behind what was the last one
                while (fresh < x.sections && memcmp(v[p.start + (x.sections - fresh) * 2 - 1].p, y.last, 12)) ++fresh;
                if (fresh == x.sections) continue;   // all of it is new: another craft at the same address
                const float seen = y.from + (y.to - y.from) * a;
                x.from = Share((float)(x.sections - 1 - fresh) - (y.to - seen), x.to);
            }
        }
    }
    void FillTails(const Tape& t, const Bodies& b, const Cmd& c, void* to, int from, int end) const {   // these pieces, each with what joins it to the one before
        const auto* v = (const Vertex*)c.q;
        auto* o = (Vertex*)to;
        const auto of = [&](int i, int k) {   // vertex k of a piece as it is seen now
            const Piece& p = t.pieces[i];
            const Tail& x = tails_[now_][i];
            const float tip = x.from + (x.to - x.from) * alpha;
            const int whole = (int)tip;
            Vertex r = v[p.start + k];
            if (k / 2 > whole) {
                const Vertex &m = v[p.start + whole * 2 + (k & 1)], &n = v[p.start + std::min(whole + 1, x.sections - 1) * 2 + (k & 1)];
                for (int d = 0; d < 3; ++d) r.p[d] = m.p[d] + (n.p[d] - m.p[d]) * (tip - whole);
            }
            return r;
        };
        for (int i = b.n + from; i < b.n + end; ++i) {
            const Piece& p = t.pieces[i];
            const Tail& x = tails_[now_][i];
            if (i > b.n) {
                const Piece& q = t.pieces[i - 1];
                const Vertex last = of(i - 1, q.n - 1), first = of(i, 0);
                for (int at = q.start + q.n; at < p.start; ++at) o[at] = at + 1 < p.start ? last : first;
            }
            const int still = std::min(p.n, ((int)(x.from + (x.to - x.from) * alpha) + 1) * 2);
            memcpy(o + p.start, v + p.start, (size_t)still * sizeof(Vertex));
            for (int k = still; k < p.n; ++k) o[p.start + k] = of(i, k);
        }
    }
public:
    float alpha = 1;
    Pool pool;   // the scene thread's own; the plugin's other one belongs to the game's thread
    float jump = 60;   // farther than this between two frames is not a movement; set for each from the time between them
    // A new frame has come while the last one was shown `a` of the way: everything goes on from where it is seen now.
    void Next(const Tape& t, float a) {
        const int old = now_, now = now_ ^= 1;
        auto& poses = poses_[now];
        size_t n = 0;
        for (const Bodies& b : t.bodies) if (b.kind != kStrips) n += b.n;
        index_[now].Start(n);
        which_.resize(std::max(which_.size(), t.bodies.size()));
        size_t made = 0;
        for (size_t k = 0; k < t.bodies.size(); ++k) {
            const Bodies& b = t.bodies[k];
            if (b.kind == kStrips) continue;
            auto& w = which_[k];
            w.assign(b.n, 0);
            for (int i = 0; i < b.n; ++i) {
                const uint64_t key = b.keys[i];
                if (!key) continue;
                Slot* s = index_[now].Find(key);
                if (s->stamp != index_[now].stamp) *s = {key, (uint32_t)made++, index_[now].stamp}, w[i] = kFirst;
                w[i] |= s->at + 1;
            }
        }
        if (poses.size() < made) poses.resize(made + made / 4);
        for (int pass = 0; pass < 2; ++pass)   // the second for what is drawn twice: in the shadows as well
            for (size_t k = 0; k < t.bodies.size(); ++k) {
                const Bodies& b = t.bodies[k];
                if (b.kind == kStrips) continue;
                auto& w = which_[k];
                pool.For(b.n, 1024, [&](int from, int to, int) {
                    for (int i = from; i < to; ++i) {
                        if (!w[i] || pass && w[i] & kFirst) continue;
                        const uint8_t* e = (const uint8_t*)b.data + (size_t)i * b.stride;
                        if (pass) { float x[16]; double age; Read(b, e, x, age); if (memcmp(x, poses[w[i] - 1].to, 64)) w[i] = 0; continue; }
                        if (w[i] & kFirst) One(poses[(w[i] & ~kFirst) - 1], b, e, b.keys[i], old, a);
                    }
                });
            }
        for (auto& w : which_) for (uint32_t& x : w) x &= ~kFirst;
        NextTails(t, a);
        tape_ = &t;
    }
private:
    static constexpr uint32_t kFirst = 0x80000000;
    void One(Pose& p, const Bodies& b, const uint8_t* e, uint64_t key, int old, float a) {
        double age;
        Read(b, e, p.to, age);
        p.moves = false, p.age_from = p.age_to = age;
        const Slot* o = index_[old].Find(key);
        if (o->stamp != index_[old].stamp) return;
        const Pose& q = poses_[old][o->at];
        if (q.moves) Between(q.from, q.to, a, p.from); else memcpy(p.from, q.to, 64);
        if (const double was = q.age_from + (q.age_to - q.age_from) * a; was <= age && age - was < 2) p.age_from = was;
        const float d[3] = {p.to[12] - p.from[12], p.to[13] - p.from[13], p.to[14] - p.from[14]};
        const float far2 = Dot(d, d);
        bool turned = false;
        for (int r = 0; r < 3; ++r) turned |= Dot(p.from + r * 4, p.to + r * 4) < 0;
        p.moves = far2 <= jump * jump && !turned && (memcmp(p.from, p.to, 64) || p.age_from != age);
    }
public:
    void Fill(const Tape& t, const Cmd& c, void* to) {
        const Bodies& b = t.bodies[c.e];
        if (tape_ != &t || alpha >= 1) { memcpy(to, c.q, c.a); return; }
        if (b.kind == kStrips) { pool.For(b.stride, 2048, [&](int from, int end, int) { FillTails(t, b, c, to, from, end); }); return; }
        const auto& w = which_[c.e];
        uint8_t* o = (uint8_t*)to;
        const uint8_t* s = (const uint8_t*)c.q;
        pool.For(b.n, 2048, [&](int first, int end, int) {
        int i = first;
        const auto still = [&](int k) { return !w[k] || !poses_[now_][w[k] - 1].moves; };
        while (i < end) {
            int j = i;
            while (j < end && still(j)) ++j;
            if (j > i) memcpy(o + (size_t)i * b.stride, s + (size_t)i * b.stride, (size_t)(j - i) * b.stride);
            for (; j < end && !still(j); ++j) {
                const Pose& p = poses_[now_][w[j] - 1];
                alignas(16) float m[16];
                Between(p.from, p.to, alpha, m);
                if (b.kind == kFlames) {
                    exhaust::Record r = *(const exhaust::Record*)(s + (size_t)j * b.stride);
                    float* rows[3] = {r.a, r.b, r.c};
                    for (int k = 0; k < 3; ++k) memcpy(rows[k], m + k * 4, 12), rows[k][3] = m[12 + k];
                    const double age = p.age_from + (p.age_to - p.age_from) * alpha;
                    r.whole = (uint32_t)age, r.part = std::min((float)(age - r.whole), 0x1.fffffep-1f);
                    memcpy(o + (size_t)j * b.stride, &r, sizeof r);
                    continue;
                }
                memcpy(o + (size_t)j * b.stride, m, 64), memcpy(o + (size_t)j * b.stride + 64, s + (size_t)j * b.stride + 64, b.stride - 64);
            }
            i = j;
        }
        });
        const size_t done = (size_t)b.n * b.stride;
        if (done < c.a) memcpy(o + done, s + done, c.a - done);
    }
};

// ---- the camera
// What a constant buffer has of it, in bits of Cmd::e: 1 = the view-projection first, 2 = its inverse first; then four bits for
// each of the five vectors that follow: 1 place, 2 right, 3 up, 4 look, +8 the other way round.
class CameraPath {
    Camera from_, to_;
    bool moves_ = false;
    static void Compose(Camera& c) {   // from inv_view (three axes and the place) and proj
        const float *r = c.inv_view, *u = r + 4, *l = r + 8, *p = r + 12;
        for (int i = 0; i < 3; ++i) c.view[i * 4] = r[i], c.view[i * 4 + 1] = u[i], c.view[i * 4 + 2] = l[i], c.view[i * 4 + 3] = 0;
        c.view[12] = -Dot(p, r), c.view[13] = -Dot(p, u), c.view[14] = -Dot(p, l), c.view[15] = 1;
        memcpy(c.position, p, 12);
        Multiply(c.view, c.proj, c.vp);
    }
    static void Mix(const Camera& a, const Camera& b, float t, Camera& o) {
        o = b;
        if (t >= 1) return;
        float* m = o.inv_view;
        for (int i = 0; i < 16; ++i) m[i] = a.inv_view[i] + (b.inv_view[i] - a.inv_view[i]) * t;
        const auto unit = [](float* v) { const float l = std::sqrt(Dot(v, v)); if (l > 0) v[0] /= l, v[1] /= l, v[2] /= l; };
        float *r = m, *u = m + 4, *l = m + 8;
        unit(l);
        const float k = Dot(r, l);
        for (int i = 0; i < 3; ++i) r[i] -= k * l[i];
        unit(r);
        float x[3] = {l[1] * r[2] - l[2] * r[1], l[2] * r[0] - l[0] * r[2], l[0] * r[1] - l[1] * r[0]};
        const float s = Dot(x, u) < 0 ? -1.f : 1.f;
        for (int i = 0; i < 3; ++i) u[i] = x[i] * s;
        Compose(o);
    }
public:
    Camera key, now;
    float inverse[16];
    bool exact = true;   // the frame's own camera
    void Next(const Camera& c, float a) {
        Camera at;
        const bool had = to_.good && c.good && to_.system == c.system;
        if (had) { if (moves_) Mix(from_, to_, a, at); else at = to_; }
        from_ = at, to_ = key = c;
        moves_ = had && memcmp(at.inv_view, c.inv_view, 64);
        if (moves_) {   // a jump is no movement: farther than the camera is from the middle of things
            const float d[3] = {at.position[0] - c.position[0], at.position[1] - c.position[1], at.position[2] - c.position[2]};
            const float height = std::max(std::abs(at.position[1]), std::abs(c.position[1]));
            if (Dot(d, d) > height * height * 4 + 10000 || Dot(at.inv_view + 8, c.inv_view + 8) < .5f) moves_ = false;
        }
    }
    bool Moving() const noexcept { return moves_; }
    void At(float a) {
        exact = !(moves_ && a < 1);
        if (moves_) Mix(from_, to_, a, now); else now = to_;
        if (!exact && !Invert(now.vp, inverse)) exact = true, now = to_;
    }
    void Mark(Cmd& c) const {
        if (!key.good || c.a < 64 || c.stage & kBodiesIn) return;
        const float* f = (const float*)c.q;
        uint32_t bits = 0;
        if (!memcmp(f, key.vp, 64)) bits = 1;
        else if ([&] {   // its depth moved towards the eye, as for lines: that column is a sum of two of the matrix
            for (int r = 0; r < 4; ++r) if (memcmp(f + r * 4, key.vp + r * 4, 8) || f[r * 4 + 3] != key.vp[r * 4 + 3]) return false;
            double zz = 0, zw = 0, ww = 0, fz = 0, fw = 0;
            for (int r = 0; r < 4; ++r) { const double z = key.vp[r * 4 + 2], w = key.vp[r * 4 + 3], x = f[r * 4 + 2]; zz += z * z, zw += z * w, ww += w * w, fz += x * z, fw += x * w; }
            const double d = zz * ww - zw * zw;
            if (!(d > 1e-12 * zz * ww)) return false;
            const float p = (float)((fz * ww - fw * zw) / d), q = (float)((fw * zz - fz * zw) / d);
            if (!std::isfinite(p) || !std::isfinite(q)) return false;
            memcpy(&c.b, &p, 4), memcpy(&c.c, &q, 4);
            return true;
        }()) bits = 4;
        else if (c.a >= 80 && f[15] != 0 && std::abs(f[0]) + std::abs(f[4]) + std::abs(f[8]) > 0) {
            float m[16];
            Multiply(f, key.vp, m);
            // Test each component positively: max(error, NaN) would silently
            // accept packed colour words such as 0xffffffff as an inverse.
            for (int i = 0; i < 16; ++i) if (!(std::abs(m[i] - (i % 5 == 0)) < 2e-2f)) return;
            bits = 2;
        }
        if (!bits || !c.p) return;
        // kWrite includes vertex/index uploads. Query only a candidate, never
        // change geometry even when its prefix happens to match the camera.
        D3D11_BUFFER_DESC desc{};
        static_cast<ID3D11Buffer*>(c.p)->GetDesc(&desc);
        if (!(desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER)) return;
        for (uint32_t k = 0; k < 5 && 64 + k * 16 + 12 <= c.a; ++k) {
            const float* v = f + 16 + k * 4;
            const float* mine[4] = {key.position, key.inv_view, key.inv_view + 4, key.inv_view + 8};
            for (uint32_t i = 0; i < 4; ++i)
                for (int s = 1; s >= -1; s -= 2) {
                    if (!i && s < 0) continue;
                    const float d = std::abs(v[0] - s * mine[i][0]) + std::abs(v[1] - s * mine[i][1]) + std::abs(v[2] - s * mine[i][2]);
                    if (d < (i ? 1e-4f : 1e-3f * (1 + std::abs(mine[0][0]) + std::abs(mine[0][1]) + std::abs(mine[0][2])))) { bits |= (i + 1 | (s < 0 ? 8u : 0u)) << (4 + k * 4); goto next; }
                }
        next:;
        }
        c.stage |= kCameraIn, c.e = bits;
    }
    void Fill(const Cmd& c, void* to) const {
        if (exact) { memcpy(to, c.q, c.a); return; }
        float v[36];
        const size_t n = std::min<size_t>(c.a, sizeof v);
        memcpy(v, c.q, n);
        memcpy(v, c.e & 5 ? now.vp : inverse, 64);
        if (c.e & 4) {
            float p, q;
            memcpy(&p, &c.b, 4), memcpy(&q, &c.c, 4);
            for (int r = 0; r < 4; ++r) v[r * 4 + 2] = p * now.vp[r * 4 + 2] + q * now.vp[r * 4 + 3];
        }
        for (uint32_t k = 0; k < 5; ++k) {
            const uint32_t w = c.e >> (4 + k * 4) & 15;
            if (!w) continue;
            const float* m = (w & 7) == 1 ? now.position : now.inv_view + ((w & 7) - 2) * 4;
            for (int i = 0; i < 3; ++i) v[16 + k * 4 + i] = w & 8 ? -m[i] : m[i];
        }
        memcpy(to, v, n);
        if (c.a > n) memcpy((uint8_t*)to + n, (const uint8_t*)c.q + n, c.a - n);
    }
};
}  // namespace perf::scene
