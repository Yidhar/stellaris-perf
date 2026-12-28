// Offline tests, independent of the game, MinHook, DXGI and a graphics device.
#include "../perf/include/perf_mesh_retry.hpp"
#include <cstdio>
#include <cstring>

namespace {
using namespace perf;
namespace retry = perf::instances::mesh_retry;
using state::Id;
using state::Level;
int bad = 0;
#define CHECK(expr) do { if (!(expr)) { ++bad; std::printf("mesh retry line %d: %s\n", __LINE__, #expr); } } while (0)

void checkState(Id id, Level level, const char* why) {
    const auto s = state::Read(id);
    CHECK(s.level == level);
    if (why) CHECK(s.reason && !std::strcmp(s.reason, why));
}

void passTransitions() {
    retry::Pass pass;
    int enables = 0, disables = 0;
    bool available = true;
    auto change = [&](bool enable) { ++(enable ? enables : disables); return available; };
    CHECK(pass.sync(true, false, change) && pass.hooked && pass.trim(true));
    CHECK(pass.sync(false, false, change) && !pass.hooked);
    CHECK(pass.sync(true, false, change) && pass.hooked && !pass.trim(true));
    CHECK(enables == 2 && disables == 1); // no turret owner to repair a missing hook
    CHECK(pass.sync(false, true, change) && pass.hooked);
    CHECK(pass.sync(true, true, change) && pass.hooked);
    CHECK(pass.sync(false, true, change) && pass.hooked); // turret tables still draining
    CHECK(enables == 2 && disables == 1);
    available = false;
    CHECK(!pass.sync(false, false, change) && pass.hooked);
    checkState(Id::MeshPass, Level::Partial, "pass_disable");
    available = true;
    CHECK(pass.sync(false, false, change) && !pass.hooked);
    available = false;
    CHECK(!pass.sync(true, false, change) && !pass.hooked && !pass.locked);
    checkState(Id::MeshPass, Level::Partial, "pass_reenable");
    available = true;
    CHECK(pass.sync(true, false, change) && pass.hooked && !pass.trim(true));
    checkState(Id::MeshPass, Level::Normal, nullptr);
    retry::Pass first;
    available = false;
    CHECK(!first.sync(true, false, change) && first.locked);
    const auto before = enables;
    available = true;
    CHECK(!first.sync(true, false, change) && before == enables);
    checkState(Id::MeshPass, Level::Locked, "pass_enable");
}

void threadStarts() {
    retry::Starts book;
    resource::Retry a, b;
    auto baseline = state::Read(Id::MeshThread).count;
    CHECK(book.failed(a, 10));
    checkState(Id::MeshThread, Level::Waiting, "thread_create");
    CHECK(book.failed(b, 11));
    CHECK(!a.due(2009) && a.due(2010) && !b.due(2010));
    book.finish(a); // a started successfully; b is still pending
    CHECK(book.pending == 1 && !a.failures());
    checkState(Id::MeshThread, Level::Waiting, "thread_create");
    book.finish(b); // engine changed the pair before the wakeup
    CHECK(!book.pending && b.due(12));
    checkState(Id::MeshThread, Level::Normal, nullptr);
    CHECK(book.failed(b, 100));
    CHECK(book.failed(b, 2100));
    CHECK(!b.due(10099) && b.due(10100));
    CHECK(book.failed(b, 10100));
    CHECK(!b.due(40099) && b.due(40100));
    CHECK(!book.failed(b, 40100) && b.exhausted() && !b.due(UINT64_MAX));
    CHECK(!book.pending && state::Read(Id::MeshThread).count == baseline + 6);
    checkState(Id::MeshPair, Level::Partial, "thread_limit");
    book.finish(b); // Forget on a device or shader-generation change
    CHECK(!book.pending && b.due(40101));
}

struct FakeDevice {
    int refs = 0, checks = 0;
    bool supported = true;
    HRESULT result = S_OK;
    void Release() { --refs; }
    HRESULT CheckFeatureSupport(D3D11_FEATURE, D3D11_FEATURE_DATA_D3D11_OPTIONS* o, UINT) {
        ++checks;
        o->ConstantBufferOffsetting = supported;
        return result;
    }
};
struct FakeContext {
    FakeDevice* device;
    bool missing = false, noOutput = false;
    int gets = 0, queries = 0;
    HRESULT query = S_OK;
    void GetDevice(FakeDevice** p) { ++gets; if (!missing) { *p = device; ++device->refs; } }
    HRESULT QueryInterface(REFIID, void** p) {
        ++queries;
        if (SUCCEEDED(query) && !noOutput) *p = this;
        return query;
    }
};
void deviceQueries() {
    retry::Device gate;
    FakeDevice d;
    FakeContext c{&d};
    CHECK(gate.change(&c));
    FakeDevice* borrowed = nullptr;
    FakeContext* held = nullptr;
    auto probe = [&](uint64_t now) {
        const bool ok = gate.probe(&c, borrowed, held, now);
        CHECK(!d.refs);
        CHECK(ok ? (borrowed == &d && held == &c) : (!borrowed && !held));
        return ok;
    };
    c.missing = true;
    CHECK(!probe(100));
    checkState(Id::MeshDevice, Level::Waiting, "no_device");
    c.missing = false;
    CHECK(!probe(2099) && c.gets == 1);
    d.result = E_OUTOFMEMORY;
    CHECK(!probe(2100) && !c.queries);
    checkState(Id::MeshDevice, Level::Waiting, "feature_query");
    d.result = S_OK;
    c.query = DXGI_ERROR_WAS_STILL_DRAWING;
    CHECK(!probe(10099) && !probe(10100) && c.gets == 3 && c.queries == 1);
    checkState(Id::MeshDevice, Level::Waiting, "interface_query");
    c.query = S_OK;
    CHECK(!probe(40099) && probe(40100) && c.gets == 4 && c.queries == 2);
    checkState(Id::MeshDevice, Level::Normal, nullptr);
    CHECK(state::Read(Id::MeshDevice).count == 3 && gate.retry.failures() == 0);
    borrowed = nullptr;
    held = nullptr;
    c.query = E_PENDING;
    CHECK(!probe(41000) && !probe(43000) && !probe(51000) && !probe(81000));
    CHECK(gate.retry.exhausted() && gate.refused);
    checkState(Id::MeshDevice, Level::Partial, "interface_query");
    CHECK(!gate.change(nullptr) && !gate.change(&c) && gate.retry.exhausted());
    const int before = c.gets;
    c.query = S_OK;
    CHECK(!probe(UINT64_MAX) && c.gets == before);
    FakeContext other{&d};
    CHECK(gate.change(&other) && !gate.refused && gate.retry.due(0));
    d.supported = false;
    CHECK(!probe(90000) && gate.refused && !gate.due(UINT64_MAX));
    checkState(Id::MeshDevice, Level::Partial, "offsets_unsupported");
    gate.reset();
    d.supported = true;
    c.query = E_NOINTERFACE;
    CHECK(!probe(90001) && gate.refused && !gate.due(UINT64_MAX));
    checkState(Id::MeshDevice, Level::Partial, "no_context1");
    gate.reset();
    c.query = S_OK;
    c.noOutput = true;
    CHECK(!probe(90002) && gate.refused);
    gate.reset();
    c.noOutput = false;
    d.result = E_INVALIDARG;
    CHECK(!probe(90003) && gate.refused && !gate.retry.failures());
    CHECK(!retry::temporary(E_FAIL) && !retry::temporary(DXGI_ERROR_UNSUPPORTED));
    CHECK(!retry::temporary(DXGI_ERROR_DEVICE_REMOVED) && !retry::temporary(DXGI_ERROR_DEVICE_HUNG));
}
} // namespace

int main() {
    passTransitions();
    threadStarts();
    deviceQueries();
    std::printf("mesh retry: %d errors\n", bad);
    return bad != 0;
}
