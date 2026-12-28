// startup_script_reader (perf_startup.hpp): script reading and scripted effect / trigger expansion, five engine
// functions replaced whole (the sixth part, the reader's scan of the global variables, is in perf_startup.cpp).
//
// Each detour gives the answer its engine function gives, by a shorter road; anything it does not recognise (a layout
// outside the expected bounds, a text with a zero byte in it) goes to the engine's function untouched. The verify modes
// run both and count differences.
#include "perf_state.hpp"
#include "perf_startup.hpp"
#include "perf_tweaks.hpp"

#include "MinHook.h"
#include "stellaris_sdk.hpp"

#include <windows.h>
#include <atomic>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace perf::startup::script {
namespace {

uintptr_t g_base = 0;
std::atomic<int> g_mode{ 1 };

// The engine's CString: a header, then an MSVC std::string (buffer or pointer, size, capacity).
struct StdString {
    union {
        char buf[16];
        char* ptr;
    };
    size_t size, cap;
    const char* data() const { return cap >= 16 ? ptr : buf; }
    std::string_view view() const { return { data(), size }; }
};
static_assert(sizeof(StdString) == 32, "MSVC std::string layout");
static_assert(sdk::rt::CString_text + sizeof(StdString) == sdk::rt::CString_size, "a CString is a header and its text");

const StdString* Text(const void* cstring) { return (const StdString*)((const uint8_t*)cstring + sdk::rt::CString_text); }

int32_t I32(const void* base, ptrdiff_t offset) { return *(const int32_t*)((const uint8_t*)base + offset); }

template <class T>
T Ptr(const void* base, ptrdiff_t offset) {
    return *(T const*)((const uint8_t*)base + offset);
}

struct SvHash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
};
struct SvEq {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept { return a == b; }
};

// ---- objects found by their key ----------------------------------------------------------------------------------

// One array of object pointers as the engine's scan sees it; count < 0 marks a table slot without an array.
struct ArrayView {
    const void* const* data;
    int count;
};

// key -> the first object with that key, over a sequence of pointer arrays scanned in order (what the engine's scans
// return). The engine's arrays are read as they are at each question:
//   - an array's address or length changed: when every array only grew at its end (the pointers that were there are
//     the same, by a position-weighted sum), the new objects are added; anything else rebuilds the index;
//   - a hit is the object now at the remembered place, and its key is compared again: a different object there
//     rebuilds the index;
//   - a miss is believed only when the pointer sums are still what they were (an object swapped in place would show).
class NameIndex {
  public:
    explicit NameIndex(ptrdiff_t key_text) : key_(key_text) {}
    std::atomic<uint64_t> hits{ 0 }, misses{ 0 }, extended{ 0 }, rebuilt{ 0 }, given_up{ 0 }, mismatches{ 0 };

    // False: not answered (the caller asks the engine). *out: the object, or null when no object has the key.
    bool Find(const void* owner, const ArrayView* v, int n, std::string_view key, const void** out) {
        bool fresh = false;
        for (int round = 0; round < 3; ++round) {
            bool stale = false;
            AcquireSRWLockShared(&lock_);
            if (Same(owner, v, n)) {
                const auto it = map_.find(key);
                if (it != map_.end()) {
                    const void* object = v[it->second >> 32].data[(uint32_t)it->second];
                    if (KeyOf(object) == key) {
                        ReleaseSRWLockShared(&lock_);
                        hits.fetch_add(1, std::memory_order_relaxed);
                        *out = object;
                        return true;
                    }
                    stale = true;
                } else if (fresh || SumsMatch(v, n)) {
                    ReleaseSRWLockShared(&lock_);
                    misses.fetch_add(1, std::memory_order_relaxed);
                    *out = nullptr;
                    return true;
                } else {
                    stale = true;
                }
            }
            ReleaseSRWLockShared(&lock_);
            AcquireSRWLockExclusive(&lock_);
            Update(owner, v, n, stale);
            ReleaseSRWLockExclusive(&lock_);
            fresh = true;
        }
        given_up.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

  private:
    struct Sig {
        const void* const* data;
        int count;
        uint64_t sum;
    };

    std::string_view KeyOf(const void* object) const { return ((const StdString*)((const uint8_t*)object + key_))->view(); }

    static uint64_t Sum(const void* const* p, int from, int to, uint64_t h) {
        for (int i = from; i < to; ++i) h += (uint64_t)(uintptr_t)p[i] * (2ull * (uint32_t)i + 0x9E3779B97F4A7C15ull);
        return h;
    }

    bool Same(const void* owner, const ArrayView* v, int n) const {
        if (owner != owner_ || (size_t)n != sig_.size()) return false;
        for (int i = 0; i < n; ++i) {
            if (sig_[i].data != v[i].data || sig_[i].count != v[i].count) return false;
        }
        return true;
    }

    bool SumsMatch(const ArrayView* v, int n) const {
        for (int i = 0; i < n; ++i) {
            if (v[i].count > 0 && Sum(v[i].data, 0, v[i].count, 0) != sig_[i].sum) return false;
        }
        return true;
    }

    void Add(const ArrayView& a, int slot, int from) {
        for (int i = from; i < a.count; ++i) {
            const uint64_t place = (uint64_t)(uint32_t)slot << 32 | (uint32_t)i;
            const auto [it, inserted] = map_.try_emplace(std::string(KeyOf(a.data[i])), place);
            if (!inserted && place < it->second) it->second = place;  // an earlier array grew: the scan meets this one first
        }
    }

    void Update(const void* owner, const ArrayView* v, int n, bool full) {
        full = full || owner != owner_ || (size_t)n != sig_.size();
        for (int i = 0; i < n && !full; ++i) {
            const Sig& s = sig_[i];
            if (s.data == v[i].data && s.count == v[i].count) continue;
            // grown at its end (moved or not): the pointers that were there are still there
            full = (s.count < 0) != (v[i].count < 0) || v[i].count < s.count ||
                   (s.count > 0 && Sum(v[i].data, 0, s.count, 0) != s.sum);
        }
        if (full) {
            map_.clear();
            sig_.assign((size_t)n, Sig{ nullptr, -1, 0 });
            owner_ = owner;
            rebuilt.fetch_add(1, std::memory_order_relaxed);
        } else {
            extended.fetch_add(1, std::memory_order_relaxed);
        }
        for (int i = 0; i < n; ++i) {
            Sig& s = sig_[i];
            if (!full && s.data == v[i].data && s.count == v[i].count) continue;
            const int from = full || s.count < 0 ? 0 : s.count;
            if (v[i].count > 0) Add(v[i], i, from);
            s.sum = v[i].count > 0 ? Sum(v[i].data, from, v[i].count, from ? s.sum : 0) : 0;
            s.data = v[i].data;
            s.count = v[i].count;
        }
    }

    SRWLOCK lock_ = SRWLOCK_INIT;
    const void* owner_ = nullptr;
    std::vector<Sig> sig_;
    std::unordered_map<std::string, uint64_t, SvHash, SvEq> map_;  // key -> array << 32 | position
    const ptrdiff_t key_;
};

constexpr int kMaxObjects = 1 << 24;  // per array: anything beyond is not a count

ArrayView ViewOf(const void* array) {
    return { Ptr<const void* const*>(array, sdk::rt::CPdxArray_data), I32(array, sdk::rt::CPdxArray_count) };
}

// ---- traits ---------------------------------------------------------------------------------------------------------

using FnFind = void* (*)(const void* database, const void* key);
FnFind g_orig_find_trait = nullptr;
bool g_trait_installed = false;
NameIndex g_traits(sdk::rt::CTrait_key);
std::atomic<uint64_t> g_trait_engine{ 0 };

// The trait database keeps its traits per group, in a hash table of arrays; the engine's lookup walks the table's
// slots in order and compares the key with every trait of every used slot. Null object when there is none.
bool FindTrait(const void* database, const void* key, void** out) {
    constexpr int kMaxSlots = 1 << 16;
    const uint8_t* slots = Ptr<const uint8_t*>(database, sdk::rt::CTraitDatabase_groups);
    const int n = I32(database, sdk::rt::CTraitDatabase_groups_mask) +
                  *((const uint8_t*)database + sdk::rt::CTraitDatabase_groups_extra) + 1;
    if (!slots || n <= 0 || n > kMaxSlots) return false;
    static thread_local std::vector<ArrayView> views;
    views.resize((size_t)n);
    for (int i = 0; i < n; ++i) {
        const uint8_t* slot = slots + (ptrdiff_t)i * sdk::rt::CTraitGroupSlot_size;
        if (slot[sdk::rt::CTraitGroupSlot_used] == 0) {
            views[i] = { nullptr, -1 };
            continue;
        }
        views[i] = ViewOf(slot + sdk::rt::CTraitGroupSlot_traits);
        if (views[i].count < 0 || views[i].count > kMaxObjects || (views[i].count > 0 && !views[i].data)) return false;
    }
    const void* object = nullptr;
    if (!g_traits.Find(database, views.data(), n, Text(key)->view(), &object)) return false;
    *out = object ? (void*)object : *(void**)(g_base + sdk::glob::TPdxNullObject_CTrait_pInstance);
    return true;
}

void* FindTraitDetour(const void* database, const void* key) {
    const int mode = g_mode.load(std::memory_order_relaxed);
    void* mine = nullptr;
    if (mode == 0 || !FindTrait(database, key, &mine)) {
        g_trait_engine.fetch_add(1, std::memory_order_relaxed);
        return g_orig_find_trait(database, key);
    }
    if (mode == 2) {
        void* engine = g_orig_find_trait(database, key);
        if (engine != mine) g_traits.mismatches.fetch_add(1, std::memory_order_relaxed);
        return engine;
    }
    return mine;
}

// ---- static modifiers -----------------------------------------------------------------------------------------------

FnFind g_orig_find_static = nullptr;
bool g_static_installed = false;
NameIndex g_statics(sdk::rt::CGameDatabaseObject_key + sdk::rt::CString_text);
std::atomic<uint64_t> g_static_engine{ 0 };

// The static modifier database's lookup by key: the first object with the key, the null object when that one is
// marked removed or there is none. Asked for every entry of every modifier block read (is it a static modifier's
// name?), so nearly always "none", after a comparison with every static modifier.
bool FindStatic(const void* database, const void* key, void** out) {
    const ArrayView v = ViewOf((const uint8_t*)database + sdk::rt::CGameDatabase_objects);
    if (v.count <= 0) return false;  // an empty database: the engine's own answer
    if (v.count > kMaxObjects || !v.data) return false;
    const void* object = nullptr;
    if (!g_statics.Find(database, &v, 1, Text(key)->view(), &object)) return false;
    if (object && *((const uint8_t*)object + sdk::rt::CGameDatabaseObject_removed) != 0) object = nullptr;
    *out = object ? (void*)object : *(void**)(g_base + sdk::glob::TPdxNullObject_CStaticModifier_pInstance);
    return true;
}

void* FindStaticDetour(const void* database, const void* key) {
    const int mode = g_mode.load(std::memory_order_relaxed);
    void* mine = nullptr;
    if (mode == 0 || !FindStatic(database, key, &mine)) {
        g_static_engine.fetch_add(1, std::memory_order_relaxed);
        return g_orig_find_static(database, key);
    }
    if (mode == 2) {
        void* engine = g_orig_find_static(database, key);
        if (engine != mine) g_statics.mismatches.fetch_add(1, std::memory_order_relaxed);
        return engine;
    }
    return mine;
}

// ---- argument substitution -----------------------------------------------------------------------------------------

using FnProcess = void (*)(void* source, const void* arguments, const void* places);
using FnGetValue = void* (*)(void* out, const void* arguments, const void* places, const void* place);
using FnAssign = void* (*)(void* cstring, const char* chars, size_t length);
using FnFree = void (*)(void* block);
FnProcess g_orig_process = nullptr;
FnGetValue g_get_value = nullptr;
FnAssign g_assign = nullptr;
FnFree g_free = nullptr;
bool g_process_installed = false;
std::atomic<uint64_t> g_process_calls{ 0 }, g_process_places{ 0 }, g_process_bytes{ 0 }, g_process_engine{ 0 },
    g_process_mismatches{ 0 };

// A CString the engine constructed into our memory, released the way the engine's code releases its temporaries.
void ReleaseTemporary(uint8_t* cstring) {
    const StdString* s = Text(cstring);
    if (s->cap >= 16 && *(const int32_t*)cstring != 1) g_free(s->ptr);
}

// The engine replaces the template's $ARGUMENT$ places from the last to the first, each time building
// source[0, start) + value + source[end, ...) through three temporary strings and two strlen passes over the whole
// text. The places ascend and do not overlap, and a value does not depend on the text, so the result is the template
// text with every place replaced, built here in one pass.
void ProcessDetour(void* source, const void* arguments, const void* places) {
    const int mode = g_mode.load(std::memory_order_relaxed);
    const int n = I32(places, sdk::rt::CPdxArray_count);
    if (mode == 0 || n <= 0) return g_orig_process(source, arguments, places);
    const uint8_t* place = Ptr<const uint8_t*>(places, sdk::rt::CPdxArray_data);
    const StdString* text = Text(source);
    const size_t length = text->size;
    const char* chars = text->data();
    // the places as the one pass needs them, and no zero byte (the engine's temporaries go through C strings)
    bool plain = place != nullptr && length < 0x7FFFFFFF && memchr(chars, 0, length) == nullptr;
    int64_t reach = 0;
    for (int i = 0; i < n && plain; ++i) {
        const int32_t start = I32(place + (ptrdiff_t)i * sdk::rt::SArgumentData_size, sdk::rt::SArgumentData_start);
        const int32_t end = I32(place + (ptrdiff_t)i * sdk::rt::SArgumentData_size, sdk::rt::SArgumentData_end);
        plain = start >= reach && end >= start && (size_t)end <= length;
        reach = end;
    }
    if (!plain) {
        g_process_engine.fetch_add(1, std::memory_order_relaxed);
        return g_orig_process(source, arguments, places);
    }
    // the values, asked in the engine's order (the lookup writes nothing but its result)
    static thread_local std::vector<std::string> values;
    if (values.size() < (size_t)n) values.resize((size_t)n);
    size_t total = length;
    for (int i = n - 1; i >= 0; --i) {
        alignas(16) uint8_t value[sdk::rt::CString_size];
        g_get_value(value, arguments, places, place + (ptrdiff_t)i * sdk::rt::SArgumentData_size);
        const std::string_view v = Text(value)->view();
        plain = plain && memchr(v.data(), 0, v.size()) == nullptr;
        values[(size_t)i].assign(v);
        total += v.size();
        ReleaseTemporary(value);
    }
    if (!plain) {
        g_process_engine.fetch_add(1, std::memory_order_relaxed);
        return g_orig_process(source, arguments, places);
    }
    static thread_local std::string out;
    out.clear();
    out.reserve(total);
    size_t at = 0;
    for (int i = 0; i < n; ++i) {
        const size_t start = (size_t)I32(place + (ptrdiff_t)i * sdk::rt::SArgumentData_size, sdk::rt::SArgumentData_start);
        out.append(chars + at, start - at);
        out.append(values[(size_t)i]);
        at = (size_t)I32(place + (ptrdiff_t)i * sdk::rt::SArgumentData_size, sdk::rt::SArgumentData_end);
    }
    out.append(chars + at, length - at);
    g_process_calls.fetch_add(1, std::memory_order_relaxed);
    g_process_places.fetch_add((uint64_t)n, std::memory_order_relaxed);
    g_process_bytes.fetch_add(out.size(), std::memory_order_relaxed);
    if (mode == 2) {
        g_orig_process(source, arguments, places);
        if (Text(source)->view() != std::string_view(out)) {
            if (g_process_mismatches.fetch_add(1, std::memory_order_relaxed) < 10) {
                Log("startup: argument substitution differs: %d places, %zu bytes here, %zu from the engine", n, out.size(),
                    Text(source)->size);
            }
        }
        return;
    }
    g_assign(source, out.data(), out.size());
}

// ---- CString::ReplaceAll ------------------------------------------------------------------------------------------

using FnReplaceAll = void (*)(void* cstring, const char* from, const char* to);
FnReplaceAll g_orig_replace_all = nullptr;
bool g_replace_all_installed = false;
std::atomic<uint64_t> g_replace_calls{ 0 }, g_replace_places{ 0 }, g_replace_engine{ 0 }, g_replace_mismatches{ 0 };

// The engine's ReplaceAll finds the next occurrence, replaces it with std::string::replace (which moves the rest of the
// text when the lengths differ) and searches on behind the replacement. An inline script's text goes through it once per
// parameter, a generated scripted effect's four times. The occurrences it replaces are the ones a left-to-right search
// of the unchanged text finds, each search starting behind the previous occurrence: the same text, built in one pass.
void ReplaceAllDetour(void* cstring, const char* from, const char* to) {
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 0) return g_orig_replace_all(cstring, from, to);
    const std::string_view all = Text(cstring)->view();
    const size_t from_length = strlen(from), to_length = strlen(to);
    const char *lo = all.data(), *hi = lo + all.size();
    // left to the engine: nothing to search for (its loop), equal lengths (it overwrites in place: nothing moves), and
    // arguments that are part of the text itself
    if (from_length == 0 || from_length == to_length || from_length > 0x7FFFFFFF || to_length > 0x7FFFFFFF ||
        (from >= lo && from <= hi) || (to >= lo && to <= hi)) {
        g_replace_engine.fetch_add(1, std::memory_order_relaxed);
        return g_orig_replace_all(cstring, from, to);
    }
    const std::string_view needle(from, from_length);
    size_t found = all.find(needle);
    if (found == std::string_view::npos) return;  // the engine's first search ends its loop: the text is not touched
    static thread_local std::string out;
    out.clear();
    size_t at = 0;
    uint64_t places = 0;
    do {
        out.append(all, at, found - at);
        out.append(to, to_length);
        at = found + from_length;
        ++places;
        found = all.find(needle, at);
    } while (found != std::string_view::npos);
    out.append(all, at, std::string_view::npos);
    g_replace_calls.fetch_add(1, std::memory_order_relaxed);
    g_replace_places.fetch_add(places, std::memory_order_relaxed);
    if (mode == 2) {
        g_orig_replace_all(cstring, from, to);
        if (Text(cstring)->view() != std::string_view(out) && g_replace_mismatches.fetch_add(1, std::memory_order_relaxed) < 10) {
            Log("startup: ReplaceAll differs: %llu places, %zu bytes here, %zu from the engine", (unsigned long long)places, out.size(),
                Text(cstring)->size);
        }
        return;
    }
    g_assign(cstring, out.data(), out.size());
}

// ---- the lexer's token names ---------------------------------------------------------------------------------------

using FnRebuild = void (*)();
using FnLexer = void* (*)();
using FnSetSize = void (*)(void* array, int size);
FnRebuild g_orig_rebuild = nullptr;
FnLexer g_lexer = nullptr;
FnSetSize g_set_size = nullptr;
bool g_rebuild_installed = false;
std::atomic<uint64_t> g_rebuild_full{ 0 }, g_rebuild_added{ 0 }, g_rebuild_tokens{ 0 }, g_rebuild_mismatches{ 0 };

// CStaticLexer::GetString(token) keeps a table token -> name and calls RebuildLookup when asked for a token past its
// end: every name emptied, then every static token's name (about 10,000) and every dynamic token's copied again. A
// dynamic token only ever gets the next number and keeps its name, so a table that was built once is still right for
// every token it has: only the names of the tokens added since are missing. Those are the last ones of the dynamic
// token list, numbered from the table's size on; anything else is left to the engine's rebuild.
void RebuildDetour() {
    const int mode = g_mode.load(std::memory_order_relaxed);
    const uint8_t* lexer = (const uint8_t*)g_lexer();
    uint8_t* names = (uint8_t*)lexer + sdk::rt::CStaticLexer_names;
    const int have = I32(names, sdk::rt::CPdxArray_count);
    const int total = I32(lexer, sdk::rt::CStaticLexer_token_count);
    const ArrayView dynamic = ViewOf(lexer + sdk::rt::CStaticLexer_dynamic);
    const int missing = total - have;
    bool append = mode != 0 && have > 0 && missing > 0 && missing <= dynamic.count && dynamic.data != nullptr;
    const int first = dynamic.count - missing;
    for (int k = first; append && k < dynamic.count; ++k) {
        append = dynamic.data[k] != nullptr && I32(dynamic.data[k], 0) == have + (k - first) &&
                 Ptr<const char*>(dynamic.data[k], sdk::rt::CToken_text) != nullptr;
    }
    // the token before them is the table's last one
    if (append && first > 0) append = dynamic.data[first - 1] != nullptr && I32(dynamic.data[first - 1], 0) == have - 1;
    if (!append) {
        g_rebuild_full.fetch_add(1, std::memory_order_relaxed);
        return g_orig_rebuild();
    }
    g_set_size(names, total);
    uint8_t* data = Ptr<uint8_t*>(names, sdk::rt::CPdxArray_data);
    for (int k = first; k < dynamic.count; ++k) {
        const char* text = Ptr<const char*>(dynamic.data[k], sdk::rt::CToken_text);
        g_assign(data + (ptrdiff_t)I32(dynamic.data[k], 0) * sdk::rt::CString_size, text, strlen(text));
    }
    g_rebuild_added.fetch_add(1, std::memory_order_relaxed);
    g_rebuild_tokens.fetch_add((uint64_t)missing, std::memory_order_relaxed);
    if (mode == 2) {
        std::vector<std::string> mine((size_t)total);
        for (int i = 0; i < total; ++i) mine[(size_t)i].assign(Text(data + (ptrdiff_t)i * sdk::rt::CString_size)->view());
        g_orig_rebuild();
        const uint8_t* now = Ptr<const uint8_t*>(names, sdk::rt::CPdxArray_data);
        uint64_t different = I32(names, sdk::rt::CPdxArray_count) == total ? 0 : 1;
        for (int i = 0; i < total && different == 0; ++i) {
            if (Text(now + (ptrdiff_t)i * sdk::rt::CString_size)->view() != std::string_view(mine[(size_t)i])) ++different;
        }
        if (different && g_rebuild_mismatches.fetch_add(1, std::memory_order_relaxed) < 10) {
            Log("startup: the lexer's name table differs from the engine's rebuild (%d tokens, %d added)", total, missing);
        }
    }
}

// ---- install ----------------------------------------------------------------------------------------------------

bool Starts(const uint8_t* at, std::initializer_list<int> bytes) {  // -1 = any byte
    __try {
        size_t i = 0;
        for (const int b : bytes) {
            if (b >= 0 && at[i] != (uint8_t)b) return false;
            ++i;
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

bool Hook(uintptr_t rva, void* detour, void** original, const char* name) {
    void* target = (void*)(g_base + rva);
    if (const MH_STATUS st = MH_CreateHook(target, detour, original); st != MH_OK) {
        Log("startup: could not hook %s (%d)", name, (int)st);
        return false;
    }
    if (const MH_STATUS st = MH_QueueEnableHook(target); st != MH_OK) {
        Log("startup: could not enable the hook of %s (%d)", name, (int)st);
        MH_RemoveHook(target);
        return false;
    }
    return true;
}

}  // namespace

bool Install(uintptr_t base) {
    g_base = base;
    g_assign = (FnAssign)(base + sdk::fn::CString_Assign);
    g_free = (FnFree)(base + sdk::fn::CRT_operator_delete);
    g_get_value = (FnGetValue)(base + sdk::fn::CMetaScriptTemplate_GetArgumentValue);
    g_lexer = (FnLexer)(base + sdk::fn::CStaticLexer_Get);
    g_set_size = (FnSetSize)(base + sdk::fn::CPdxArray_CString_SetSize);

    // the trait lookup: mov [rsp+10h], rdx; push rbx; sub rsp, 50h; mov r9, [rcx + GROUPS]; mov r8, rcx; mov rbx, r9;
    // cmp byte ptr [r9 + USED], 0
    const uint8_t* t = (const uint8_t*)(base + sdk::fn::CTraitDatabase_FindByName);
    if (Starts(t, { 0x48, 0x89, 0x54, 0x24, 0x10, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x4C, 0x8B, 0x89, -1, -1, -1, -1, 0x4C, 0x8B, 0xC1,
                    0x49, 0x8B, 0xD9, 0x41, 0x80, 0x79, -1, 0x00 }) &&
        Rel32(t + 13) == sdk::rt::CTraitDatabase_groups && t[26] == sdk::rt::CTraitGroupSlot_used) {
        g_trait_installed = Hook(sdk::fn::CTraitDatabase_FindByName, (void*)&FindTraitDetour, (void**)&g_orig_find_trait, "the trait lookup");
    } else {
        Log("startup: the trait lookup is not what it was; its hash lookup is unavailable");
    }

    // the static modifier lookup: (four register saves, three pushes, sub rsp) mov ebp, [rcx + COUNT]; xor ebx, ebx;
    // test ebp, ebp; jle; mov r15, [rdx + 28h]; lea rsi, [rdx + 10h]; mov r14, [rcx + DATA]
    const uint8_t* s = (const uint8_t*)(base + sdk::fn::CStaticModifierDatabase_Find);
    if (Starts(s + 30, { 0x8B, 0x69, -1, 0x33, 0xDB, 0x85, 0xED, 0x7E, -1, 0x4C, 0x8B, 0x7A, 0x28, 0x48, 0x8D, 0x72, 0x10, 0x4C, 0x8B,
                         0x71, -1 }) &&
        s[32] == sdk::rt::CGameDatabase_objects + sdk::rt::CPdxArray_count &&
        s[50] == sdk::rt::CGameDatabase_objects + sdk::rt::CPdxArray_data) {
        g_static_installed =
            Hook(sdk::fn::CStaticModifierDatabase_Find, (void*)&FindStaticDetour, (void**)&g_orig_find_static, "the static modifier lookup");
    } else {
        Log("startup: the static modifier lookup is not what it was; its hash lookup is unavailable");
    }

    // ProcessSourceForArguments: ...; mov r13, r8; mov r12, rdx; mov r14, rcx; xor edi, edi; mov [rbp + X], edi;
    // mov esi, [r8 + COUNT]; sub esi, 1; js; movsxd rax, esi; imul r15, rax, PLACE
    const uint8_t* p = (const uint8_t*)(base + sdk::fn::CMetaScriptTemplate_ProcessSourceForArguments);
    // (the place size as an 8-bit or a 32-bit immediate)
    if (Starts(p + 0x24, { 0x4D, 0x8B, 0xE8, 0x4C, 0x8B, 0xE2, 0x4C, 0x8B, 0xF1, 0x33, 0xFF, 0x89, 0x7D, -1, 0x41, 0x8B, 0x70, -1,
                           0x83, 0xEE, 0x01, 0x0F, 0x88, -1, -1, -1, -1, 0x48, 0x63, 0xC6, 0x4C, -1, 0xF8 }) &&
        p[0x24 + 17] == sdk::rt::CPdxArray_count &&
        ((p[0x24 + 31] == 0x6B && (int8_t)p[0x24 + 33] == sdk::rt::SArgumentData_size) ||
         (p[0x24 + 31] == 0x69 && Rel32(p + 0x24 + 33) == sdk::rt::SArgumentData_size))) {
        g_process_installed = Hook(sdk::fn::CMetaScriptTemplate_ProcessSourceForArguments, (void*)&ProcessDetour, (void**)&g_orig_process,
                                   "the argument substitution");
    } else {
        Log("startup: the argument substitution is not what it was; its single pass is unavailable");
    }

    // RebuildLookup: (saves, pushes, sub rsp) call the lexer's getter; xor r14d, r14d; mov rdi, rax;
    // mov rdx, [rax + NAMES.data]; movsxd rcx, [rax + NAMES.count]; lea r9, [rcx + rcx*2]; shl r9, 4
    const uint8_t* r = (const uint8_t*)(base + sdk::fn::CStaticLexer_RebuildLookup);
    if (Starts(r + 0x12, { 0xE8, -1, -1, -1, -1, 0x45, 0x33, 0xF6, 0x48, 0x8B, 0xF8, 0x48, 0x8B, 0x50, -1, 0x48, 0x63, 0x48, -1, 0x4C,
                           0x8D, 0x0C, 0x49, 0x49, 0xC1, 0xE1, 0x04 }) &&
        (uintptr_t)(r + 0x17 + Rel32(r + 0x13)) == base + sdk::fn::CStaticLexer_Get &&
        r[0x12 + 14] == sdk::rt::CStaticLexer_names + sdk::rt::CPdxArray_data &&
        r[0x12 + 18] == sdk::rt::CStaticLexer_names + sdk::rt::CPdxArray_count) {
        g_rebuild_installed = Hook(sdk::fn::CStaticLexer_RebuildLookup, (void*)&RebuildDetour, (void**)&g_orig_rebuild, "the lexer's name table");
    } else {
        Log("startup: the lexer's name table rebuild is not what it was; its extension is unavailable");
    }
    // ReplaceAll: (saves, pushes, sub rsp) mov rbx, r8; mov rdi, rdx; mov r13, rcx; mov rsi, -1 (the first strlen)
    const uint8_t* a = (const uint8_t*)(base + sdk::fn::CString_ReplaceAll);
    if (Starts(a + 0x1E, { 0x49, 0x8B, 0xD8, 0x48, 0x8B, 0xFA, 0x4C, 0x8B, 0xE9, 0x48, 0xC7, 0xC6, 0xFF, 0xFF, 0xFF, 0xFF })) {
        g_replace_all_installed = Hook(sdk::fn::CString_ReplaceAll, (void*)&ReplaceAllDetour, (void**)&g_orig_replace_all, "ReplaceAll");
    } else {
        Log("startup: CString::ReplaceAll is not what it was; its single pass is unavailable");
    }
    state::Check(state::Id::Reader, g_trait_installed && g_static_installed && g_process_installed && g_replace_all_installed && g_rebuild_installed, "script_sites", state::Level::Partial);
    Log("startup: trait hash %s, static modifier hash %s, argument substitution %s, ReplaceAll %s, lexer names %s",
        g_trait_installed ? "hooked" : "unavailable", g_static_installed ? "hooked" : "unavailable",
        g_process_installed ? "hooked" : "unavailable", g_replace_all_installed ? "hooked" : "unavailable",
        g_rebuild_installed ? "hooked" : "unavailable");
    return g_trait_installed || g_static_installed || g_process_installed || g_rebuild_installed || g_replace_all_installed;
}

void NotApplied() {
    g_trait_installed = g_static_installed = g_process_installed = g_rebuild_installed = g_replace_all_installed = false;
}

void SetMode(int script_reader) { g_mode.store(script_reader); }

std::string Stats() {
    char buf[1100];
    const std::string lookup = std::to_string(g_mode.load()), linear = lookup;
    const auto u = [](const std::atomic<uint64_t>& a) { return (unsigned long long)a.load(std::memory_order_relaxed); };
    snprintf(buf, sizeof buf,
             " | trait_hash=%s hits=%llu misses=%llu extended=%llu rebuilt=%llu engine=%llu mismatches=%llu | static_modifier_hash=%s "
             "hits=%llu misses=%llu extended=%llu rebuilt=%llu engine=%llu mismatches=%llu | arguments=%s calls=%llu places=%llu "
             "bytes=%llu engine=%llu mismatches=%llu | replace_all=%s calls=%llu places=%llu engine=%llu mismatches=%llu | "
             "lexer_names=%s added=%llu tokens=%llu full=%llu mismatches=%llu",
             g_trait_installed ? lookup.c_str() : "unavailable", u(g_traits.hits), u(g_traits.misses), u(g_traits.extended),
             u(g_traits.rebuilt), u(g_trait_engine), u(g_traits.mismatches), g_static_installed ? lookup.c_str() : "unavailable",
             u(g_statics.hits), u(g_statics.misses), u(g_statics.extended), u(g_statics.rebuilt), u(g_static_engine),
             u(g_statics.mismatches), g_process_installed ? linear.c_str() : "unavailable", u(g_process_calls), u(g_process_places),
             u(g_process_bytes), u(g_process_engine), u(g_process_mismatches),
             g_replace_all_installed ? linear.c_str() : "unavailable", u(g_replace_calls), u(g_replace_places), u(g_replace_engine),
             u(g_replace_mismatches), g_rebuild_installed ? linear.c_str() : "unavailable",
             u(g_rebuild_added), u(g_rebuild_tokens), u(g_rebuild_full), u(g_rebuild_mismatches));
    return buf;
}

}  // namespace perf::startup::script
