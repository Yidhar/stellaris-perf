// The game start's file questions answered from folder listings (perf_startup.hpp, startup_file_cache).
//
// The virtual file system asks Windows about one path at a time. "Does this file exist" is asked once per search root
// (the game folder and every mod) with GetFileAttributesExW, and reading a file tries to open it under every root in
// turn with CreateFileW until one has it. With 24 mods that was 826,000 different paths, each asked once, and most
// opens failing: 15 s of the main thread and a fifth of the loader threads' time. A per-path memory cannot help there.
//
// Here a folder is listed once (FindFirstFileExW, the same attributes, times and sizes GetFileAttributesExW returns),
// and every later question about a name in it is answered from the listing, present or absent. A folder that is not in
// its parent's listing is known to be missing without asking. What the listing cannot decide goes to Windows.
#include "perf_state.hpp"
#include "perf_startup.hpp"
#include "perf_tweaks.hpp"

#include <windows.h>
#include <atomic>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace perf::startup::files {
namespace {

using FnGetFileAttributesExW = BOOL(WINAPI*)(LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
using FnCreateFileW = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using FnCreateDirectoryW = BOOL(WINAPI*)(LPCWSTR, LPSECURITY_ATTRIBUTES);
using FnDeleteFileW = BOOL(WINAPI*)(LPCWSTR);
using FnMoveFileExW = BOOL(WINAPI*)(LPCWSTR, LPCWSTR, DWORD);

FnGetFileAttributesExW g_real_gfa = nullptr;
FnCreateFileW g_real_create = nullptr;
FnCreateDirectoryW g_real_mkdir = nullptr;
FnDeleteFileW g_real_delete = nullptr;
FnMoveFileExW g_real_move = nullptr;
struct Patched {
    void** slot;
    void* real;
};
std::vector<Patched> g_patched;  // stellaris.exe's import table entries that point here now

std::atomic<int> g_mode{ 1 };          // 0 off, 1 on, 2 verify
std::atomic<bool> g_on{ false };       // answering: from Install until the main loop's first frame
std::atomic<bool> g_ended{ false };
std::wstring g_game_dir;               // normalized, no trailing '/'

std::atomic<uint64_t> g_answered{ 0 }, g_refused{ 0 }, g_asked{ 0 }, g_outside{ 0 }, g_listed{ 0 }, g_names{ 0 }, g_probed{ 0 },
    g_inferred{ 0 }, g_opaque{ 0 }, g_forgotten{ 0 }, g_dropped{ 0 }, g_mismatches{ 0 }, g_verified{ 0 }, g_list_cycles{ 0 };

// ---- paths --------------------------------------------------------------------------------------------------------

constexpr size_t kPathMax = 520;

// A path as the index keys it: '/' separators and ASCII letters in lower case (Windows compares names without regard
// to case; for letters beyond ASCII its own table decides, so a name with such letters that the listing does not have
// is asked about instead of being called absent).
struct Path {
    std::wstring_view dir, leaf;  // into the caller's buffer; dir has no trailing '/'
    bool plain_leaf;              // ASCII only
};

bool Under(std::wstring_view dir, std::wstring_view marker) {
    const size_t at = dir.find(marker);
    if (at == std::wstring_view::npos) return false;
    const size_t end = at + marker.size();
    return end == dir.size() || dir[end] == L'/';
}

// Folders the game reads but does not change while it starts: its own, the workshop's mods, the mod folder.
bool Listable(std::wstring_view dir) {
    const size_t g = g_game_dir.size();
    if (g && dir.size() >= g && dir.compare(0, g, g_game_dir) == 0 && (dir.size() == g || dir[g] == L'/')) return true;
    return Under(dir, L"/steamapps/workshop/content") || Under(dir, L"/paradox interactive/stellaris/mod");
}

wchar_t Fold(wchar_t c) { return c == L'\\' ? L'/' : (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c; }

bool ComponentOk(const wchar_t* s, size_t n) {
    if (n == 0) return false;  // "//" or a trailing separator
    const wchar_t last = s[n - 1];
    return last != L'.' && last != L' ';  // ".", "..", and names Windows would trim
}

// False: not a path the index answers (not "x:\folder\name" in plain form, or outside the listed folders).
bool Normalize(const wchar_t* path, wchar_t* buf, Path* out) {
    if (!path[0] || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/')) return false;
    size_t n = 0, last = 2, start = 3;
    bool plain = true;
    for (; path[n]; ++n) {
        if (n >= kPathMax - 1) return false;
        const wchar_t c = Fold(path[n]);
        if (c == L'/') {
            if (n > 2 && !ComponentOk(buf + start, n - start)) return false;
            last = n;
            start = n + 1;
            plain = true;
        } else if (c < 0x20 || c == L'*' || c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|' || c == L'~' ||
                   (c == L':' && n != 1)) {
            return false;  // wildcards, streams, short names: Windows' business
        } else if (c >= 0x80) {
            plain = false;
        }
        buf[n] = c;
    }
    if (n < 4 || !ComponentOk(buf + start, n - start)) return false;
    buf[n] = 0;
    out->dir = std::wstring_view(buf, last);
    out->leaf = std::wstring_view(buf + last + 1, n - last - 1);
    out->plain_leaf = plain;
    return Listable(out->dir);
}

bool Plain(std::wstring_view s) {
    for (const wchar_t c : s) {
        if (c >= 0x80) return false;
    }
    return true;
}

// For calls that change the file system: could this path be inside the listed folders at all (loose on purpose).
bool MaybeInside(const wchar_t* path) {
    if (!path) return false;
    wchar_t buf[kPathMax];
    size_t n = 0;
    for (; path[n]; ++n) {
        if (n >= kPathMax - 1) return true;
        buf[n] = Fold(path[n]);
    }
    const std::wstring_view s(buf, n);
    return (!g_game_dir.empty() && s.find(g_game_dir) != std::wstring_view::npos) ||
           s.find(L"/steamapps/workshop/content") != std::wstring_view::npos ||
           s.find(L"/paradox interactive/stellaris/mod") != std::wstring_view::npos;
}

// ---- the index ----------------------------------------------------------------------------------------------------

struct Hash {
    using is_transparent = void;
    size_t operator()(std::wstring_view s) const noexcept {
        uint64_t h = 1469598103934665603ull;
        for (const wchar_t c : s) h = (h ^ c) * 1099511628211ull;
        return (size_t)h;
    }
};
struct Eq {
    using is_transparent = void;
    bool operator()(std::wstring_view a, std::wstring_view b) const noexcept { return a == b; }
};

struct Dir {
    enum State : uint8_t {
        Listed,   // names has everything in it
        Missing,  // no such folder: `error` is what Windows answers about anything inside
        Opaque,   // could not be listed although something is there: every question goes to Windows
    };
    State state = Opaque;
    DWORD error = 0;
    std::unordered_map<std::wstring, WIN32_FILE_ATTRIBUTE_DATA, Hash, Eq> names;
};

SRWLOCK g_lock = SRWLOCK_INIT;
std::unordered_map<std::wstring, Dir, Hash, Eq> g_dirs;

struct Info {
    Dir::State state;
    DWORD error;
    bool has;
    WIN32_FILE_ATTRIBUTE_DATA data;
};

Info Describe(const Dir& d, std::wstring_view name) {
    Info i{ d.state, d.error, false, {} };
    if (d.state == Dir::Listed) {
        const auto it = d.names.find(name);
        if (it != d.names.end()) {
            i.has = true;
            i.data = it->second;
        }
    }
    return i;
}

Info Ensure(std::wstring_view dir, std::wstring_view name, const wchar_t* probe);

// Lists one folder. `probe`: the path being asked about inside it, in the caller's own spelling; when the folder
// cannot be listed, Windows' answer about that path tells what it says about everything in there.
Dir Build(std::wstring_view dir, const wchar_t* probe) {
    Dir d;
    const auto missing = [&d](DWORD error) {
        d.state = Dir::Missing;
        d.error = error;
    };
    // a folder that its (listed) parent does not have, or under a missing one: no such path
    const size_t cut = dir.rfind(L'/');
    if (cut != std::wstring_view::npos && cut > 2) {
        const std::wstring_view parent = dir.substr(0, cut), name = dir.substr(cut + 1);
        if (Listable(parent)) {
            const Info p = Ensure(parent, name, nullptr);
            if ((p.state == Dir::Missing && p.error == ERROR_PATH_NOT_FOUND) || (p.state == Dir::Listed && !p.has && Plain(name))) {
                g_inferred.fetch_add(1, std::memory_order_relaxed);
                missing(ERROR_PATH_NOT_FOUND);
                return d;
            }
        }
    }
    const uint64_t t0 = __rdtsc();
    std::wstring pattern(dir);
    for (wchar_t& c : pattern) {
        if (c == L'/') c = L'\\';
    }
    pattern += L"\\*";
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        WIN32_FILE_ATTRIBUTE_DATA unused;
        if (probe) {
            if (!g_real_gfa(probe, GetFileExInfoStandard, &unused)) {
                missing(GetLastError());
                g_probed.fetch_add(1, std::memory_order_relaxed);
            }
        } else if (e == ERROR_PATH_NOT_FOUND) {
            missing(e);
            g_probed.fetch_add(1, std::memory_order_relaxed);
        }
        if (d.state == Dir::Opaque) g_opaque.fetch_add(1, std::memory_order_relaxed);
        g_list_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
        return d;
    }
    do {
        const wchar_t* s = fd.cFileName;
        if (s[0] == L'.' && (!s[1] || (s[1] == L'.' && !s[2]))) continue;
        std::wstring key(s);
        for (wchar_t& c : key) c = Fold(c);
        WIN32_FILE_ATTRIBUTE_DATA a;
        a.dwFileAttributes = fd.dwFileAttributes;
        a.ftCreationTime = fd.ftCreationTime;
        a.ftLastAccessTime = fd.ftLastAccessTime;
        a.ftLastWriteTime = fd.ftLastWriteTime;
        a.nFileSizeHigh = fd.nFileSizeHigh;
        a.nFileSizeLow = fd.nFileSizeLow;
        d.names.emplace(std::move(key), a);
    } while (FindNextFileW(h, &fd));
    const DWORD e = GetLastError();
    FindClose(h);
    if (e == ERROR_NO_MORE_FILES) {
        d.state = Dir::Listed;
        g_listed.fetch_add(1, std::memory_order_relaxed);
        g_names.fetch_add(d.names.size(), std::memory_order_relaxed);
    } else {
        d.names.clear();  // the listing broke off: not the whole truth
        g_opaque.fetch_add(1, std::memory_order_relaxed);
    }
    g_list_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    return d;
}

// What the index knows about `name` in `dir`; lists the folder (and the folders above it, up to the listed roots) when
// it has not been yet.
Info Ensure(std::wstring_view dir, std::wstring_view name, const wchar_t* probe) {
    AcquireSRWLockShared(&g_lock);
    const auto it = g_dirs.find(dir);
    if (it != g_dirs.end()) {
        const Info i = Describe(it->second, name);
        ReleaseSRWLockShared(&g_lock);
        return i;
    }
    ReleaseSRWLockShared(&g_lock);
    Dir d = Build(dir, probe);  // no lock held: it asks Windows, and two threads listing the same folder agree
    const Info i = Describe(d, name);
    AcquireSRWLockExclusive(&g_lock);
    if (g_on.load(std::memory_order_relaxed)) g_dirs.try_emplace(std::wstring(dir), std::move(d));
    ReleaseSRWLockExclusive(&g_lock);
    return i;
}

enum class Kind { Present, Absent, Ask };
struct Answer {
    Kind kind;
    DWORD error;
    WIN32_FILE_ATTRIBUTE_DATA data;
};

Answer Lookup(const Path& p, const wchar_t* original) {
    const Info i = Ensure(p.dir, p.leaf, original);
    if (i.state == Dir::Listed) {
        if (i.has) {
            // a folder's times in its parent's listing lag behind the folder's own (NTFS updates them lazily), and a
            // link's target is not the listing's business: Windows answers those
            if (i.data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return { Kind::Ask, 0, {} };
            return { Kind::Present, 0, i.data };
        }
        if (p.plain_leaf) return { Kind::Absent, ERROR_FILE_NOT_FOUND, {} };
    } else if (i.state == Dir::Missing) {
        return { Kind::Absent, i.error, {} };
    }
    return { Kind::Ask, 0, {} };
}

void Mismatch(const wchar_t* what, const wchar_t* path, const Answer& a, bool ok, DWORD error,
              const WIN32_FILE_ATTRIBUTE_DATA* w = nullptr) {
    if (g_mismatches.fetch_add(1, std::memory_order_relaxed) >= 20) return;
    if (a.kind == Kind::Present && ok && w) {
        Log("startup: file index differs from Windows (%ls) for %ls: attributes %lx / %lx, size %lu / %lu, written %08lx%08lx / "
            "%08lx%08lx, created %08lx%08lx / %08lx%08lx", what, path, (unsigned long)a.data.dwFileAttributes,
            (unsigned long)w->dwFileAttributes, (unsigned long)a.data.nFileSizeLow, (unsigned long)w->nFileSizeLow,
            (unsigned long)a.data.ftLastWriteTime.dwHighDateTime, (unsigned long)a.data.ftLastWriteTime.dwLowDateTime,
            (unsigned long)w->ftLastWriteTime.dwHighDateTime, (unsigned long)w->ftLastWriteTime.dwLowDateTime,
            (unsigned long)a.data.ftCreationTime.dwHighDateTime, (unsigned long)a.data.ftCreationTime.dwLowDateTime,
            (unsigned long)w->ftCreationTime.dwHighDateTime, (unsigned long)w->ftCreationTime.dwLowDateTime);
        return;
    }
    Log("startup: file index differs from Windows (%ls) for %ls: index %s error %lu, Windows %s error %lu", what, path,
        a.kind == Kind::Present ? "present" : "absent", (unsigned long)a.error, ok ? "present" : "absent", (unsigned long)error);
}

// One folder's listing is no longer the truth (a file was created or written in it).
void Forget(std::wstring_view dir) {
    AcquireSRWLockExclusive(&g_lock);
    const auto it = g_dirs.find(dir);
    if (it != g_dirs.end()) {
        g_dirs.erase(it);
        g_forgotten.fetch_add(1, std::memory_order_relaxed);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// Folders or files were created, removed or renamed in there: start over.
void Drop() {
    AcquireSRWLockExclusive(&g_lock);
    if (!g_dirs.empty()) {
        g_dirs.clear();
        g_dropped.fetch_add(1, std::memory_order_relaxed);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

int Mode() { return g_on.load(std::memory_order_acquire) ? g_mode.load(std::memory_order_relaxed) : 0; }

// ---- the import table entries -------------------------------------------------------------------------------------

BOOL WINAPI GetFileAttributesExDetour(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info) {
    const int mode = Mode();
    if (!mode || level != GetFileExInfoStandard || !name || !info) return g_real_gfa(name, level, info);
    wchar_t buf[kPathMax];
    Path p;
    if (!Normalize(name, buf, &p)) {
        g_outside.fetch_add(1, std::memory_order_relaxed);
        return g_real_gfa(name, level, info);
    }
    const Answer a = Lookup(p, name);
    if (a.kind == Kind::Ask) {
        g_asked.fetch_add(1, std::memory_order_relaxed);
        return g_real_gfa(name, level, info);
    }
    if (mode == 2) {
        const BOOL ok = g_real_gfa(name, level, info);
        const DWORD error = GetLastError();
        const auto* w = (const WIN32_FILE_ATTRIBUTE_DATA*)info;
        g_verified.fetch_add(1, std::memory_order_relaxed);
        const bool same = a.kind == Kind::Present
                              ? ok && w->dwFileAttributes == a.data.dwFileAttributes && w->nFileSizeHigh == a.data.nFileSizeHigh &&
                                    w->nFileSizeLow == a.data.nFileSizeLow &&
                                    CompareFileTime(&w->ftLastWriteTime, &a.data.ftLastWriteTime) == 0 &&
                                    CompareFileTime(&w->ftCreationTime, &a.data.ftCreationTime) == 0
                              : !ok && error == a.error;
        if (!same) Mismatch(L"attributes", name, a, ok != FALSE, error, w);
        SetLastError(error);
        return ok;
    }
    g_answered.fetch_add(1, std::memory_order_relaxed);
    if (a.kind == Kind::Present) {
        memcpy(info, &a.data, sizeof a.data);
        return TRUE;
    }
    SetLastError(a.error);
    return FALSE;
}

constexpr DWORD kReadAccess =
    GENERIC_READ | GENERIC_EXECUTE | FILE_READ_DATA | FILE_READ_ATTRIBUTES | FILE_READ_EA | FILE_EXECUTE | READ_CONTROL | SYNCHRONIZE;

HANDLE WINAPI CreateFileDetour(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags,
                               HANDLE tmpl) {
    const int mode = Mode();
    if (!mode || !name) return g_real_create(name, access, share, sa, disposition, flags, tmpl);
    wchar_t buf[kPathMax];
    Path p;
    const bool reads = disposition == OPEN_EXISTING && (access & ~kReadAccess) == 0;
    if (!reads) {
        const HANDLE h = g_real_create(name, access, share, sa, disposition, flags, tmpl);
        const DWORD error = GetLastError();
        if (Normalize(name, buf, &p)) {
            Forget(p.dir);
        } else if (MaybeInside(name)) {
            Drop();
        }
        SetLastError(error);
        return h;
    }
    if (Normalize(name, buf, &p)) {
        // a file the listing does not have cannot be opened; one it has is Windows' to open
        const Answer a = Lookup(p, name);
        if (a.kind == Kind::Absent) {
            if (mode == 2) {
                const HANDLE h = g_real_create(name, access, share, sa, disposition, flags, tmpl);
                const DWORD error = GetLastError();
                g_verified.fetch_add(1, std::memory_order_relaxed);
                if (h != INVALID_HANDLE_VALUE || error != a.error) Mismatch(L"open", name, a, h != INVALID_HANDLE_VALUE, error);
                SetLastError(error);
                return h;
            }
            g_refused.fetch_add(1, std::memory_order_relaxed);
            SetLastError(a.error);
            return INVALID_HANDLE_VALUE;
        }
    }
    return g_real_create(name, access, share, sa, disposition, flags, tmpl);
}

void Changed(const wchar_t* a, const wchar_t* b = nullptr) {
    if (Mode() && (MaybeInside(a) || MaybeInside(b))) {
        const DWORD error = GetLastError();
        Drop();
        SetLastError(error);
    }
}

BOOL WINAPI CreateDirectoryDetour(LPCWSTR name, LPSECURITY_ATTRIBUTES sa) {
    const BOOL ok = g_real_mkdir(name, sa);
    Changed(name);
    return ok;
}

BOOL WINAPI DeleteFileDetour(LPCWSTR name) {
    const BOOL ok = g_real_delete(name);
    Changed(name);
    return ok;
}

BOOL WINAPI MoveFileExDetour(LPCWSTR from, LPCWSTR to, DWORD flags) {
    const BOOL ok = g_real_move(from, to, flags);
    Changed(from, to);
    return ok;
}

void** FindImport(uintptr_t base, const char* function) {
    auto dos = (const IMAGE_DOS_HEADER*)base;
    auto nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto d = (const IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; ++d) {
        auto names = (const IMAGE_THUNK_DATA*)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        auto slots = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto by_name = (const IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData);
            if (strcmp((const char*)by_name->Name, function) == 0) return (void**)&slots->u1.Function;
        }
    }
    return nullptr;
}

bool SetSlot(void** slot, void* value) {
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

// Points one import of stellaris.exe at `detour`; *real gets the function it pointed at.
template <typename Fn>
bool Patch(uintptr_t base, const char* function, Fn detour, Fn* real) {
    void** slot = FindImport(base, function);
    if (!slot) return false;
    *real = (Fn)*slot;  // before the entry changes: a call can come through at once
    if (!SetSlot(slot, (void*)detour)) {
        *real = nullptr;
        return false;
    }
    g_patched.push_back({ slot, (void*)*real });
    return true;
}

}  // namespace

bool Install(uintptr_t base) {
    wchar_t exe[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, exe, (DWORD)(sizeof exe / sizeof exe[0]));
    if (n && n < sizeof exe / sizeof exe[0]) {
        std::wstring dir(exe);
        for (wchar_t& c : dir) c = Fold(c);
        const size_t cut = dir.find_last_of(L'/');
        if (cut != std::wstring::npos && cut > 2) g_game_dir = dir.substr(0, cut);
    }
    g_on.store(g_mode.load() != 0);
    if (!Patch(base, "GetFileAttributesExW", &GetFileAttributesExDetour, &g_real_gfa)) {
        g_on.store(false);
        Log("startup: stellaris.exe's GetFileAttributesExW import could not be patched; startup_file_cache unavailable");
        return false;
    }
    const bool open = Patch(base, "CreateFileW", &CreateFileDetour, &g_real_create);
    const bool changes = Patch(base, "CreateDirectoryW", &CreateDirectoryDetour, &g_real_mkdir) &
                         Patch(base, "DeleteFileW", &DeleteFileDetour, &g_real_delete) &
                         Patch(base, "MoveFileExW", &MoveFileExDetour, &g_real_move);
    if (!open || !changes) {
        state::Note(state::Id::File, state::Level::Partial, "file_imports");
        Log("startup: file index without %s%s", open ? "" : "the open of missing files refused ",
            changes ? "" : "(the game's own folder changes are not all seen)");
    }
    return true;
}

void Uninstall() {
    End("unload");
    for (const Patched& p : g_patched) SetSlot(p.slot, p.real);
    g_patched.clear();
}

void SetMode(int mode) {
    g_mode.store(mode);
    if (mode == 0 && g_on.load()) End("switched off");
}

bool Ended() { return g_ended.load(std::memory_order_relaxed); }

void End(const char* why) {
    if (g_ended.exchange(true)) return;
    g_on.store(false, std::memory_order_release);
    AcquireSRWLockExclusive(&g_lock);
    std::unordered_map<std::wstring, Dir, Hash, Eq>().swap(g_dirs);
    ReleaseSRWLockExclusive(&g_lock);
    Log("startup: file index ended (%s): %llu questions answered from %llu folder listings (%llu names), %llu opens of missing "
        "files refused, %llu asked Windows, %llu outside the listed folders; %llu missing folders asked about, %llu known from "
        "the folder above, %llu not listable; %llu listings forgotten, %llu times started over; verify: %llu checked, %llu "
        "different",
        why, (unsigned long long)g_answered.load(), (unsigned long long)g_listed.load(), (unsigned long long)g_names.load(),
        (unsigned long long)g_refused.load(), (unsigned long long)g_asked.load(), (unsigned long long)g_outside.load(),
        (unsigned long long)g_probed.load(), (unsigned long long)g_inferred.load(), (unsigned long long)g_opaque.load(),
        (unsigned long long)g_forgotten.load(), (unsigned long long)g_dropped.load(), (unsigned long long)g_verified.load(),
        (unsigned long long)g_mismatches.load());
}

std::string Stats() {
    char buf[320];
    snprintf(buf, sizeof buf, "file_index=%s answered=%llu opens_refused=%llu asked=%llu outside=%llu folders=%llu missing=%llu+%llu "
                              "forgotten=%llu dropped=%llu mismatches=%llu",
             g_patched.empty() ? "unavailable" : (g_ended.load() ? "ended" : (g_on.load() ? std::to_string(g_mode.load()).c_str() : "off")),
             (unsigned long long)g_answered.load(), (unsigned long long)g_refused.load(), (unsigned long long)g_asked.load(),
             (unsigned long long)g_outside.load(), (unsigned long long)g_listed.load(), (unsigned long long)g_probed.load(),
             (unsigned long long)g_inferred.load(), (unsigned long long)g_forgotten.load(), (unsigned long long)g_dropped.load(),
             (unsigned long long)g_mismatches.load());
    return buf;
}

}  // namespace perf::startup::files
