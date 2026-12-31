#pragma once
#include "stellaris_sdk.hpp"
#include <cstdint>
#include <cstring>

namespace perf::galaxy::engine {
// Keep explicit SDK names: extract_sdk.py discovers them in the C++ sources.
// A site denotes a return address, never the instruction to patch.
struct Signature {
    const char* name;
    uintptr_t anchor;
    size_t length;
    uint32_t hash;
    bool preceding;
};
inline constexpr Signature signatures[] = {
    {"postCameraIp", sdk::fn::Galaxy_postCameraIp, sdk::rt::Galaxy_postCameraIp_bytes,
     sdk::rt::Galaxy_postCameraIp_fingerprint, false},
    {"primIp", sdk::fn::Galaxy_primIp, sdk::rt::Galaxy_primIp_bytes, sdk::rt::Galaxy_primIp_fingerprint, false},
    {"textPrimIp", sdk::fn::Galaxy_textPrimIp, sdk::rt::Galaxy_textPrimIp_bytes, sdk::rt::Galaxy_textPrimIp_fingerprint,
     false},
    {"portraitAIp", sdk::fn::Galaxy_portraitAIp, sdk::rt::Galaxy_portraitAIp_bytes,
     sdk::rt::Galaxy_portraitAIp_fingerprint, false},
    {"portraitBIp", sdk::fn::Galaxy_portraitBIp, sdk::rt::Galaxy_portraitBIp_bytes,
     sdk::rt::Galaxy_portraitBIp_fingerprint, false},
    {"panelIp", sdk::fn::Galaxy_panelIp, sdk::rt::Galaxy_panelIp_bytes, sdk::rt::Galaxy_panelIp_fingerprint, false},
    {"GuiGet", sdk::fn::Galaxy_GuiGet, sdk::rt::Galaxy_GuiGet_bytes, sdk::rt::Galaxy_GuiGet_fingerprint, false},
    {"showFn", sdk::fn::Galaxy_showFn, sdk::rt::Galaxy_showFn_bytes, sdk::rt::Galaxy_showFn_fingerprint, false},
    {"branchFn", sdk::fn::Galaxy_branchFn, sdk::rt::Galaxy_branchFn_bytes, sdk::rt::Galaxy_branchFn_fingerprint, false},
    {"updateRva", sdk::fn::Galaxy_updateRva, sdk::rt::Galaxy_updateRva_bytes, sdk::rt::Galaxy_updateRva_fingerprint,
     false},
    {"rootUpdate", sdk::fn::Galaxy_rootUpdate, sdk::rt::Galaxy_rootUpdate_bytes, sdk::rt::Galaxy_rootUpdate_fingerprint,
     false},
    {"fleetUpdate", sdk::fn::Galaxy_fleetUpdate, sdk::rt::Galaxy_fleetUpdate_bytes,
     sdk::rt::Galaxy_fleetUpdate_fingerprint, false},
    {"stormUpdate", sdk::fn::Galaxy_stormUpdate, sdk::rt::Galaxy_stormUpdate_bytes,
     sdk::rt::Galaxy_stormUpdate_fingerprint, false},
    {"draw", sdk::fn::Galaxy_draw, sdk::rt::Galaxy_draw_bytes, sdk::rt::Galaxy_draw_fingerprint, false},
    {"drawIndexed", sdk::fn::Galaxy_drawIndexed, sdk::rt::Galaxy_drawIndexed_bytes,
     sdk::rt::Galaxy_drawIndexed_fingerprint, false},
    {"drawInstanced", sdk::fn::Galaxy_drawInstanced, sdk::rt::Galaxy_drawInstanced_bytes,
     sdk::rt::Galaxy_drawInstanced_fingerprint, false},
    {"present", sdk::fn::Galaxy_present, sdk::rt::Galaxy_present_bytes, sdk::rt::Galaxy_present_fingerprint, false},
    {"instancedDispatch", sdk::fn::Galaxy_instancedDispatch, sdk::rt::Galaxy_instancedDispatch_bytes,
     sdk::rt::Galaxy_instancedDispatch_fingerprint, false},
    {"updateSite", sdk::site::Galaxy_updateSite, sdk::rt::Galaxy_updateSite_bytes,
     sdk::rt::Galaxy_updateSite_fingerprint, true},
    {"lowRestoreSite", sdk::site::Galaxy_lowRestoreSite, sdk::rt::Galaxy_lowRestoreSite_bytes,
     sdk::rt::Galaxy_lowRestoreSite_fingerprint, true},
    {"skySite", sdk::site::Galaxy_skySite, sdk::rt::Galaxy_skySite_bytes, sdk::rt::Galaxy_skySite_fingerprint, true},
    {"restoreSite", sdk::site::Galaxy_restoreSite, sdk::rt::Galaxy_restoreSite_bytes,
     sdk::rt::Galaxy_restoreSite_fingerprint, true},
    {"regionSite", sdk::site::Galaxy_regionSite, sdk::rt::Galaxy_regionSite_bytes,
     sdk::rt::Galaxy_regionSite_fingerprint, true},
    {"nebulaSite", sdk::site::Galaxy_nebulaSite, sdk::rt::Galaxy_nebulaSite_bytes,
     sdk::rt::Galaxy_nebulaSite_fingerprint, true},
    {"dustSite", sdk::site::Galaxy_dustSite, sdk::rt::Galaxy_dustSite_bytes, sdk::rt::Galaxy_dustSite_fingerprint,
     true},
    {"waySite", sdk::site::Galaxy_waySite, sdk::rt::Galaxy_waySite_bytes, sdk::rt::Galaxy_waySite_fingerprint, true},
    {"stormSite", sdk::site::Galaxy_stormSite, sdk::rt::Galaxy_stormSite_bytes, sdk::rt::Galaxy_stormSite_fingerprint,
     true},
    {"pinSite", sdk::site::Galaxy_pinSite, sdk::rt::Galaxy_pinSite_bytes, sdk::rt::Galaxy_pinSite_fingerprint, true},
    {"textSite", sdk::site::Galaxy_textSite, sdk::rt::Galaxy_textSite_bytes, sdk::rt::Galaxy_textSite_fingerprint,
     true},
    {"instancedReturn", sdk::site::Galaxy_instancedReturn, sdk::rt::Galaxy_instancedReturn_bytes,
     sdk::rt::Galaxy_instancedReturn_fingerprint, true},
};

inline constexpr auto iconsArray = sdk::rt::Galaxy_iconsArray;
inline constexpr auto iconsN = sdk::rt::Galaxy_iconsN;
inline constexpr auto iconWorld = sdk::rt::Galaxy_iconWorld;
inline constexpr auto iconTarget = sdk::rt::Galaxy_iconTarget;
inline constexpr auto iconRoot = sdk::rt::Galaxy_iconRoot;
inline constexpr auto iconLocal = sdk::rt::Galaxy_iconLocal;
inline constexpr auto iconVisible = sdk::rt::Galaxy_iconVisible;
inline constexpr auto sibling = sdk::rt::Galaxy_sibling;
inline constexpr auto iconSlot = sdk::rt::Galaxy_iconSlot;
inline constexpr auto GuiSlot = sdk::rt::Galaxy_GuiSlot;
inline constexpr auto GuiObject = sdk::rt::Galaxy_GuiObject;
inline constexpr auto starID = sdk::rt::Galaxy_starID;
inline constexpr auto fleetID = sdk::rt::Galaxy_fleetID;
inline constexpr auto stormID = sdk::rt::Galaxy_stormID;
inline constexpr auto showSlot = sdk::rt::Galaxy_showSlot;
inline constexpr auto branchSlot = sdk::rt::Galaxy_branchSlot;
inline constexpr auto showByte = sdk::rt::Galaxy_showByte;
inline constexpr auto branchByte = sdk::rt::Galaxy_branchByte;
inline constexpr auto deltaCapRva = sdk::rt::Galaxy_deltaCapRva;
inline constexpr auto vpOffset = sdk::rt::Galaxy_vpOffset;
inline constexpr auto contextAt = sdk::rt::Galaxy_contextAt;
inline constexpr auto vertexCount = sdk::rt::Galaxy_vertexCount;
inline constexpr auto indexCount = sdk::rt::Galaxy_indexCount;
inline constexpr auto swapChain = sdk::rt::Galaxy_swapChain;
inline constexpr auto contextCount = sdk::rt::Galaxy_contextCount;
inline constexpr auto slotTable = sdk::rt::TPdxRefDatabase_slots;
inline constexpr auto slotSize = sdk::rt::TPdxRefDatabase_slot_size;
inline constexpr auto slotObject = sdk::rt::TPdxRefDatabase_slot_object;
inline constexpr auto slotCapacity = sdk::rt::TPdxRefDatabase_capacity;
inline constexpr auto idMask = sdk::rt::TPdxRef_index_mask;
inline constexpr auto systemDB = sdk::glob::TPdxRef_CGalacticObject_pDatabase;
inline constexpr auto stormDB = sdk::glob::TPdxRef_CCosmicStorm_pDatabase;
inline constexpr auto fleetDB = sdk::glob::TPdxRef_CFleet_pDatabase;
inline constexpr auto systemRef = sdk::rt::CGalacticObject_id;
inline constexpr auto stormRef = sdk::rt::CCosmicStorm_id;
inline constexpr auto fleetRef = sdk::rt::CFleet_id;

template <class T> T Read(uintptr_t p, ptrdiff_t offset = 0) noexcept {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(p + offset), sizeof(T));
    return value;
}
} // namespace perf::galaxy::engine
