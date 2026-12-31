#include "perf_gpu_trace.hpp"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <io.h>
#include <atomic>
#include <emmintrin.h>
#include <cstring>
#include <cmath>
#include <initializer_list>

namespace perf::gpu_trace {
alignas(64) std::atomic<bool> frozen{};
alignas(64) std::atomic<uint64_t> playCursor{};
AppendCount appendCross, appendSplit, appendEarly;
void AppendCount::Hit(uint64_t serial, uint32_t bytes) noexcept {
    if (frozen.load(std::memory_order_relaxed)) return;
    const auto n = total.load(std::memory_order_relaxed);
    if (!n) { firstSerial = serial; firstBytes = bytes; }
    total.store(n + 1, std::memory_order_release);
}
namespace {

std::atomic<HANDLE> logHandle{};

FILETIME stamp() noexcept {
    FILETIME t;
    GetSystemTimePreciseAsFileTime(&t);
    return t;
}

// Never spin. A stalled writer can cost one slot, not the whole dump.
// A writer delayed for a full lap must not overwrite a newer ticket.
struct alignas(64) Slot {
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    uint64_t ticket{}, detail{};
    FILETIME time{};
    const char* label{};
    DWORD thread{};
    HRESULT hr{};
    uint64_t usage{}, budget{};
};
struct TrackRing {
    std::atomic<uint64_t> tickets{};
    char pad[alignof(Slot) - sizeof tickets]{}; // separate the counter from the first slot
    Slot slots[PerTrack];
} tracks[unsigned(Track::Count)];
constexpr const char* trackNames[] = {"life", "device", "borrow", "submit", "play", "shader", "capture", "compile", "create"};
static_assert(sizeof trackNames / sizeof *trackNames == unsigned(Track::Count));
static_assert(std::atomic<uint64_t>::is_always_lock_free);

// Single writer, as in Progress. Every update checks frozen (seq_cst) first,
// so at most one can straddle Lost. It writes the spare slot, never one of
// the N readable entries, then publishes the new end. No other reader until frozen.
template<class T, unsigned N>
struct History {
    T data[N + 1]{};
    std::atomic<uint64_t> end{};

    void push(const T& value) noexcept {
        const auto n = end.load(std::memory_order_relaxed);
        data[n % (N + 1)] = value;
        end.store(n + 1);
    }
    const T& last() const noexcept { return data[(end.load() + N) % (N + 1)]; }
    void each(auto emit) const noexcept {
        const auto n = end.load();
        for (uint64_t i = n > N ? n - N : 0; i < n; ++i) emit(data[i % (N + 1)]);
    }
};

struct MemorySample {
    const char* label{};
    FILETIME time{};
    uint64_t usage{}, budget{};
};
History<MemorySample, 1> memory;
History<MemorySample, 16> samples; // 30 s between oldest and newest at 2 s cadence
uint64_t sampledAt{};

struct Picture {
    FILETIME time;
    uint64_t serial, replay;
    Counts counts;
};
History<Picture, 16> frames;
History<Picture, 1> lastError;
struct ConstantIssue {
    FILETIME time;
    uint64_t serial;
    uint32_t bytes, offset;
};
History<ConstantIssue, 1> firstNonFinite, firstGather;
uint64_t replay{}; // scene writer only: several pictures may share one tape serial
struct Playback {
    uint64_t serial, at, replay;
    HRESULT hr;
    bool active;
};
History<Playback, 1> playback;

// Keep a pending Present1 separate from the last completed run: loss on
// another thread can catch the owner inside DXGI. Publish both, and the end
// of the preceding runs, as one snapshot. One spare run as in History.
constexpr unsigned Runs = 16;
constexpr uint64_t SlowUs = 25000; // a normal 60 Hz vsync wait still coalesces
struct Run {
    FILETIME first{}, last{};
    DWORD thread{};
    HRESULT hr{};
    uint64_t count{}, firstSerial{}, lastSerial{}, lastReplay{}, maxUs{}, ended{};
    bool normal() const noexcept { return hr == S_OK && maxUs < SlowUs; }
};
struct Presentation {
    struct State {
        struct Pending {
            FILETIME time;
            DWORD thread;
            uint64_t serial, replay, started;
        } call;
        Run recent;
        uint64_t previous;
    };
    Run old[Runs]; // up to Runs - 1 prior, plus recent
    History<State, 1> live;
} scenePresents, displayPresents;

uint64_t ticks() noexcept {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

constexpr const char* lanes[] = {"capture", "playback", "scene.Present1", "display.compose"};
struct Lane {
    struct Counts { uint64_t submitted, completed; } counts[2]{};
    std::atomic<unsigned> active{};
} progress[4];

// A published pointer owns one reference. Retirement and the one winning
// loss reporter *take* it with exchange; neither ever AddRefs a borrowed
// atomic load. No lock is held across a call to D3D or DXGI.
struct Device {
    std::atomic<ID3D11Device*> held{};
    std::atomic<uint64_t> version{};
} devices[3];
constexpr const char* roles[] = {"scene", "capture", "display"};

uint64_t driverVersion(ID3D11Device* d) {
    // Cache the UMD version for the actual adapter, not whichever module
    // happens to be first on a hybrid laptop. No adapter calls after loss.
    LARGE_INTEGER version{};
    Microsoft::WRL::ComPtr<IDXGIDevice> dx;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    if (FAILED(d->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(dx->GetAdapter(&adapter)) ||
        FAILED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version))) return 0;
    return version.QuadPart;
}

void release(ID3D11Device* d) noexcept {
    if (d) {
        try { d->Release(); } catch (...) {}
    }
}

bool reason(ID3D11Device* d, HRESULT& hr) noexcept {
    try {
        hr = d->GetDeviceRemovedReason();
        return true;
    } catch (...) { return false; }
}

const char* status(HRESULT code) noexcept {
    switch (code) {
    case S_OK: return "OK";
    case DXGI_ERROR_DEVICE_HUNG: return "HUNG";
    case DXGI_ERROR_DEVICE_RESET: return "RESET";
    case DXGI_ERROR_DEVICE_REMOVED: return "REMOVED";
    case DXGI_ERROR_DRIVER_INTERNAL_ERROR: return "DRIVER_INTERNAL_ERROR";
    case DXGI_ERROR_INVALID_CALL: return "INVALID_CALL";
    default: return "unknown";
    }
}

// Static scratch space, exclusively owned by the first loss reporter.
// One synchronous write on the already-open, flushed append handle. No
// normal logger, CRT stream/locale lock, heap-backed string or open on failure.
struct Dump {
    char text[Capacity * 256 + 49152]; // steps, runs, frames, VRAM, modules
    size_t used{};
    SYSTEMTIME now{};

    Dump& add(const char* s, unsigned limit = 256) noexcept {
        while (limit-- && *s && used < sizeof text) text[used++] = *s++;
        return *this;
    }
    Dump& number(uint64_t x, unsigned width = 0, unsigned base = 10) noexcept {
        char buf[20];
        unsigned n = 0;
        do {
            buf[n++] = "0123456789ABCDEF"[x % base];
            x /= base;
        } while (x);
        while (n < width) buf[n++] = '0';
        while (n && used < sizeof text) text[used++] = buf[--n];
        return *this;
    }
    Dump& code(long hr) noexcept {
        return add("0x").number(static_cast<unsigned long>(hr), 8, 16);
    }
    Dump& clock(const SYSTEMTIME& t) noexcept {
        return number(t.wHour, 2).add(":").number(t.wMinute, 2).add(":").number(t.wSecond, 2)
            .add(".").number(t.wMilliseconds, 3);
    }
    Dump& prefix(const SYSTEMTIME& t) noexcept { return add("[").clock(t).add("] gpu_trace: "); }
    void device(const char* name, ID3D11Device* d, uint64_t version) noexcept {
        prefix(now).add(name).add(" GetDeviceRemovedReason=");
        HRESULT hr{};
        if (d && reason(d, hr)) {
            code(hr).add(" (").add(status(hr)).add(")");
        } else add("unavailable");
        if (version)
            add(" driver=").number(version >> 48).add(".").number(version >> 32 & 65535).add(".")
                .number(version >> 16 & 65535).add(".").number(version & 65535).add("\r\n");
        else add(" driver=unavailable\r\n");
    }
    SYSTEMTIME local(FILETIME time) const noexcept {
        FILETIME stamp{};
        SYSTEMTIME t{};
        if (!FileTimeToLocalFileTime(&time, &stamp) || !FileTimeToSystemTime(&stamp, &t)) return now;
        return t;
    }
    void bytes(uint64_t usage, uint64_t budget) noexcept {
        add(" local_bytes=").number(usage).add(" budget_bytes=").number(budget);
    }
    void vram() noexcept {
        prefix(now).add("VRAM: readings after removal are unreliable\r\n");
        const auto& m = memory.last();
        if (m.label) {
            prefix(local(m.time)).add("last_vram=").add(m.label, 64);
            bytes(m.usage, m.budget);
            add("\r\n");
        } else prefix(now).add("last_vram=unavailable\r\n");
        samples.each([&](const MemorySample& sample) {
            prefix(local(sample.time)).add("vram=").add(sample.label, 64);
            bytes(sample.usage, sample.budget);
            add("\r\n");
        });
    }
    void anomaly(const char* name, const ConstantIssue& issue) noexcept {
        if (issue.bytes)
            prefix(local(issue.time)).add(name).add(" serial=").number(issue.serial)
                .add(" bytes=").number(issue.bytes).add(" offset=").number(issue.offset).add("\r\n");
    }
    void append(const char* label, const AppendCount& counter) noexcept {
        const auto n = counter.total.load(std::memory_order_acquire);
        prefix(now).add(label).add(" count=").number(n)
            .add(" first_serial=").number(n ? counter.firstSerial : 0)
            .add(" bytes=").number(n ? counter.firstBytes : 0).add("\r\n");
    }
    void pictures() noexcept {
        prefix(now).add("imgui(frames=").number(imgui.frames.load()).add(" draws=").number(imgui.draws.load())
            .add(" swapped=").number(imgui.swapped.load()).add(" started_inside=").number(imgui.startedInside.load())
            .add(")\r\n");
        append("append.cross", appendCross);
        append("append.split", appendSplit);
        append("append.early", appendEarly);
        anomaly("constant.nonfinite_bits", firstNonFinite.last());
        anomaly("constant.gather_like_range", firstGather.last());
        if (playback.end.load()) {
            const auto& p = playback.last();
            prefix(now).add("cpu_play=").add(p.active ? "active" : "last").add(" serial=").number(p.serial)
                .add(" at=").number(p.active ? playCursor.load(std::memory_order_relaxed) : p.at)
                .add(" replay=").number(p.replay);
            if (!p.active) add(" hr=").code(p.hr);
            add(" (zero-based CPU cursor, not GPU fault location)\r\n");
        }
        const auto& failure = lastError.last();
        if (failure.counts.error)
            prefix(local(failure.time)).add("last_play_error serial=").number(failure.serial)
                .add(" replay=").number(failure.replay).add(" at=").number(failure.counts.errorAt)
                .add(" hr=").code(failure.counts.error).add("\r\n");
        frames.each([&](const Picture& p) {
            const auto& c = p.counts;
            prefix(local(p.time)).add("frame=").number(p.serial).add(" commands=").number(c.commands)
                .add(" draws=").number(c.draws).add(" discard=").number(c.discards)
                .add(" discard_bytes=").number(c.discardBytes).add(" cb1=").number(c.cb1);
            if (c.error) add(" error_at=").number(c.errorAt).add(" hr=").code(c.error);
            add(" replay=").number(p.replay).add("\r\n");
        });
    }
    void presents(const char* name, const Presentation& lane) noexcept {
        const auto& state = lane.live.last();
        const auto emit = [&](const Run& r) {
            prefix(local(r.first)).add(name).add(".present1 tid=").number(r.thread).add(" hr=").code(r.hr)
                .add(" count=").number(r.count).add(" first=").clock(local(r.first)).add(" last=").clock(local(r.last))
                .add(" max_us=").number(r.maxUs);
            if (r.lastReplay) add(" last_replay=").number(r.lastReplay);
            add(" first_serial=").number(r.firstSerial).add(" last_serial=").number(r.lastSerial);
            if (r.maxUs >= SlowUs) add(" slow");
            add("\r\n");
        };
        const auto n = state.previous;
        for (uint64_t i = n >= Runs ? n - (Runs - 1) : 0; i < n; ++i) emit(lane.old[i % Runs]);
        if (state.recent.count) emit(state.recent);
        const auto& c = state.call;
        if (c.thread) {
            prefix(local(c.time)).add(name).add(".present1 in_flight tid=").number(c.thread);
            if (c.replay) add(" replay=").number(c.replay);
            add(" serial=").number(c.serial).add("\r\n");
        }
    }
    void creation(const Slot& s) noexcept {
        // The first breadcrumb is sent *before* the device call. Only a
        // failure generates a second one; the first is not a success reply.
        if (s.hr == S_OK) add(" phase=enter");
        else add(" phase=failed hr=").code(s.hr);
        add(" size=");
        unsigned n = 0;
        while (n < 64 && s.label[n]) ++n;
        if (n >= 3 && s.label[n-3] == '.' && s.label[n-2] == 'w' && s.label[n-1] == 'h')
            number(s.detail >> 32).add("x").number(uint32_t(s.detail));
        else number(s.detail);
    }
    void steps() noexcept {
        unsigned written = 0, expected = 0;
        for (unsigned k = 0; k < unsigned(Track::Count); ++k) {
            auto& track = tracks[k];
            const uint64_t end = track.tickets.load();
            const uint64_t start = end > PerTrack ? end - PerTrack : 0;
            expected += unsigned(end - start);
            for (uint64_t i = start; i < end; ++i) {
                auto& s = track.slots[i % PerTrack];
                if (s.busy.test_and_set(std::memory_order_acquire)) continue;
                // Permanently frozen. Late writers will skip this slot.
                if (s.ticket != i + 1) continue;
                prefix(local(s.time)).add("#").number(s.ticket).add(" tid=").number(s.thread).add(" ").add(s.label, 64);
                if (Track(k) == Track::Create) creation(s);
                else {
                    add(" hr=").code(s.hr);
                    if (s.budget || s.usage) bytes(s.usage, s.budget);
                    else add(" detail=").number(s.detail);
                }
                add(" track=").add(trackNames[k]).add("\r\n");
                ++written;
            }
        }
        prefix(now).add("steps=").number(written).add(" skipped=").number(expected - written).add("\r\n");
    }
} out;

// Basenames only. Include non-system proxy DLLs (possible renamed ReShade),
// without identifying them as any particular product. Never load, call or
// use a module for rendering policy.
bool relevant(const MODULEENTRY32W& e, const wchar_t* system, UINT length) noexcept {
    const auto matches = [&](const wchar_t* name, int n = -1) {
        return CompareStringOrdinal(e.szModule, n, name, n, TRUE) == CSTR_EQUAL;
    };
    if (matches(L"nvngx", 5) || matches(L"_nvngx", 6) || matches(L"sl.", 3) || matches(L"reshade", 7)) return true;
    constexpr const wchar_t* names[] = {
        L"nvpresent64.dll", L"NvCamera64.dll", L"nvspcap64.dll", L"RTSSHooks64.dll",
        L"gameoverlayrenderer64.dll", L"DiscordHook64.dll", L"graphics-hook64.dll"
    };
    for (const auto name : names) if (matches(name)) return true;
    if (!matches(L"dxgi.dll") && !matches(L"d3d11.dll")) return false;
    return length && length < MAX_PATH &&
           (CompareStringOrdinal(e.szExePath, length, system, length, TRUE) != CSTR_EQUAL ||
            e.szExePath[length] != L'\\');
}

void modules() noexcept {
    out.prefix(out.now);
    out.add("modules=");
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (list == INVALID_HANDLE_VALUE) {
        out.add("unavailable (").number(GetLastError()).add(")\r\n");
        return;
    }
    wchar_t system[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(system, MAX_PATH);
    MODULEENTRY32W e{};
    e.dwSize = sizeof e;
    unsigned count = 0;
    for (BOOL ok = Module32FirstW(list, &e); ok; ok = Module32NextW(list, &e)) {
        if (!relevant(e, system, length)) continue;
        char name[MAX_MODULE_NAME32 + 1]{};
        for (size_t i = 0; i < MAX_MODULE_NAME32 && e.szModule[i]; ++i) {
            const auto c = e.szModule[i];
            name[i] = c >= 32 && c <= 126 ? char(c) : '?';
        }
        if (count) out.add(",");
        out.add(name);
        if (++count == 48) { out.add(",..."); break; }
    }
    if (GetLastError() != ERROR_NO_MORE_FILES && count < 48) out.add(" [incomplete]");
    else if (!count) out.add("none");
    CloseHandle(list);
    out.add("\r\n");
}
} // namespace

void SetLog(std::FILE* log) noexcept {
    if (log && !logHandle.load(std::memory_order_relaxed)) {
        const auto h = _get_osfhandle(_fileno(log));
        if (h != -1) logHandle.store(reinterpret_cast<HANDLE>(h));
    }
}

static void record(Track id, const char* label, long hr, uint64_t detail, const MemorySample* sample) noexcept {
    if (frozen.load(std::memory_order_relaxed) || unsigned(id) >= unsigned(Track::Count)) return;
    auto& track = tracks[unsigned(id)];
    const auto i = track.tickets.fetch_add(1, std::memory_order_relaxed);
    auto& s = track.slots[i % PerTrack];
    if (s.busy.test_and_set(std::memory_order_acquire)) return;
    if (s.ticket < i + 1) {
        s.time = sample ? sample->time : stamp();
        s.usage = sample ? sample->usage : 0;
        s.budget = sample ? sample->budget : 0;
        s.ticket = i + 1;
        s.thread = GetCurrentThreadId();
        s.label = label ? label : "?";
        s.hr = hr;
        s.detail = detail;
    }
    s.busy.clear(std::memory_order_release);
}

void Step(Track track, const char* label, long hr, uint64_t detail) noexcept {
    record(track, label, hr, detail, nullptr);
}

void Step(const char* label, long hr, uint64_t detail) noexcept {
    Step(Track::Life, label, hr, detail);
}

void PlayBegin(uint64_t serial, uint64_t from) noexcept {
    if (frozen.load()) return;
    playCursor.store(from, std::memory_order_relaxed);
    playback.push({serial, from, ++replay, S_OK, true});
    Step(Track::Play, "play.begin", S_OK, serial);
}

void PlayEnd(uint64_t serial, uint64_t at, long hr) noexcept {
    if (frozen.load()) return;
    playback.push({serial, at, replay, hr, false});
    Step(Track::Play, "play.end", hr, serial);
}

void CheckConstants(const void* data, uint32_t bytes, uint64_t serial) noexcept {
    if (frozen.load(std::memory_order_relaxed) || !data) return;
    const auto* p = static_cast<const uint8_t*>(data);
    if (!firstNonFinite.end.load(std::memory_order_relaxed)) {
        const auto ex = _mm_set1_epi32(0x7f800000);
        for (uint32_t i = 0; i < bytes / 16; ++i) {
            auto v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + i * 16));
            const int bits = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(_mm_and_si128(v, ex), ex)));
            if (!bits) continue;
            unsigned long k;
            _BitScanForward(&k, bits);
            firstNonFinite.push({stamp(), serial, bytes, uint32_t(i * 16 + k * 4)});
            break;
        }
    }
    // Shape of downsample_luminance.shader PixelConstants: 1x1 destination,
    // inverse source extents, gather dimensions, HDR limits. A diagnostic
    // only: no substitution, shader identification or clamping by shape.
    if (bytes == 48 && !firstGather.end.load(std::memory_order_relaxed)) {
        float v[10];
        std::memcpy(v, p, sizeof v);
        if (v[0] != 1 || v[1] != 1 || !(v[6] > 0 && v[6] <= 1 && v[7] > 0 && v[7] <= 1) ||
            !(v[8] <= v[9])) return;
        for (int i : {4, 5}) {
            if (v[i] >= 1 && v[i] <= 16384 && v[i] * v[i+2] <= 1.001f) continue;
            firstGather.push({stamp(), serial, bytes, uint32_t(4*i)});
            break;
        }
    }
}

void Frame(uint64_t serial, const Counts& counts) noexcept {
    if (frozen.load()) return;
    const Picture picture{stamp(), serial, replay, counts};
    frames.push(picture);
    if (counts.error) lastError.push(picture);
}

void PresentBegin(Role role, uint64_t serial) noexcept {
    if (role == Role::Capture || frozen.load()) return;
    auto& lane = role == Role::Scene ? scenePresents : displayPresents;
    auto state = lane.live.last();
    state.call = {stamp(), GetCurrentThreadId(), serial, role == Role::Scene ? replay : 0, ticks()};
    lane.live.push(state);
}

void PresentEnd(Role role, long hr) noexcept {
    if (role == Role::Capture || frozen.load()) return;
    const auto ended = ticks();
    auto& lane = role == Role::Scene ? scenePresents : displayPresents;
    auto state = lane.live.last();
    const auto& c = state.call;
    if (!c.thread) return;
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    const auto us = (ended - c.started) * 1000000 / uint64_t(frequency.QuadPart);
    auto& r = state.recent;
    // Never absorb a non-S_OK result, a slow call or a restart. Keep both
    // sides of the break even if the failed call immediately triggers Lost.
    if (r.count && (!r.normal() || hr != S_OK || us >= SlowUs || c.thread != r.thread ||
                    c.started - r.ended > uint64_t(frequency.QuadPart))) {
        lane.old[state.previous++ % Runs] = r;
        r = {};
    }
    if (!r.count) {
        r.first = c.time;
        r.firstSerial = c.serial;
        r.thread = c.thread;
        r.hr = hr;
    }
    ++r.count;
    r.last = stamp();
    r.lastSerial = c.serial;
    r.lastReplay = c.replay;
    r.ended = ended;
    if (us > r.maxUs) r.maxUs = us;
    state.call = {};
    lane.live.push(state);
}

void Budget(const char* label, uint64_t used, uint64_t budget) noexcept {
    if (frozen.load()) return;
    if (!budget) return Step(label, E_FAIL); // don't erase the last meaningful reading
    const MemorySample m{label ? label : "?", stamp(), used, budget};
    memory.push(m);
    record(Track::Life, m.label, S_OK, 0, &m);
}

void Sample(uint64_t used, uint64_t budget, uint64_t nowMs) noexcept {
    if (!budget || frozen.load()) return;
    if (!nowMs) nowMs = GetTickCount64();
    if (sampledAt && nowMs - sampledAt < 2000) return;
    sampledAt = nowMs;
    const MemorySample m{"pressure", stamp(), used, budget};
    memory.push(m);
    samples.push(m);
}

void Memory(const char* label, ID3D11Device* device) noexcept {
    if (!device || frozen.load()) return;
    HRESULT hr{};
    if (!reason(device, hr) || FAILED(hr)) return; // never sample the post-removal low-water mark
    try {
        Microsoft::WRL::ComPtr<IDXGIDevice> dx;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        Microsoft::WRL::ComPtr<IDXGIAdapter3> local;
        DXGI_QUERY_VIDEO_MEMORY_INFO q{};
        if (FAILED(hr = device->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(hr = dx->GetAdapter(&adapter)) ||
            FAILED(hr = adapter.As(&local))) return Step(label, hr);
        if (frozen.load()) return;
        hr = local->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &q);
        if (FAILED(hr)) return Step(label, hr);
        if (reason(device, hr) && SUCCEEDED(hr)) Budget(label, q.CurrentUsage, q.Budget);
    } catch (...) {
        Step(label, E_UNEXPECTED);
    }
}

void Progress(unsigned lane, uint64_t submitted, uint64_t completed) noexcept {
    if (lane >= 4 || frozen.load()) return;
    // With one writer, at most one update can straddle the freeze. Publish a
    // complete pair; the other copy remains readable even mid-update.
    auto& p = progress[lane];
    const unsigned next = p.active.load() ^ 1;
    p.counts[next] = {submitted, completed};
    p.active.store(next);
}

void SetDevice(Role role, ID3D11Device* d) noexcept {
    auto& slot = devices[unsigned(role)];
    if (auto old = slot.held.exchange(nullptr)) {
        if (!frozen.load()) {
            HRESULT code{};
            if (reason(old, code) && FAILED(code)) Lost(role, "retire", code, old);
        }
        release(old);
    }
    if (!d || frozen.load()) return;
    try {
        if (d->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) return;
        slot.version.store(driverVersion(d));
        d->AddRef();
        slot.held.store(d);
        // Loss may have raced registration and already drained this slot.
        if (frozen.load()) release(slot.held.exchange(nullptr));
    } catch (...) {}
}

void Lost(Role role, const char* where, long hr, ID3D11Device* local) noexcept {
    if (frozen.exchange(true)) return;
    ID3D11Device* held[3];
    for (unsigned i = 0; i < 3; ++i) held[i] = devices[i].held.exchange(nullptr);
    if (auto log = logHandle.load()) {
        GetLocalTime(&out.now);
        out.prefix(out.now).add("loss role=").add(roles[unsigned(role)]).add(" at=").add(where ? where : "?", 80)
            .add(" hr=").code(hr).add(" (").add(status(hr)).add(")\r\n");
        // A display failure belongs to its capture producer, which can be
        // newer than the scene renderer. Explicit local devices win.
        const bool localGame = local && role != Role::Display;
        unsigned primary = role == Role::Scene ? 0 : 1;
        if (!localGame && !held[primary]) primary ^= 1;
        auto* main = localGame ? local : held[primary];
        auto* display = local && role == Role::Display ? local : held[2];
        out.device("game", main, main ? devices[primary].version.load() : 0);
        out.device("display", display, display ? devices[2].version.load() : 0);
        for (unsigned i = 0; i < 4; ++i) {
            auto& p = progress[i];
            const auto counts = p.counts[p.active.load()];
            if (!counts.submitted && !counts.completed) continue;
            out.prefix(out.now).add("gpu=").add(lanes[i]).add(" submitted=").number(counts.submitted)
                .add(" completed=").number(counts.completed).add("\r\n");
        }
        out.pictures();
        out.presents("scene", scenePresents);
        out.presents("display", displayPresents);
        out.vram();
        out.steps();
        modules();
        DWORD written{};
        WriteFile(log, out.text, DWORD(out.used), &written, nullptr);
    }
    for (auto* d : held) release(d);
}

} // namespace perf::gpu_trace
