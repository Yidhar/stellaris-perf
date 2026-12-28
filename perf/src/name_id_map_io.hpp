#pragma once
#include "name_id_map.hpp"

// No hooks or global state. Bind once on a game thread after SDK validation;
// the empty-vector accessor is an engine function, not a raw static pointer.
namespace perf::name_ids::map32 {
struct IO {
    Memory mem;
    Value* (*parse)(Value*, const char*);
    void (*writeFixed)(void*, const void*, Value);
    void (*newLine)(void*, int);
    void* (*format)(void*, Value);
    void* (*append)(void*, const char*, size_t);
    void (*freeString)(void*);
    size_t (*contains)(const char*, size_t, size_t, const char*, size_t);

    static IO from_image(uintptr_t base) {
        const auto empty = reinterpret_cast<void* (*)()>(base + sdk::fn::VMap_Empty);
        return {{reinterpret_cast<decltype(Memory::allocate)>(base + sdk::fn::VMap_Alloc),
                 reinterpret_cast<decltype(Memory::release)>(base + sdk::fn::VMap_Free), empty()},
                reinterpret_cast<decltype(parse)>(base + sdk::fn::VMap_Parse),
                reinterpret_cast<decltype(writeFixed)>(base + sdk::fn::VMap_WriteFixed),
                reinterpret_cast<decltype(newLine)>(base + sdk::fn::VMap_NewLine),
                reinterpret_cast<decltype(format)>(base + sdk::fn::VMap_Format),
                reinterpret_cast<decltype(append)>(base + sdk::fn::CString_Append),
                reinterpret_cast<decltype(freeString)>(base + sdk::fn::CRT_operator_delete),
                reinterpret_cast<decltype(contains)>(base + sdk::fn::VMap_Contains)};
    }
    Table table(void* variables) const { return Table{map_of(variables), mem}; }

    static std::string_view text(const void* s) {
        if (!s) return {};
        auto len = load<size_t>(s, sdk::rt::NameId_length);
        auto cap = load<size_t>(s, sdk::rt::NameId_capacity);
        if (len > cap) return {};
        auto* chars = cap < sdk::rt::NameId_small ?
            static_cast<const char*>(s) + sdk::rt::CString_text :
            load<const char*>(s, sdk::rt::CString_text);
        return chars ? std::string_view(chars, len) : std::string_view{};
    }

    // The reader already holds a complete member. Parse the value exactly
    // once, before any validation/allocation, even for a rejected key.
    template<class Accept> bool read_member(const void* reader, Accept accept) const {
        if (!reader) return false;
        const char* token = load<const char*>(reader, sdk::rt::VMap_readerToken);
        if (!token) return false;
        Value v{};
        if (parse(&v, token) != &v) return false;
        const char* key = load<const char*>(reader, sdk::rt::VMap_readerName);
        return key && accept(std::string_view(key), v);
    }
    template<class Intern> bool read(void* variables, const void* reader, Intern intern) const {
        return read_member(reader, [&](std::string_view name, Value v) {
            if (name.find_first_not_of(' ') == std::string_view::npos) return false;
            return table(variables).set(intern(name), v);
        });
    }

    // Spelling returns a stable engine-compatible CString*, not a pointer
    // into a relocatable array. The same pointer used for sorting is emitted.
    template<class Spelling> bool write(const void* variables, void* writer, Spelling spelling) const {
        const auto src = table(const_cast<void*>(variables));
        return writer && src.ordered([&](Id id) {
            const void* s = spelling(id);
            return Table::Name{text(s), s};
        }, [&](Id, Value value, const void* s) { writeFixed(writer, s, value); });
    }
    template<class Resolve> bool print(const void* variables, void* out, bool indent, Resolve resolve) const {
        const auto src = table(const_cast<void*>(variables));
        bool ok = true;
        if (!out || !src.visit([&](Id id, Value) { if (resolve(id).empty()) ok = false; }) || !ok)
            return false;
        return src.visit([&](Id id, Value v) {
            const std::string_view name = resolve(id);
            newLine(out, 1);
            if (indent) append(out, " ", 1);
            alignas(void*) Byte temp[sdk::rt::CString_size]{};
            format(temp, v);
            struct Cleanup {
                const IO& io;
                void* s;
                ~Cleanup() {
                    if (load<size_t>(s, sdk::rt::NameId_capacity) >= sdk::rt::NameId_small &&
                        load<int>(s, sdk::rt::VMap_stringTag) != 1)
                        io.freeString(load<void*>(s, sdk::rt::CString_text));
                }
            } cleanup{*this, temp};
            const auto val = text(temp);
            append(out, name.data(), name.size());
            append(out, ": ", 2);
            append(out, val.data(), val.size());
        });
    }

    // Both callers of the effect helper pass the effect, then a nullable
    // CVariables*. Its needle is an inline-or-heap C string, not a name ID.
    template<class Resolve> bool erase_matching(const void* effect, void* variables, Resolve resolve) const {
        if (!variables) return true;
        if (!effect) return false;
        const auto* field = static_cast<const Byte*>(effect) + sdk::rt::VMap_matchText;
        const auto cap = load<size_t>(field, sdk::rt::NameId_capacity - sdk::rt::CString_text);
        const char* needle = cap < sdk::rt::NameId_small ?
            reinterpret_cast<const char*>(field) : load<const char*>(field, 0);
        if (!needle) return false;
        const auto len = std::strlen(needle);
        auto dst = table(variables);
        bool ok = true;
        if (!dst.visit([&](Id id, Value) { if (resolve(id).empty()) ok = false; }) || !ok)
            return false;
        return dst.erase_if([&](Id id, Value) {
            const std::string_view name = resolve(id);
            return uint32_t(contains(name.data(), name.size(), 0, needle, len)) != UINT32_MAX;
        });
    }
};
} // namespace perf::name_ids::map32
