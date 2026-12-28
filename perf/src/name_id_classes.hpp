#pragma once
#include "stellaris_sdk.hpp"
#include <cstdint>
#include <cstring>
#include <string_view>

// The owner arms these adapters only after *all* variable consumers have
// accepted wide IDs. No return-address classification or ambient parse mode.
namespace perf::name_ids::classes {
enum class Kind { Other, Effect, Trigger };
using AssignFn = bool (*)(void*, const void*, uint64_t);
using ValidateFn = bool (*)(const void*);
using InternFn = uint32_t (*)(std::string_view) noexcept;

namespace detail {
struct Layout {
    size_t key, base, target, context, assignSlot, postSlot;
    uintptr_t assign, validate;
};
inline constexpr Layout effect{
    sdk::rt::NameClass_EffectKey, sdk::rt::NameClass_EffectBase,
    sdk::rt::NameClass_EffectTarget, sdk::rt::NameClass_EffectContext,
    sdk::rt::NameClass_EffectAssignOffset, sdk::rt::NameClass_EffectPostOffset,
    sdk::fn::NameClass_AssignEffect, sdk::fn::NameClass_ValidateEffect
};
inline constexpr Layout trigger{
    sdk::rt::NameClass_TriggerKey, sdk::rt::NameClass_TriggerBase,
    sdk::rt::NameClass_TriggerTarget, sdk::rt::NameClass_TriggerContext,
    sdk::rt::NameClass_TriggerAssignOffset, sdk::rt::NameClass_TriggerPostOffset,
    sdk::fn::NameClass_AssignTrigger, sdk::fn::NameClass_ValidateTrigger
};
static_assert(effect.key + sizeof(uint32_t) <= effect.base && trigger.key + sizeof(uint32_t) <= trigger.base);
static_assert(effect.target - effect.base == sdk::rt::CString_size &&
              trigger.target - trigger.base == sdk::rt::CString_size);
static_assert(sdk::rt::NameId_capacity + sizeof(size_t) == sdk::rt::CString_size);

struct Class {
    uintptr_t vft;
    Kind kind;
    uintptr_t customValidation = 0;
    const Layout& layout() const noexcept { return kind == Kind::Effect ? effect : trigger; }
};
inline constexpr Class known[] = {
    {sdk::vt::NameClass_set_variable, Kind::Effect},
    {sdk::vt::NameClass_change_variable, Kind::Effect},
    {sdk::vt::NameClass_add_variable, Kind::Effect},
    {sdk::vt::NameClass_subtract_variable, Kind::Effect},
    {sdk::vt::NameClass_multiply_variable, Kind::Effect},
    {sdk::vt::NameClass_divide_variable, Kind::Effect},
    {sdk::vt::NameClass_modulo_variable, Kind::Effect},
    {sdk::vt::NameClass_round_variable_to_closest, Kind::Effect},
    {sdk::vt::NameClass_round_variable, Kind::Effect},
    {sdk::vt::NameClass_floor_variable, Kind::Effect},
    {sdk::vt::NameClass_ceiling_variable, Kind::Effect},
    {sdk::vt::NameClass_clear_variable, Kind::Effect},
    {sdk::vt::NameClass_export_modifier_to_variable, Kind::Effect, sdk::glob::NameClass_PostModifier},
    {sdk::vt::NameClass_export_modifier_duration_to_variable, Kind::Effect},
    {sdk::vt::NameClass_export_resource_income_to_variable, Kind::Effect},
    {sdk::vt::NameClass_export_resource_produce_to_variable, Kind::Effect},
    {sdk::vt::NameClass_export_resource_stockpile_to_variable, Kind::Effect},
    {sdk::vt::NameClass_export_resource_maximum_to_variable, Kind::Effect},
    {sdk::vt::NameClass_export_trigger_value_to_variable, Kind::Effect, sdk::glob::NameClass_PostTriggerValue},
    {sdk::vt::NameClass_get_galaxy_setup_value, Kind::Effect, sdk::glob::NameClass_PostGalaxy},
    {sdk::vt::NameClass_set_variable_to_random_value, Kind::Effect},
    {sdk::vt::NameClass_check_variable, Kind::Trigger},
    {sdk::vt::NameClass_is_variable_set, Kind::Trigger}
};
static_assert(sizeof known / sizeof *known == 23);

using StringFn = void* (*)(void*, const char*, size_t);
using FreeFn = void (*)(void*);
using ParseFn = bool (*)(const void*, void*, void*, uint64_t, const void*);
using CreateFn = uint16_t* (*)(uint16_t*, const void*);
struct Engine {
    uintptr_t image;
    StringFn string;
    FreeFn release;
    ParseFn parse;
    CreateFn create;
};
// Initialized once by Check during installation, before the owner's release-store.
inline Engine engine{};

template<class T> inline T load(const void* p, size_t off = 0) noexcept {
    T v;
    std::memcpy(&v, static_cast<const unsigned char*>(p) + off, sizeof v);
    return v;
}
inline const Class* find(const void* self) noexcept {
    if (!engine.image || !self) return nullptr;
    const uintptr_t vft = load<uintptr_t>(self) - engine.image;
    for (const auto& c : known) if (c.vft == vft) return &c;
    return nullptr;
}
inline void write(void* self, const Layout& layout, uint32_t id) noexcept {
    std::memcpy(static_cast<unsigned char*>(self) + layout.key, &id, sizeof id);
}
struct Text {
    alignas(16) unsigned char data[sdk::rt::CString_size]{};
    explicit Text(std::string_view s) {
        const size_t cap = sdk::rt::NameId_small - 1;
        std::memcpy(data + sdk::rt::NameId_capacity, &cap, sizeof cap);
        engine.string(data, s.data(), s.size());
    }
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;
    ~Text() {
        if (load<size_t>(data, sdk::rt::NameId_capacity) >= sdk::rt::NameId_small && load<uint32_t>(data) != 1)
            engine.release(load<void*>(data, sdk::rt::CString_text));
    }
};
} // namespace detail

// Call once, before creating or enabling any of this component's detours.
inline bool Check(uintptr_t image) noexcept {
    if (!image) return false;
    struct Body { uintptr_t rva; size_t bytes; uint32_t fingerprint; };
    constexpr Body bodies[] = {
        {sdk::fn::NameClass_AssignEffect, sdk::rt::NameClass_AssignEffect_bytes, sdk::rt::NameClass_AssignEffect_fingerprint},
        {sdk::fn::NameClass_AssignTrigger, sdk::rt::NameClass_AssignTrigger_bytes, sdk::rt::NameClass_AssignTrigger_fingerprint},
        {sdk::fn::NameClass_ValidateEffect, sdk::rt::NameClass_ValidateEffect_bytes, sdk::rt::NameClass_ValidateEffect_fingerprint},
        {sdk::fn::NameClass_ValidateTrigger, sdk::rt::NameClass_ValidateTrigger_bytes, sdk::rt::NameClass_ValidateTrigger_fingerprint},
        {sdk::fn::NameClass_Parse, sdk::rt::NameClass_Parse_bytes, sdk::rt::NameClass_Parse_fingerprint},
        {sdk::fn::CString_Assign, sdk::rt::NameClass_String_bytes, sdk::rt::NameClass_String_fingerprint},
        {sdk::fn::CRT_operator_delete, sdk::rt::NameClass_Free_bytes, sdk::rt::NameClass_Free_fingerprint},
        {sdk::fn::NameId_Create, sdk::rt::NameId_Create_bytes, sdk::rt::NameId_Create_fingerprint}
    };
    for (const auto& body : bodies) {
        const auto* p = reinterpret_cast<const unsigned char*>(image + body.rva);
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < body.bytes; ++i) h = (h ^ p[i]) * 16777619u;
        if (h != body.fingerprint) return false;
    }
    for (const auto& c : detail::known) {
        const auto& x = c.layout();
        const auto* vt = reinterpret_cast<const void*>(image + c.vft);
        if (detail::load<uintptr_t>(vt, x.assignSlot) != image + x.assign ||
            detail::load<uintptr_t>(vt, x.postSlot) != image + (c.customValidation ? c.customValidation : x.validate))
            return false;
    }
    detail::engine = {image, reinterpret_cast<detail::StringFn>(image + sdk::fn::CString_Assign),
                      reinterpret_cast<detail::FreeFn>(image + sdk::fn::CRT_operator_delete),
                      reinterpret_cast<detail::ParseFn>(image + sdk::fn::NameClass_Parse),
                      reinterpret_cast<detail::CreateFn>(image + sdk::fn::NameId_Create)};
    return true;
}

inline Kind Classify(const void* self) noexcept {
    const auto* c = detail::find(self);
    return c ? c->kind : Kind::Other;
}
inline uint32_t ReadId(const void* self) noexcept {
    const auto* c = detail::find(self);
    return c ? detail::load<uint32_t>(self, c->layout().key) : UINT16_MAX;
}
inline bool WriteId(void* self, uint32_t id) noexcept {
    const auto* c = detail::find(self);
    if (!c) return false;
    detail::write(self, c->layout(), id);
    return true;
}

inline bool Assign(Kind expected, AssignFn native, void* self, const void* token, uint64_t scope, InternFn intern) {
    const auto* c = detail::find(self);
    if (!c || c->kind != expected || !intern || !token) return native(self, token, scope);
    const auto* raw = detail::load<const char*>(token, sdk::rt::NameClass_TokenText);
    if (!raw) return native(self, token, scope);
    const std::string_view name(raw);
    const auto& x = c->layout();
    if (name.find('@') == std::string_view::npos) {
        // Without '@' the parser returns false without touching the object.
        // A missing/blank key or allocation failure takes the entire native path.
        const uint32_t id = intern(name);
        if (id <= UINT16_MAX) {
            const bool ok = native(self, token, scope);
            // Native Assign writes only the low word. Reassignment can follow
            // a wide private key even though the factory zero-filled this object.
            if (ok) detail::write(self, x, detail::load<uint16_t>(self, x.key));
            return ok;
        }
        detail::write(self, x, id);
        return true;
    }
    // Delegate the inner target to the engine with its exact context. It may
    // log and update the base even on failure; never replay Assign afterward.
    detail::Text text(name);
    auto* bytes = static_cast<unsigned char*>(self);
    if (detail::engine.parse(text.data, bytes+x.base, bytes+x.target, scope, bytes+x.context)) return true;
    uint32_t id = intern(name);
    if (id <= UINT16_MAX) {
        uint16_t old = UINT16_MAX;
        detail::engine.create(&old, text.data);
        id = old;
    }
    detail::write(self, x, id);
    return true;
}

inline bool PostValidate(Kind expected, ValidateFn native, const void* self) {
    const auto* c = detail::find(self);
    if (!c || c->kind != expected || c->customValidation) return native(self);
    const auto& x = c->layout();
    // Shared validation tests only whether the static name is nonempty.
    // Only nonempty strings receive private IDs. All dynamic and legacy
    // cases retain their native callback and ERROR_FLAG_INDEX semantics.
    if (!detail::load<size_t>(self, x.base + sdk::rt::NameId_length) &&
        detail::load<uint32_t>(self, x.key) > UINT16_MAX) return true;
    return native(self);
}
} // namespace perf::name_ids::classes
