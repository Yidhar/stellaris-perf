// No device or game. Record the actual BindItems/Flush and Fleet::Hulls calls,
// with a buffer ending exactly at the last object (no allocation slack).
#include "perf_instances.cpp"
#include "scene/recorder.hpp"
#include "scene/fleet.hpp"

#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

// The other modules called by perf_instances.cpp are absent from this test.
namespace perf {
void Log(const char*, ...) {}
std::wstring LogDirectory() { return {}; }
Pool& Threads() { static Pool pool; return pool; }
namespace exhaust {
void ShaderText(void*, const char*) {}
void Anew() {}
}
namespace scene {
std::atomic<bool> recording{false};
void Rewritten(unsigned&, bool, void*) noexcept {}
void* Real(void* p) { return p; }
uint64_t* Keys(void*, int, int, Kind) { return nullptr; }
}
namespace fleet { void Hulls(int, int, int, int, uint32_t, bool) { std::abort(); } }
namespace turrets {
bool Any() { return false; }
Group Of(uintptr_t) { return {}; }
void Look(const Group&) {}
void Worlds(const Group&, int, int, char*, int, const void*) {}
void Names(const Group&, int, int, uint64_t*) {}
}
}

namespace perf::instances {
static_assert(kElement == 256 && kInstances == 256);
static void Mesh(scene::Recorder& c, ID3D11Buffer* buffer, int first, int count, bool joined) {
    Program ready;
    ready.state = kReady;
    g_context = g_context1 = &c;
    g_large = buffer;
    g_variant = joined ? &ready : nullptr;
    g_ours = joined && count > 1;
    g_bound = -1;
    g_stages = 3;
    g_first = first;
    g_count = count;
    g_draw = [](Address, int, int, int) { g_context->DrawIndexed(6, 0, 0); };
    alignas(int) unsigned char engine[sdk::rt::Galaxy_indexCount + sizeof(int)]{};
    At<int>((Address)engine, sdk::rt::Galaxy_indexCount) = 6;
    Flush((Address)engine);
    g_variant = nullptr;
    g_large = nullptr;
    g_context = g_context1 = nullptr;
}
}

namespace {
using namespace perf;
using namespace perf::scene;

struct Buffer final : ID3D11Buffer {
    UINT bytes;
    explicit Buffer(UINT n) : bytes(n * 256) {}
    void STDMETHODCALLTYPE GetDesc(D3D11_BUFFER_DESC* d) override { *d = {}; d->ByteWidth = bytes; }
    void STDMETHODCALLTYPE GetType(D3D11_RESOURCE_DIMENSION* d) override { *d = D3D11_RESOURCE_DIMENSION_BUFFER; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    void STDMETHODCALLTYPE GetDevice(ID3D11Device**) override { std::abort(); }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    void STDMETHODCALLTYPE SetEvictionPriority(UINT) override {}
    UINT STDMETHODCALLTYPE GetEvictionPriority() override { return 0; }
};

static void Crafts(Recorder& c, Buffer& buffer, int first, int count, bool joined) {
    static_assert(fleet::kElement == 256 && fleet::kInstances == 256);
    fleet::Frame frame;
    auto cls = std::make_shared<fleet::Class>();
    cls->reach = 1e12f;
    cls->lods = 1;
    frame.classes = std::make_shared<std::vector<std::shared_ptr<const fleet::Class>>>(2, cls);
    frame.rows.resize(frame.rows_at = first + count);
    for (int i = 0; i < first + count; ++i) {
        auto& r = frame.rows[i];
        r.at = i;
        r.cls = i < first ? 0 : 1; // only the second class is drawn
        r.piece = -1;
        r.world[12] = float(i);
    }
    frame.Done();
    Fleet f;
    Pool pool; // only this thread
    f.Next(&frame, 1, 0, pool);
    f.Begin();
    auto& v = f.See({}, {}, 1, pool);
    CHECK(v.total == first + count);
    v.buffer = &buffer;
    v.room = buffer.bytes;
    gpu_trace::Counts counts{};
    f.Hulls({}, {0, 1, 0, 3, 6, joined}, {}, 1, nullptr, &c, pool, {counts, 0});
    CHECK(!counts.error && counts.discards == 1 && counts.discardBytes == buffer.bytes);
    CHECK(counts.draws == (joined ? (count + 255) / 256 : count) && counts.cb1 == counts.draws * 2);
    f.Drop();
}

static void Test(bool crafts, int first, int count, bool joined) {
    std::printf("%s first=%d count=%d instanced=%d\n", crafts ? "fleet" : "mesh", first, count, joined);
    Buffer buffer(first + count);
    Tape tape;
    Recorder c(nullptr, nullptr);
    c.tape = &tape;
    c.owner = GetCurrentThreadId();
    if (crafts) Crafts(c, buffer, first, count, joined);
    else instances::Mesh(c, &buffer, first, count, joined);

    UINT next = first, end = first + count, slots[kStages]{};
    bool filled = false;
    for (const Cmd& cmd : tape.cmds) {
        CHECK(next < end);
        if (cmd.op == kWrite) {
            CHECK(crafts && cmd.p == &buffer && cmd.q && cmd.a == buffer.bytes);
            filled = true;
            CHECK(static_cast<const float*>(cmd.q)[(end - 1) * 64 + 12] == float(end - 1));
        } else if (cmd.op == kConstants1) {
            CHECK(cmd.a == 1 && cmd.b == 1 && cmd.p && cmd.q && *static_cast<ID3D11Buffer**>(cmd.p) == &buffer);
            CHECK(cmd.stage == VS || cmd.stage == PS);
            const auto* range = static_cast<const UINT*>(cmd.q);
            const UINT at = range[0], size = range[1]; // in 16-byte registers
            CHECK(at % 16 == 0 && size % 16 == 0 && size <= 4096);
            CHECK(at == next * 16 && size > 0);
            CHECK((uint64_t(at) + size) * 16 <= buffer.bytes);
            slots[cmd.stage] = size / 16;
        } else {
            CHECK(cmd.op == (joined ? kDrawIndexedInstanced : kDrawIndexed));
            const UINT drawn = joined ? cmd.b : 1u;
            CHECK(drawn == (joined ? std::min(256u, end - next) : 1u));
            for (Stage s : {VS, PS}) {
                // SV_InstanceID restarts at zero, including the one-object tail.
                if (joined) CHECK(cmd.e == 0 && uint64_t(cmd.e) + drawn - 1 < slots[s]);
                CHECK(slots[s] == drawn);
                slots[s] = 0;
            }
            next += drawn;
        }
    }
    CHECK(filled == crafts && next == end);
}
}

int main() {
    for (bool crafts : {false, true}) {
        Test(crafts, 0, 256, true);
        Test(crafts, 0, 257, true);
        Test(crafts, 255, 257, true); // nonzero prefix, final draw at object 511
        Test(crafts, 511, 1, false);
    }
}
