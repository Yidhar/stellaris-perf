// Synthetic loss only: no driver reset, game, overlays or disk log required.
#include "perf_gpu_trace.hpp"

#include <d3d11.h>
#include <wrl/client.h>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <cstring>
#include <string>

using namespace perf::gpu_trace;
using Microsoft::WRL::ComPtr;
static int failures;
#define CHECK(x) do { if (!(x)) ++failures, std::printf("FAILED line %d: %s\n", __LINE__, #x); } while (0)

static unsigned refs(ID3D11Device* d) {
    d->AddRef();
    return d->Release();
}

static unsigned occurrences(const std::string& s, const char* key) {
    unsigned n = 0;
    for (auto i = s.find(key); i != s.npos; i = s.find(key, i + 1)) ++n;
    return n;
}

int main() {
    ComPtr<ID3D11Device> game, display;
    for (auto* d : {game.GetAddressOf(), display.GetAddressOf()}) {
        const auto hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                           D3D11_SDK_VERSION, d, nullptr, nullptr);
        if (FAILED(hr)) return std::printf("WARP failed: %08lX\n", (unsigned long)hr), 1;
    }
    // Mirror the DLL's flushed append stream. Remove only this test's new file
    // automatically, including when the test fails.
    char name[80];
    std::snprintf(name, sizeof name, "gpu_trace_test_%lu.tmp", GetCurrentProcessId());
    HANDLE file = CreateFileA(name, GENERIC_WRITE | GENERIC_READ, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 1;
    FILE* f = _fdopen(_open_osfhandle(intptr_t(file), _O_RDWR | _O_APPEND | _O_BINARY), "a+b");
    if (!f) return 1;
    std::fputs("before\r\n", f);
    std::fflush(f);
    SetLog(f);
    const auto start = std::ftell(f);
    const auto g = refs(game.Get()), d = refs(display.Get());
    SetDevice(Role::Scene, game.Get());
    SetDevice(Role::Capture, game.Get());
    SetDevice(Role::Display, display.Get());
    CHECK(refs(game.Get()) == g + 2 && refs(display.Get()) == d + 1);
    SetDevice(Role::Capture, nullptr);
    CHECK(refs(game.Get()) == g + 1);
    Progress(0, 9, 8);
    Progress(1, 42, 29);
    Progress(1, 43, 30);
    Progress(2, 44, 31);
    Progress(3, 45, 32);
    Progress(4, 99, 99);
    // Fill all tracks. A flood on any one must not evict the others.
    for (unsigned k = 0; k < unsigned(Track::Count); ++k) {
        if (Track(k) == Track::Device) continue;
        for (unsigned i = 0; i < PerTrack + 17; ++i)
            Step(Track(k), i < 17 ? "evicted" : "fill");
    }
    Step("scene.on");
    Step(Track::Capture, "capture.ready");
    Step(Track::Compile, "shader.compile");
    Step(Track::Create, "CreateBuffer.bytes", S_OK, 512);
    Step(Track::Create, "CreateTexture2D.wh", S_OK, (1920ull << 32) | 1080);
    Step(Track::Create, "CreateTexture2D.wh", E_FAIL, (1920ull << 32) | 1080);
    Step(Track::Create, "CreateTexture3D.wh", S_OK, UINT64_MAX);
    Step(Track::Shader, "shader.mesh.play");
    Step(Track::Borrow, "sync.lend");
    Step(Track::Submit, "scene.submit", 0, 42);
    for (unsigned i = 0; i < 20; ++i) {
        Sample(i, 9000, 1000 + i * 2000);
        Sample(999, 9000, 1001 + i * 2000); // an immediate re-entry is not another sample
        PresentBegin(Role::Scene, 1000 + i);
        PresentEnd(Role::Scene, DXGI_STATUS_OCCLUDED);
    }
    Sample(999, 0, 41000);
    Budget("pool.before", 3, 4);
    Budget("pool.after", 6ull << 30, 7ull << 30);
    Budget("no.budget", 0, 0);
    for (unsigned i = 0; i < Capacity + 17; ++i)
        Step(Track::Device, i < Capacity + 17 - PerTrack ? "evicted" : "device.call", S_OK, i);
    for (unsigned i = 1; i <= 256; ++i) {
        PlayBegin(i, 0);
        Cursor(76);
        Frame(i, {77, 32, 4, 6ull << 30, 5});
        PlayEnd(i, 76);
        PresentBegin(Role::Scene, i);
        PresentEnd(Role::Scene, S_OK);
    }
    PresentBegin(Role::Scene, 257);
    Sleep(45); // force a single slow success
    PresentEnd(Role::Scene, S_OK);
    for (unsigned i = 258; i < 260; ++i) {
        PresentBegin(Role::Scene, i);
        PresentEnd(Role::Scene, S_OK);
        PresentBegin(Role::Display, i);
        PresentEnd(Role::Display, S_OK);
    }
    imgui.frames=91; imgui.draws=210; imgui.swapped=70; imgui.startedInside=1;
    appendCross.Hit(121, 1240640);
    appendCross.Hit(999, 16);
    appendSplit.Hit(131, 4096);
    appendEarly.Hit(156, 80);
    PlayBegin(260, 0);
    Frame(260, {77, 32, 4, 6ull << 30, 5, 12, E_FAIL});
    PlayEnd(260, 76, E_FAIL);
    PresentBegin(Role::Scene, 260);
    PresentEnd(Role::Scene, DXGI_ERROR_DEVICE_REMOVED);
    PresentBegin(Role::Display, 261); // no return: preserve this and the prior completed run
    PlayBegin(260, 80); // same tape, different replay
    Cursor(89);
    CHECK(std::ftell(f) == start);
    Lost(Role::Scene, "synthetic", DXGI_ERROR_DEVICE_HUNG);
    CHECK(refs(game.Get()) == g && refs(display.Get()) == d);
    const long end = std::ftell(f);
    CHECK(end > start);
    Step("late");
    Budget("late.budget", 9, 10);
    Sample(999, 9000, 43000);
    Cursor(90);
    PlayEnd(260, 90);
    Frame(261, {});
    PresentEnd(Role::Display, S_OK);
    Memory("after.loss", game.Get());
    Lost(Role::Display, "duplicate", DXGI_ERROR_DEVICE_RESET);
    SetDevice(Role::Scene, nullptr);
    SetDevice(Role::Display, nullptr);
    CHECK(std::ftell(f) == end);
    std::fputs("after\r\n", f);
    std::fflush(f);
    std::rewind(f);
    std::string s(size_t(end) + 16, '\0');
    s.resize(std::fread(s.data(), 1, s.size(), f));
    std::fclose(f);
    CHECK(s.starts_with("before\r\n[") && s.ends_with("\r\nafter\r\n"));
    CHECK(s.find("loss role=scene at=synthetic hr=0x887A0006 (HUNG)") != s.npos);
    // The synthetic trigger must not be misreported as either device's reason.
    CHECK(s.find("imgui(frames=91 draws=210 swapped=70 started_inside=1)") != s.npos);
    CHECK(s.find("append.cross count=2 first_serial=121 bytes=1240640") != s.npos);
    CHECK(s.find("append.split count=1 first_serial=131 bytes=4096") != s.npos);
    CHECK(s.find("append.early count=1 first_serial=156 bytes=80") != s.npos);
    CHECK(s.find("game GetDeviceRemovedReason=0x00000000 (OK) driver=") != s.npos);
    CHECK(s.find("display GetDeviceRemovedReason=0x00000000 (OK) driver=") != s.npos);
    CHECK(s.find("gpu=capture submitted=9 completed=8") != s.npos);
    CHECK(s.find("gpu=playback submitted=43 completed=30") != s.npos);
    CHECK(s.find("gpu=scene.Present1 submitted=44 completed=31") != s.npos);
    CHECK(s.find("gpu=display.compose submitted=45 completed=32") != s.npos);
    CHECK(s.find("last_vram=pool.after local_bytes=6442450944 budget_bytes=7516192768") != s.npos);
    CHECK(s.find("pool.before hr=0x00000000 local_bytes=3 budget_bytes=4") != s.npos);
    CHECK(s.find("pool.after hr=0x00000000 local_bytes=6442450944 budget_bytes=7516192768") != s.npos);
    CHECK(s.find("readings after removal are unreliable") != s.npos);
    CHECK(occurrences(s, "gpu_trace: vram=pressure ") == 16);
    CHECK(s.find("vram=pressure local_bytes=4 budget_bytes=9000") != s.npos);
    CHECK(s.find("vram=pressure local_bytes=19 budget_bytes=9000") != s.npos);
    CHECK(s.find("local_bytes=999 ") == s.npos);
    CHECK(occurrences(s, "gpu_trace: frame=") == 16);
    CHECK(s.find("frame=241 ") == s.npos && s.find("frame=242 ") != s.npos);
    CHECK(s.find("frame=260 commands=77 draws=32 discard=4 discard_bytes=6442450944 cb1=5 error_at=12 hr=0x80004005") != s.npos);
    CHECK(s.find("cpu_play=active serial=260 at=89 replay=258") != s.npos);
    CHECK(s.find("last_play_error serial=260 replay=257 at=12 hr=0x80004005") != s.npos);
    CHECK(s.find("play.begin hr=0x00000000 detail=260 track=play") != s.npos);
    CHECK(s.find("play.end hr=0x00000000 detail=256 track=play") != s.npos);
    CHECK(occurrences(s, "scene.present1 tid=") == 16);
    CHECK(s.find("first_serial=1000 ") == s.npos && s.find("first_serial=1019 ") != s.npos);
    CHECK(s.find("count=256 first=") != s.npos && s.find(" last=") != s.npos && s.find(" max_us=") != s.npos);
    CHECK(s.find("first_serial=1 last_serial=256\r\n") != s.npos);
    CHECK(s.find("first_serial=257 last_serial=257 slow\r\n") != s.npos);
    CHECK(occurrences(s, "first_serial=258 last_serial=259\r\n") == 2);
    CHECK(s.find("hr=0x887A0005 count=1 ") != s.npos && s.find("last_replay=257 first_serial=260 last_serial=260") != s.npos);
    CHECK(occurrences(s, "display.present1 tid=") == 1);
    CHECK(s.find("display.present1 in_flight tid=") != s.npos && s.find(" serial=261\r\n") != s.npos);
    CHECK(s.find("after.loss") == s.npos && s.find("late.budget") == s.npos);
    CHECK(s.find("modules=") != s.npos);
    CHECK(s.find(" evicted hr=") == s.npos && s.find(" at=duplicate") == s.npos && s.find(" late hr=") == s.npos);
    CHECK(s.find("steps=" + std::to_string(Capacity) + " skipped=0") != s.npos);
    for (auto label : {"scene.on", "capture.ready", "shader.compile", "shader.mesh.play", "sync.lend", "scene.submit"})
        CHECK(s.find(label) != s.npos);
    size_t pos = 0;
    for (unsigned i = Capacity + 17 - PerTrack; i < Capacity + 17; ++i) {
        pos = s.find("gpu_trace: #" + std::to_string(i + 1) + " tid=", pos);
        if (pos == s.npos || pos < 15) { CHECK(false); break; }
        const char* stamp = s.data() + pos - 15;
        CHECK(stamp[0] == '[' && stamp[3] == ':' && stamp[6] == ':' && stamp[9] == '.' && stamp[13] == ']');
        for (int j : {1,2,4,5,7,8,10,11,12}) CHECK(stamp[j] >= '0' && stamp[j] <= '9');
    }
    CHECK(s.find("device.call hr=0x00000000 detail=" + std::to_string(Capacity + 16) + " track=device") != s.npos);
    CHECK(s.find("CreateBuffer.bytes phase=enter size=512 track=create") != s.npos);
    CHECK(s.find("CreateTexture2D.wh phase=enter size=1920x1080 track=create") != s.npos);
    CHECK(s.find("CreateTexture2D.wh phase=failed hr=0x80004005 size=1920x1080 track=create") != s.npos);
    CHECK(s.find("CreateTexture3D.wh phase=enter size=4294967295x4294967295 track=create") != s.npos);
    std::printf("gpu_trace_test: %d failures\n", failures);
    return failures != 0;
}
