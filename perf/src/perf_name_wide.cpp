#include "perf_name_wide.hpp"
#include "perf_hooks.hpp"
#include "perf_tweaks.hpp"
#include "name_registry.hpp"
#include "name_id_map_shadow.hpp"
#include "name_id_classes.hpp"
#include "name_width.hpp"
#include "perf_state.hpp"
#include "name_narrow.hpp"
#include "wide_flag_rows.hpp"
#include "wide_flag_profile.hpp"
#include "name_value.hpp"
#include <windows.h>
#include <intrin.h>
#include <array>
#include <algorithm>

extern "C" {
extern volatile LONG NameGuardArmed;
volatile LONG WideActive;
const void *WideLegacy, *WideError;
const void*** WidePages;
void WideAC(); void WideAD(); void WideAB(); void WideCD(); void WideSC();
}

namespace perf::name_ids::wide {
namespace {
uintptr_t image;
int mode;
Registry* reg;
IO io{};
Narrow narrow;
std::atomic<bool> ready{}, entered{};
bool prepared{};
struct Counts {
    std::atomic<uint64_t> reads{}, assignments{}, checks{}, failed{}, diffs{}, grows{}, copies{}, mixed{}, dyn{}, old{}, invalidSet{}, written{}, mismatch{}, shadowFail{};
} totals;
void error(const char* text) {
    if(totals.failed.fetch_add(1)==0) Log("variable_names: first runtime error: %s",text);
}
const void* legacy(Id id) noexcept {
    if(id>=invalid || id>=load<uint32_t>(WideLegacy,sdk::rt::CPdxArray_count))return nullptr;
    const auto* p=load<const Byte*>(WideLegacy,sdk::rt::CPdxArray_data);
    return p?p+id*sdk::rt::CString_size:nullptr;
}
Id normalize(Id id,bool add) {
    if(id<invalid && !reg->alias[id].load(std::memory_order_relaxed)) ++totals.old;
    return reg->normalize(id,add,[](Id i){return IO::text(legacy(i));});
}
Id intern(std::string_view s) noexcept {return reg->lookup(s,true);}
const void* spelling(Id id) noexcept {return reg->spelling(id);}
std::string_view resolve(Id id) noexcept {return reg->text(id);}

using CreateFn=uint16_t* (*)(uint16_t*,const void*);
using DynCreate=uint16_t* (*)(uint16_t*,void*,const void*,const void*,const void*);
using InitFn=void(*)(void*);
using SetFn=void(*)(void*,Id,Value);
using CopyFn=void(*)(void*,const void*);
using WriteFn=void(*)(const void*,void*);
using PrintFn=void(*)(const void*,void*,bool);
using FilterFn=void(*)(const void*,void*);
CreateFn nativeCreate{}, nativeLookup{};
DynCreate nativeDynamic{};
InitFn nativeInit{};
SetFn nativeSet{};
CopyFn nativeCopy{};
WriteFn nativeWrite{};
PrintFn nativePrint{};
FilterFn nativeFilter{};
classes::AssignFn effects{}, triggers{};
classes::ValidateFn checkEffects{},checkTriggers{};

#include "wide_flag_runtime.hpp"

bool effect(void* p,const void* t,uint64_t scope){
    if(wf::assignCommon(p,t,true))return true;
    return !Active()?effects(p,t,scope):classes::Assign(classes::Kind::Effect,effects,p,t,scope,intern);
}
bool trigger(void* p,const void* t,uint64_t scope){
    if(wf::assignCommon(p,t,false))return true;
    return !Active()?triggers(p,t,scope):classes::Assign(classes::Kind::Trigger,triggers,p,t,scope,intern);
}
bool effectCheck(const void* p){
    return !Active()?checkEffects(p):classes::PostValidate(classes::Kind::Effect,checkEffects,p);
}
bool triggerCheck(const void* p){
    return !Active()?checkTriggers(p):classes::PostValidate(classes::Kind::Trigger,checkTriggers,p);
}

// One marker around one dynamic resolution. Its only use is at the
// *last* lookup of the engine's own resolved string. Inner resolutions
// mask the marker, even if they look up a non-variable event target.
struct Resolution {
    bool variable;
    wf::Frame* flag{};
    Id id=invalid;
    Resolution* parent;
    static thread_local Resolution* top;
    Resolution(uintptr_t pc,bool create):variable(false),parent(top) {
        for(const auto& d:name_width::dynamic)
            if(d.ret==pc && d.create==create){variable=true;break;}
        top=this;
    }
    ~Resolution(){top=parent;}
    uint16_t* finish(uint16_t* out){
        if(variable){
            if(id==invalid && *out!=UINT16_MAX)id=*out;
            store(out,0,id);
            ++totals.dyn;
        }
        return out;
    }
};
thread_local Resolution* Resolution::top;
struct Dual {
    const name_width::Mixed* site{};
    Id id{};
};
thread_local Dual pending;
uint16_t* create(uint16_t* out,const void* text) {
    if(!Active())return nativeCreate(out,text);
    const auto pc=uintptr_t(_ReturnAddress())-image;
    auto* d=Resolution::top;
    if(pc==name_width::dyn_create_return && d && d->variable) {
        d->id=intern(IO::text(text));
        if(d->id==invalid)return nativeCreate(out,text);
        *out=UINT16_MAX;
        return out;
    }
    if(pc==name_width::dyn_create_return && d && d->flag && wf::bind(d->flag,out,IO::text(text),true))return out;
    if(pc==name_width::read_return) {
        Id key=intern(IO::text(text));
        if(key==invalid) {nativeCreate(out,text);key=*out;}
        store(out,0,key);
        return out;
    }
    return nativeCreate(out,text);
}
uint16_t* lookup(uint16_t* out,const void* view) {
    if(!Active())return nativeLookup(out,view);
    const auto pc=uintptr_t(_ReturnAddress())-image;
    const auto key=[view] {
        const auto p=load<const char*>(view,0);
        const auto n=load<uint32_t>(view,sdk::rt::NameWidth_viewLen);
        return p && n?std::string_view(p,n):std::string_view{};
    };
    auto* d=Resolution::top;
    if(pc==name_width::dyn_get_return && d && d->variable){
        d->id=reg->lookup(key(),false);
        *out=UINT16_MAX;
        return out;
    }
    if(pc==name_width::dyn_get_return && d && d->flag && wf::bind(d->flag,out,key(),false))return out;
    for(const auto x:name_width::lookup)if(x==pc){
        store(out,0,reg->lookup(key(),false));
        return out;
    }
    for(const auto& m:name_width::mixed)if(m.lookup==pc){
        const auto id=reg->lookup(key(),false);
        auto r=nativeLookup(out,view); // DX must still be the engine flag ID
        if(wf::live)wf::textKey=flagsIssued.load()?wf::route(key(),false):0;
        if(wf::live && *out==wf::pool->tag())*out=UINT16_MAX;
        pending={&m,id};
        ++totals.mixed;
        return r;
    }
    // All direct non-variable lookups, including the inner dynamic
    // resolver. The reserved blank must not escape as a public ID.
    auto* result=nativeLookup(out,view);
    if(wf::live && *out==wf::pool->tag())*out=UINT16_MAX;
    return result;
}
uint16_t* makeDynamic(uint16_t* out,void* scope,const void* target,const void* text,const void* where) {
    if(!Active())return nativeDynamic(out,scope,target,text,where);
    const auto ret=uintptr_t(_ReturnAddress())-image;
    Resolution d(ret,true);
    if(wf::live)d.flag=wf::capture(ret,text);
    nativeDynamic(out,scope,target,text,where);
    return d.finish(out);
}

void compare(Shadow::Result r,const char* op){
    ++totals.checks;
    if(r!=Shadow::Result::match && ++totals.diffs<=8)
        Log("variable_names: mismatch %s kind=%d",op,int(r));
}
} // anonymous
} // namespace
#include "name_verify.hpp"
namespace perf::name_ids::wide {
namespace {
bool readValue(Table map,Id key,Value& v){
    const auto id=normalize(key,false);
    const auto hit=map.find(id,v);
    ++totals.reads;
    if(mode==2){
        const auto name=key<invalid?IO::text(legacy(key)):resolve(key);
        oracle->check(map,name,hit,v);
    }
    return hit;
}
bool setValue(Table map,Id key,Value v) {
    const auto id=normalize(key,true);
    if(!valid(id)){++totals.invalidSet;return false;}
    const auto before=Oracle::snapshot(map);
    if(!map.set(id,v)){error("map write");return false;}
    ++totals.assignments;
    if(map.data()!=before.p)++totals.grows;
    if(oracle)oracle->change(before,map,[&](Shadow& s){return s.set(key<invalid?IO::text(legacy(key)):resolve(key),v);});
    return true;
}
void set(void* vars,Id key,Value v) {
    if(!Active())return nativeSet(vars,key,v);
    if(oracle && key<invalid)narrow.check(Operation::Set,uintptr_t(_ReturnAddress())-image,key);
    setValue(io.table(vars),key,v);
}
void copy(void* dst,const void* src) {
    if(!Active())return nativeCopy(dst,src);
    Table a{dst,io.mem},b{const_cast<void*>(src),io.mem};
    if(oracle){
        const auto pc=uintptr_t(_ReturnAddress())-image;
        b.inspectKeys([pc](Id key){if(key<invalid)narrow.check(Operation::Copy,pc,key);});
    }
    if(!a.copy_from(b)){error("copy");return;}
    ++totals.copies;
    if(oracle)oracle->copied(b,a);
}
void write(const void* vars,void* writer){
    if(!Active())return nativeWrite(vars,writer);
    if(!io.write(vars,writer,spelling))error("write archive");
    else ++totals.written;
}
void print(const void* vars,void* out,bool indent){
    if(!Active())return nativePrint(vars,out,indent);
    if(!io.print(vars,out,indent,resolve))error("print");
}
void filter(const void* eff,void* vars) {
    if(!Active())return nativeFilter(eff,vars);
    const auto table=io.table(vars);
    const auto before=Oracle::snapshot(table);
    if(!io.erase_matching(eff,vars,resolve))return error("erase matching");
    if(oracle && vars){
        auto* field=static_cast<const Byte*>(eff)+sdk::rt::VMap_matchText;
        const auto cap=load<size_t>(field,sdk::rt::NameId_capacity-sdk::rt::CString_text);
        auto* needle=cap<sdk::rt::NameId_small?reinterpret_cast<const char*>(field):load<const char*>(field,0);
        oracle->change(before,table,[&](Shadow& s){return s.erase_matching(needle);});
    }
}
void* inserted(void* pair) {
    store(pair,0,uintptr_t{});
    store(pair,sdk::rt::NameId_inserted,uint8_t(1));
    return pair;
}
} // anonymous

bool Retained() noexcept {return prepared;}
std::atomic<bool> flagsIssued{};
bool verifyFlags{};
void CheckStatic(const void* owner,uint16_t key,bool hit){
    if(wf::reference)wf::reference->check(wf::columns(owner),key,perf::wide_flags::Result{hit?0:-1},true);
}
void RequestFlags(int value) noexcept {
    if(!value)return;
    if(!Requested() || (value!=1 && value!=2)){
        state::Note(state::Id::WideFlags,state::Level::Locked,"needs_variable_names_or_mode");
        return;
    }
    wf::request=value;
    state::Note(state::Id::WideFlags,state::Level::Partial,"missed_InitGame");
}
bool CheckWideStatic(const void* p,const void* owner,uint16_t id){
    if(id!=UINT16_MAX)return wf::find(wf::columns(owner),id).index>=0;
    if(auto k=wf::stamp(p,wf::condition)){
        wf::catchUp();
        if(!wf::reference && !wf::pool->possible(k))return false;
        const auto c=wf::columns(owner);
        const auto result=wf::pool->find(c,k,false);
        if(wf::reference)wf::reference->check(c,k,result);
        return result.index>=0;
    }
    wf::Frame frame(p,wf::condition,sdk::site::WideFlag_HasResolve);
    wf::lost(frame,owner,"has");
    return false;
}
bool CheckFlag(FlagTest engine,const void* p,void* scope){
    wf::Frame f(p,wf::condition,sdk::site::WideFlag_HasResolve);
    return engine(p,scope);
}
bool Active() noexcept {return WideActive!=0;}
bool Requested() noexcept {return mode!=0;}
void Request(int value) noexcept {mode=value==1||value==2?value:0;}
uint16_t* DynamicGet(DynamicFn original,uintptr_t pc,uint16_t* out,void* scope,const void* target,const void* text,const void* where,bool log) {
    Resolution d(pc-image,false);
    if(wf::live)d.flag=wf::capture(pc-image,text);
    original(out,scope,target,text,where,log);
    return d.finish(out);
}
void Read(void* vars,void* reader){
    if(!io.read_member(reader,[&](std::string_view name,Value v) {
        return setValue(io.table(vars),intern(name),v);
    }))error("read variable");
}
extern "C" bool WideHas(void* vars,Id key,uintptr_t ret) {
    auto site=pending.site;
    const bool dual=site && site->has==ret-image;
    if(oracle && key<invalid)narrow.check(Operation::Has,ret-image,key,dual);
    if(dual)key=pending.id;
    Value v=0;
    bool found=readValue(io.table(vars),key,v);
    if(dual && !found)pending={};
    if(dual && found && wf::live)wf::textKey=0;
    return found;
}
extern "C" Value* WideGet(void* vars,Value* out,Id key){
    const bool dual=pending.site && pending.site->get==uintptr_t(_ReturnAddress())-image;
    if(oracle && key<invalid)narrow.check(Operation::Get,uintptr_t(_ReturnAddress())-image,key,dual);
    if(dual){
        key=pending.id;
        pending={};
    }
    readValue(io.table(vars),key,*out);
    return out;
}
extern "C" void WideClear(void* vars,Id key) {
    if(oracle && key<invalid)narrow.check(Operation::Clear,uintptr_t(_ReturnAddress())-image,key);
    auto id=normalize(key,false);
    if(!valid(id))return;
    auto t=io.table(vars);
    auto before=Oracle::snapshot(t);
    if(!t.clear(id))return error("clear");
    if(oracle)oracle->change(before,t,[&](Shadow& s){return s.clear(resolve(id));});
}
extern "C" void* WideInsert(void* map,void* result,uint32_t,const void* key,const Value* value) {
    // The copy effect uses a wide key. The special local_spent_ call
    // still supplies a 16-bit engine key; never read its adjacent bytes.
    auto id=uintptr_t(_ReturnAddress())-image==name_width::copy_return?load<Id>(key,0):load<uint16_t>(key,0);
    if(oracle && id<invalid)narrow.check(Operation::Insert,uintptr_t(_ReturnAddress())-image,id);
    setValue({map,io.mem},id,*value);
    return inserted(result);
}
extern "C" void* WidePair(void* map,void* result,uint32_t,const void* pair) {
    auto id=load<Id>(pair,0);
    if(oracle && id<invalid)narrow.check(Operation::Copy,uintptr_t(_ReturnAddress())-image,id);
    setValue({map,io.mem},id,load<Value>(pair,sdk::rt::VMap_value-sdk::rt::VMap_key));
    return inserted(result);
}
} // namespace perf::name_ids::wide

#include "name_width_install.hpp"
