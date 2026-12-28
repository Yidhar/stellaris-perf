#pragma once
#include "stellaris_sdk.hpp"
// Reproduce the role and second fit on a disposable reference only. The real caller stays in charge.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace perf::default_role {
using U=std::uintptr_t;
using I=std::uint32_t;
static_assert(sizeof(U)==8);
using CreateFn=U(*)(U,U,U,I,I,U,I); // country, hull, unused ship class, owner, seed, budget, mode
namespace detail {
template<class T> inline T read(U at) noexcept {
    T x;std::memcpy(&x,reinterpret_cast<const void*>(at),sizeof x);return x;
}
struct Check {I offset,bytes,full,tail;};
inline constexpr Check checks[]={
    {sdk::fn::Auto_Add,sdk::rt::Auto_Add_bytes,sdk::rt::Auto_Add_fingerprint,sdk::rt::AutoDefault_tailAdd_hash},
    {sdk::fn::Auto_Create,sdk::rt::Auto_Create_bytes,sdk::rt::Auto_Create_fingerprint,sdk::rt::AutoDefault_tailCreate_hash},
    {sdk::fn::AutoDefault_Roll,sdk::rt::AutoDefault_Roll_bytes,sdk::rt::AutoDefault_Roll_hash,sdk::rt::AutoDefault_tailRoll_hash},
    {sdk::fn::Auto_Sections,sdk::rt::Auto_Sections_bytes,sdk::rt::Auto_Sections_fingerprint,sdk::rt::AutoDefault_tailSections_hash},
    {sdk::fn::Auto_Populate,sdk::rt::Auto_Populate_bytes,sdk::rt::Auto_Populate_fingerprint,sdk::rt::AutoDefault_tailPopulate_hash},
    {sdk::fn::AutoDefault_Ctor,sdk::rt::AutoDefault_Ctor_bytes,sdk::rt::AutoDefault_Ctor_hash,0},
    {sdk::fn::AutoDefault_Delete,sdk::rt::AutoDefault_Delete_bytes,sdk::rt::AutoDefault_Delete_hash,0},
    {sdk::fn::AutoDefault_Destroy,sdk::rt::AutoDefault_Destroy_bytes,sdk::rt::AutoDefault_Destroy_hash,0},
    {sdk::fn::AutoDefault_Clear,sdk::rt::AutoDefault_Clear_bytes,sdk::rt::AutoDefault_Clear_hash,0},
    {sdk::fn::CString_Assign,sdk::rt::AutoDefault_Assign_bytes,sdk::rt::AutoDefault_Assign_hash,0},
    {sdk::fn::AutoDefault_PickRole,sdk::rt::AutoDefault_PickRole_bytes,sdk::rt::AutoDefault_PickRole_hash,0},
    {sdk::fn::AutoDefault_True,sdk::rt::AutoDefault_True_bytes,sdk::rt::AutoDefault_True_hash,0},
    {sdk::fn::AutoDefault_False,sdk::rt::AutoDefault_False_bytes,sdk::rt::AutoDefault_False_hash,0},
};
inline I digest(U p,I size) noexcept {
    auto a=reinterpret_cast<const std::uint8_t*>(p);
    I h=2166136261u;
    for(I n=0;n<size;n++)h=(h^a[n])*16777619u;
    return h;
}
inline bool checkImage(U base,bool ownHooks) noexcept {
    if(!base || read<std::uint16_t>(base)!=0x5A4D)return false;
    const U pe=base+read<I>(base+0x3C);
    if(read<I>(pe)!=0x4550 || read<I>(pe+8)!=sdk::kExeTimestamp || read<I>(pe+0x50)!=sdk::rt::AutoDefault_imageSize)return false;
    for(const auto& x:checks){
        const U p=base+x.offset;
        if(digest(p,x.bytes)==x.full)continue;
        // Only where Install has already certified the full function before
        // enabling our own MinHook prologue. Never ignore interior changes.
        if(!ownHooks||!x.tail||read<std::uint8_t>(p)!=0xE9||digest(p+sdk::rt::AutoDefault_callBytes,x.bytes-sdk::rt::AutoDefault_callBytes)!=x.tail)return false;
    }
    return read<U>(base+sdk::vt::AutoDefault_design+sizeof(U)*sdk::vt::AutoDefault_DeleteSlot)==base+sdk::fn::AutoDefault_Delete &&
           read<U>(base+sdk::vt::AutoDefault_validity+sizeof(U)*sdk::vt::AutoDefault_Valid)==base+sdk::fn::AutoDefault_True &&
           read<U>(base+sdk::vt::AutoDefault_nullValidity+sizeof(U)*sdk::vt::AutoDefault_Valid)==base+sdk::fn::AutoDefault_False;
}
inline bool unregistered(U base,U d) noexcept {
    return d && read<U>(d)==base+sdk::vt::AutoDefault_design && read<U>(d+sdk::rt::AutoDefault_secondary)==base+sdk::vt::AutoDefault_validity &&
           read<I>(d+sdk::rt::CShipDesign_id)==0xffffffffu;
}
struct Calls {
    using Pick=U(*)(U,U,U,I);
    using Assign=void*(*)(void*,const char*,std::size_t);
    using Clear=void(*)(U);
    using Sections=void(*)(U,U,I);
    using Erase=U(*)(U,I);
    Pick pick; Assign assign; Clear clear;
    Sections roll,required,populate;
    Erase erase;
};
inline Calls sites(U base) noexcept {
    return {reinterpret_cast<Calls::Pick>(base+sdk::fn::AutoDefault_PickRole),
            reinterpret_cast<Calls::Assign>(base+sdk::fn::CString_Assign),
            reinterpret_cast<Calls::Clear>(base+sdk::fn::AutoDefault_Clear),
            reinterpret_cast<Calls::Sections>(base+sdk::fn::AutoDefault_Roll),
            reinterpret_cast<Calls::Sections>(base+sdk::fn::Auto_Sections),
            reinterpret_cast<Calls::Sections>(base+sdk::fn::Auto_Populate),
            reinterpret_cast<Calls::Erase>(base+sdk::fn::AutoDefault_Delete)};
}
// Including the initial draw, not the serial name/registration draws.
// Return 0 on layout or identity failures. The caller retains ownership.
inline I run(const Calls& f,U base,U country,U hull,U d,I roleSeed,I sectionSeed,I slotSeed) {
    if(!base||!country||!hull||!d)return 0;
    if(d==read<U>(base+sdk::glob::AutoDefault_nullDesign))
        return read<U>(d+sdk::rt::AutoDefault_secondary)==base+sdk::vt::AutoDefault_nullValidity ? 1u:0u;
    if(!unregistered(base,d))return 0;
    // The caller checks the secondary vtable. Its verified method always
    // returns true for a regular temporary even though the ID is invalid.
    if(read<I>(hull+sdk::rt::CShipSize_flags)&sdk::rt::AutoDefault_templateMask)return 1;
    const auto prefs=read<U>(country+sdk::rt::AutoDefault_pref);
    if(!prefs)return 0;
    const U role=f.pick(prefs,hull,read<U>(country+sdk::rt::AutoDefault_personality),roleSeed);
    if(!role)return 0;
    const U bytes=read<U>(role+sdk::rt::AutoDefault_strLength);
    if(!bytes)return 2;
    const U capacity=read<U>(role+sdk::rt::AutoDefault_strCapacity);
    if(bytes>capacity || bytes>65535)return 0;
    const U chars=capacity<sdk::rt::AutoDefault_small?role+sdk::rt::CString_text:read<U>(role+sdk::rt::CString_text);
    if(!chars)return 0;
    // The game scans to the first NUL; size is only the nonempty test.
    const auto* s=reinterpret_cast<const char*>(chars);
    U len=0;while(len<=bytes&&s[len])++len;
    if(len>bytes)return 0;
    const auto n=read<I>(d+sdk::rt::AutoDefault_stageCount);
    const U stages=read<U>(d+sdk::rt::CShipDesign_stages);
    if(n>64 || (n&&!stages))return 0;
    for(I k=0;k<n;++k) {
        const U stage=stages+U(k)*sdk::rt::AutoDefault_stageStride;
        const I count=read<I>(stage+sdk::rt::CShipGrowthStage_section_count);
        if(!read<U>(stage+sdk::rt::CShipGrowthStage_ship_size) || count>4096 || (count&&!read<U>(stage+sdk::rt::CShipGrowthStage_sections)))return 0;
    }
    f.assign(reinterpret_cast<void*>(d+sdk::rt::AutoDefault_role),s,len);
    // Clear only sections, NOT required components: the next call consumes
    // the previous pass's required component list before replacing it.
    for(I k=0;k<n;++k)f.clear(stages+U(k)*sdk::rt::AutoDefault_stageStride+sdk::rt::AutoDefault_clearSections);
    f.roll(country,d,0);
    f.roll(country,d,sectionSeed);
    f.required(country,d,0); // R8B home slot overwritten before use
    f.populate(country,d,slotSeed); // Fourth draw is consumed; Populate does not read its homed R8D.
    return 4;
}
inline bool dispose(const Calls& f,U base,U d){
    if(!d)return true;
    if(!base)return false;
    if(d==read<U>(base+sdk::glob::AutoDefault_nullDesign))return true;
    if(!unregistered(base,d) || read<U>(base+sdk::vt::AutoDefault_design+sizeof(U)*sdk::vt::AutoDefault_DeleteSlot)!=U(f.erase))return false;
    (void)f.erase(d,sdk::rt::AutoDefault_freeStorage); // engine scalar deleting destructor
    return true;
}
} // detail

inline bool validate(U base,bool ownHooks=false) noexcept {
#if defined(_MSC_VER)
    __try {return detail::checkImage(base,ownHooks);}
    __except(1){return false;}
#else
    return detail::checkImage(base,ownHooks);
#endif
}
inline I after(U base,U country,U hull,U design,I roleSeed,I sectionSeed,I slotSeed){
    return detail::run(detail::sites(base),base,country,hull,design,roleSeed,sectionSeed,slotSeed);
}
inline bool destroy(U base,U design){
    return detail::dispose(detail::sites(base),base,design);
}
} // role60
