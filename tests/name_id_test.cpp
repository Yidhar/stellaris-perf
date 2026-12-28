// Link the same gates and use stand-ins only. Never load a game DLL.
#include "../perf/src/perf_name_ids.cpp"
#include <array>
#include "name_registry.hpp"
#include "name_narrow.hpp"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace perf::name_ids;
int checks;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#x); std::exit(1); } } while (0)
std::vector<std::string> logs;
struct Pair { void* bucket; unsigned char inserted; };
static_assert(offsetof(Pair, inserted) == sdk::rt::NameId_inserted);
struct Map { bool occupied{}; uint16_t id{}; int64_t value{}; };
struct Target { unsigned char record[sdk::rt::NameId_target]; uint16_t key; };
static_assert(sizeof(Target) == sdk::rt::NameId_stride);
using Vec = std::vector<Target>;
int called;
Pair* Put(Map* map, Pair* out, uint32_t hash, const uint16_t* key, const int64_t* value) {
    ++called;
    CHECK(hash == 1234);
    out->bucket = map;
    out->inserted = !map->occupied;
    if (out->inserted) *map = {true,*key,*value};
    return out;
}
Pair* Copy(Map* map, Pair* out, uint32_t hash, const uint16_t* source) {
    return Put(map, out, hash, source, &map->value);
}
void Save(Vec* array, uint16_t id, const Target* data) {
    ++called;
    if (!array->empty() && array->back().key == id) array->back() = *data;
    else array->push_back(*data);
}
Target* Insert(Vec* array, int at, const Target* data) {
    ++called;
    array->insert(array->begin()+at, *data);
    return &array->at(at);
}
void CopyTargets(void* dst, int index, const unsigned char* data, int n) {
    ++called;
    auto* a = static_cast<Vec*>(dst);
    auto* src = reinterpret_cast<const Target*>(data);
    a->insert(a->begin()+index, src, src+n);
}

int reads;
void ReadSpy(void*, void*, int token) { CHECK(token==3);++reads; }
bool HasSpy(const Map*,uint16_t k){return k==1;}
void ClearSpy(Map*,uint16_t){++called;}
int64_t* GetSpy(Map*,int64_t* out,uint16_t k){*out=k;return out;}
Target* TargetSpy(Map*,uint16_t){static Target ok{{},2};return &ok;}
void readsAndClears(){
    Map m;
    NameVarHasOriginal=(void*)HasSpy;
    NameVarGetOriginal=(void*)GetSpy;
    NameVarClearOriginal=NameTargetClearOriginal=(void*)ClearSpy;
    auto get=reinterpret_cast<decltype(&GetSpy)>(NameVarGetGate);
    auto has=reinterpret_cast<decltype(&HasSpy)>(NameVarHasGate);
    CHECK(has(&m,1) && !has(&m,UINT16_MAX));
    int64_t out=99;
    CHECK(get(&m,&out,UINT16_MAX)==&out && out==0);
    CHECK(get(&m,&out,7)==&out && out==7);
    for(auto* g:{&NameTargetClearGate,&NameVarClearGate}){
        auto clear=reinterpret_cast<decltype(&ClearSpy)>(g);
        int n=called;
        clear(&m,UINT16_MAX);CHECK(called==n);
        clear(&m,0);CHECK(called==n+1);
    }
    Target nil{{},UINT16_MAX};
    void* nullRef=&nil;
    NameNullTarget=&nullRef;
    NameTargetGetOriginal=NameScopeGetOriginal=NameScopeTipGetOriginal=(void*)TargetSpy;
    for(auto* g:{&NameTargetGetGate,&NameScopeGetGate,&NameScopeTipGetGate}){
        auto find=reinterpret_cast<decltype(&TargetSpy)>(g);
        CHECK(find(&m,UINT16_MAX)==&nil && find(&m,2)->key==2);
    }
    readOriginal=(void*)ReadSpy;
    unsigned char rdr[sdk::rt::NameId_readKey+sizeof(void*)]{};
    auto feed=[&](const char* text){
        std::memcpy(rdr+sdk::rt::NameId_readKey,&text,sizeof text);
        Read(&m,rdr,3);
    };
    auto n=logs.size();
    feed("ERROR_FLAG_INDEX_EXTRA");feed("");CHECK(logs.size()==n);
    feed("ERROR_FLAG_INDEX");feed("ERROR_FLAG_INDEX");
    CHECK(logs.size()==n+1 && reads==4 && logs.back().find("literal")!=std::string::npos);
}
void gates() {
    NameVariableOriginal = (void*)Put;
    NameCopyOriginal = (void*)Copy;
    NameGlobalOriginal = NameLocalOriginal = NameTooltipOriginal = (void*)Save;
    NameInsertOriginal = (void*)Insert;
    rangeOriginal = (void*)CopyTargets;
    Map map;
    auto update = [&](uint16_t id, int64_t value) {
        Pair out{};
        const auto gate = reinterpret_cast<decltype(&Put)>(&NameVariableGate);
        CHECK(gate(&map, &out, 1234, &id, &value) == &out);
        if (!out.inserted) static_cast<Map*>(out.bucket)->value = value;
    };
    Request(false); Install(0); Commit(true);
    CHECK(!NameGuardArmed && !queued);
    update(UINT16_MAX, 99); // an unarmed gate passes through, even a bad name
    CHECK(map.value==99 && called==1);
    map={}; called=0;
    queued=true; Commit(false);
    CHECK(!NameGuardArmed);
    Commit(true);
    update(0, 12); update(0, -7);
    CHECK(called==2 && map.id==0 && map.value==-7);
    update(UINT16_MAX, 3); update(UINT16_MAX, 4);
    CHECK(called==2 && map.value==-7 && NameVarDrops==2);
    map={};
    update(UINT16_MAX, 5);
    CHECK(!map.occupied);
    update(UINT16_MAX-1, 8);
    CHECK(map.id==UINT16_MAX-1 && map.value==8);
    Pair out{&map,0};
    uint16_t bad=UINT16_MAX,good=12;
    const auto clone=reinterpret_cast<decltype(&Copy)>(&NameCopyGate);
    clone(&map,&out,1234,&bad);
    CHECK(!out.bucket && out.inserted && called==3);
    clone(&map,&out,1234,&good);
    CHECK(out.bucket==&map && called==4);

    Target old{{4},UINT16_MAX}, other{{5},UINT16_MAX}, real{{2},12};
    for(auto* entry : {&NameGlobalGate,&NameLocalGate,&NameTooltipGate}) {
        Vec events{old};
        const auto gate=reinterpret_cast<decltype(&Save)>(entry);
        gate(&events,other.key,&other);
        CHECK(events.size()==1 && events[0].record[0]==4);
        gate(&events,real.key,&real);
        CHECK(events.size()==2 && events[1].key==12);
        Target replacement{{3},12};
        gate(&events,12,&replacement);
        CHECK(events.size()==2 && events[1].record[0]==3);
    }
    CHECK(NameSaveDrops==3);
    Vec v;
    const auto insert=reinterpret_cast<decltype(&Insert)>(&NameInsertGate);
    CHECK(!insert(&v,0,&other) && v.empty());
    auto* saved=insert(&v,0,&real);
    CHECK(saved==v.data() && v.size()==1 && saved->key==12);
    CHECK(NameInsertDrops==1);
    // Compare all well-ordered subsequences, including the empty one.
    for(unsigned mask=0; mask<256; ++mask) {
        Target src[8]{};
        Vec want, got;
        for(int i=0;i<8;++i) {
            src[i].key = mask&(1u<<i) ? UINT16_MAX : uint16_t(i);
            if(src[i].key!=UINT16_MAX) want.push_back(src[i]);
        }
        Range(&got,0,reinterpret_cast<const unsigned char*>(src),8);
        CHECK(got.size()==want.size());
        for(size_t i=0;i<want.size();++i) CHECK(got[i].key==want[i].key);
    }
    CHECK(rangeDrops==1024);
    Report();
    const auto n=logs.size();Report();CHECK(logs.size()==n);
}
void diagnostic() {
    Watermarks levels;
    std::vector<int> seen;
    for(auto used:{0u,52427u,52428u,52429u,62258u,62259u,65534u,65535u,65535u,65536u,4u})
        levels.observe(used,[&](unsigned i){seen.push_back(i);});
    CHECK((seen==std::vector<int>{80,95,100}));
    Families f;
    f.add("kept"); f.add("b99");f.add("a012");f.add("b1");f.add("a2");f.add("c12_1");
    CHECK(f.top()=="a#:2, b#:2, c12_#:1");
    // An in-process fixture with the actual generated layouts. A single
    // observation can cross several levels but the summary must wait.
    std::vector<unsigned char> image((std::max)(sdk::glob::NameId_Used,sdk::glob::NameId_Strings)+128);
    base=reinterpret_cast<uintptr_t>(image.data());
    std::vector<unsigned char> slots(limit*sdk::rt::CString_size);
    auto store=[](uintptr_t at,auto value){std::memcpy(reinterpret_cast<void*>(at),&value,sizeof value);};
    auto hdr=base+sdk::glob::NameId_Strings;
    store(base+sdk::glob::NameId_Used,limit);
    store(hdr+sdk::rt::CPdxArray_count,limit-1);
    store(hdr+sdk::rt::CPdxArray_data,slots.data());
    auto name=[&](size_t idx,const char* s){
        const size_t n=std::strlen(s);
        auto at=reinterpret_cast<uintptr_t>(slots.data())+idx*sdk::rt::CString_size;
        store(at+sdk::rt::NameId_length,n);store(at+sdk::rt::NameId_capacity,n);
        if(n>=sdk::rt::NameId_small)store(at+sdk::rt::CString_text,s);
        else std::memcpy((void*)(at+sdk::rt::CString_text),s,n);
    };
    name(0,"x1");name(1,"test_long_family_100");name(2,"test_long_family_101");
    logs.clear(); Service();
    CHECK(logs.size()==3 && logs[0].find("80%")!=std::string::npos && logs[1].find("95%")!=std::string::npos &&
          logs[2].find("100%")!=std::string::npos);
    store(hdr+sdk::rt::CPdxArray_count,limit);
    Service();CHECK(logs.size()==3);Service();Service();
    CHECK(logs.size()==4 && logs.back().find("test_long_family_#:2, x#:1")!=std::string::npos);
}
}
void perf::Log(const char* fmt,...) {
    char buf[2048];va_list v;va_start(v,fmt);
    std::vsnprintf(buf,sizeof buf,fmt,v);va_end(v);
    logs.emplace_back(buf);
}
// A real spelling in an old save, not the invalid ID. Exercise the same
// registry + map + serializer templates without consulting a 16-bit table.
// Deliberately give it a *valid* private ID whose low word is all ones.
static void oldSaveLiteral(perf::name_ids::wide::Registry& names) {
    using namespace perf::name_ids::wide;
    namespace rt = sdk::rt;
    constexpr char key[]="ERROR_FLAG_INDEX";
    constexpr char token[]="2500";
    alignas(8) std::array<Byte,2*rt::VMap_stride> empty{};
    empty[rt::VMap_stride+rt::VMap_dist]=0xff;
    alignas(8) std::array<Byte,rt::VMap_map+rt::VMap_load+sizeof(float)> obj{};
    auto* map=map_of(obj.data());
    store(map,rt::VMap_data,empty.data());
    store(map,rt::VMap_load,0.9f);
    IO fixture{};
    fixture.mem={std::malloc,std::free,empty.data()};
    fixture.parse=[](Value* out,const char* text) -> Value* {
        CHECK(std::strcmp(text,"2500")==0);
        *out=250000000;
        return out;
    };
    fixture.writeFixed=[](void* writer,const void* name,Value v) {
        CHECK(IO::text(name)=="ERROR_FLAG_INDEX" && v==250000000);
        ++*static_cast<int*>(writer);
    };
    std::array<Byte,rt::VMap_readerToken+sizeof(void*)> reader{};
    store(reader.data(),rt::VMap_readerName,static_cast<const char*>(key));
    store(reader.data(),rt::VMap_readerToken,static_cast<const char*>(token));
    CHECK(names.lookup(key,false)==invalid);
    CHECK(fixture.read(obj.data(),reader.data(),[&](std::string_view s){return names.lookup(s,true);}));
    const Id id=names.lookup(key,false);
    CHECK(id==0x1ffff && id!=invalid);
    const auto table=fixture.table(obj.data());
    Value value{};
    CHECK(!table.find(invalid,value) && table.find(id,value) && value==250000000);
    int writes=0;
    CHECK(fixture.write(obj.data(),&writes,[&](Id i){return names.spelling(i);}));
    CHECK(writes==1 && table.size()==1);
    fixture.mem.release(table.data());
}
static void privateNames(){
    using namespace perf::name_ids::wide;
    auto r=std::make_unique<Registry>();
    auto decode=[](uint16_t i){return i==7 ? std::string_view("first") : std::string_view{};};
    CHECK(r->normalize(7,false,decode)==invalid && r->normalize(7,true,decode)==65536);
    CHECK(r->lookup("first",false)==65536 && r->normalize(7,false,decode)==65536);
    CHECK(r->lookup("   ",true)==invalid && r->normalize(65535,true,decode)==invalid);
    auto first=r->spelling(65536);
    for(unsigned i=1;i<=70000;++i) {
        if(i==UINT16_MAX){oldSaveLiteral(*r);continue;}
        const auto s="long_variable_spelling_0"+std::to_string(i);
        const Id n=r->lookup(s,true);
        CHECK(n==i+65536 && r->text(n)==s && r->normalize(n,false,decode)==n);
    }
    CHECK(first==r->spelling(65536) && IO::text(first)=="first");
}
static void narrowChecks(){
    using namespace perf::name_ids::wide;
    Narrow audit;
    const auto& m=name_width::mixed[0];
    audit.check(Operation::Set,sdk::site::NameNarrow_Set00,5);
    audit.check(Operation::Has,m.has,7,true);
    audit.check(Operation::Get,m.get,12,true);
    audit.check(Operation::Insert,sdk::site::NameNarrow_Local,0);
    audit.check(Operation::Insert,name_width::copy_return,UINT16_MAX);
    audit.check(Operation::Copy,name_width::copy_return,0x10005);
    CHECK(audit.total==4 && !audit.unknown);
    const auto n=logs.size();
    for(int i=0;i<2;++i)
        audit.check(Operation::Insert,name_width::copy_return,uint16_t(0x10005u));
    CHECK(audit.unknown==2 && logs.size()==n+1);
    audit.check(Operation::Has,m.has,0,false); // lost its mixed lookup
    audit.check(Operation::Get,m.has,0,true);   // wrong consumer
    audit.check(Operation::Clear,m.get,1);
    audit.check(Operation::Copy,name_width::copy_return,5);
    CHECK(audit.unknown==6 && logs.size()==n+5);
}
int main(){
    narrowChecks();
    gates(); readsAndClears(); diagnostic(); privateNames();
    std::printf("name_id_test: %d checks passed\n",checks);
}
