// Included by perf_name_wide.cpp only. Activation happens exactly once,
// inside InitGame, on its own thread before any script object is built.
namespace perf::name_ids::wide {
namespace {
template<class B> bool fingerprint(B part){
    uint32_t hash=2166136261u;
    const auto* p=reinterpret_cast<const Byte*>(image+part.rva);
    for(size_t i=0;i<part.size;++i)hash=(hash^p[i])*16777619u;
    return hash==uint32_t(part.hash);
}
struct Patch {
    Byte* code{};
    size_t n{};
    std::array<Byte,32> original{}, replacement{};
    DWORD protection{};
};
constexpr size_t number = std::size(name_width::widths)+std::size(name_value::widths)+std::size(name_width::reverse);
std::array<Patch,number> edits;
size_t cursor;

template<class W> bool prepareWidth(W item) {
    auto& e=edits[cursor++];
    e.code=(Byte*)(image+item.rva);
    e.n=item.size;
    if(e.n>sizeof(item.before)||std::memcmp(e.code,&item.before,e.n))return false;
    std::memcpy(e.original.data(),e.code,e.n);
    std::memcpy(e.replacement.data(),&item.after,e.n);
    return true;
}
bool prepareReverse(name_width::Reverse item){
    if(!fingerprint(item))return false;
    auto& e=edits[cursor++];
    e.code=(Byte*)(image+item.rva);
    e.n=item.size;
    if(e.n!=e.original.size())return false;
    void (*fn)()=nullptr;
    if(!item.src){
        if(item.dst==1)fn=WideAC;
        if(item.dst==2)fn=WideAD;
        if(item.dst==3)fn=WideAB;
    }else if(item.src==1 && item.dst==2)fn=WideCD;
    else if(item.src==6 && item.dst==1)fn=WideSC;
    if(!fn)return false;
    std::memcpy(e.original.data(),e.code,e.n);
    // This exact block has no external entry to an interior instruction.
    // Call a register-specific read-only lookup and step over its address.
    constexpr Byte call[] = {0xff,0x15,2,0,0,0,0xeb,8};
    e.replacement.fill(0x90);
    std::memcpy(e.replacement.data(),call,sizeof call);
    std::memcpy(e.replacement.data()+sizeof call,&fn,sizeof fn);
    return true;
}
bool stage(){
    cursor=0;
    for(auto b:name_value::bodies)if(!fingerprint(b))return false;
    for(auto b:name_width::bodies)if(!fingerprint(b))return false;
    for(auto b:name_width::hooks)if(!fingerprint(b))return false;
    for(auto m:name_value::widths)if(!prepareWidth(m))return false;
    for(auto m:name_width::widths)if(!prepareWidth(m))return false;
    for(auto m:name_width::reverse)if(!prepareReverse(m))return false;
    return cursor==number;
}
bool publish(){
    if(cursor!=number)return false;
    for(const auto& e:edits)if(std::memcmp(e.code,e.original.data(),e.n))return false;
    // Acquire every page before the first write. Restore in reverse order:
    // multiple sites may occupy the same page.
    size_t open=0;
    for(auto& e:edits){
        if(!VirtualProtect(e.code,e.n,PAGE_EXECUTE_READWRITE,&e.protection))break;
        ++open;
    }
    bool good=open==number;
    if(good){
        for(const auto& e:edits)std::memcpy(e.code,e.replacement.data(),e.n);
        good=FlushInstructionCache(GetCurrentProcess(),nullptr,0)!=0;
        if(!good){
            for(const auto& e:edits)std::memcpy(e.code,e.original.data(),e.n);
            FlushInstructionCache(GetCurrentProcess(),nullptr,0);
        }
    }
    while(open){
        DWORD ignored;
        const auto& e=edits[--open];
        if(!VirtualProtect(e.code,e.n,e.protection,&ignored))Log("variable_names: could not restore page access");
    }
    return good;
}
void activateFlags();
void initGame(void* self){
    if(!entered.exchange(true) && ready.load() && NameGuardArmed){
        try{
            io=IO::from_image(image);
            if(io.mem.empty && publish()){
                InterlockedExchange(&WideActive,1);
                activateFlags();
                state::Clear(state::Id::VariableNames);
                Log("variable_names: active=%d at InitGame; original names=%u, %zu sites",mode,
                    load<uint32_t>(WideLegacy,sdk::rt::CPdxArray_count),number);
            }else {
                state::Note(state::Id::VariableNames,state::Level::Locked,"activation_check");
                Log("variable_names: activation rejected before loading scripts");
            }
        }catch(...){state::Note(state::Id::VariableNames,state::Level::Locked,"init_failed");Log("variable_names: initialization failed, engine tables unchanged");}
    }
    nativeInit(self);
    Service(true);
}
template<class T> bool hook(uintptr_t rva,T detour,T& orig) {
    auto* ptr=reinterpret_cast<void*>(image+rva);
    return MH_CreateHook(ptr,(void*)detour,(void**)&orig)==MH_OK && EnableHook(ptr)==MH_OK;
}
#include "wide_flag_install.hpp"
void activateFlags(){
    wf::start();

}
} // anonymous
void Install(uintptr_t base) {
    if(!Requested())return;
    image=base;
    static constexpr name_width::Body checks[]={
        {sdk::fn::NameId_InitGame,sdk::rt::NameId_InitGame_bytes,sdk::rt::NameId_InitGame_fingerprint},
        {sdk::fn::VMap_Write,sdk::rt::VMap_Write_bytes,sdk::rt::VMap_Write_fingerprint},
        {sdk::fn::VMap_Copy,sdk::rt::VMap_Copy_bytes,sdk::rt::VMap_Copy_fingerprint},
        {sdk::fn::VMap_Read,sdk::rt::VMap_Read_bytes,sdk::rt::VMap_Read_fingerprint},
        {sdk::fn::VMap_Print,sdk::rt::VMap_Print_bytes,sdk::rt::VMap_Print_fingerprint},
        {sdk::fn::VMap_EraseMatching,sdk::rt::VMap_EraseMatching_bytes,sdk::rt::VMap_EraseMatching_fingerprint},
        {sdk::fn::VMap_Get,sdk::rt::VMap_Get_bytes,sdk::rt::VMap_Get_fingerprint},
        {sdk::fn::VMap_Has,sdk::rt::VMap_Has_bytes,sdk::rt::VMap_Has_fingerprint},
        {sdk::fn::VMap_Clear,sdk::rt::VMap_Clear_bytes,sdk::rt::VMap_Clear_fingerprint},
        {sdk::fn::VMap_Set,sdk::rt::VMap_Set_bytes,sdk::rt::VMap_Set_fingerprint},
    };
    for(auto b:checks)if(!fingerprint(b)){state::Note(state::Id::VariableNames,state::Level::Locked,"map_fingerprint");Log("variable_names: invalid map or load entry +%llX",b.rva);return;}
    if(!classes::Check(image)){state::Note(state::Id::VariableNames,state::Level::Locked,"class_fingerprint");Log("variable_names: unsupported class table");return;}
    if(!stage()){state::Note(state::Id::VariableNames,state::Level::Locked,"width_fingerprint");Log("variable_names: unsupported key, reverse use or body");return;}
    try{
        if(mode==2)oracle=new Oracle;
        reg=new Registry;
        reg->names.reserve(65536);reg->storage.reserve(65536);
        WidePages=reg->pages;
        WideLegacy=reinterpret_cast<void*>(image+sdk::glob::NameId_Strings);
        WideError=reinterpret_cast<void*>(image+sdk::glob::NameWidth_ErrorString);
    }catch(...){state::Note(state::Id::VariableNames,state::Level::Locked,"memory");delete oracle;oracle=nullptr;delete reg;reg=nullptr;Log("variable_names: no memory before installation");return;}
    prepared =
        hook(sdk::fn::NameWidth_CreateDynamic,makeDynamic,nativeDynamic) &&
        hook(sdk::fn::NameId_Create,create,nativeCreate) &&
        hook(sdk::fn::NameWidth_GetFlag,lookup,nativeLookup) &&
        hook(sdk::fn::NameClass_AssignEffect,effect,effects) &&
        hook(sdk::fn::NameClass_AssignTrigger,trigger,triggers) &&
        hook(sdk::fn::NameClass_ValidateEffect,effectCheck,checkEffects) &&
        hook(sdk::fn::NameClass_ValidateTrigger,triggerCheck,checkTriggers) &&
        hook(sdk::fn::VMap_Set,set,nativeSet) &&
        hook(sdk::fn::VMap_Write,write,nativeWrite) &&
        hook(sdk::fn::VMap_Copy,copy,nativeCopy) &&
        hook(sdk::fn::VMap_Print,print,nativePrint) &&
        hook(sdk::fn::VMap_EraseMatching,filter,nativeFilter) &&
        hook(sdk::fn::NameId_InitGame,initGame,nativeInit);
    if(prepared && wf::request){
        wf::staged=wf::prepare();
        if(!wf::staged)wf::disable("group_or_fingerprint");
    }
    if(!prepared)state::Note(state::Id::VariableNames,state::Level::Locked,"hook_group");
    if(!prepared)Log("variable_names: hook group not complete, forwarding only");
}
void Commit(bool ok){
    if(!prepared || !ok || !NameGuardArmed)return;
    // Reports start at the first in-game update. If InitGame never
    // entered through this hook, the whole session keeps the native table.
    state::Note(state::Id::VariableNames,state::Level::Partial,"missed_InitGame");
    ready.store(true);
    Log("variable_names: requested=%d waiting for InitGame (no mid-game activation)",mode);
}
void Service(bool force) {
    if(!Active())return;
    if(force && oracle)narrow.report();
    static std::atomic<unsigned> polls{};
    if(!force && ++polls%15!=0)return;
    wf::report();
    Log("variable_names: mode=%d shared=%u private=%u reads=%llu assignments=%llu archive=%llu checks=%llu diff=%llu errors=%llu shadow_fail=%llu invalid_set=%llu no_id=%u grow=%llu copy=%llu mixed=%llu dynamic=%llu narrow_total=%llu narrow_unknown=%llu",
        mode,load<uint32_t>(WideLegacy,sdk::rt::CPdxArray_count),reg->next.load()-0x10000u,
        totals.reads.load(), totals.assignments.load(),totals.written.load(),totals.checks.load(),
        totals.diffs.load(),totals.failed.load(),totals.shadowFail.load(),totals.invalidSet.load(),
        reg->exhausted.load(),totals.grows.load(),totals.copies.load(),totals.mixed.load(),totals.dyn.load(),narrow.total.load(),narrow.unknown.load());
}
} // namespace perf::name_ids::wide
