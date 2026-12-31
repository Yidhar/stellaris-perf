#include "perf_gpu_trace.hpp"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <io.h>
#include <atomic>

namespace perf::gpu_trace {
namespace {

std::atomic<HANDLE> logHandle{};
std::atomic<bool> frozen{};
std::atomic<uint64_t> tickets{};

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
} ring[Capacity];
static_assert(std::atomic<uint64_t>::is_always_lock_free);

// Keep the last good sample even when several hundred presentation
// steps have since wrapped. One writer, same publication rule as Progress.
struct MemorySample {
    const char* label{};
    FILETIME time{};
    uint64_t usage{}, budget{};
} memory[2];
std::atomic<unsigned> activeMemory{};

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
    char text[Capacity * 256 + 16384];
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
    Dump& prefix(const SYSTEMTIME& t) noexcept {
        return add("[").number(t.wHour, 2).add(":").number(t.wMinute, 2).add(":").number(t.wSecond, 2)
            .add(".").number(t.wMilliseconds, 3).add("] gpu_trace: ");
    }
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
    void steps() noexcept {
        const auto m = memory[activeMemory.load()];
        if (m.label) {
            prefix(local(m.time)).add("last_vram=").add(m.label, 64);
            bytes(m.usage, m.budget);
            add("\r\n");
        } else prefix(now).add("last_vram=unavailable\r\n");
        const uint64_t end = tickets.load();
        const uint64_t start = end > Capacity ? end - Capacity : 0;
        unsigned written = 0;
        for (uint64_t i = start; i < end; ++i) {
            auto& s = ring[i % Capacity];
            if (s.busy.test_and_set(std::memory_order_acquire)) continue;
            // Permanently frozen. Late writers will skip this slot.
            if (s.ticket != i + 1) continue;
            prefix(local(s.time)).add("#").number(s.ticket).add(" tid=").number(s.thread).add(" ").add(s.label, 64)
                .add(" hr=").code(s.hr);
            if (s.budget || s.usage) bytes(s.usage, s.budget);
            else add(" detail=").number(s.detail);
            add("\r\n");
            ++written;
        }
        prefix(now).add("steps=").number(written).add(" skipped=").number(end - start - written).add("\r\n");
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

static void record(const char* label, long hr, uint64_t detail, const MemorySample* sample) noexcept {
    if (frozen.load(std::memory_order_relaxed)) return;
    const auto i = tickets.fetch_add(1, std::memory_order_relaxed);
    auto& s = ring[i % Capacity];
    if (s.busy.test_and_set(std::memory_order_acquire)) return;
    if (s.ticket < i + 1) {
        if (sample) s.time = sample->time;
        else GetSystemTimePreciseAsFileTime(&s.time);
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

void Step(const char* label, long hr, uint64_t detail) noexcept {
    record(label, hr, detail, nullptr);
}

void Budget(const char* label, uint64_t used, uint64_t budget) noexcept {
    if (frozen.load()) return;
    if (!budget) return Step(label, E_FAIL); // don't erase the last meaningful reading
    const unsigned next = activeMemory.load() ^ 1;
    auto& m = memory[next];
    m.label = label;
    GetSystemTimePreciseAsFileTime(&m.time);
    m.usage = used;
    m.budget = budget;
    activeMemory.store(next);
    record(label, S_OK, 0, &m);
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
        out.steps();
        modules();
        DWORD written{};
        WriteFile(log, out.text, DWORD(out.used), &written, nullptr);
    }
    for (auto* d : held) release(d);
}

} // namespace perf::gpu_trace
