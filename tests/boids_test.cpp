// The flocking alone: limits, independence of frame rate and threads, no motion without time, cost.
#include "perf_boids.hpp"
#include <chrono>
#include <cstdio>
#include <random>
using namespace perf;
using namespace perf::boids;
struct Way { V3 c; float r, w, f; bool rest; };
static V3 At(const Way& w, float t) { return w.rest ? w.c : V3{w.c.x + w.r * std::cos(w.w * t + w.f), w.c.y, w.c.z + w.r * std::sin(w.w * t + w.f)}; }
static std::vector<Way> Ways(int n) {
    std::mt19937 g(7); std::uniform_real_distribution<float> u(0, 1); std::vector<Way> w(n);
    for (auto& x : w) x = {{u(g) * 600 - 300, 25 + 10 * u(g), u(g) * 600 - 300}, 20 + 60 * u(g), (u(g) < .5f ? -1 : 1) * (.6f + u(g)), 6.28f * u(g), u(g) < .1f};
    return w;
}
static Flock Fly(Pool& pool, const std::vector<Way>& w, const Params& q, float seconds, float dt, double* cost = nullptr, int* most = nullptr) {
    Flock f; f.crafts.resize(w.size());
    for (size_t i = 0; i < w.size(); ++i) Flock::Place(f.crafts[i], At(w[i], 0), (At(w[i], .01f) - At(w[i], 0)) * 100.f, (uint32_t)i);
    double total = 0; int frames = 0;
    for (int k = 1; k * dt <= seconds + 1e-4f; ++k) {
        const float t = k * dt; const auto a = std::chrono::steady_clock::now();
        f.Advance(pool, q, dt, [&](int i) { return At(w[i], t); }, [](int) { return true; }, [](int, V3, int, int) {});
        total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); ++frames;
        if (most) *most = std::max(*most, f.stepped);
    }
    if (cost) *cost = total / frames;
    return f;
}
static void Spread(const char* name, const Flock& f, const std::vector<Way>& w, float t) {
    std::vector<float> d, v; for (size_t i = 0; i < w.size(); ++i) d.push_back(Length(f.crafts[i].p - At(w[i], t))), v.push_back(Length(f.crafts[i].v));
    std::sort(d.begin(), d.end()); std::sort(v.begin(), v.end()); const size_t n = d.size();
    printf("%-26s off anchor p50 %.1f p95 %.1f max %.1f   speed p5 %.0f p50 %.0f max %.0f\n", name, d[n / 2], d[n * 95 / 100], d[n - 1], v[n / 20], v[n / 2], v[n - 1]);
}
int main() {
    int bad = 0; auto check = [&](bool ok, const char* what) { if (!ok) ++bad; printf("%s %s\n", ok ? "ok  " : "FAIL", what); };
    Pool one, many; many.Start(11); Params q;
    // the pool itself
    { std::vector<int> hit(100001); for (int r = 0; r < 2000; ++r) many.For((int)hit.size() - r, 1 + r % 700, [&](int a, int b, int) { for (int i = a; i < b; ++i) ++hit[i]; });
      bool ok = true; for (int i = 0; i < (int)hit.size() - 2000; ++i) ok &= hit[i] == 2000; check(ok, "pool: every index once per job");
      check(!many.For(100, 1, [](int a, int, int) { if (a == 50) *(volatile int*)0 = 1; }), "pool: a fault is reported, the rest still runs");
      check(many.For(100, 1, [](int, int, int) {}), "pool: usable afterwards"); }
    const auto w = Ways(33000);
    const Flock a = Fly(one, w, q, 3, 1 / 30.f), b = Fly(many, w, q, 3, 1 / 30.f);
    check(!memcmp(a.crafts.data(), b.crafts.data(), a.crafts.size() * sizeof(Craft)), "same result with 1 and 12 threads");
    for (float hz : {144.f, 60.f, 30.f, 10.f, 3.f}) {
        double ms; int most = 0; const Flock f = Fly(many, w, q, 4, 1 / hz, &ms, &most); char s[40]; snprintf(s, sizeof s, "%.0f fps, %.2f ms/frame", hz, ms); Spread(s, f, w, 4);
        bool in = true, fin = true; for (size_t i = 0; i < w.size(); ++i) { const float d = Length(f.crafts[i].p - f.crafts[i].a0); fin &= std::isfinite(d) && std::isfinite(f.crafts[i].v.x) && std::isfinite(f.crafts[i].up.x); in &= d < q.leash * 1.6f; }
        check(fin, "finite"); check(in, "within the limit (plus one frame)");
    }
    { Flock f = Fly(many, w, q, 1, 1 / 60.f); const auto keep = f.crafts; for (int k = 0; k < 50; ++k) f.Advance(many, q, 0, [&](int i) { return At(w[i], 1); }, [](int) { return true; }, [](int, V3, int, int) {});
      check(!memcmp(keep.data(), f.crafts.data(), keep.size() * sizeof(Craft)), "paused: nothing moves"); }
    { // smoothness: turn per step and jump per step
      Flock f; f.crafts.resize(w.size()); for (size_t i = 0; i < w.size(); ++i) Flock::Place(f.crafts[i], At(w[i], 0), {30, 0, 0}, (uint32_t)i);
      float turn = 0, jump = 0; for (int k = 1; k <= 150; ++k) { f.Advance(many, q, kStep * 1.0001f, [&](int i) { return At(w[i], k * kStep); }, [](int) { return true; }, [](int, V3, int, int) {});
        if (k > 30) for (auto& c : f.crafts) { turn = std::max(turn, std::acos(std::clamp(Dot(Unit(c.v, {}), Unit(c.v0, {})), -1.f, 1.f)) * 57.3f / kStep); jump = std::max(jump, Length(c.p - c.p0) / kStep); } }
      printf("largest turn %.0f deg/s, largest speed on screen %.0f\n", turn, jump); check(turn <= q.turn * 2.55f, "turn limit (it widens up to 2.5 times with the pace of the anchor)"); }
    // squadrons on a large circle, as round a carrier: how steady the paths are, how far the hulls roll
    for (float speed : {60.f, 150.f, 350.f}) for (int loose = 0; loose < 2; ++loose) {
        Params r = q; if (loose) r.spacing = 9, r.alignment = 3;
        const int n = 6000; std::mt19937 g(3); std::uniform_real_distribution<float> u(-1, 1); std::vector<V3> off(n); for (auto& o : off) o = {u(g) * 9, u(g) * 4, u(g) * 9};
        const auto at = [&](int i, float t) { const float f = (i / 12) * .7f + t * speed / 150.f; return V3{150 * std::cos(f) + off[i].x, 30.f + off[i].y + (i / 12) % 40 * 40.f, 150 * std::sin(f) + off[i].z}; };
        Flock f; f.crafts.resize(n); for (int i = 0; i < n; ++i) Flock::Place(f.crafts[i], at(i, 0), (at(i, .01f) - at(i, 0)) * 100.f, (uint32_t)i);
        std::vector<V3> last(n); std::vector<float> wig, bank, gone; double shake = 0; long count = 0;
        for (int k = 1; k <= 240; ++k) { f.Advance(many, r, kStep * 1.0001f, [&](int i) { return at(i, k * kStep); }, [](int) { return true; }, [](int, V3, int, int) {});
            for (int i = 0; i < n; ++i) { const auto& c = f.crafts[i]; const V3 d = Unit(c.v, {}) - Unit(c.v0, {}); if (k > 90) { shake += Length(d - last[i]) * 57.3f / kStep; ++count; if (k % 30 == 0) bank.push_back(std::acos(std::clamp(c.up.y, -1.f, 1.f)) * 57.3f), gone.push_back(Length(c.p - at(i, k * kStep))); } last[i] = d; } }
        std::sort(bank.begin(), bank.end()); std::sort(gone.begin(), gone.end());
        printf("squadrons at %3.0f, %s  shake %.1f deg/s per step   roll p50 %.0f p95 %.0f max %.0f   off anchor p50 %.1f p95 %.1f\n", speed, loose ? "loose  " : "default", shake / count, bank[bank.size() / 2], bank[bank.size() * 95 / 100], bank.back(), gone[gone.size() / 2], gone[gone.size() * 95 / 100]);
        check(bank[bank.size() * 95 / 100] <= 48.f, "the hulls do not lie on their side");
    }
    printf("%d failed\n", bad); return bad;
}
