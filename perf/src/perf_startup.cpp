// The game start's slow spots on the main thread (perf_startup.hpp); the file questions are in perf_startup_files.cpp,
// the engine functions replaced whole in perf_startup_script.cpp.
//
// Five of the patches sit inside engine functions: MinHook places its jump at the start of the loop to replace, and the
// jump leads to a few instructions generated here (a "stub") that call a C++ function and continue at the engine's own
// instructions after the loop, with the registers the loop would have left. Every patch site is checked byte for byte
// first (layout constants against the SDK); a mismatch leaves that part off and says so in the log.
#include "perf_state.hpp"
#include "perf_startup.hpp"
#include "perf_tweaks.hpp"

#include "MinHook.h"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace perf::startup {
namespace {

uintptr_t g_base = 0;
uintptr_t g_image_end = 0;

std::atomic<int> g_log_mode{ 1 };
std::atomic<int> g_lookup_mode{ 1 };
std::atomic<int> g_script_mode{ 1 };

// ---- patterns and stubs -------------------------------------------------------------------------------------------

// "48 8b ?? ..." -> bytes and a mask (?? = any byte)
struct Pattern {
    std::vector<uint8_t> bytes, mask;
};

Pattern Parse(const char* text) {
    Pattern p;
    for (const char* s = text; *s;) {
        if (*s == ' ') {
            ++s;
            continue;
        }
        if (s[0] == '?' && s[1] == '?') {
            p.bytes.push_back(0);
            p.mask.push_back(0);
        } else {
            p.bytes.push_back((uint8_t)strtoul(std::string(s, 2).c_str(), nullptr, 16));
            p.mask.push_back(1);
        }
        s += 2;
    }
    return p;
}

bool Matches(const uint8_t* at, const Pattern& p) {
    __try {
        for (size_t i = 0; i < p.bytes.size(); ++i) {
            if (p.mask[i] && at[i] != p.bytes[i]) return false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int32_t Rel32(const uint8_t* at) {
    int32_t v;
    memcpy(&v, at, 4);
    return v;
}

// The target of a rel8 jump whose opcode byte is at `at`.
const uint8_t* Jump8(const uint8_t* at) { return at + 2 + (int8_t)at[1]; }

// Executable memory for the stubs, one page, filled once at install.
struct Emitter {
    uint8_t* page = nullptr;
    size_t used = 0;
    std::vector<uint8_t> cur;
    void b(std::initializer_list<uint8_t> x) { cur.insert(cur.end(), x); }
    void q(uint64_t v) {
        for (int i = 0; i < 8; ++i) cur.push_back((uint8_t)(v >> (8 * i)));
    }
    void mov_rax(const void* p) {  // mov rax, imm64
        b({ 0x48, 0xB8 });
        q((uint64_t)p);
    }
    void call_rax() { b({ 0xFF, 0xD0 }); }
    void jmp_rax() { b({ 0xFF, 0xE0 }); }
    void jmp_abs(const void* p) {
        mov_rax(p);
        jmp_rax();
    }
    // Finishes the current stub: copies it into the page and returns its address.
    void* finish() {
        if (!page) {
            // executable from the start: MinHook only accepts an executable detour; sealed read-only after the fix-ups
            page = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (!page) return nullptr;
        }
        if (used + cur.size() > 4096) return nullptr;
        uint8_t* at = page + used;
        memcpy(at, cur.data(), cur.size());
        used += (cur.size() + 15) & ~(size_t)15;
        cur.clear();
        return at;
    }
    bool seal() {
        if (!page) return true;  // no stub was needed
        DWORD old;
        return VirtualProtect(page, 4096, PAGE_EXECUTE_READ, &old) && FlushInstructionCache(GetCurrentProcess(), page, 4096);
    }
};

// ---- startup_log_linear -------------------------------------------------------------------------------------------

using FnAppend = void* (*)(void* cstring, const char* chars, size_t length);
FnAppend g_append = nullptr;
std::atomic<uint64_t> g_log_messages{ 0 }, g_log_newlines{ 0 }, g_log_cycles{ 0 };
bool g_log_installed = false;

// The engine's CString: a header, then an MSVC std::string (buffer or pointer, size, capacity).
struct StdString {
    union {
        char buf[16];
        char* ptr;
    };
    size_t size, cap;
    char* data() { return cap >= 16 ? ptr : buf; }
};
static_assert(sizeof(StdString) == 32, "MSVC std::string layout");

// Called by the stub in place of the newline loop, with the line's CString. Inserts '\r' before every '\n' (what the
// loop's replace(pos, 1, "\r\n") does, '\r' already there or not). False: not done, the engine's loop runs.
bool LinearNewlines(void* cstring) {
    if (g_log_mode.load(std::memory_order_relaxed) == 0) return false;
    const uint64_t t0 = __rdtsc();
    StdString* s = (StdString*)((uint8_t*)cstring + sdk::rt::CString_text);
    const size_t n = s->size;
    size_t k = 0;
    for (const char *p = s->data(), *end = p + n; (p = (const char*)memchr(p, '\n', (size_t)(end - p))) != nullptr; ++p) ++k;
    if (k != 0) {
        const std::vector<char> filler(k, '\r');
        g_append(cstring, filler.data(), k);  // grows through the engine's allocator; the size is now n + k
        if (s->size != n + k) {
            Log("startup: CString append left %zu bytes, expected %zu; newlines may be wrong in this log line", s->size, n + k);
            return true;
        }
        char* d = s->data();
        size_t i = n, j = n + k;
        while (i != j) {  // from the back; once no '\n' is left in front, i == j and the rest is in place
            const char c = d[--i];
            d[--j] = c;
            if (c == '\n') d[--j] = '\r';
        }
    }
    g_log_messages.fetch_add(1, std::memory_order_relaxed);
    g_log_newlines.fetch_add(k, std::memory_order_relaxed);
    g_log_cycles.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    return true;
}

// The line writer's newline loop (CLogger_FormatLine), from its first instruction to the jump back. The replace call
// is the SDK site; the loop leaves through `jb`/`ja`/`je` to the instruction right after the closing jump. Behind it
// no register the loop set is read before being written again (r13 is reloaded, ebx/esi/edi reassigned).
const char kNewlineLoop[] =
    "48 8b df 41 bd 01 00 00 00 0f 1f 00 48 8d 7c 24 50 48 83 7c 24 68 10 48 0f 43 7c 24 50 48 8b 4c 24 60 49 3b cd "
    "72 7b 48 8d 41 ff 48 3b d8 77 72 48 8d 34 39 48 8d 0c 1f 4c 8b c6 4c 2b c1 ba 0a 00 00 00 e8 ?? ?? ?? ?? 48 85 c0 "
    "48 8b d8 74 52 80 38 0a 75 04 33 c9 eb 05 1b c9 41 0b cd 85 c9 74 0e 48 ff c3 4c 8b c6 4c 2b c3 48 8b cb eb ce "
    "48 2b df 48 83 fb ff 74 29 48 c7 44 24 20 02 00 00 00 4c 8d 0d ?? ?? ?? ?? 4d 8b c5 48 8b d3 48 8d 4c 24 ?? "
    "e8 ?? ?? ?? ?? 48 83 c3 02 e9 6a ff ff ff";
constexpr size_t kReplaceAt = 0x94;   // the call to CString::replace
constexpr size_t kStringDisp = 0x93;  // the disp8 of `lea rcx, [rsp + X]` before it: the line's CString

bool InstallLog(Emitter& em) {
    const Pattern p = Parse(kNewlineLoop);
    uint8_t* site = (uint8_t*)(g_base + sdk::site::CLogger_FormatLine_NewlineReplace);
    uint8_t* loop = site - kReplaceAt;
    if (p.bytes.size() != 0xA2 || !Matches(loop, p) || site + 5 + Rel32(site + 1) != (uint8_t*)(g_base + sdk::fn::CString_Replace) ||
        loop[0x25] != 0x72 || Jump8(loop + 0x25) != loop + p.bytes.size()) {
        Log("startup: the logger's newline loop is not where or what it was; startup_log_linear unavailable");
        return false;
    }
    const uint8_t disp = loop[kStringDisp];
    uint8_t* exit = loop + p.bytes.size();
    g_append = (FnAppend)(g_base + sdk::fn::CString_Append);
    // lea rcx, [rsp + disp]; call LinearNewlines; test al, al; jz engine; jmp exit; engine: jmp trampoline
    // (rsp is the writer's own, 16-byte aligned; [rsp, rsp + 0x20) is its outgoing home area, free here)
    static void* trampoline = nullptr;
    em.b({ 0x48, 0x8D, 0x4C, 0x24, disp });
    em.mov_rax((void*)&LinearNewlines);
    em.call_rax();
    em.b({ 0x84, 0xC0, 0x74, 0x0C });
    em.jmp_abs(exit);
    const size_t fix = em.cur.size() + 2;  // the trampoline is known only after MH_CreateHook: patched below
    em.jmp_abs(nullptr);
    uint8_t* stub = (uint8_t*)em.finish();
    if (!stub) return false;
    if (const MH_STATUS st = MH_CreateHook(loop, stub, &trampoline); st != MH_OK) {
        Log("startup: could not patch the logger's newline loop (%d)", (int)st);
        return false;
    }
    memcpy(stub + fix, &trampoline, 8);
    return true;  // enabled after the page is sealed
}

// ---- startup_lookup_hash: modifier definitions --------------------------------------------------------------------

// A hash index token -> first position over an array that only grows at its end. Rebuilt when the array moved or
// shrank, extended when it grew.
struct Index {
    SRWLOCK lock = SRWLOCK_INIT;
    const uint8_t* data = nullptr;
    int indexed = 0;
    std::unordered_map<int32_t, int32_t> map;
    std::atomic<uint64_t> hits{ 0 }, misses{ 0 }, rebuilds{ 0 }, mismatches{ 0 }, scans{ 0 };

    // -1 when absent. stride/offset: the elements' size and where their token is.
    int Find(const uint8_t* arr, int count, int32_t token, ptrdiff_t stride, ptrdiff_t offset) {
        for (int round = 0; round < 3; ++round) {
            AcquireSRWLockShared(&lock);
            if (data == arr && indexed == count) {
                const auto it = map.find(token);
                const int r = it == map.end() ? -1 : it->second;
                ReleaseSRWLockShared(&lock);
                if (r < 0 || *(const int32_t*)(arr + (ptrdiff_t)r * stride + offset) == token) {
                    (r < 0 ? misses : hits).fetch_add(1, std::memory_order_relaxed);
                    return r;
                }
                AcquireSRWLockExclusive(&lock);  // an element changed under the index: from scratch
                data = nullptr;
                ReleaseSRWLockExclusive(&lock);
                continue;
            }
            ReleaseSRWLockShared(&lock);
            AcquireSRWLockExclusive(&lock);
            if (data != arr || indexed > count) {
                map.clear();
                map.reserve((size_t)count * 2);
                data = arr;
                indexed = 0;
                rebuilds.fetch_add(1, std::memory_order_relaxed);
            }
            for (; indexed < count; ++indexed) map.try_emplace(*(const int32_t*)(arr + (ptrdiff_t)indexed * stride + offset), indexed);
            ReleaseSRWLockExclusive(&lock);
        }
        return Scan(arr, count, token, stride, offset);
    }
    int Scan(const uint8_t* arr, int count, int32_t token, ptrdiff_t stride, ptrdiff_t offset) {
        scans.fetch_add(1, std::memory_order_relaxed);
        for (int i = 0; i < count; ++i) {
            if (*(const int32_t*)(arr + (ptrdiff_t)i * stride + offset) == token) return i;
        }
        return -1;
    }
    void Clear() {
        AcquireSRWLockExclusive(&lock);
        map.clear();
        map.rehash(0);
        data = nullptr;
        indexed = 0;
        ReleaseSRWLockExclusive(&lock);
    }
};

Index g_modifiers;
bool g_modifier_installed = false;

// TryReadMember's search: the position of the definition with this token, -1 when there is none.
int FindModifierDefinition(int32_t token) {
    const uint8_t* arr = *(const uint8_t* const*)(g_base + sdk::glob::CModifier_Definitions);
    const int count = *(const int32_t*)(g_base + sdk::glob::CModifier_Definitions + sdk::rt::CModifierDefinitions_count);
    if (count <= 0) return -1;
    const int mode = g_lookup_mode.load(std::memory_order_relaxed);
    constexpr ptrdiff_t stride = sdk::rt::CModifierDefinition_size, offset = sdk::rt::CModifierDefinition_token;
    if (mode == 0) return g_modifiers.Scan(arr, count, token, stride, offset);
    const int r = g_modifiers.Find(arr, count, token, stride, offset);
    if (mode == 2) {
        const int s = g_modifiers.Scan(arr, count, token, stride, offset);
        if (s != r) g_modifiers.mismatches.fetch_add(1, std::memory_order_relaxed);
        return s;
    }
    return r;
}

// TryReadMember from its entry through the scan: the `xor edi, edi` at +0x29 starts the scan (edi = the position),
// `jle` (empty array) and the end of the scan lead to "not a member" (+0x5B), `je` to the found path (+0x6D), which
// reads edi, rbx (reader) and rsi (modifier) only.
const char kTryReadMember[] =
    "48 89 5c 24 08 55 56 57 48 83 ec 60 48 8b da 48 8b f1 41 83 f8 1b 0f 84 ?? ?? ?? ?? 41 81 f8 f0 00 00 00 "
    "0f 84 ?? ?? ?? ?? 33 ff 4c 63 0d ?? ?? ?? ?? 4d 85 c9 7e 24 33 d2 48 8b 05 ?? ?? ?? ?? 48 05 ?? ?? ?? ?? "
    "44 39 00 74 22 ff c7 48 ff c2 48 05 ?? ?? ?? ?? 49 3b d1 7c eb";

bool InstallModifier(Emitter& em) {
    uint8_t* f = (uint8_t*)(g_base + sdk::fn::CPdxModifier_TryReadMember);
    const uintptr_t defs = g_base + sdk::glob::CModifier_Definitions;
    if (!Matches(f, Parse(kTryReadMember)) || (uintptr_t)(f + 50 + Rel32(f + 46)) != defs + sdk::rt::CModifierDefinitions_count ||
        (uintptr_t)(f + 64 + Rel32(f + 60)) != defs || Rel32(f + 66) != sdk::rt::CModifierDefinition_token ||
        Rel32(f + 82) != sdk::rt::CModifierDefinition_size || Jump8(f + 53) != f + 0x5B || Jump8(f + 73) != f + 0x6D) {
        Log("startup: CPdxModifier::TryReadMember's scan is not what it was; its hash lookup is unavailable");
        return false;
    }
    // mov ecx, r8d; call FindModifierDefinition; mov edi, eax; test eax, eax; js not_found; jmp found; not_found: jmp
    // (rsp: entry - 8 - 3 pushes - 0x60, 16-byte aligned; [rsp, rsp + 0x20) is the function's outgoing home area)
    em.b({ 0x44, 0x89, 0xC1 });
    em.mov_rax((void*)&FindModifierDefinition);
    em.call_rax();
    em.b({ 0x89, 0xC7, 0x85, 0xC0, 0x78, 0x0C });
    em.jmp_abs(f + 0x6D);
    em.jmp_abs(f + 0x5B);
    void* stub = em.finish();
    void* t = nullptr;
    const MH_STATUS st = stub ? MH_CreateHook(f + 0x29, stub, &t) : MH_ERROR_MEMORY_ALLOC;
    if (st != MH_OK) Log("startup: could not patch TryReadMember's scan (%d)", (int)st);
    return st == MH_OK;
}

// ---- startup_lookup_hash: global scripted variables ---------------------------------------------------------------

using FnFindVariable = bool (*)(int32_t token, const void* variables, void* out);
FnFindVariable g_orig_find_variable = nullptr;
std::mutex g_variables_mutex;
std::unordered_map<const void*, Index*> g_variable_indexes;  // per static array object; never freed while hooked
std::atomic<uint64_t> g_variable_local{ 0 };
bool g_variable_installed = false;

Index* VariableIndex(const void* arr) {
    std::lock_guard<std::mutex> lock(g_variables_mutex);
    Index*& slot = g_variable_indexes[arr];
    if (!slot) slot = new Index();
    return slot;
}

bool FindVariableDetour(int32_t token, const void* variables, void* out) {
    const int mode = g_lookup_mode.load(std::memory_order_relaxed);
    const uintptr_t a = (uintptr_t)variables;
    if (mode == 0 || a < g_base || a >= g_image_end) {  // a file's own variables: few, and the array is short-lived
        g_variable_local.fetch_add(1, std::memory_order_relaxed);
        return g_orig_find_variable(token, variables, out);
    }
    const uint8_t* data = *(const uint8_t* const*)((const uint8_t*)variables + sdk::rt::CPdxArray_data);
    const int count = *(const int32_t*)((const uint8_t*)variables + sdk::rt::CPdxArray_count);
    if (count <= 0) return false;
    constexpr ptrdiff_t stride = sdk::rt::CScriptedVariable_size, offset = sdk::rt::CScriptedVariable_token;
    Index* index = VariableIndex(variables);
    int r = index->Find(data, count, token, stride, offset);
    if (mode == 2) {
        const int s = index->Scan(data, count, token, stride, offset);
        if (s != r) index->mismatches.fetch_add(1, std::memory_order_relaxed);
        r = s;
    }
    if (r < 0) return false;  // the engine's "not found" writes nothing
    // the engine's own copy of the value, through a one-element view of the array that starts at the found variable
    alignas(8) uint8_t view[0x40] = {};
    static_assert(sdk::rt::CPdxArray_data + 8 <= sizeof(view) && sdk::rt::CPdxArray_count + 4 <= sizeof(view), "array view");
    *(const uint8_t**)(view + sdk::rt::CPdxArray_data) = data + (ptrdiff_t)r * stride;
    *(int32_t*)(view + sdk::rt::CPdxArray_count) = 1;
    return g_orig_find_variable(token, view, out);
}

// The lookup's own start, to make sure it is still the plain scan the view relies on (it reads only data and count).
const char kFindVariable[] =
    "41 56 48 83 ec 20 48 63 42 ?? 45 33 c9 4d 8b f0 85 c0 7e ?? 4c 8b 42 ?? 4c 8b d0 41 8b d1 49 8d 40 ?? 39 08 74 ?? "
    "41 ff c1 48 ff c2 48 05 ?? ?? ?? ??";

bool InstallVariables() {
    uint8_t* f = (uint8_t*)(g_base + sdk::fn::CReader_FindVariable);
    if (!Matches(f, Parse(kFindVariable)) || f[9] != sdk::rt::CPdxArray_count || f[23] != sdk::rt::CPdxArray_data ||
        f[33] != sdk::rt::CScriptedVariable_token || Rel32(f + 46) != sdk::rt::CScriptedVariable_size) {
        Log("startup: the @variable lookup is not what it was; its hash lookup is unavailable");
        return false;
    }
    return MH_CreateHook(f, (void*)&FindVariableDetour, (void**)&g_orig_find_variable) == MH_OK;
}

// The reader of an @variable reference asks the lookup above about the reader's own variables and then scans the
// global ones itself, with its own copy of the loop. The same index answers that one (startup_script_reader).
bool g_global_variable_installed = false;
uint8_t* g_global_variable_at = nullptr;  // the patched instruction
std::atomic<uint64_t> g_variable_inline{ 0 };

// The position of the global variable with this token, -1 when there is none.
int FindGlobalVariable(int32_t token) {
    const uint8_t* arr = (const uint8_t*)(g_base + sdk::glob::CReader_GlobalVariables);
    const uint8_t* data = *(const uint8_t* const*)(arr + sdk::rt::CPdxArray_data);
    const int count = *(const int32_t*)(arr + sdk::rt::CPdxArray_count);
    if (count <= 0) return -1;
    constexpr ptrdiff_t stride = sdk::rt::CScriptedVariable_size, offset = sdk::rt::CScriptedVariable_token;
    const int mode = g_script_mode.load(std::memory_order_relaxed);
    Index* index = VariableIndex(arr);
    g_variable_inline.fetch_add(1, std::memory_order_relaxed);
    if (mode == 0) return index->Scan(data, count, token, stride, offset);
    int r = index->Find(data, count, token, stride, offset);
    if (mode == 2) {
        const int s = index->Scan(data, count, token, stride, offset);
        if (s != r) index->mismatches.fetch_add(1, std::memory_order_relaxed);
        r = s;
    }
    return r;
}

// From the reader's call of the lookup (token in esi, its own variables in rbx) through its scan of the global ones:
// not found there and `rbx` is not the global array itself: ecx = 0 (the hook goes here, +30), the count, the data
// into rbx, then the scan with edx = the position. Found (`je`) goes on with rdx and rbx (the data) alone; the end of
// the scan and the two early exits lead to "unknown variable" (+87), which reads none of the scan's registers.
const char kGlobalVariableScan[] =
    "48 8b d3 8b ce e8 ?? ?? ?? ?? 84 c0 0f 85 ?? ?? ?? ?? 48 8d 05 ?? ?? ?? ?? 48 3b d8 74 ?? 41 8b cc 44 8b 05 ?? ?? ?? ?? "
    "45 85 c0 7e ?? 48 8b 1d ?? ?? ?? ?? 0f 1f 84 00 00 00 00 00 48 63 d1 48 69 c2 ?? ?? ?? ?? 39 74 18 ?? 0f 84 ?? ?? ?? ?? "
    "ff c1 41 3b c8 7c e5";
const char kGlobalVariableFound[] = "48 69 fa ?? ?? ?? ??";  // imul rdi, rdx, size

bool InstallGlobalVariables(Emitter& em) {
    uint8_t* f = (uint8_t*)(g_base + sdk::fn::CReader_ReadVariable);
    const Pattern p = Parse(kGlobalVariableScan);
    uint8_t* s = nullptr;
    for (size_t off = 0; off < 0x1000 && !s; ++off) {
        if (Matches(f + off, p)) s = f + off;
    }
    const uintptr_t vars = g_base + sdk::glob::CReader_GlobalVariables;
    const uint8_t* found = s ? s + 80 + Rel32(s + 76) : nullptr;
    if (!s || p.bytes.size() != 87 || (uintptr_t)(s + 10 + Rel32(s + 6)) != g_base + sdk::fn::CReader_FindVariable ||
        (uintptr_t)(s + 25 + Rel32(s + 21)) != vars || (uintptr_t)(s + 40 + Rel32(s + 36)) != vars + sdk::rt::CPdxArray_count ||
        (uintptr_t)(s + 52 + Rel32(s + 48)) != vars + sdk::rt::CPdxArray_data || Rel32(s + 66) != sdk::rt::CScriptedVariable_size ||
        s[73] != sdk::rt::CScriptedVariable_token || Jump8(s + 28) != s + 87 || Jump8(s + 43) != s + 87 ||
        !Matches(found, Parse(kGlobalVariableFound)) || Rel32(found + 3) != sdk::rt::CScriptedVariable_size) {
        Log("startup: the reader's scan of the global @variables is not what it was; its hash lookup is unavailable");
        return false;
    }
    // mov ecx, esi; call FindGlobalVariable; test eax, eax; js none; movsxd rdx, eax; mov rbx, [the data]; jmp found;
    // none: jmp +87
    // (rsp is the reader's own, as at its call of the lookup three instructions earlier)
    em.b({ 0x89, 0xF1 });
    em.mov_rax((void*)&FindGlobalVariable);
    em.call_rax();
    em.b({ 0x85, 0xC0, 0x78, 0x1C, 0x48, 0x63, 0xD0, 0x48, 0xBB });
    em.q((uint64_t)(vars + sdk::rt::CPdxArray_data));
    em.b({ 0x48, 0x8B, 0x1B });
    em.jmp_abs(found);
    em.jmp_abs(s + 87);
    void* stub = em.finish();
    void* t = nullptr;
    const MH_STATUS st = stub ? MH_CreateHook(s + 30, stub, &t) : MH_ERROR_MEMORY_ALLOC;
    if (st != MH_OK) {
        Log("startup: could not patch the reader's scan of the global @variables (%d)", (int)st);
        return false;
    }
    g_global_variable_at = s + 30;
    return true;
}

// ---- startup_lookup_hash: effect instance removal -----------------------------------------------------------------

std::atomic<uint64_t> g_effect_calls{ 0 }, g_effect_steps{ 0 }, g_effect_mismatches{ 0 };
bool g_effect_installed = false;

// The instance's position in the database's instance list, -1 when absent. The engine scans from the front; an
// instance is in the list once (its constructor adds it, its destructor removes it), so the back gives the same one.
int FindEffectInstance(const uint8_t* database, const void* effect) {
    const void* const* data = *(const void* const* const*)(database + sdk::rt::CPdxArray_data);
    const int count = *(const int32_t*)(database + sdk::rt::CPdxArray_count);
    const int mode = g_lookup_mode.load(std::memory_order_relaxed);
    g_effect_calls.fetch_add(1, std::memory_order_relaxed);
    int forward = -1, back = -1;
    if (mode != 1) {
        for (int i = 0; i < count; ++i) {
            if (data[i] == effect) {
                forward = i;
                break;
            }
        }
        if (mode == 0) return forward;
    }
    int i = count - 1;
    for (; i >= 0; --i) {
        if (data[i] == effect) break;
    }
    back = i;
    g_effect_steps.fetch_add((uint64_t)(count - (i < 0 ? 0 : i)), std::memory_order_relaxed);
    if (mode == 2) {
        if (forward != back) g_effect_mismatches.fetch_add(1, std::memory_order_relaxed);
        return forward;
    }
    return back;
}

// The removal from its entry through the scan: the hook goes at +0xD (`xor r8d, r8d`, after `mov rdi, rdx`); the
// found path (+0x38) reads r8d (position), rcx (database), edx (count), rbx, rdi; "absent" (+0x90) reads rbx, rdi.
const char kRemoveInstance[] =
    "48 89 5c 24 08 57 48 83 ec 20 48 8b fa 45 33 c0 48 63 51 ?? 48 8b d9 85 d2 7e ?? 48 8b 41 ?? 45 33 c9 48 39 38 "
    "74 ?? 41 ff c0 49 ff c1 48 83 c0 08 4c 3b ca 7c ec eb ?? 41 83 f8 ff 7e ??";

bool InstallEffect(Emitter& em) {
    uint8_t* f = (uint8_t*)(g_base + sdk::fn::CEffectDatabase_RemoveInstance);
    if (!Matches(f, Parse(kRemoveInstance)) || f[19] != sdk::rt::CPdxArray_count || f[30] != sdk::rt::CPdxArray_data ||
        Jump8(f + 37) != f + 0x38 || Jump8(f + 25) != Jump8(f + 54) || Jump8(f + 60) != Jump8(f + 25)) {
        Log("startup: the effect instance removal is not what it was; its backward scan is unavailable");
        return false;
    }
    const uint8_t* absent = Jump8(f + 25);
    // mov rbx, rcx; mov rdx, rdi; call FindEffectInstance; mov rcx, rbx; movsxd rdx, [rbx + COUNT]; mov r8d, eax;
    // test eax, eax; js absent; jmp found; absent: jmp
    // (rsp: entry - 8 - push - 0x20, 16-byte aligned; [rsp, rsp + 0x20) is the function's own home area)
    em.b({ 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0xD7 });
    em.mov_rax((void*)&FindEffectInstance);
    em.call_rax();
    em.b({ 0x48, 0x8B, 0xCB, 0x48, 0x63, 0x53, (uint8_t)sdk::rt::CPdxArray_count, 0x44, 0x8B, 0xC0, 0x85, 0xC0, 0x78, 0x0C });
    em.jmp_abs(f + 0x38);
    em.jmp_abs(absent);
    void* stub = em.finish();
    void* t = nullptr;
    const MH_STATUS st = stub ? MH_CreateHook(f + 0xD, stub, &t) : MH_ERROR_MEMORY_ALLOC;
    if (st != MH_OK) Log("startup: could not patch the effect instance removal (%d)", (int)st);
    return st == MH_OK;
}

// ---- startup_lookup_hash: modifier registration -------------------------------------------------------------------

bool g_add_modifier_installed = false;
uint8_t* g_add_modifier_at = nullptr;  // the patched instruction
std::atomic<uint64_t> g_add_modifier_found{ 0 }, g_add_modifier_new{ 0 };

// TryAddDynamicModifier's search: the definition with this token, null when there is none yet.
const uint8_t* FindModifierDefinitionEntry(int32_t token) {
    const int r = FindModifierDefinition(token);
    (r < 0 ? g_add_modifier_new : g_add_modifier_found).fetch_add(1, std::memory_order_relaxed);
    if (r < 0) return nullptr;
    return *(const uint8_t* const*)(g_base + sdk::glob::CModifier_Definitions) + (ptrdiff_t)r * sdk::rt::CModifierDefinition_size;
}

// TryAddDynamicModifier once it has the name's token in ebx: the count into rax (the hook goes there, +2), then the
// scan with r8 = the definition and r9 = its position. Found (`je`) goes on with r8 alone; "none" (`jle` over an empty
// table, or the scan's end, +51) with eax = the count, the position the new definition gets. r8 and r9 are not read
// there: the empty table reaches it without setting them.
const char kAddModifierScan[] =
    "8b d8 48 63 05 ?? ?? ?? ?? 85 c0 7e 26 45 33 c9 4c 8b 05 ?? ?? ?? ?? 41 39 98 ?? ?? ?? ?? 0f 84 ?? ?? ?? ?? 49 ff c1 "
    "49 81 c0 ?? ?? ?? ?? 4c 3b c8 7c e4 89 06";
const char kAddModifierFound[] = "41 8b 80 ?? ?? ?? ?? 89 06";  // mov eax, [r8 + type]; mov [rsi], eax

bool InstallAddModifier(Emitter& em) {
    uint8_t* f = (uint8_t*)(g_base + sdk::fn::CModifier_TryAddDynamicModifier);
    const Pattern p = Parse(kAddModifierScan);
    uint8_t* s = nullptr;
    for (size_t off = 0; off < 0x100 && !s; ++off) {
        if (Matches(f + off, p)) s = f + off;
    }
    const uintptr_t defs = g_base + sdk::glob::CModifier_Definitions;
    if (!s || (uintptr_t)(s + 9 + Rel32(s + 5)) != defs + sdk::rt::CModifierDefinitions_count || (uintptr_t)(s + 23 + Rel32(s + 19)) != defs ||
        Rel32(s + 26) != sdk::rt::CModifierDefinition_token || Rel32(s + 42) != sdk::rt::CModifierDefinition_size ||
        Jump8(s + 11) != s + 51 || !Matches(s + 36 + Rel32(s + 32), Parse(kAddModifierFound))) {
        Log("startup: CModifier::TryAddDynamicModifier's scan is not what it was; its hash lookup is unavailable");
        return false;
    }
    const uint8_t* found = s + 36 + Rel32(s + 32);
    // mov ecx, ebx; call FindModifierDefinitionEntry; test rax, rax; jz none; mov r8, rax; jmp found;
    // none: movsxd rax, [count]; jmp +51 (through r11: rax carries the count)
    // (rsp: entry - 8 - push - 0xB0, 16-byte aligned; [rsp, rsp + 0x20) is the function's outgoing home area)
    em.b({ 0x89, 0xD9 });
    em.mov_rax((void*)&FindModifierDefinitionEntry);
    em.call_rax();
    em.b({ 0x48, 0x85, 0xC0, 0x74, 0x0F, 0x49, 0x89, 0xC0 });
    em.jmp_abs(found);
    em.mov_rax((void*)(defs + sdk::rt::CModifierDefinitions_count));
    em.b({ 0x48, 0x63, 0x00, 0x49, 0xBB });
    em.q((uint64_t)(s + 51));
    em.b({ 0x41, 0xFF, 0xE3 });
    void* stub = em.finish();
    void* t = nullptr;
    const MH_STATUS st = stub ? MH_CreateHook(s + 2, stub, &t) : MH_ERROR_MEMORY_ALLOC;
    if (st != MH_OK) {
        Log("startup: could not patch TryAddDynamicModifier's scan (%d)", (int)st);
        return false;
    }
    g_add_modifier_at = s + 2;
    return true;
}

// ---- startup_lookup_hash: deferred references ---------------------------------------------------------------------

using FnRegister = void (*)(void* resolver, const void* owner, const void* key, const void* database, void* resolve);
using FnUnregister = void (*)(void* resolver, const void* owner);
FnRegister g_orig_register = nullptr;
FnUnregister g_orig_unregister = nullptr;
bool g_deferred_installed = false;
std::atomic<bool> g_deferred_ready{ false };  // both hooks are in: "not in the set" means "owns nothing"
std::atomic<const uint8_t*> g_resolver{ nullptr };
SRWLOCK g_owners_lock = SRWLOCK_INIT;
std::unordered_set<const void*> g_owners;  // every object that may own a pending reference (some no longer do)
bool g_owners_seeded = false;
std::atomic<size_t> g_owner_count{ 0 };
std::atomic<uint64_t> g_register_calls{ 0 }, g_register_kept{ 0 }, g_unregister_calls{ 0 }, g_unregister_walked{ 0 },
    g_unregister_skipped{ 0 }, g_unregister_idle{ 0 }, g_unregister_mismatches{ 0 };

int PendingReferences(const uint8_t* resolver) { return *(const int32_t*)(resolver + sdk::rt::CPdxArray_count); }

const void* ReferenceOwner(const uint8_t* resolver, int i) {
    const uint8_t* data = *(const uint8_t* const*)(resolver + sdk::rt::CPdxArray_data);
    return *(const void* const*)(data + (ptrdiff_t)i * sdk::rt::SDatabaseObjectReference_size + sdk::rt::SDatabaseObjectReference_owner);
}

// With the lock held, once: the owners of the references that were pending before the hooks were in.
void SeedOwners(const uint8_t* resolver) {
    if (g_owners_seeded) return;
    g_owners_seeded = true;
    for (int i = 0, n = PendingReferences(resolver); i < n; ++i) g_owners.insert(ReferenceOwner(resolver, i));
}

void DropOwners() {
    if (g_owner_count.load(std::memory_order_relaxed) == 0) return;
    AcquireSRWLockExclusive(&g_owners_lock);
    std::unordered_set<const void*>().swap(g_owners);
    g_owner_count.store(0, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_owners_lock);
}

// A reference is appended only here (while the databases load; afterwards it is resolved at once and nothing is kept).
void RegisterDetour(void* resolver, const void* owner, const void* key, const void* database, void* resolve) {
    const uint8_t* r = (const uint8_t*)resolver;
    g_resolver.store(r, std::memory_order_relaxed);
    g_register_calls.fetch_add(1, std::memory_order_relaxed);
    const int before = PendingReferences(r);
    g_orig_register(resolver, owner, key, database, resolve);
    if (PendingReferences(r) > before) {
        AcquireSRWLockExclusive(&g_owners_lock);
        SeedOwners(r);
        g_owners.insert(owner);
        g_owner_count.store(g_owners.size(), std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&g_owners_lock);
        g_register_kept.fetch_add(1, std::memory_order_relaxed);
    }
}

// Every destroyed trigger, effect and other scripted object comes here, and the engine then walks all pending
// references for the ones the object owns. Nearly none owns any: for an object that never registered one, no walk.
void UnregisterDetour(void* resolver, const void* owner) {
    const uint8_t* r = (const uint8_t*)resolver;
    const int mode = g_deferred_ready.load(std::memory_order_acquire) ? g_lookup_mode.load(std::memory_order_relaxed) : 0;
    g_unregister_calls.fetch_add(1, std::memory_order_relaxed);
    if (PendingReferences(r) <= 0) {  // always so once the databases are loaded: the walk would not take a step
        DropOwners();
        g_unregister_idle.fetch_add(1, std::memory_order_relaxed);
        if (mode == 0) g_orig_unregister(resolver, owner);
        return;
    }
    AcquireSRWLockExclusive(&g_owners_lock);
    SeedOwners(r);
    const bool may_own = g_owners.erase(owner) != 0;
    g_owner_count.store(g_owners.size(), std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_owners_lock);
    if (mode == 0 || may_own) {
        if (may_own) g_unregister_walked.fetch_add(1, std::memory_order_relaxed);
        g_orig_unregister(resolver, owner);
        return;
    }
    if (mode == 2) {
        for (int i = 0, n = PendingReferences(r); i < n; ++i) {
            if (ReferenceOwner(r, i) == owner) {
                g_unregister_mismatches.fetch_add(1, std::memory_order_relaxed);
                g_orig_unregister(resolver, owner);
                return;
            }
        }
    }
    g_unregister_skipped.fetch_add(1, std::memory_order_relaxed);
}

// Unregister from its entry to the walk's first comparison: the count, the element size, the data, the owner.
const char kUnregister[] =
    "48 89 54 24 10 48 89 4c 24 08 53 55 56 57 41 54 41 55 41 56 41 57 48 83 ec ?? 0f 29 74 24 ?? 48 8d 05 ?? ?? ?? ?? "
    "48 89 44 24 ?? 45 33 c9 4c 89 4c 24 ?? 45 33 c0 4c 89 44 24 ?? 33 db 44 8b 71 ?? 41 83 ee 01 0f 88 ?? ?? ?? ?? "
    "49 63 c6 4c 69 f8 ?? ?? ?? ?? 49 8b ef 4c 89 bc 24 ?? ?? ?? ?? 4d 8d 51 ff f3 0f 10 35 ?? ?? ?? ?? 0f 1f 40 00 "
    "48 8b 41 ?? 4a 39 54 38 ??";

bool InstallDeferred() {
    uint8_t* reg = (uint8_t*)(g_base + sdk::fn::CDeferredResolver_Register);
    uint8_t* unreg = (uint8_t*)(g_base + sdk::fn::CDeferredResolver_Unregister);
    if (!Matches(unreg, Parse(kUnregister)) || unreg[64] != sdk::rt::CPdxArray_count ||
        Rel32(unreg + 81) != sdk::rt::SDatabaseObjectReference_size || unreg[115] != sdk::rt::CPdxArray_data ||
        unreg[120] != sdk::rt::SDatabaseObjectReference_owner) {
        Log("startup: the deferred reference removal is not what it was; its shortcut is unavailable");
        return false;
    }
    if (MH_CreateHook(reg, (void*)&RegisterDetour, (void**)&g_orig_register) != MH_OK) return false;
    if (MH_CreateHook(unreg, (void*)&UnregisterDetour, (void**)&g_orig_unregister) != MH_OK) {
        MH_RemoveHook(reg);
        return false;
    }
    return true;
}

}  // namespace

bool Install(uintptr_t base) {
    g_base = base;
    auto nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    g_image_end = base + nt->OptionalHeader.SizeOfImage;
    Emitter em;
    g_log_installed = InstallLog(em);
    g_modifier_installed = InstallModifier(em);
    g_effect_installed = InstallEffect(em);
    g_variable_installed = InstallVariables();
    g_add_modifier_installed = InstallAddModifier(em);
    g_deferred_installed = InstallDeferred();
    g_global_variable_installed = InstallGlobalVariables(em);
    bool script = script::Install(base);  // whole functions: created and queued, enabled with the others below
    struct Hook {
        uintptr_t target;
        bool* flag;
        const char* name;
    };
    // the deferred pair last: its second entry is given up when the first cannot be enabled
    const Hook hooks[] = {
        { g_base + sdk::site::CLogger_FormatLine_NewlineReplace - kReplaceAt, &g_log_installed, "the logger's newline loop" },
        { g_base + sdk::fn::CPdxModifier_TryReadMember + 0x29, &g_modifier_installed, "CPdxModifier::TryReadMember's scan" },
        { g_base + sdk::fn::CEffectDatabase_RemoveInstance + 0xD, &g_effect_installed, "the effect instance removal" },
        { g_base + sdk::fn::CReader_FindVariable, &g_variable_installed, "the @variable lookup" },
        { (uintptr_t)g_add_modifier_at, &g_add_modifier_installed, "CModifier::TryAddDynamicModifier's scan" },
        { (uintptr_t)g_global_variable_at, &g_global_variable_installed, "the reader's scan of the global @variables" },
        { g_base + sdk::fn::CDeferredResolver_Register, &g_deferred_installed, "the deferred reference registration" },
        { g_base + sdk::fn::CDeferredResolver_Unregister, &g_deferred_installed, "the deferred reference removal" },
    };
    if (!em.seal()) {
        Log("startup: could not make the stubs executable; the startup patches stay off");
        for (const Hook& h : hooks) {
            if (*h.flag) MH_RemoveHook((void*)h.target);
        }
        for (const Hook& h : hooks) *h.flag = false;
    }
    // one thread freeze for all of them (each MH_EnableHook freezes every thread of the game: ~0.3 s while it loads)
    for (const Hook& h : hooks) {
        if (*h.flag && MH_QueueEnableHook((void*)h.target) != MH_OK) {
            Log("startup: could not enable the patch of %s", h.name);
            *h.flag = false;
        }
    }
    if (MH_ApplyQueued() != MH_OK) {
        Log("startup: could not apply the patches");
        for (const Hook& h : hooks) *h.flag = false;
        script::NotApplied();
        script = false;
    }
    // (a registration hook left alone only keeps a set nobody asks; the removal never skips unless both are in)
    g_deferred_ready.store(g_deferred_installed, std::memory_order_release);
    state::Check(state::Id::Newlines, g_log_installed);
    state::Check(state::Id::Hash, g_modifier_installed && g_add_modifier_installed && g_variable_installed && g_effect_installed && g_deferred_installed, "startup_subhook", state::Level::Partial);
    state::Check(state::Id::Reader, script && g_global_variable_installed, "script_subhook", state::Level::Partial);
    const bool index = files::Install(base);
    state::Check(state::Id::File, index, "file_import");
    Log("startup: log_linear %s, modifier hash %s (registration %s), variable hash %s (the reader's global scan %s), effect "
        "backward scan %s, deferred reference shortcut %s, file index %s",
        g_log_installed ? "patched" : "unavailable", g_modifier_installed ? "patched" : "unavailable",
        g_add_modifier_installed ? "patched" : "unavailable", g_variable_installed ? "hooked" : "unavailable",
        g_global_variable_installed ? "patched" : "unavailable", g_effect_installed ? "patched" : "unavailable",
        g_deferred_installed ? "hooked" : "unavailable", index ? "on until the main menu" : "unavailable");
    return g_log_installed || g_modifier_installed || g_effect_installed || g_variable_installed || g_add_modifier_installed ||
           g_deferred_installed || g_global_variable_installed || script || index;
}

void Uninstall() { files::Uninstall(); }

void SetModes(int log_linear, int file_cache, int lookup_hash, int script_reader) {
    g_log_mode.store(log_linear);
    g_lookup_mode.store(lookup_hash);
    g_script_mode.store(script_reader);
    files::SetMode(file_cache);
    script::SetMode(script_reader);
}

void OnAppUpdate() {
    if (!files::Ended()) {
        files::End("the main loop's first frame");
        Log("%s", Stats().c_str());  // the start's counters, once
    }
    // the databases are loaded: nothing is pending any more, and nothing will be
    const uint8_t* r = g_resolver.load(std::memory_order_relaxed);
    if (r && PendingReferences(r) <= 0) DropOwners();
}

std::string Stats() {
    char buf[1400];
    uint64_t vh = 0, vm = 0, vr = 0, vx = 0, vs = 0;
    {
        std::lock_guard<std::mutex> lock(g_variables_mutex);
        for (auto& [arr, ix] : g_variable_indexes) {
            vh += ix->hits.load(), vm += ix->misses.load(), vr += ix->rebuilds.load(), vx += ix->mismatches.load(), vs += ix->scans.load();
        }
    }
    const std::string lookup = std::to_string(g_lookup_mode.load());
    const auto mode = [&lookup](bool installed) { return installed ? lookup.c_str() : "unavailable"; };
    snprintf(buf, sizeof buf,
             "startup: log_linear=%s messages=%llu newlines=%llu | modifier_hash=%s hits=%llu misses=%llu rebuilds=%llu scans=%llu "
             "mismatches=%llu registration=%s found=%llu new=%llu | variable_hash=%s hits=%llu misses=%llu local=%llu rebuilds=%llu "
             "mismatches=%llu reader_scan=%s asked=%llu | effect_back=%s calls=%llu steps=%llu mismatches=%llu | deferred=%s registered=%llu kept=%llu "
             "removals=%llu walked=%llu skipped=%llu idle=%llu mismatches=%llu",
             g_log_installed ? std::to_string(g_log_mode.load()).c_str() : "unavailable",
             (unsigned long long)g_log_messages.load(), (unsigned long long)g_log_newlines.load(), mode(g_modifier_installed),
             (unsigned long long)g_modifiers.hits.load(), (unsigned long long)g_modifiers.misses.load(),
             (unsigned long long)g_modifiers.rebuilds.load(), (unsigned long long)g_modifiers.scans.load(),
             (unsigned long long)g_modifiers.mismatches.load(), mode(g_add_modifier_installed),
             (unsigned long long)g_add_modifier_found.load(), (unsigned long long)g_add_modifier_new.load(),
             mode(g_variable_installed), (unsigned long long)vh, (unsigned long long)vm,
             (unsigned long long)g_variable_local.load(), (unsigned long long)vr, (unsigned long long)vx,
             g_global_variable_installed ? std::to_string(g_script_mode.load()).c_str() : "unavailable",
             (unsigned long long)g_variable_inline.load(), mode(g_effect_installed),
             (unsigned long long)g_effect_calls.load(), (unsigned long long)g_effect_steps.load(),
             (unsigned long long)g_effect_mismatches.load(), mode(g_deferred_installed),
             (unsigned long long)g_register_calls.load(), (unsigned long long)g_register_kept.load(),
             (unsigned long long)g_unregister_calls.load(), (unsigned long long)g_unregister_walked.load(),
             (unsigned long long)g_unregister_skipped.load(), (unsigned long long)g_unregister_idle.load(),
             (unsigned long long)g_unregister_mismatches.load());
    return buf + script::Stats() + " | " + files::Stats();
}

}  // namespace perf::startup
