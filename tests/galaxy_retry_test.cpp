// CPU-only. The clocks below are synthetic; there is no swap chain, Present or sleep.
#include "galaxy/preparation.hpp"
#include "galaxy/compositor.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {
using namespace perf;
using namespace perf::galaxy;
using state::Id;
using state::Level;

void require(bool good, int line) {
    if (!good) {
        std::fprintf(stderr, "galaxy retry check failed at %d\n", line);
        std::exit(1);
    }
}
#define CHECK(x) require(!!(x), __LINE__)

void status(Id id, Level level, uint64_t count, const char* reason = nullptr) {
    const auto s = state::Read(id);
    CHECK(s.level == level && s.count == count);
    if (reason) CHECK(s.reason && !std::strcmp(s.reason, reason));
}

void shaderClock() {
    ShaderBytes compute, compose;
    ShaderStartup s;
    int cs = 0, ps = 0;
    auto pack = [&] {
        compute.build([&](auto& bytes) -> HRESULT {
            ++cs;
            if (cs == 1) return E_OUTOFMEMORY;
            bytes.push_back(1);
            return S_OK;
        });
        return compute.result;
    };
    auto draw = [&] {
        compose.build([&](auto& bytes) -> HRESULT {
            ++ps;
            bytes.push_back(2);
            if (ps == 1) throw std::bad_alloc{};
            if (ps == 2) return E_OUTOFMEMORY;
            return S_OK;
        });
        return compose.result;
    };
    constexpr uint64_t t = 500;
    auto run = [&](uint64_t ms) { return s.prepare(7, t + ms, pack, draw); };
    CHECK(!run(0) && s.pending == 7 && cs == 1 && ps == 0);
    status(Id::GalaxyShader, Level::Waiting, 1, "compute shader: out of memory");
    CHECK(!run(4999) && cs == 1 && ps == 0);
    CHECK(!run(5000) && cs == 2 && ps == 1 && compose.bytes.empty());
    status(Id::GalaxyShader, Level::Waiting, 2, "composition shader: out of memory");
    CHECK(!run(24999) && ps == 1);
    CHECK(!run(25000) && ps == 2 && compose.bytes.empty());
    CHECK(!run(84999) && ps == 2);
    CHECK(run(85000) && ps == 3 && cs == 2 && !s.pending);
    status(Id::GalaxyShader, Level::Normal, 3);
    CHECK(run(90000) && ps == 3 && cs == 2);
    CHECK(compute.bytes.size() == 1 && compose.bytes.size() == 1);

    // Compile the real embedded composition program once, on this test thread.
    CHECK(Composer::prepare() == S_OK);
    CHECK(Composer::prepare() == S_OK);
}

void shaderStop() {
    ShaderStartup s;
    int n = 0;
    auto oom = [&] { ++n; return E_OUTOFMEMORY; };
    auto ok = [] { return S_OK; };
    for (uint64_t t : {0, 5000, 25000, 85000}) CHECK(!s.prepare(3, t, ok, oom));
    CHECK(!s.pending && s.retry.exhausted() && !s.prepare(3, 999999, ok, oom) && n == 4);
    status(Id::GalaxyShader, Level::Locked, 7, "shader memory retries exhausted");
    s.cancel(); // explicit off clears only a transient generation
    CHECK(!s.prepare(3, 1000000, oom, ok) && s.pending == 3);
    s.cancel(); // off during a pending retry must also disarm Service
    CHECK(!s.pending && s.retry.failures() == 0);
    status(Id::GalaxyShader, Level::Normal, 8);
    ShaderBytes bad;
    int errors = 0;
    auto broken = [&] {
        bad.build([&](auto&) { ++errors; return E_FAIL; });
        return bad.result;
    };
    CHECK(!s.prepare(3, 1000010, ok, broken) && s.permanent);
    s.cancel();
    CHECK(!s.prepare(3, 2000000, ok, broken) && !s.pending);
    CHECK(FAILED(broken()) && errors == 1);
    status(Id::GalaxyShader, Level::Locked, 9, "composition shader compilation");
}

struct Fake {
    int* ptr{};
    int* Get() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
    Fake& operator=(int* value) { ptr = value; return *this; }
};

void pinClock() {
    int base = 0, ext = 0, foreign = 0, n = 0;
    PinInterfaces<Fake, Fake> gate;
    auto probe = [&](int* p, Fake& candidate) -> HRESULT {
        CHECK(p == &base);
        ++n;
        if (n == 1) return E_FAIL;  // no device
        if (n == 2) return S_OK;    // no extended interface despite success
        candidate = &ext;
        return n == 3 ? E_OUTOFMEMORY : S_OK;
    };
    for (const int t : {0, 1999, 2000, 9999, 10000, 39999}) {
        CHECK(!gate.acquire(&base, t, probe));
        CHECK(!gate.native && !gate.c);
        CHECK(n == (t < 2000 ? 1 : t < 10000 ? 2 : 3));
        status(Id::PinDevice, Level::Waiting, n, "pin device query failed");
    }
    CHECK(gate.acquire(&base, 40000, probe) && gate.native.Get() == &base && gate.c.Get() == &ext);
    CHECK(gate.acquire(&base, 40001, probe) && !gate.acquire(&foreign, 40001, probe) && n == 4);
    status(Id::PinDevice, Level::Normal, 3);

    PinInterfaces<Fake, Fake> stop;
    auto fail = [&](int*, Fake&) { ++n; return E_FAIL; };
    for (const int t : {0, 2000, 10000, 40000, 90000}) CHECK(!stop.acquire(&base, t, fail));
    CHECK(n == 8 && stop.retry.exhausted() && !stop.native && !stop.c);
    status(Id::PinDevice, Level::Locked, 7, "pin device retries exhausted");
    PinInterfaces<Fake, Fake> refused;
    auto missing = [&](int*, Fake&) { ++n; return DXGI_ERROR_UNSUPPORTED; };
    CHECK(!refused.acquire(&base, 0, missing) && !refused.acquire(&base, 90000, missing));
    CHECK(n == 9 && refused.unsupported && !refused.native && !refused.c);
    status(Id::PinDevice, Level::Locked, 8, "pin device or offsets unavailable");
}
} // namespace

int main() {
    shaderClock();
    shaderStop();
    pinClock();
    std::puts("galaxy_retry_test: shader + pin recovery, exhaustion, permanent failures and status ok");
}
