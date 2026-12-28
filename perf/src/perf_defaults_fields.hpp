#pragma once
#include "stellaris_sdk.hpp"
// Same-session, ordered semantic snapshots. Never compare private allocations, padding or reference counts.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
namespace perf::default_fields {
using U=uintptr_t;
using I=uint32_t;
struct Entry {
    U value;
    const char* field;
    I stage,section,slot,sub;
};
struct Snapshot {
    std::vector<Entry> words;
    I stages{},sections{},required{},components{};
    char error[128]{};
};
namespace detail {
template<class T> inline T get(U p) noexcept {T x;std::memcpy(&x,(const void*)p,sizeof x);return x;}
inline U ptr(U p) noexcept {return get<U>(p);}
inline I u32(U p) noexcept {return get<I>(p);}
inline I byteAt(U p) noexcept {return get<unsigned char>(p);}
struct Reader {
    Snapshot& out;
    U base;
    I s{},q{},i{};
    const char* at="init";
    bool fail(const char* why){
        std::snprintf(out.error,sizeof out.error,"%s: %s stage=%u section=%u index=%u",why,at,s,q,i);
        return false;
    }
    bool put(const char* label,U x,I off=0){
        at=label;
        if(out.words.size()>=(1u<<20))return fail("snapshot limit");
        out.words.push_back({x,label,s,q,i,off});
        return true;
    }
    bool need(U p,I n,I limit,const char* label){
        at=label;
        return (n<=limit && (!n||p)) || fail("bad array");
    }
    bool str(const char* key,U a){
        at=key;
        U n=ptr(a+sdk::rt::AutoDefault_stdLength),cap=ptr(a+sdk::rt::AutoDefault_stdCapacity);
        if(n>65536 || cap<n)return fail("bad string");
        U data=cap<sdk::rt::AutoDefault_small?a:ptr(a);
        if(!put(key,n))return false;
        if(!n)return true;
        if(!data)return fail("null string");
        for(I pos=0;pos<n;pos+=8){
            U word=0;std::memcpy(&word,(const void*)(data+pos),n-pos>8?8:n-pos);
            if(!put(key,word,pos+1))return false;
        }
        return true;
    }
    bool key(const char* label,U obj,U offset=sdk::rt::AutoDefault_buildKey){
        return obj?str(label,obj+offset):put(label,~U(0));
    }
    bool persistent(U a,I depth=0){
        if(depth>12)return fail("persistent nesting");
        if(!str("persistent.key",a+sdk::ent::CPersistentName::key)||!put("persistent.literal",byteAt(a+sdk::ent::CPersistentName::literal)))return false;
        const U p=ptr(a+sdk::ent::CPersistentName::variables-sdk::rt::CPdxArray_count+sdk::rt::CPdxArray_data);I n=u32(a+sdk::ent::CPersistentName::variables);
        if(!need(p,n,4096,"persistent.variables")||!put("persistent.variables",n))return false;
        I old=i;
        for(I j=0;j<n;j++){
            i=j;
            U x=p+sdk::rt::AutoDefault_varSize*j, value=ptr(x+sdk::rt::AutoDefault_varName);
            if(!str("variable.key",x+sdk::rt::AutoDefault_varKey)||!put("variable.present",!!value)||
               (value&&!persistent(value,depth+1)))return false;
        }
        i=old;return true;
    }
    // Return the template ordinal, never retain the instance's address.
    bool trigger(U triggerPtr){
        if(!triggerPtr)return put("design.buildTrigger",0);
        U db=ptr(base+sdk::glob::TGameDatabase_CDesignerDatabase_pInstance);
        if(!db)return fail("missing designer DB");
        U p=ptr(db+sdk::rt::AutoDefault_ownerDBList);I n=u32(db+sdk::rt::AutoDefault_ownerDBCount);
        if(!need(p,n,65536,"designerDB"))return false;
        for(I j=0;j<n;j++){
            U obj=ptr(p+j*sizeof(U));
            if(obj&&ptr(obj+sdk::rt::AutoDefault_buildTrigger)==triggerPtr)return put("design.buildTrigger",j+1);
        }
        return fail("unknown build trigger");
    }
    // 6AA5DA, 6AA5F0, 6AA61E: the source is a *shared database*
    // economic subtable; the engine itself merges by exact subtable identity.
    // It need not still be equipped when this cached list is read. Compare
    // its identity in the same loaded DB, never the containing runtime entry
    // or a temporary ship / stage / component allocation. Not portable across
    // game sessions. Keep the numeric category ID and coefficient as well.
    bool economicEntry(U el){
        const U cat=ptr(el), source=ptr(el+sdk::rt::AutoDefault_economicSource);
        if(!put("economy.categoryRef",cat) ||
           !put("economy.sourceRef",source) ||
           !put("economy.fixed",ptr(el+sdk::rt::AutoDefault_economicFactor)))return false;
        if(!cat||!source)return fail("null economic template");
        if(!put("economy.category",u32(cat+sdk::rt::AutoDefault_categoryIndex)))return false;
        // The source is +08/+50/+98/+E0 of a CEconomicUnitTemplate.
        // A category whose definition changes between snapshots must be
        // reported, not normalized to another matching string.
        const U entrySource=source-sdk::rt::AutoDefault_economicBase-sdk::rt::AutoDefault_economicStep*q;
        return put("economy.originCategoryRef",ptr(entrySource));
    }
    bool stage(U st,U parent){
        if(!put("stage.parent",ptr(st)==parent)||!key("hull",ptr(st+sdk::rt::CShipGrowthStage_ship_size)))return false;
        U a=ptr(st+sdk::rt::CShipGrowthStage_components);I n=u32(st+sdk::rt::CShipGrowthStage_component_count);
        if(!need(a,n,4096,"required")||!put("required.count",n))return false;
        out.required+=n;
        for(i=0;i<n;i++)if(!key("required.template",ptr(a+i*sizeof(U))))return false;
        i=0;a=ptr(st+sdk::rt::CShipGrowthStage_sections);n=u32(st+sdk::rt::CShipGrowthStage_section_count);
        if(!need(a,n,4096,"section")||!put("section.count",n))return false;
        out.sections+=n;
        for(q=0;q<n;q++){
            U sec=ptr(a+q*sizeof(U));
            if(!put("section.present",!!sec))return false;
            if(!sec)continue;
            if(!str("section.slot",sec+sdk::ent::CShipDesignSection::slot)||!put("section.slotTag",u32(sec+sdk::rt::AutoDefault_sectionTag))||
               !key("section.template",ptr(sec+sdk::rt::CShipDesignSection_template)))return false;
            U v=ptr(sec+sdk::rt::CShipDesignSection_components);I m=u32(sec+sdk::rt::CShipDesignSection_component_count);
            if(!need(v,m,8192,"component")||!put("component.count",m))return false;
            out.components+=m;
            for(i=0;i<m;i++){
                U el=v+sdk::rt::CShipDesignComponent_size*i,slot=ptr(el+sdk::rt::CShipDesignComponent_slot);
                if(!key("slot.name",slot,sdk::rt::CComponentSlot_name)||!key("component.template",ptr(el+sdk::rt::CShipDesignComponent_template)))return false;
                if(slot&&(!put("slot.size",byteAt(slot+sdk::rt::CComponentSlot_size_kind))||!put("slot.type",byteAt(slot+sdk::rt::CComponentSlot_type_kind))))return false;
            }
            i=0;
        }
        i=q=0;
        if(!put("stage.flags",u32(st+sdk::rt::AutoDefault_stageFlags))||!put("stage.fixed",ptr(st+sdk::rt::AutoDefault_baseValue))||
           !put("stage.optional",byteAt(st+sdk::rt::AutoDefault_optional))||
           (byteAt(st+sdk::rt::AutoDefault_optional)&&!put("stage.optionalValue",ptr(st+sdk::rt::AutoDefault_optionalValue)))||
           !put("stage.restricted",byteAt(st+sdk::rt::AutoDefault_restricted)))return false;
        if(byteAt(st+sdk::rt::AutoDefault_restricted)){
            U p=ptr(st+sdk::rt::AutoDefault_restrictionTable);I m=u32(st+sdk::rt::AutoDefault_restrictionCount);
            if(!need(p,m,65536,"restriction")||!put("restriction.count",m))return false;
            for(i=0;i<m;i++)if(!put("restriction.amount",ptr(p+i*sizeof(U))))return false;
            i=0;
        }
        // Empty CVariables only: do not silently skip a mod's nonempty map.
        if(ptr(st+sdk::rt::AutoDefault_variables))return fail("stage.variables not empty");
        for(q=0;q<sdk::rt::AutoDefault_economyCount;q++){
            U row=st+sdk::rt::AutoDefault_economy+sdk::rt::AutoDefault_economyStride*q,p=ptr(row+sdk::rt::CPdxArray_data);I m=u32(row+sdk::rt::CPdxArray_count);
            if(!need(p,m,8192,"economy")||!put("economy.count",m))return false;
            for(i=0;i<m;i++){
                if(!economicEntry(p+sdk::rt::AutoDefault_economicEntry*i))return false;
            }
            i=0;
        }
        q=0;return true;
    }
    bool capture(U d){
        at="validity";
        if(!d || d==ptr(base+sdk::glob::AutoDefault_nullDesign))return put("valid",0);
        if(!put("valid",1)||!put("id",u32(d+sdk::rt::CShipDesign_id))||!put("flags",u32(d+sdk::rt::AutoDefault_designFlags))||
            !put("owner",u32(d+sdk::ent::CShipDesign::ship_owner_type))||!str("role",d+sdk::ent::CShipDesign::role)||
            !str("specialization",d+sdk::ent::CShipDesign::fleet_specialization_tag)||!str("newborn",d+sdk::ent::CShipDesign::newborn_ship_design)||
            !str("countryType",d+sdk::ent::CShipDesign::country_type)||!key("culture",ptr(d+sdk::ent::CShipDesign::graphical_culture))||
            !put("target",ptr(d+sdk::rt::AutoDefault_target)==ptr(base+sdk::glob::AutoDefault_nullTarget))||
            !put("target.extra",u32(d+sdk::rt::AutoDefault_targetExtra))||!trigger(ptr(d+sdk::rt::AutoDefault_buildTrigger)))return false;
        if(ptr(d+sdk::rt::AutoDefault_target)!=ptr(base+sdk::glob::AutoDefault_nullTarget)&&!key("target.key",ptr(d+sdk::rt::AutoDefault_target)))return false;
        if(!put("name",1)||!persistent(d+sdk::ent::CShipDesign::name)||!put("longName",1)||!persistent(d+sdk::rt::AutoDefault_longName))return false;
        U p=ptr(d+sdk::rt::AutoDefault_upgrades+sdk::rt::CPdxArray_data);I n=u32(d+sdk::rt::AutoDefault_upgrades+sdk::rt::CPdxArray_count);
        if(!need(p,n,8192,"upgrades")||!put("upgrade.count",n))return false;
        for(i=0;i<n;i++)if(!str("upgrade.key",p+sdk::rt::CString_size*i+sdk::rt::CString_text))return false;
        i=0;p=ptr(d+sdk::ent::CShipDesign::custom_upgrades_to+sdk::rt::CPdxArray_data);n=u32(d+sdk::ent::CShipDesign::custom_upgrades_to+sdk::rt::CPdxArray_count);
        if(!need(p,n,8192,"custom")||!put("custom.count",n))return false;
        for(i=0;i<n;i++)if(!put("custom.id",u32(p+sizeof(I)*i)))return false;
        i=0;
        if(!put("custom.newborn",u32(d+sdk::ent::CShipDesign::custom_newborn_design)))return false;
        p=ptr(d+sdk::rt::CShipDesign_stages);n=u32(d+sdk::rt::AutoDefault_stageCount);
        if(!need(p,n,64,"stages")||!put("stage.count",n))return false;
        out.stages=n;
        for(s=0;s<n;s++)if(!stage(p+sdk::rt::AutoDefault_stageStride*s,d))return false;
        return true;
    }
};
inline bool safe(Reader& r,U d){
    __try { return r.capture(d); }
    __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH){
        return r.fail("unreadable");
    }
}
} // namespace detail
inline bool take(Snapshot& out,U design,U image) noexcept {
    out.words.clear();out.stages=out.sections=out.required=out.components=0;out.error[0]=0;
    detail::Reader r{out,image};
    try {return detail::safe(r,design);}
    catch (...) {return r.fail("capture error");}
}
inline bool compare(const Snapshot& a,const Snapshot& b,char* why,size_t cap) noexcept {
    if(why && cap)*why=0;
    if(a.error[0]||b.error[0]||a.words.empty()||b.words.empty()){
        if(why&&cap)std::snprintf(why,cap,"snapshot error: %.96s / %.96s",a.error,b.error);
        return false;
    }
    size_t n=a.words.size()<b.words.size()?a.words.size():b.words.size();
    for(size_t j=0;j<n;j++){
        auto& x=a.words[j];auto& y=b.words[j];
        if(x.value!=y.value||x.stage!=y.stage||x.section!=y.section||x.slot!=y.slot||
           x.sub!=y.sub||std::strcmp(x.field,y.field)){
            if(why&&cap)std::snprintf(why,cap,"word=%zu %s[%u,%u,%u]+%u=%llX vs %s[%u,%u,%u]+%u=%llX",
                j,x.field,x.stage,x.section,x.slot,x.sub,x.value,y.field,y.stage,y.section,y.slot,y.sub,y.value);
            return false;
        }
    }
    if(a.words.size()==b.words.size())return true;
    if(why&&cap)std::snprintf(why,cap,"word count %zu vs %zu",a.words.size(),b.words.size());
    return false;
}
}
