// Included inside the variable-name adapter, with the same one-time
// InitGame publication point. The original variable group is independent.
namespace wf {
extern "C" {
void WideFlag_Input();void WideFlag_Append();void WideFlag_Output();void WideFlag_Value();
void WideFlag_Transfer();void WideFlag_Compare();void WideFlag_Date();void WideFlag_Rel();void WideFlag_Time();void WideFlag_Check();
Key WideFlag_LoadKey(const void* s){return readKey(s);}
void WideFlag_LoadRow(void* p,Key k,int32_t d,int32_t days){readRow(p,k,d,days);}
const char* WideFlag_WriteName(const void* p,size_t i){auto s=writeName(p,i);return s?s:"";}
uint64_t WideFlag_WriteValue(const void* p,size_t i){return writeValue(p,i);}
void WideFlag_Copy(void* d,const void* s){copyRows(d,s);}
bool WideFlag_Equal(const Byte* a,const Byte* b){
    constexpr auto delta=sdk::rt::WideFlag_SpeciesCount-sdk::rt::CPdxIntegerFlags_count;
    return equalRows(a+delta,b+delta);
}
void WideFlag_DatePut(void* p,Word k,int32_t date,int32_t days){datePut(p,k,date,days);}
int WideFlag_Relation(void* p,Word id){return relIndex(p,id);}
bool WideFlag_Days(void* p,Word id,int64_t* value){return daysValue(p,id,value);}
bool WideFlag_Has(void* p,Word id){return hasValue(p,id);}
}
struct Window {
    Byte* pc{};
    size_t n{},used{};
    DWORD prot{};
    std::array<Byte,512> before{}, after{};
    void op(std::initializer_list<Byte> bytes){
        for(auto c:bytes){if(used<n)after[used]=c;++used;}
    }
    template<class T> void write(T x) {
        if(used+sizeof x<=n)std::memcpy(after.data()+used,&x,sizeof x);
        used+=sizeof x;
    }
    template<class T> void call(T fn){
        // Same RIP-relative indirect call over a QWORD as NameWidth.
        op({0xff,0x15,2,0,0,0,0xeb,8});write(uintptr_t(fn));
    }
    void jump(uintptr_t dest){
        const auto offset=intptr_t(dest)-intptr_t(pc+used+sizeof(int32_t));
        if(offset<INT32_MIN || offset>INT32_MAX){used=n+1;return;}
        write(int32_t(offset));
    }
};
inline std::array<Window,12+std::size(profile::text)> blocks{};
inline bool prepareWindows(){
    size_t j=0;
    auto slot=[&](profile::Region a)->Window&{
        auto& w=blocks[j++];
        w.pc=(Byte*)(image+a.pc);w.n=a.size;w.after.fill(0x90);
        if(!w.n||w.n>w.before.size()||!fingerprint(name_width::Body{a.pc,uint32_t(a.size),a.hash})){
            w.n=0;return w;
        }
        std::memcpy(w.before.data(),w.pc,w.n);
        return w;
    };
    // SDlcRecommendationScriptData builds temporary flags directly
    // from CStrings. RDX is the current name, RBX is the host.
    auto& dlc=slot(profile::DlcRow);
    dlc.op({0x48,0x89,0xd9}); // mov rcx,rbx
    dlc.call(dlcFlag);
    slot(profile::LoadKey).call(WideFlag_Input);
    slot(profile::LoadRow).call(WideFlag_Append);
    slot(profile::WriteName).call(WideFlag_Output);
    slot(profile::WriteValue).call(WideFlag_Value);
    slot(profile::CopyRows).call(WideFlag_Transfer);
    auto& eq=slot(profile::EqualRows);
    eq.call(WideFlag_Compare);eq.op({0x84,0xc0,0x0f,0x84}); // test al,al; jz original false
    eq.jump(image+sdk::site::WideFlag_EqualRowsMiss);
    slot(profile::DatePut).call(WideFlag_Date);
    slot(profile::RelTest).call(WideFlag_Rel);
    slot(profile::BackTest).call(WideFlag_Rel);
    slot(profile::DaysTest).call(WideFlag_Time);
    slot(profile::HasTest).call(WideFlag_Check);
    for(auto t:profile::text){
        auto& w=slot(t.span);
        // Only replace the miss arm after HasVariable. Keep both native
        // formatters, the return value and both unwind paths.
        w.op({0x48,0x8d,0x8b});w.write(int32_t(t.offset)); // lea rcx,[rbx+flags]
        w.op({0x0f,0xb7,0xd2}); // movzx edx,dx
        w.call(textDate);
        w.op({0x48,0x85,0xc0,0x0f,0x84});w.jump(uintptr_t(w.pc+w.n));
        w.op({0x41,0x89,0xc3,0xe9});w.jump(image+t.date); // mov r11d,eax; jmp formatDate
    }
    if(j!=blocks.size())return false;
    for(auto& w:blocks)if(!w.used||w.used>w.n)return false;
    return true;
}
inline bool prepare(){
    // All hot entries still point to their original bodies here.
    for(auto& b:profile::required)
        if(!fingerprint(name_width::Body{b.pc,uint32_t(b.length),b.hash})){
            Log("wide_flags: mismatched +%llX",b.pc);return false;
        }
    if(!prepareWindows())return false;
    arrays=Arrays::at(image);
    try{pool=new perf::wide_flags::Pool;if(request==2)reference=new Reference;}catch(...){return false;}
    return hook(sdk::fn::WideFlag_Set,set,normalSet) && hook(sdk::fn::WideFlag_Clear,erase,normalClear) &&
        hook(sdk::fn::WideFlag_ReadTimed,readScript<0>,members[0]) &&
        hook(sdk::fn::WideFlag_ReadDate,readScript<1>,members[1]) &&
        hook(sdk::fn::WideFlag_ReadDays,readScript<2>,members[2]) &&
        hook(sdk::fn::WideFlag_ReadRelation,readScript<3>,members[3]) &&
        hook(sdk::fn::WideFlag_ReadRelationCond,readScript<4>,members[4]) &&
        hook(sdk::fn::WideFlag_SSet,execute<0>,effects[0]) && hook(sdk::fn::WideFlag_SClear,execute<1>,effects[1]) &&
        hook(sdk::fn::WideFlag_RSet,execute<2>,effects[2]) && hook(sdk::fn::WideFlag_RClear,execute<3>,effects[3]) &&
        hook(sdk::fn::WideFlag_RTimed,execute<4>,effects[4]) && hook(sdk::fn::WideFlag_STimed,execute<5>,effects[5]) &&
        hook(sdk::fn::WideFlag_SDate,execute<6>,effects[6]) && hook(sdk::fn::WideFlag_Rel,relTest<0>,tests[0]) &&
        hook(sdk::fn::WideFlag_RelBack,relTest<1>,tests[1]) && hook(sdk::fn::WideFlag_Days,daysTest,measure);
}
inline void disable(const char* why){
    state::Note(state::Id::WideFlags,state::Level::Locked,why);
    Log("wide_flags: not enabled (%s); no wide flags issued",why);
}
inline void start(){
    if(!staged)return;
    for(auto& w:blocks)if(std::memcmp(w.pc,w.before.data(),w.n))return disable("changed_before_InitGame");
    size_t acquired=0;
    for(auto& w:blocks){
        if(!VirtualProtect(w.pc,w.n,PAGE_EXECUTE_READWRITE,&w.prot))break;
        ++acquired;
    }
    bool done=acquired==blocks.size();
    if(done){
        for(auto& w:blocks)std::memcpy(w.pc,w.after.data(),w.n);
        done=FlushInstructionCache(GetCurrentProcess(),nullptr,0)!=0;
        if(!done){
            for(auto& w:blocks)std::memcpy(w.pc,w.before.data(),w.n);
            FlushInstructionCache(GetCurrentProcess(),nullptr,0);
        }
    }
    while(acquired){
        auto& w=blocks[--acquired];
        DWORD tmp;
        if(!VirtualProtect(w.pc,w.n,w.prot,&tmp))Log("wide_flags: protection restore failed");
    }
    if(!done)return disable("publication");
    initThread=GetCurrentThreadId();
    verifyFlags=reference!=nullptr;
    live.store(true,std::memory_order_release);
    state::Clear(state::Id::WideFlags);
    Log("wide_flags: active=%d at InitGame; threshold=%u",request,unsigned(spill));
}
inline void report(){
    if(!live)return;
    Log("wide_flags: mode=%d tag=%u private=%zu rows=%zu assigned=%llu dynamic=%llu set=%llu clear=%llu read=%llu write=%llu copy=%llu text=%llu check=%llu diff=%llu errors=%llu failed=%llu dlc=%llu delayed=%llu unbound=%llu dynamic_miss=%llu dynamic_empty=%llu",
        request,unsigned(pool->tag()),pool->names(),pool->records(),stats.assigned.load(),stats.expanded.load(),
        stats.sets.load(),stats.erases.load(),stats.loaded.load(),stats.saved.load(),stats.copied.load(),
        stats.text.load(),pool->checks.load(),pool->diff.load(),pool->failures.load(),stats.failed.load(),
        stats.dlc.load(),stats.delayed.load(),stats.unbound.load(),stats.dynamicMiss.load(),stats.dynamicEmpty.load());
}
} // namespace wf
