// Included in perf_name_wide.cpp after the shared-table trampolines.
// The two registries never share IDs. A normal engine name always wins
// at the point at which a new name is first classified.
namespace wf {
using namespace perf::wide_flags;
// A failed dynamic has_* is common. Keep the hot increment thread-local.
// Slots are assigned once per thread, never recycled while readers run.
struct MissCounts {
    struct alignas(64) Cell {std::atomic<uint64_t> value{};};
    static constexpr size_t limit=128;
    Cell cells[limit+1]{};
    static inline std::atomic<size_t> slots{};
    uint64_t load()const noexcept{
        uint64_t n=0;
        for(const auto& c:cells)n+=c.value.load(std::memory_order_relaxed);
        return n;
    }
    operator uint64_t() const noexcept{return load();}
    uint64_t increment() noexcept{
        static thread_local const auto slot=slots.fetch_add(1,std::memory_order_relaxed);
        if(slot>=limit)return cells[limit].value.fetch_add(1,std::memory_order_relaxed);
        auto& n=cells[slot].value;
        auto old=n.load(std::memory_order_relaxed);
        n.store(old+1,std::memory_order_relaxed);
        return old;
    }
    std::atomic<unsigned> logged{};
};
struct Stats {
    std::atomic<uint64_t> assigned{}, expanded{}, sets{}, erases{}, loaded{}, saved{},
        copied{}, text{}, dlc{}, delayed{}, failed{};
    MissCounts unbound{}, dynamicMiss{}, dynamicEmpty{};
};
inline Stats stats;
inline int request{};
inline bool staged{};
inline DWORD initThread{};
inline std::atomic<bool> live{};
inline perf::wide_flags::Pool* pool{};
inline std::mutex registration;
inline auto& any=flagsIssued;
inline bool eligible(){
    return live && load<uint32_t>(WideLegacy,sdk::rt::CPdxArray_count)>=spill;
}
inline void fault(const char* why){
    if(!stats.failed.fetch_add(1)){
        state::Note(state::Id::WideFlags,state::Level::Partial,why);
        Log("wide_flags: first failure: %s",why);
    }
}
// Verify stores spelling independently at interning and at each row
// issue. Not indexed by owner address: the real three columns are the
// authority for slot order, lifetime and the native countdown.
struct Reference {
    std::mutex lock;
    std::unordered_map<Key,std::string> spelling;
    struct Row{std::string name;int32_t date;};
    std::unordered_map<int32_t,Row> issued;
    void remember(Key k,std::string_view text){
        try{
            std::lock_guard hold(lock);
            if(!k||spelling.try_emplace(k,text).first->second!=text)++pool->diff;
        }catch(...){fault("verify_memory");}
    }
    void record(int32_t token,Key id,int32_t date) {
        try{
            std::lock_guard hold(lock);
            auto& s=spelling.at(id);
            auto& old=issued.try_emplace(token,Row{s,date}).first->second;
            if(old.date!=date||old.name!=s)++pool->diff;
        }catch(...){fault("verify_row");}
    }
    void check(Columns c,Key id,Result proposed,bool existenceOnly=false){
        if(id==missing)return;
        // Construct the expected answer by spelling (including the
        // date and remaining life), not by repeating the numeric scan.
        std::unique_lock hold(lock,std::defer_lock);
        if(id>missing || any.load(std::memory_order_acquire))hold.lock();
        try{
            auto name=id<missing ? IO::text(legacy(id)) : std::string_view(spelling.at(id));
            Result answer;
            const auto marker=pool->tag();
            for(int i=0;i<c.size;++i){
                if(c.ids[i]==missing)continue;
                int d=c.dates[i];
                if(c.ids[i]==marker){
                    if(!hold.owns_lock())hold.lock();
                    auto& x=issued.at(d);
                    if(x.name!=name)continue;
                    d=x.date;
                }else if(IO::text(legacy(c.ids[i]))!=name)continue;
                answer={i,d,c.days[i]};break;
            }
            ++pool->checks;
            if(existenceOnly ? (answer.index>=0)!=(proposed.index>=0) : !(answer==proposed)){
                if(pool->diff.fetch_add(1)<8)
                    Log("wide_flags: mismatch key=%u actual=%d expected=%d",id,proposed.index,answer.index);
            }
        }catch(...){fault("verify_lookup");}
    }
};
inline Reference* reference{};
inline Word shared(std::string_view s) {
    struct View {const char* p;uint32_t n;uint32_t yes;};
    static_assert(offsetof(View,n)==sdk::rt::NameWidth_viewLen);
    View v{s.data(),uint32_t(s.size()),1};
    Word id=missing;
    nativeLookup(&id,&v);
    return id;
}
enum class Site { Script, Membership, Archive };
inline Key route(std::string_view s,bool add,Site site=Site::Script){
    if(!add)return any.load(std::memory_order_acquire)?pool->lookup(s,false):0;
    if(!eligible() || s.empty() || s.find('\0')!=s.npos)return 0;
    if(auto id=pool->lookup(s,false))return id;
    if(s.find_first_not_of(' ')==s.npos || shared(s)!=missing)return 0;
    std::lock_guard lock(registration);
    if(pool->tag()==missing){
        // Create rejects *all* spaces. Its insert primitive, however,
        // expects a hash of the C string as copied, not a binary key.
        // Reserve once, with exactly the same ABI, hash and append order
        // as Create's missing-name arm. No retry after a partial failure.
        // A save may be deserialized off the InitGame thread. In
        // the reader (checked inline Create) and at the final native
        // CreateDynamic -> Create only, this is already the engine's
        // own allocator of name IDs. Never promote a query to a writer.
        if(site==Site::Script && GetCurrentThreadId()!=initThread){++stats.delayed;return 0;}
        static bool tried{};
        if(tried)return 0;
        tried=true;
        Symbol symbol(reserved);
        const auto end=load<uint32_t>(WideLegacy,sdk::rt::CPdxArray_count);
        if(end>=missing || shared(reserved)!=missing ||
           load<uint32_t>(reinterpret_cast<void*>(image+sdk::glob::NameId_Used),0)!=end){
            fault("no_tag");return 0;
        }
        using Hash=uint32_t(*)(uint32_t,const char*,uint32_t);
        using Insert=void*(*)(const Word*,void*,uint32_t,const void*,const Word*);
        using Reverse=void(*)(void*,uint32_t,const void*);
        const auto hash=reinterpret_cast<Hash>(image+sdk::fn::WideFlag_Hash)(0,reserved.data(),uint32_t(reserved.size()));
        Word id=Word(end);
        alignas(16) Byte pair[sizeof(void*)*2]{};
        reinterpret_cast<Insert>(image+sdk::fn::WideFlag_Insert)(&id,pair,hash,symbol.header,&id);
        if(!load<uint8_t>(pair,sdk::rt::NameId_inserted)){fault("tag_insert");return 0;}
        reinterpret_cast<Reverse>(image+sdk::fn::WideFlag_Reverse)(const_cast<void*>(WideLegacy),end,symbol.header);
        if(IO::text(legacy(id))!=reserved || shared(reserved)!=id || !pool->bind(id)){
            fault("tag_roundtrip");return 0;
        }
        Log("wide_flags: reserved %u on thread %lu init=%lu source=%s",unsigned(id),GetCurrentThreadId(),initThread,
            site==Site::Archive?"reader":site==Site::Membership?"dynamic":"script");
    }
    const auto id=pool->lookup(s,true);
    if(id && reference)reference->remember(id,s);
    if(id)any.store(true,std::memory_order_release);
    else fault("interner");
    return id;
}
struct Layout {size_t key,base,where;};
constexpr Layout action{sdk::rt::NameClass_EffectKey,sdk::rt::NameClass_EffectBase,sdk::rt::NameClass_EffectContext};
constexpr Layout condition{sdk::rt::NameClass_TriggerKey,sdk::rt::NameClass_TriggerBase,sdk::rt::NameClass_TriggerContext};
constexpr Layout timed{sdk::rt::WideFlag_TimedKey,sdk::rt::WideFlag_TimedText,action.where};
constexpr Layout daysLeft{sdk::rt::WideFlag_DaysKey,sdk::rt::WideFlag_DaysText,condition.where};
constexpr Layout relation{sdk::rt::WideFlag_RelationKey,sdk::rt::WideFlag_RelationText,action.where};
constexpr Layout relCondition{sdk::rt::WideFlag_ReadRelKey,sdk::rt::WideFlag_ReadRelText,condition.where};

// A static script has an empty short dynamic-base string. Keep its length,
// capacity and terminator untouched. No side map keyed by a recycled 'this'.
// The private bytes are *inside* the SSO array, not object tail padding.
struct Stamp {uint32_t magic;Key id,inverse;};
constexpr uint32_t magic=0x464C4757;
constexpr size_t spare=sdk::rt::CString_text+sdk::rt::NameId_small-sizeof(Stamp);
static_assert(spare>sdk::rt::CString_text);
inline bool emptyShort(const void* p,Layout l){
    return load<size_t>(p,l.base+sdk::rt::NameId_length)==0 &&
           load<size_t>(p,l.base+sdk::rt::NameId_capacity)==sdk::rt::NameId_small-1 &&
           !load<char>(p,l.base+sdk::rt::CString_text);
}
inline Key stamp(const void* p, Layout l){
    if(!emptyShort(p,l) || load<Word>(p,l.key)!=missing)return 0;
    const auto z=load<Stamp>(p,l.base+spare);
    return z.magic==magic && z.inverse==~z.id && z.id>=first?z.id:0;
}
inline bool assign(void* p,Layout l,const char* text,bool literal=false){
    if(!p||!text||!emptyShort(p,l))return false;
    if(stamp(p,l))store(p,l.base+spare,Stamp{});
    if(!literal && std::strchr(text,'@'))return false;
    const Key id=route(text,true);
    if(!id)return false;
    store(p,l.key,missing);
    store(p,l.base+spare,Stamp{magic,id,~id});
    ++stats.assigned;
    return true;
}
inline bool assignCommon(void* p,const void* token,bool effect){
    if(!eligible()||!p||!token)return false;
    const auto vt=load<const void*>(p,0);
    const auto slot=effect?sdk::rt::WideFlag_EffectSlot:sdk::rt::WideFlag_TriggerSlot;
    const auto pc=load<uintptr_t>(vt,slot)-image;
    if(effect ? pc!=sdk::fn::WideFlag_SSet && pc!=sdk::fn::WideFlag_SClear : pc!=sdk::fn::WideFlag_Has)return false;
    return assign(p,effect?action:condition,load<const char*>(token,sdk::rt::NameClass_TokenText));
}
using Member=void (*)(void*,void*,int,uint64_t);
inline Member members[5]{};
template<int N> void readScript(void* p,void* reader,int t,uint64_t context){
    constexpr auto kind=N==2?daysLeft:N==3?relation:N==4?relCondition:timed;
    if(eligible()&&t==(N==1?sdk::rt::WideFlag_DateToken:sdk::rt::WideFlag_NameToken)&&
       assign(p,kind,load<const char*>(reader,sdk::rt::VMap_readerToken),N==1))return;
    members[N](p,reader,t,context);
}

// Scope stack, not a remembered last ID. Only the final expansion in the
// matching outer script may supply the key, including in re-entrant events.
struct Frame {
    const void* script;
    const void* text;
    bool expanded{};
    uintptr_t resolvePC,consumePC;
    Key key;
    Frame* prev;
    static inline thread_local Frame* top{};
    Frame(const void* p,Layout l,uintptr_t lookup,uintptr_t use=0):
        script(p),text(static_cast<const Byte*>(p)+l.base),resolvePC(lookup),consumePC(use),key(stamp(p,l)),prev(top){top=this;}
    ~Frame(){top=prev;}
};
// A dynamic query may legitimately miss (e.g. has_* before set).
// A static FFFF without a stamp could instead be a field copied with
// CString length semantics. Detect it *before* the numeric verifier drops
// the sentinel. No logging, counting or additional reads for narrow hits.
inline void lost(const Frame& f,const void* host,const char* op){
    if(!any.load(std::memory_order_acquire))return;
    const bool dynamic=load<size_t>(f.text,sdk::rt::NameId_length)!=0;
    auto& n=!dynamic?stats.unbound:f.expanded?stats.dynamicMiss:stats.dynamicEmpty;
    if(n.increment()>=4 || n.logged.fetch_add(1,std::memory_order_relaxed)>=4)return;
    Log("wide_flags: %s op=%s script_vft=+%llX consumer=+%llX host=%p host_vft=+%llX",
        !dynamic?"unbound":f.expanded?"dynamic_miss":"dynamic_empty",op,
        load<uintptr_t>(f.script,0)-image,f.resolvePC,host,
        host ? load<uintptr_t>(host,0)-image : uintptr_t{});
}
inline Key consume(Word id,uintptr_t caller=0,const void* host=nullptr,const char* op="query"){
    if(id!=missing)return id;
    if(auto f=Frame::top; f && f->consumePC==caller){
        if(f->key)return f->key;
        if(host)lost(*f,host,op);
    }
    return missing;
}
inline Frame* capture(uintptr_t ret,const void* text){
    auto f=Frame::top;
    return f && f->resolvePC==ret && f->text==text ? f : nullptr;
}
inline bool bind(Frame* f,Word* out,std::string_view s,bool add){
    if(!f)return false;
    f->expanded=!s.empty();
    if(auto k=route(s,add,Site::Membership)){
        ++stats.expanded;
        f->key=k;
        *out=missing;
        return true;
    }
    return false;
}
using Exec=void(*)(void*,void*);
using Test=bool(*)(const void*,void*);
using Measure=bool(*)(const void*,void*,int64_t*);
inline Exec effects[7]{};
inline Test tests[2]{};
inline Measure measure{};
template<int N> void execute(void* p,void* scope){
    if(!eligible())return effects[N](p,scope);
    using namespace sdk::site;
    constexpr uintptr_t query[]={sdk::site::WideFlag_SSetResolve,sdk::site::WideFlag_SClearResolve,sdk::site::WideFlag_RSetResolve,sdk::site::WideFlag_RClearResolve,sdk::site::WideFlag_RTimedResolve,sdk::site::WideFlag_STimedResolve,sdk::site::WideFlag_SDateResolve};
    // SClear tail-jumps from the end of Execute. Such a call must come
    // back to this wrapper rather than through an unrelated Clear site.
    constexpr uintptr_t writes[]={sdk::site::WideFlag_SSetReturn,0,sdk::site::WideFlag_RSetReturn,sdk::site::WideFlag_RClearReturn,sdk::site::WideFlag_RTimedReturn,sdk::site::WideFlag_STimedReturn,0};
    Frame frame(p,N<2?action:N<5?relation:timed,query[N],writes[N]);
    effects[N](p,scope);
}
template<int N> bool relTest(const void* p,void* scope){
    if(!any.load())return tests[N](p,scope);
    Frame frame(p,relCondition,N?sdk::site::WideFlag_RelBackResolve:sdk::site::WideFlag_RelResolve);
    return tests[N](p,scope);
}
inline bool daysTest(const void* p,void* scope,int64_t* value){
    if(!any.load())return measure(p,scope,value);
    Frame frame(p,daysLeft,sdk::site::WideFlag_DaysResolve);
    return measure(p,scope,value);
}
inline Columns columns(const void* p){
    return {load<Word*>(p,sdk::rt::CPdxIntegerFlags_ids),load<int32_t*>(p,sdk::rt::WideFlag_Dates),
            load<int32_t*>(p,sdk::rt::CPdxIntegerFlags_days),load<int32_t>(p,sdk::rt::CPdxIntegerFlags_count)};
}
inline bool lengths(const void* p,int expected) {
    if(load<int>(p,sdk::rt::CPdxIntegerFlags_count)==expected &&
       load<int>(p,sdk::rt::WideFlag_DateArray+sdk::rt::CPdxArray_count)==expected &&
       load<int>(p,sdk::rt::WideFlag_DaysArray+sdk::rt::CPdxArray_count)==expected)return true;
    ++pool->diff;fault("unaligned_columns");return false;
}
// An event target or other ambiguous consumer may later allocate a
// real word for a spelling that already has a private script key. Never
// compare a truncated key or expose the shared carrier through that word.
// Only IDs allocated *after* the carrier can alias an existing
// private spelling. A new private name checks the native table first.
// Publish both directions, including a negative entry, exactly once.
// The source count is the reverse array length, not the hash count
// (the latter is incremented before the native string becomes readable).
inline std::atomic<Key> aliases[missing-spill]{};
inline std::atomic<Key> classified{spill};
inline void catchUp(){
    auto i=classified.load(std::memory_order_acquire);
    const auto end=load<uint32_t>(WideLegacy,sdk::rt::CPdxArray_count);
    if(i>=end||end>missing)return;
    const Word marker=pool->tag();
    for(;i<end;++i){
        auto& entry=aliases[i-spill];
        if(entry.load(std::memory_order_acquire))continue;
        const auto match=i==marker?0:pool->lookup(IO::text(legacy(i)),false);
        if(match)pool->associate(match,Word(i));
        entry.store(match?match:i,std::memory_order_release);
    }
    auto previous=classified.load(std::memory_order_relaxed);
    while(previous<end && !classified.compare_exchange_weak(previous,end,std::memory_order_release)){}
}
inline Key logical(Key k){
    if(k<spill||k>=missing||!any.load(std::memory_order_acquire))return k;
    auto& entry=aliases[k-spill];
    if(auto cached=entry.load(std::memory_order_acquire))return cached;
    catchUp();
    auto cached=entry.load(std::memory_order_acquire);
    return cached?cached:k;
}
inline Result find(Columns c,Key k){
    k=logical(k);
    Result result;
    if(k>missing){
        catchUp();
        result=pool->find(c,k,false);
    }else if(k!=missing && (!any.load() || k!=pool->tag()))
        for(int i=0;i<c.size;++i)if(c.ids[i]==k){result={i,c.dates[i],c.days[i]};break;}
    if(reference)reference->check(c,k,result);
    return result;
}
using EngineSet=void (*)(void*,Word,const int32_t*,int32_t,int32_t);
using EngineClear=void (*)(void*,Word);
inline EngineSet normalSet{};
inline EngineClear normalClear{};
// Only native allocation and the native range erase need the host.
// The offline fixture supplies the same signatures with bounded arrays.
struct Arrays {
    using AddId=void (*)(void*,const Word*);
    using AddDate=void (*)(void*,const int32_t*);
    using AddDays=void (*)(void*,int,const int32_t*);
    using EraseRange=int (*)(void*,int,int);
    AddId ids;
    AddDate dates;
    AddDays days;
    EraseRange pop;
    static Arrays at(uintptr_t base){
        return {reinterpret_cast<AddId>(base+sdk::fn::WideFlag_AppendKey),
                reinterpret_cast<AddDate>(base+sdk::fn::WideFlag_AppendDate),
                reinterpret_cast<AddDays>(base+sdk::fn::WideFlag_AppendDays),
                reinterpret_cast<EraseRange>(base+sdk::fn::WideFlag_PopDays)};
    }
};
inline Arrays arrays{};
inline void append(void* p,Word id,int32_t date,int32_t days) {
    auto b=static_cast<Byte*>(p);
    arrays.ids(b+sdk::rt::WideFlag_IDArray,&id);
    arrays.dates(b+sdk::rt::WideFlag_DateArray,&date);
    auto d=b+sdk::rt::WideFlag_DaysArray;
    arrays.days(d,load<int>(d,sdk::rt::CPdxArray_count),&days);
}
inline void expose(void* p,Word id){
    if(id<spill || !any.load())return;
    const auto key=logical(id);
    if(key==id)return;
    const auto c=columns(p);
    const auto previous=pool->find(c,key,false);
    if(previous.index>=0){
        // A genuine narrow consumer is writing this very flag. Convert
        // this row in place; do not disturb order or lifetime.
        c.ids[previous.index]=id;
        c.dates[previous.index]=previous.date;
    }
}
inline void put(void* p,Key k,int32_t date,int32_t days,int mode,bool archive=false){
    if(k==missing)return;
    if(k<missing){
        if(archive)append(p,Word(k),date,days);
        else {expose(p,Word(k));normalSet(p,Word(k),&date,days,mode);}
        return;
    }
    const auto c=columns(p);
    const auto prev=archive?Result{}:find(c,k);
    if(prev.index>=0 && c.ids[prev.index]!=pool->tag()){
        normalSet(p,c.ids[prev.index],&date,days,mode);
        return;
    }
    if(prev.index>=0 && mode==1){
        date=std::min(date,prev.date);days=std::max(days,prev.days);
    }
    const auto token=pool->encode(k,date);
    if(!token){fault("row_alloc");return;}
    if(reference)reference->record(int32_t(token),k,date);
    if(prev.index<0)append(p,pool->tag(),int32_t(token),days);
    else {c.dates[prev.index]=int32_t(token);c.days[prev.index]=days;}
    if(reference && lengths(p,c.size+(prev.index<0))){
        auto now=columns(p);
        const auto result=find(now,k);
        if(!archive && (result.index<0 || result.date!=date || result.days!=days)){
            ++pool->diff;fault("stored_value");
        }
    }
    ++stats.sets;
}
inline void set(void* p,Word id,const int32_t* date,int32_t days,int mode){
    if(!live)return normalSet(p,id,date,days,mode);
    if(id!=missing){
        if(id==pool->tag())return;
        expose(p,id);return normalSet(p,id,date,days,mode);
    }
    const auto key=consume(id,uintptr_t(_ReturnAddress())-image,p,"set");
    if(key>missing)put(p,key,*date,days,mode);
}
inline void erase(void* p,Word id){
    if(!live)return normalClear(p,id);
    if(id!=missing){
        if(id==pool->tag())return;
        expose(p,id);return normalClear(p,id);
    }
    auto f=Frame::top;
    if(!f || (f->resolvePC!=sdk::site::WideFlag_SClearResolve && f->resolvePC!=sdk::site::WideFlag_RClearResolve))return;
    if(f->consumePC && f->consumePC!=uintptr_t(_ReturnAddress())-image)return;
    auto c=columns(p);
    if(!f->key){lost(*f,p,"clear");return;}
    int j=find(c,f->key).index;
    if(j<0)return;
    int end=c.size-1;
    c.ids[j]=c.ids[end];c.dates[j]=c.dates[end];c.days[j]=c.days[end];
    store(p,sdk::rt::CPdxIntegerFlags_count,end);
    store(p,sdk::rt::WideFlag_DateArray+sdk::rt::CPdxArray_count,end);
    // EraseRange([end,oldSize)), not Resize(end). R8D is still the
    // old count on the engine's tail jump. Ignoring it shifts the next
    // timer by one physical slot despite every name comparing equal.
    arrays.pop(static_cast<Byte*>(p)+sdk::rt::WideFlag_DaysArray,end,c.size);
    if(reference && lengths(p,end))find(columns(p),f->key);
    ++stats.erases;
}
inline void datePut(void* p,Word id,int32_t date,int32_t days){put(p,consume(id,0,p,"date"),date,days,0);}
inline int relIndex(void* rel,Word id){
    auto* flags=static_cast<Byte*>(rel)+sdk::rt::WideFlag_RelFlags;
    return find(columns(flags),consume(id,0,flags,"relation")).index;
}
inline bool daysValue(void* p,Word id,int64_t* value){
    auto r=find(columns(p),consume(id,0,p,"days"));
    *value=int64_t(r.days)*sdk::rt::WideFlag_FixedOne;
    return r.index>=0;
}
inline bool hasValue(void* p,Word id){
    const auto key=consume(id,0,p,"has");
    return key!=missing && find(columns(p),key).index>=0;
}
inline Key readKey(const void* s,Site site=Site::Archive){
    if(auto k=route(IO::text(s),true,site))return k;
    Word id=missing;nativeCreate(&id,s);return id;
}
inline void dlcFlag(Byte* host,const void* name){
    const auto id=readKey(name,Site::Script);
    put(host+sdk::rt::WideFlag_DlcFlags,id,0,-1,0);
    if(id>missing)++stats.dlc;
}
inline void readRow(void* p,Key k,int32_t date,int32_t days){
    put(p,k,date,days,0,true);
    if(k>missing)++stats.loaded;
}
inline const char* writeName(const void* p,size_t i){
    auto c=columns(p);
    auto id=c.ids[i];
    if(id!=pool->tag())return IO::text(legacy(id)).data();
    ++stats.saved;
    auto s=pool->text(pool->read(c.dates[i]).name);
    if(s.empty()){fault("write_name");return "";}
    return s.data();
}
inline uint64_t writeValue(const void* p,size_t i){
    auto c=columns(p);
    auto date=c.dates[i];
    if(c.ids[i]==pool->tag())date=pool->read(date).date;
    return (uint64_t(uint32_t(date))<<32)|uint32_t(c.days[i]);
}
inline void copyRows(void* dst,const void* src){
    auto c=columns(src);
    if(dst==src)return;
    for(int i=0;i<c.size;++i){
        auto date=c.dates[i];
        Key id=c.ids[i];
        if(id==pool->tag() && id!=missing){
            const auto row=pool->read(date);
            if(!row.name){fault("copy_name");continue;}
            date=row.date;id=row.name;
            ++stats.copied;
        }
        put(dst,id,date,c.days[i],0);
    }
}
inline bool equalRows(const void* a,const void* b){
    const auto x=columns(a), y=columns(b);
    if(x.size!=y.size)return false;
    const auto tag=pool->tag();
    auto id=[tag](Columns c,int i)->Key{
        if(c.ids[i]!=tag || tag==missing)return logical(c.ids[i]);
        return pool->read(c.dates[i]).name;
    };
    for(int i=0;i<x.size;++i){
        const auto value=id(x,i);
        int d=0;
        for(int j=0;j<x.size;++j)d+=(id(x,j)==value)-(id(y,j)==value);
        if(d)return false;
    }
    return true;
}
inline thread_local Key textKey{};
inline uint64_t textDate(const void* p,Word id){
    auto r=find(columns(p),textKey ? textKey : Key(id));
    if(textKey && r.index>=0)++stats.text;
    textKey=0;
    return r.index>=0 ? (uint64_t(1)<<32)|uint32_t(r.date) : 0;
}
} // wf
