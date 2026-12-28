#include "wide_flag_rows.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

using namespace perf::wide_flags;
#define CHECK(x) do{ if(!(x)) { std::fprintf(stderr,"failed at %d: %s\n",__LINE__,#x);std::abort(); } }while(false)
struct Mock {
    std::vector<Word> ids;
    std::vector<int32_t> dates,days;
    Columns view() {return {ids.data(), dates.data(), days.data(),int32_t(ids.size())};}
    void remove(int i) {
        for(auto* a:{&dates,&days}){a->at(i)=a->back();a->pop_back();}
        ids.at(i)=ids.back();ids.pop_back();
    }
    void update() {
        for(int i=int(days.size())-1;i>=0;--i)if(days[i]>=0 && --days[i]==0)remove(i);
    }
};
void adapters();
int main() {
    adapters();
    Pool p;
    CHECK(!p.bind(missing) && p.bind(spill) && !p.bind(spill+1));
    CHECK(!p.lookup("",true) && !p.lookup("   ",true) && !p.lookup(reserved,true));
    const auto k=p.lookup("first",true), a=p.lookup("two",true);
    CHECK(k==first && a>k);
    Mock x{{0,1,missing-1},{10,20,30},{-1,-1,-1}};
    auto add=[&](Key key,int date,int days){
        x.ids.push_back(p.tag());x.dates.push_back(p.encode(key,date));x.days.push_back(days);
    };
    add(k,-34,2);add(a,0,-1);add(p.lookup("dynamic_1234",true),INT32_MAX,1);
    CHECK(p.find(x.view(),k,true).date==-34 && p.find(x.view(),a,true).days==-1);
    CHECK(p.encode(k,-34)==Key(x.dates[3]));
    auto y=x;
    x.update();CHECK(p.find(x.view(),k,true).days==1);
    x.update();CHECK(p.find(x.view(),k,true).index==-1 && p.find(x.view(),a,true).index==3);
    CHECK(p.find(y.view(),k,true).days==2);
    x=Mock{};
    CHECK(p.find(x.view(),a,true).index==-1);
    std::thread jobs[4];
    for(auto& t:jobs)t=std::thread([&]{
        for(int i=0;i<75000;++i){
            auto s="flag_"+std::to_string(i);
            auto id=p.lookup(s,true);
            CHECK(id>=first && p.text(id)==s && p.lookup(s,false)==id);
            CHECK(p.read(p.encode(id,i)).name==id);
        }
    });
    for(auto& t:jobs)t.join();
    CHECK(p.names()==75003 && p.records()==75003);
    CHECK(p.find(y.view(),k,true).date==-34 && p.find(y.view(),k+65536,true).index<0);
    CHECK(p.hints(k)&first);
    p.associate(a,spill+1);
    Mock late{{Word(spill+1)},{77},{12}};
    CHECK(p.find(late.view(),a,true).days==12);
    CHECK(p.find(late.view(),k,true).index<0);
    Mock packed;
    for(int i=0;i<39;++i){
        packed.ids.push_back(i%4?spill:Word(i));
        packed.dates.push_back(i%4?p.encode(k,i):42);
        packed.days.push_back(-1);
    }
    for(int n=1;n<=39;++n){
        for(int at=0;at<n;++at){
            auto before=packed.dates[at];auto old=packed.ids[at];
            packed.ids[at]=spill;packed.dates[at]=p.encode(k+3,at);
            auto c=packed.view();c.size=n;
            CHECK(p.find(c,k+3,true).index==at && p.find(c,k+3,false).index==at);
            CHECK(p.find(c,k+4,true).index<0);
            packed.ids[at]=old;packed.dates[at]=before;
        }
    }
    CHECK(!p.failures && !p.diff);
    std::printf("wide_flag_test: %zu names, %zu immutable rows, copy/expiry/reuse and concurrent readers OK\n",p.names(),p.records());
}

// Exercise the production adapter in a second namespace. No engine is
// loaded. Only dependent callbacks are provided by this translation unit.
#include <windows.h>
#include <array>
#include "name_registry.hpp"
#include "perf_state.hpp"
#include <cstring>

namespace perf::name_ids::flag_fixture {
using namespace wide;
using namespace map32;
std::atomic<bool> flagsIssued{};
uintptr_t image{};
const void* WideLegacy{};
const void* legacy(Key){return nullptr;}
void Log(const char*,...){}
Word* nativeCreate(Word* v,const void*){CHECK(false);return v;}
Word* nativeLookup(Word* v,const void*){*v=missing;return v;}
#include "wide_flag_runtime.hpp"

constexpr size_t capacity=512;
using namespace sdk;
constexpr size_t bytes=rt::WideFlag_DaysArray+rt::CPdxArray_count+sizeof(int);
struct Owner {
    alignas(16) Byte storage[rt::WideFlag_DlcFlags+bytes]{};
    Word keys[capacity]{};
    int dates[capacity]{},life[capacity]{};
    Byte* flags(){return storage+rt::WideFlag_DlcFlags;}
    Owner(){
        store(flags(),rt::CPdxIntegerFlags_ids,keys);
        store(flags(),rt::WideFlag_Dates,dates);
        store(flags(),rt::CPdxIntegerFlags_days,life);
    }
};
template<class T> void push(void* arr,const T* value){
    int n=load<int>(arr,rt::CPdxArray_count);
    CHECK(n>=0 && n<capacity);
    load<T*>(arr,rt::CPdxArray_data)[n]=*value;
    store(arr,rt::CPdxArray_count,n+1);
}
void pushLife(void* arr,int at,const int* value){
    CHECK(at==load<int>(arr,rt::CPdxArray_count));
    push(arr,value);
}
int pop(void* arr,int start,int limit){
    CHECK(start+1==limit && limit==load<int>(arr,rt::CPdxArray_count));
    store(arr,rt::CPdxArray_count,start);
    return 1;
}
void test(){
    Byte stub[rt::CPdxArray_count+sizeof(int)]{};
    WideLegacy=stub;store(stub,rt::CPdxArray_count,unsigned(spill+1));
    wf::arrays={push<Word>,push<int>,pushLife,pop};
    wf::pool=new perf::wide_flags::Pool;
    wf::reference=new wf::Reference;
    CHECK(wf::pool->bind(spill));
    wf::live=true;
    wf::request=2;
    using namespace wf;
    Owner a,d;
    Symbol u("dlc_first"),v("dlc_second");
    dlcFlag(a.storage,u.header);
    dlcFlag(a.storage,v.header);
    dlcFlag(a.storage,u.header);
    CHECK(lengths(a.flags(),2));
    const auto k=route(u.owned,false),l=route(v.owned,false);
    CHECK(k>=first && k!=l && find(columns(a.flags()),l).date==0);
    // Same WORD carrier, distinct logical keys must not compare equal.
    put(d.flags(),l,1,-1,0);put(d.flags(),route("third",true),1,-1,0);
    CHECK(!equalRows(a.flags(),d.flags()));
    Owner replica;
    copyRows(replica.flags(),a.flags());
    CHECK(equalRows(a.flags(),replica.flags()));
    put(replica.flags(),k,77,90,0);
    put(replica.flags(),k,81,20,1);
    auto value=find(columns(replica.flags()),k);
    CHECK(value.date==77 && value.days==90);
    CHECK(std::string_view(writeName(replica.flags(),value.index))==u.owned);
    CHECK(writeValue(replica.flags(),value.index)==((uint64_t(77)<<32)|90));
    CHECK(find(columns(a.flags()),k).days==-1);
    // All shared script layouts: preserve the terminator and never
    // truncate a full key into the live WORD, even across reassignment.
    for(auto shape:{action,condition,timed,daysLeft,relation,relCondition}){
        std::array<Byte,rt::WideFlag_TimedText+rt::CString_size> script{};
        auto p=script.data();
        store(p,shape.base+rt::NameId_capacity,size_t(rt::NameId_small-1));
        CHECK(assign(p,shape,"dlc_first"));
        CHECK(stamp(p,shape)==k && load<Word>(p,shape.key)==missing);
        CHECK(IO::text(p+shape.base).empty());
        {
            Frame outer(p,shape,site::WideFlag_HasResolve);
            CHECK(consume(missing)==k);
            Frame nested(p,shape,site::WideFlag_DaysResolve);
            CHECK(capture(site::WideFlag_HasResolve,p+shape.base)==nullptr);
            Word tmp;
            CHECK(bind(&nested,&tmp,"dlc_second",false));
            CHECK(consume(tmp)==l && consume(tmp,1)==missing);
        }
        CHECK(consume(missing)==missing);
        CHECK(assign(p,shape,"dlc_second") && stamp(p,shape)==l);
        CHECK(!assign(p,shape,"unresolved@owner") && !stamp(p,shape));
    }
    std::array<Byte,rt::NameClass_EffectBase+rt::CString_size> script{};
    store(script.data(),action.base+rt::NameId_capacity,size_t(rt::NameId_small-1));
    CHECK(assign(script.data(),action,"dlc_first"));
    {
        Frame f(script.data(),action,site::WideFlag_SClearResolve);
        erase(replica.flags(),missing);
    }
    CHECK(lengths(replica.flags(),1) && find(columns(replica.flags()),l).index==0);
    put(replica.flags(),k,8,2,0);
    CHECK(lengths(replica.flags(),2) && find(columns(replica.flags()),k).days==2);
    CHECK(!wf::pool->diff && !wf::pool->failures && !stats.failed);
    // Invalidating one reference spelling must trip verify.
    reference->spelling.at(k)="wrong";
    (void)find(columns(replica.flags()),k);
    CHECK(wf::pool->diff==1);
    // Simulate a length-only copy of an empty dynamic-base string.
    std::array<Byte,rt::NameClass_TriggerBase+rt::CString_size> lostBase{};
    store(lostBase.data(),condition.base+rt::NameId_capacity,size_t(rt::NameId_small-1));
    store(lostBase.data(),condition.key,missing);
    {
        Frame f(lostBase.data(),condition,site::WideFlag_HasResolve);
        CHECK(!hasValue(replica.flags(),missing) && stats.unbound==1);
        store(lostBase.data(),condition.base+rt::NameId_length,size_t(2));
        CHECK(!hasValue(replica.flags(),missing) && stats.dynamicEmpty==1);
        f.expanded=true;
        CHECK(!hasValue(replica.flags(),missing) && stats.dynamicMiss==1 && stats.unbound==1);
    }
    delete reference;delete wf::pool;
}
}
void adapters(){perf::name_ids::flag_fixture::test();}
