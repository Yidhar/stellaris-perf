#include "bench.hpp"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <atomic>
#include <condition_variable>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>

namespace bench {

// ---- log ----------------------------------------------------------------------------------

namespace {
std::mutex g_log_mutex;
FILE* g_log = nullptr;
}

void Log(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (!g_log) {
        char path[MAX_PATH];
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        char* slash = strrchr(path, '\\');
        if (slash) strcpy(slash + 1, "stellaris_bench.log");
        g_log = fopen(path, "a");
        if (!g_log) return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

namespace {

using FnPresent = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags);
using FnSetPaused = void (*)(void* idler, const void* settings);
using FnSetGameSpeed = void (*)(void* idler, int speed);
using FnSaveGame = int (*)(void* idler, const void* name, bool cloud, bool overwrite);  // 0 = saving
using FnSelect = void (*)(void* idler, const void* selectable);
using FnMousePosition = int32_t* (*)(void* input, int32_t* point);

uintptr_t g_base = 0;
void** g_present_slot = nullptr;  // IDXGISwapChain::Present in DXGI's swap chain vtable
FnPresent g_orig_present = nullptr;
std::atomic<int> g_in_present{ 0 };
std::atomic<uint64_t> g_frames{ 0 };
double g_qpc_period = 0;

// ---- main-thread commands -----------------------------------------------------------------

struct Task {
    std::string line;
    std::string reply;
    bool done = false;
};
std::mutex g_tasks_mutex;
std::condition_variable g_tasks_cv;
std::deque<std::shared_ptr<Task>> g_tasks;

double Now() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * g_qpc_period;
}

void* ReadPtr(uintptr_t addr) {
    __try {
        return *(void* const*)addr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool ReadU32(uintptr_t addr, uint32_t* out) {
    __try {
        *out = *(const uint32_t*)addr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* Idler() { return ReadPtr(g_base + sdk::glob::g_CurrentInGameIdler); }
bool WriteSlot(void** slot, void* value);

// The engine asks its input object for the mouse position through a virtual (the GUI's hover test, the tooltips, the
// cursor and the map's picking all do). While a point is set, that virtual answers with it instead of the real
// cursor's, so a test can hover something without moving the user's mouse.
void** g_mouse_slot = nullptr;  // the getter's slot in the input object's vtable
FnMousePosition g_orig_mouse = nullptr;
std::atomic<bool> g_mouse_on{ false };
std::atomic<int32_t> g_mouse_x{ 0 }, g_mouse_y{ 0 };

int32_t* MousePositionHook(void* input, int32_t* point) {
    if (!g_mouse_on.load(std::memory_order_relaxed)) return g_orig_mouse(input, point);
    point[0] = g_mouse_x.load(std::memory_order_relaxed);
    point[1] = g_mouse_y.load(std::memory_order_relaxed);
    return point;
}

bool HookMouse() {
    if (g_mouse_slot) return true;
    void* idler = ReadPtr(g_base + sdk::glob::g_CurrentIdler);
    void* input = idler ? ReadPtr((uintptr_t)idler + sdk::rt::CGameIdler_input) : nullptr;
    void** vtable = input ? (void**)ReadPtr((uintptr_t)input) : nullptr;
    if (!vtable) return false;
    void** slot = &vtable[sdk::vt::CInput_GetMousePosition];
    g_orig_mouse = (FnMousePosition)ReadPtr((uintptr_t)slot);
    if (!g_orig_mouse || !WriteSlot(slot, (void*)&MousePositionHook)) return false;
    g_mouse_slot = slot;
    return true;
}

// The GUI object under the (real or given) mouse, as the engine's GUI update last found it.
void* HoveredObject() {
    void* idler = ReadPtr(g_base + sdk::glob::g_CurrentIdler);
    void* gui = idler ? ReadPtr((uintptr_t)idler + sdk::rt::CGameIdler_gui) : nullptr;
    return gui ? ReadPtr((uintptr_t)gui + sdk::rt::CGui_hovered_object) : nullptr;
}
void* GameState() { return ReadPtr(g_base + sdk::glob::g_CurrentGameState); }

// The engine applies a save's random_seed / random_count only while its console variable UseSavedRandom is set;
// otherwise a loaded game is reseeded from the clock and two runs of the same save diverge within days. The variable is
// the SDK's sdk::glob::UseSavedRandom (the bool its console registration names).
uint8_t* g_use_saved_random = nullptr;

std::string Status() {
    void* idler = Idler();
    void* state = GameState();
    uint32_t hours = 0, speed = 0, paused_word = 0;
    const bool in_game = idler && state && ReadU32((uintptr_t)state + sdk::rt::CGameState_date_hours, &hours) &&
                         ReadU32((uintptr_t)idler + sdk::rt::CInGameIdler_speed, &speed) &&
                         ReadU32((uintptr_t)idler + sdk::rt::CInGameIdler_paused, &paused_word);
    char buf[384];
    snprintf(buf, sizeof(buf),
             "{\"ok\":true,\"in_game\":%s,\"hours\":%u,\"day\":%u,\"paused\":%s,\"speed\":%u,\"frames\":%llu,\"t\":%.6f,"
             "\"saved_random\":%s,\"hovered\":%s,\"mouse\":%s,\"smooth\":%u,\"ticks_per_turn\":%d,\"tid\":%lu}",
             in_game ? "true" : "false", hours, hours / 24, (paused_word & 0xFF) ? "true" : "false", speed,
             (unsigned long long)g_frames.load(), Now(), g_use_saved_random && *g_use_saved_random ? "true" : "false",
             HoveredObject() ? "true" : "false", g_mouse_on.load() ? "true" : "false",
             (unsigned)*(const uint8_t*)(g_base + sdk::glob::g_bFrameSmoothing),
             *(const int*)(g_base + sdk::glob::g_nTicksPerTurn), GetCurrentThreadId());
    return buf;
}

// SPauseGameSettings (Windows): +0x10 std::string naming who pauses (empty), +0x30 bool paused,
// +0x31 source; 2 goes past the lock a named pauser holds (as the UI's own button does).
struct PauseSettings {
    uint64_t unknown[2]{};
    char who[16]{};
    uint64_t who_size = 0;
    uint64_t who_capacity = 15;
    uint8_t paused = 1;
    uint8_t source = 2;
    uint8_t pad[14]{};
};
static_assert(offsetof(PauseSettings, paused) == 0x30, "SPauseGameSettings layout");

bool CallSetPaused(void* idler, bool paused) {
    PauseSettings settings;
    settings.paused = paused ? 1 : 0;
    __try {
        ((FnSetPaused)(g_base + sdk::fn::CInGameIdler_SetPaused))(idler, &settings);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CallSetGameSpeed(void* idler, int speed) {
    __try {
        ((FnSetGameSpeed)(g_base + sdk::fn::CInGameIdler_SetGameSpeed))(idler, speed);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A CString holding a short name in its std::string's small buffer: +0x10 the 16-byte buffer, +0x20 size,
// +0x28 capacity (15 while the buffer is in use).
struct SaveName {
    uint64_t header[2]{};
    char buf[16]{};
    uint64_t size = 0;
    uint64_t capacity = 15;
};
static_assert(sizeof(SaveName) == 0x30, "CString layout");

// CInGameIdler::SaveGame(name, cloud, overwrite): a local save into the campaign's folder, written over the next
// frames (the serialization on a worker, then the compression and the file). The name is at most 15 characters.
bool CallSaveGame(void* idler, const char* name, int* status) {
    SaveName s;
    const size_t n = strlen(name);
    if (n == 0 || n > 15) return false;
    memcpy(s.buf, name, n);
    s.size = n;
    __try {
        *status = ((FnSaveGame)(g_base + sdk::fn::CInGameIdler_SaveGame))(idler, &s, false, true);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The fleet with this id, or null: the fleet database's slot for the id's index part, whose fleet carries the id.
void* FleetById(uint32_t id) {
    void* db = ReadPtr(g_base + sdk::db::CFleet);
    uint32_t capacity = 0, own = 0;
    const uint32_t index = id & (uint32_t)sdk::rt::TPdxRef_index_mask;
    if (!db || !ReadU32((uintptr_t)db + sdk::rt::TPdxRefDatabase_capacity, &capacity) || index >= capacity) return nullptr;
    void* slots = ReadPtr((uintptr_t)db + sdk::rt::TPdxRefDatabase_slots);
    if (!slots) return nullptr;
    void* fleet = ReadPtr((uintptr_t)slots + (size_t)index * sdk::rt::TPdxRefDatabase_slot_size + sdk::rt::TPdxRefDatabase_slot_object);
    if (!fleet || !ReadU32((uintptr_t)fleet + sdk::rt::CFleet_id, &own) || own != id) return nullptr;
    return fleet;
}

// CInGameIdler::Select on the fleet's CSelectable base: what a click on the fleet does (the fleet window opens on it).
bool CallSelect(void* idler, void* fleet) {
    __try {
        ((FnSelect)(g_base + sdk::fn::CInGameIdler_Select))(idler, (const char*)fleet + sdk::rt::CFleet_selectable);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string Error(const char* what) { return std::string("{\"ok\":false,\"error\":\"") + what + "\"}"; }

// Present thread only. Unlike trace, no throttling, GPU readback, formatting or I/O during capture.
// "timings start" through "timings stop", inclusive: [QPC seconds, game hours, paused].
struct Stamp { double t; uint32_t hours, paused; };
constexpr size_t kMaxStamps = 32768;
Stamp g_stamps[kMaxStamps];
size_t g_stamp_count = 0;
bool g_timing = false;
double g_present_time = 0;

void StampFrame() {
    if (g_stamp_count == kMaxStamps) return;
    void* state = GameState();
    void* idler = Idler();
    uint32_t hours = 0, paused = 1;
    if (state) ReadU32((uintptr_t)state + sdk::rt::CGameState_date_hours, &hours);
    if (idler) ReadU32((uintptr_t)idler + sdk::rt::CInGameIdler_paused, &paused);
    g_stamps[g_stamp_count++] = {g_present_time, hours, paused & 1u};
}

std::string StopTimings() {
    if (!g_timing) return Error("timings not started");
    g_timing = false;
    if (g_stamp_count == kMaxStamps) return Error("timings buffer full");
    std::string out = Status();
    out.pop_back();
    out += ",\"stamps\":[";
    for (size_t i = 0; i < g_stamp_count; ++i) {
        const auto& s = g_stamps[i];
        char row[64];
        snprintf(row, sizeof row, "%s[%.7f,%u,%u]", i ? "," : "", s.t, s.hours, s.paused);
        out += row;
    }
    return out + "]}";
}

// ---- frame trace: what the game itself drew, read from its back buffer ----------------------

std::atomic<bool> g_trace{ false };
FILE* g_trace_log = nullptr;
char g_trace_dir[260];
ID3D11Texture2D* g_trace_resolve = nullptr;
ID3D11Texture2D* g_trace_staging = nullptr;
UINT g_trace_width = 0, g_trace_height = 0;
double g_trace_last = 0, g_trace_image_at = 0;
float g_trace_fill = -1, g_trace_mean = -1;

void StopTrace() {
    g_trace.store(false);
    if (g_trace_log) fclose(g_trace_log);
    if (g_trace_resolve) g_trace_resolve->Release();
    if (g_trace_staging) g_trace_staging->Release();
    g_trace_log = nullptr;
    g_trace_resolve = g_trace_staging = nullptr;
    g_trace_width = g_trace_height = 0;
}

bool StartTrace(const char* dir) {
    StopTrace();
    snprintf(g_trace_dir, sizeof g_trace_dir, "%s", dir);
    char path[300];
    snprintf(path, sizeof path, "%s\\trace.csv", dir);
    g_trace_log = fopen(path, "w");
    if (!g_trace_log) return false;
    fputs("t,fill,mean\n", g_trace_log);
    g_trace_fill = g_trace_mean = -1;
    g_trace_last = g_trace_image_at = 0;
    g_trace.store(true);
    return true;
}

double EpochSeconds() {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    const uint64_t v = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (double)(v - 116444736000000000ULL) / 1e7;
}

// quarter size, 24-bit
void WriteBmp(double t, const uint8_t* pixels, UINT pitch, UINT width, UINT height, bool bgra) {
    const UINT w = width / 4, h = height / 4, row = (w * 3 + 3) & ~3u;
    char path[320];
    snprintf(path, sizeof path, "%s\\f%.3f.bmp", g_trace_dir, t);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    BITMAPFILEHEADER fh = {};
    BITMAPINFOHEADER ih = {};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof fh + sizeof ih;
    fh.bfSize = fh.bfOffBits + row * h;
    ih.biSize = sizeof ih;
    ih.biWidth = (LONG)w;
    ih.biHeight = (LONG)h;
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    std::string line(row, '\0');
    for (UINT y = 0; y < h; ++y) {
        const uint8_t* src = pixels + (size_t)(h - 1 - y) * 4 * pitch;
        for (UINT x = 0; x < w; ++x) {
            const uint8_t* p = src + (size_t)x * 16;
            line[x * 3 + 0] = (char)p[bgra ? 0 : 2];
            line[x * 3 + 1] = (char)p[1];
            line[x * 3 + 2] = (char)p[bgra ? 2 : 0];
        }
        fwrite(line.data(), 1, row, f);
    }
    fclose(f);
}

void TracePixels(const uint8_t* pixels, UINT pitch, UINT width, UINT height, bool bgra) {
    // the loading bar: bottom centre, a green fill
    float fill = 0;
    const UINT x0 = width * 30 / 100, x1 = width * 70 / 100;
    for (UINT y = height * 84 / 100; y < height * 97 / 100; y += 3) {
        const uint8_t* row = pixels + (size_t)y * pitch;
        UINT green = 0;
        for (UINT x = x0; x < x1; ++x) {
            const int r = row[x * 4 + (bgra ? 2 : 0)], g = row[x * 4 + 1], b = row[x * 4 + (bgra ? 0 : 2)];
            if (g > 70 && g * 100 > r * 135 && g * 100 > b * 115) ++green;
        }
        const float f = (float)green / (float)(x1 - x0);
        if (f > fill) fill = f;
    }
    uint64_t sum = 0, n = 0;
    for (UINT y = 0; y < height; y += 40)
        for (UINT x = 0; x < width; x += 40, ++n) {
            const uint8_t* p = pixels + (size_t)y * pitch + (size_t)x * 4;
            sum += p[0] + p[1] + p[2];
        }
    const float mean = n ? (float)sum / (float)(n * 3) : 0;
    const double t = EpochSeconds();
    fprintf(g_trace_log, "%.3f,%.4f,%.1f\n", t, fill, mean);
    fflush(g_trace_log);
    if (fabsf(fill - g_trace_fill) >= 0.01f || fabsf(mean - g_trace_mean) >= 5 || t - g_trace_image_at >= 2) {
        WriteBmp(t, pixels, pitch, width, height, bgra);
        g_trace_fill = fill;
        g_trace_mean = mean;
        g_trace_image_at = t;
    }
}

void TraceFrame(IDXGISwapChain* swap_chain) {
    const double now = Now();
    if (now - g_trace_last < 0.02) return;
    g_trace_last = now;
    ID3D11Texture2D* back = nullptr;
    if (FAILED(swap_chain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) || !back) return;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    back->GetDevice(&device);
    if (device) device->GetImmediateContext(&context);
    D3D11_TEXTURE2D_DESC desc;
    back->GetDesc(&desc);
    const bool bgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const bool rgba = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM || desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if (context && (bgra || rgba)) {
        if (desc.Width != g_trace_width || desc.Height != g_trace_height) {
            if (g_trace_resolve) g_trace_resolve->Release();
            if (g_trace_staging) g_trace_staging->Release();
            g_trace_resolve = g_trace_staging = nullptr;
            D3D11_TEXTURE2D_DESC d = desc;
            d.SampleDesc.Count = 1;
            d.SampleDesc.Quality = 0;
            d.BindFlags = 0;
            d.MiscFlags = 0;
            d.Usage = D3D11_USAGE_DEFAULT;
            d.CPUAccessFlags = 0;
            device->CreateTexture2D(&d, nullptr, &g_trace_resolve);
            d.Usage = D3D11_USAGE_STAGING;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            device->CreateTexture2D(&d, nullptr, &g_trace_staging);
            g_trace_width = desc.Width;
            g_trace_height = desc.Height;
        }
        if (g_trace_resolve && g_trace_staging) {
            if (desc.SampleDesc.Count > 1)
                context->ResolveSubresource(g_trace_resolve, 0, back, 0, desc.Format);
            else
                context->CopyResource(g_trace_resolve, back);
            context->CopyResource(g_trace_staging, g_trace_resolve);
            D3D11_MAPPED_SUBRESOURCE map;
            if (SUCCEEDED(context->Map(g_trace_staging, 0, D3D11_MAP_READ, 0, &map))) {
                TracePixels((const uint8_t*)map.pData, map.RowPitch, desc.Width, desc.Height, bgra);
                context->Unmap(g_trace_staging, 0);
            }
        }
    }
    if (context) context->Release();
    if (device) device->Release();
    back->Release();
}

std::string Run(const std::string& line) {
    char cmd[32] = {};
    int arg = 0;
    const int n = sscanf(line.c_str(), "%31s %d", cmd, &arg);
    if (n < 1) return Error("empty command");
    if (!strcmp(cmd, "status")) return Status();
    if (!strcmp(cmd, "timings")) {
        if (line == "timings stop") return StopTimings();
        if (line != "timings start") return Error("use timings start or timings stop");
        g_timing = true;
        g_stamp_count = 0;
        StampFrame();
        return Status();
    }
    if (!strcmp(cmd, "saved_random")) {
        if (n < 2) return Error("missing argument");
        if (!g_use_saved_random) return Error("UseSavedRandom not found in this exe");
        *g_use_saved_random = arg ? 1 : 0;
        return Status();
    }
    if (!strcmp(cmd, "pause") || !strcmp(cmd, "speed")) {
        if (n < 2) return Error("missing argument");
        void* idler = Idler();
        if (!idler || !GameState()) return Error("not in game");
        const bool ok = !strcmp(cmd, "pause") ? CallSetPaused(idler, arg != 0) : CallSetGameSpeed(idler, arg);
        if (!ok) return Error("exception in the engine call");
        return Status();
    }
    if (!strcmp(cmd, "mouse")) {
        int x = 0, y = 0;
        const int got = sscanf(line.c_str(), "%31s %d %d", cmd, &x, &y);
        if (got < 3) {  // "mouse off": the real cursor again
            g_mouse_on.store(false);
            return Status();
        }
        if (!HookMouse()) return Error("the input object's position getter was not found");
        g_mouse_x.store(x);
        g_mouse_y.store(y);
        g_mouse_on.store(true);
        return Status();
    }
    if (!strcmp(cmd, "select")) {
        unsigned id = 0;
        if (sscanf(line.c_str(), "%31s %u", cmd, &id) < 2) return Error("missing argument");
        void* idler = Idler();
        if (!idler || !GameState()) return Error("not in game");
        void* fleet = FleetById(id);
        if (!fleet) return Error("no fleet with this id");
        if (!CallSelect(idler, fleet)) return Error("exception in the engine call");
        uint32_t ships = 0;
        // the ship array's count: a CPdxArray's, as far behind its pointer as the flag containers' is behind theirs
        ReadU32((uintptr_t)fleet + sdk::ent::CFleet::ships + (sdk::rt::CPdxIntegerFlags_count - sdk::rt::CPdxIntegerFlags_ids), &ships);
        char buf[96];
        snprintf(buf, sizeof buf, "{\"ok\":true,\"fleet\":%u,\"ships\":%u}", id, ships);
        return buf;
    }
    if (!strcmp(cmd, "trace")) {
        char dir[260] = {};
        if (sscanf(line.c_str(), "%31s %259s", cmd, dir) < 2) return Error("missing argument");
        if (!strcmp(dir, "off")) {
            StopTrace();
            return Status();
        }
        if (!StartTrace(dir)) return Error("could not write there");
        return Status();
    }
    if (!strcmp(cmd, "save")) {
        char name[32] = {};
        if (sscanf(line.c_str(), "%31s %31s", cmd, name) < 2) return Error("missing argument");
        void* idler = Idler();
        if (!idler || !GameState()) return Error("not in game");
        int status = -1;
        if (!CallSaveGame(idler, name, &status)) return Error("the name is 1 to 15 characters, or the engine call raised");
        if (status != 0) {
            char what[64];
            snprintf(what, sizeof what, "the game refused the save (status %d)", status);
            return Error(what);
        }
        return Status();
    }
    return Error("unknown command");
}

void DrainTasks() {
    std::unique_lock<std::mutex> lock(g_tasks_mutex);
    while (!g_tasks.empty()) {
        std::shared_ptr<Task> task = g_tasks.front();
        g_tasks.pop_front();
        lock.unlock();
        std::string reply = Run(task->line);
        lock.lock();
        task->reply = std::move(reply);
        task->done = true;
        g_tasks_cv.notify_all();
    }
}

HRESULT STDMETHODCALLTYPE PresentHook(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags) {
    g_in_present.fetch_add(1);
    g_frames.fetch_add(1, std::memory_order_relaxed);
    g_present_time = Now();
    if (g_timing) StampFrame();
    DrainTasks();
    if (g_trace) TraceFrame(swap_chain);
    const HRESULT hr = g_orig_present(swap_chain, sync_interval, flags);
    g_in_present.fetch_sub(1);
    return hr;
}

bool ExeMatchesSdk(uintptr_t base) {
    auto dos = (PIMAGE_DOS_HEADER)base;
    auto nt = (PIMAGE_NT_HEADERS)(base + dos->e_lfanew);
    const uint32_t stamp = nt->FileHeader.TimeDateStamp;
    if (stamp != sdk::kExeTimestamp) {
        Log("exe TimeDateStamp 0x%08X does not match the SDK (0x%08X); not installing", stamp, sdk::kExeTimestamp);
        return false;
    }
    return true;
}

// The swap chain vtable of a throwaway device: DXGI shares it with the game's swap chain.
void** FindPresentSlot() {
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"stellaris_bench_dummy";
    RegisterClassExW(&wc);
    HWND wnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    if (!wnd) return nullptr;
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = wnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    IDXGISwapChain* swap_chain = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                               D3D11_SDK_VERSION, &sd, &swap_chain, &device, nullptr, &context);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
                                           &swap_chain, &device, nullptr, &context);
    }
    void** slot = nullptr;
    if (SUCCEEDED(hr) && swap_chain) {
        slot = &(*(void***)swap_chain)[8];  // IDXGISwapChain::Present
    } else {
        Log("D3D11CreateDeviceAndSwapChain failed: 0x%08X", (unsigned)hr);
    }
    if (swap_chain) swap_chain->Release();
    if (context) context->Release();
    if (device) device->Release();
    DestroyWindow(wnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return slot;
}

bool WriteSlot(void** slot, void* value) {
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

}  // namespace

bool Install(uintptr_t base) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpc_period = 1.0 / (double)f.QuadPart;
    if (!ExeMatchesSdk(base)) return false;
    g_base = base;
    void** slot = FindPresentSlot();
    if (!slot) return false;
    g_orig_present = (FnPresent)*slot;
    if (!WriteSlot(slot, (void*)&PresentHook)) {
        Log("could not patch the Present slot at %p", (void*)slot);
        return false;
    }
    g_present_slot = slot;
    Log("patched IDXGISwapChain::Present slot %p (was %p)", (void*)slot, (void*)g_orig_present);
    g_use_saved_random = (uint8_t*)(base + sdk::glob::UseSavedRandom);
    *g_use_saved_random = 1;
    Log("UseSavedRandom set: a save loaded from now on keeps its random seed, so runs of it repeat exactly");
    return true;
}

void Uninstall() {
    g_mouse_on.store(false);
    if (g_mouse_slot) {
        WriteSlot(g_mouse_slot, (void*)g_orig_mouse);
        g_mouse_slot = nullptr;
    }
    if (!g_present_slot) return;
    WriteSlot(g_present_slot, (void*)g_orig_present);
    g_present_slot = nullptr;
    // a frame already inside the hook finishes its original Present call; the last instructions
    // after it are microseconds, the sleep covers them
    for (int i = 0; i < 500 && g_in_present.load() != 0; ++i) Sleep(10);
    Sleep(200);
    StopTrace();
    // wake anyone still waiting for a command; it will time out
    std::lock_guard<std::mutex> lock(g_tasks_mutex);
    g_tasks.clear();
    g_tasks_cv.notify_all();
}

std::string Execute(const std::string& line, unsigned timeout_ms) {
    if (!g_present_slot) return Error("not installed");
    auto task = std::make_shared<Task>();
    task->line = line;
    std::unique_lock<std::mutex> lock(g_tasks_mutex);
    g_tasks.push_back(task);
    if (!g_tasks_cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] { return task->done; })) {
        // no frame rendered in time (minimized window, loading screen)
        for (auto it = g_tasks.begin(); it != g_tasks.end(); ++it) {
            if (*it == task) {
                g_tasks.erase(it);
                break;
            }
        }
        return Error("timeout: no frame rendered");
    }
    return task->reply;
}

}  // namespace bench
