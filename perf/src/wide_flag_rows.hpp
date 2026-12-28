#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <bit>
#include <emmintrin.h>
#include <limits>
#include <mutex>

#include <string>
#include <string_view>
#include <unordered_map>

// Process lifetime. The reverse interner owns all bytes. A row never
// contains a host address or a pointer into another owner's storage.
namespace perf::wide_flags {
using Word = uint16_t;
using Key = uint32_t;
constexpr Word missing = UINT16_MAX;
constexpr Key first = Key(missing) + 1;
constexpr Key spill = 60000;
// A space-only name is refused at every native Create site. Plain
// Get needs a separate guard; callers of Get may cache even a miss.
constexpr std::string_view reserved{"             "};

struct Value { Key name; int32_t date; };
struct Columns {
    Word* ids;
    int32_t* dates;
    int32_t* days;
    int32_t size;
    bool valid() const noexcept { return size >= 0 && (!size || (ids && dates && days)); }
};
struct Result {
    int index = -1;
    int32_t date{}, days = -1;
    bool operator==(const Result& rhs) const noexcept {
        return index == rhs.index && date == rhs.date && days == rhs.days;
    }
};
// Rows and spellings have stable addresses until process exit. One
// producer at a time; readers never lock or touch the writer's maps.
// A count (or hash head) release-publishes the initialized slot and all
// links leading to it. Slots and links are not moved, rewritten or freed.
template<class T> class Pages {
    static constexpr unsigned shift=11, slots=1u<<shift, mask=slots-1;
    struct Block { T entry[slots]{}; };
    struct Directory { Block* block[slots]{}; };
    Directory* root[1u<<(32-2*shift)]{};
    size_t bytes{};
public:
    Pages()=default;
    Pages(const Pages&)=delete;
    ~Pages(){
        for(auto* d:root)if(d){
            for(auto* b:d->block)delete b;
            delete d;
        }
    }
    T& reserve(Key i){
        auto& d=root[i>>(shift*2)];
        if(!d){d=new Directory;bytes+=sizeof(Directory);}
        auto& b=d->block[(i>>shift)&mask];
        if(!b){b=new Block;bytes+=sizeof(Block);}
        return b->entry[i&mask];
    }
    // A caller must have acquired a published head or count.
    T& at(Key i)const noexcept{
        return root[i>>(shift*2)]->block[(i>>shift)&mask]->entry[i&mask];
    }
    size_t committed()const noexcept{return bytes;} // writer only
};

class Pool final {
    struct Name {
        std::string spelling;
        Key next{};
        // Monotone hints, separate from the immutable spelling. Before
        // the first write no container can contain a token for this ID.
        // Low word, if nonzero, is a later ordinary alias of this name.
        std::atomic<Key> state{};
    };
    static_assert(std::atomic<Key>::is_always_lock_free);
    std::mutex writer;
    Pages<Name> symbols;
    Pages<Value> values;
    static constexpr Key bucketCount=65536;
    std::atomic<Key> heads[bucketCount]{};
    std::unordered_map<uint64_t,Key> tokens; // writers only
    std::atomic<Word> carrier{missing};
    // Most script flags were declared but have never existed on any
    // host. False positives are fine (scan); negatives require a bit
    // set before the first physical row/alias can become accessible.
    static constexpr Key filterSize=65536;
    std::atomic<uint64_t> present[filterSize/64]{};
    void announce(Key key) noexcept {
        const auto slot=(key-first)&(filterSize-1);
        auto& word=present[slot>>6];
        const auto mask=uint64_t(1)<<(slot&63);
        if(!(word.load(std::memory_order_acquire)&mask))word.fetch_or(mask,std::memory_order_release);
    }
    std::atomic<Key> wordCount{},rowCount{};
    std::atomic<size_t> allocated{};

    static size_t bucket(std::string_view s)noexcept{
        // Only chooses a chain. Always compare all bytes on a hit.
        uint64_t a=0,b=0;
        if(s.size()>=sizeof a){
            std::memcpy(&a,s.data(),sizeof a);
            std::memcpy(&b,s.data()+s.size()-sizeof b,sizeof b);
        }else if(!s.empty())std::memcpy(&a,s.data(),s.size());
        return ((a+(b^(s.size()*0x9e3779b97f4a7c15ull)))*0xd6e8feb86659fd93ull)>>48;
    }
    Key search(Key at,std::string_view s)const noexcept{
        while(at){
            const auto& n=symbols.at(at-first);
            if(n.spelling==s)return at;
            at=n.next;
        }
        return 0;
    }
    Value decode(int32_t token) const noexcept {
        auto i = Key(token);
        return i && i <= rowCount.load(std::memory_order_acquire) ? values.at(i-1) : Value{};
    }
    std::string_view byId(Key id) const noexcept {
        return id>=first && id-first<wordCount.load(std::memory_order_acquire)
            ? std::string_view(symbols.at(id-first).spelling) : std::string_view{};
    }
public:
    std::atomic<uint64_t> failures{}, checks{}, diff{};
    Word tag() const noexcept { return carrier.load(std::memory_order_acquire); }
    bool bind(Word v) noexcept {
        if(v==missing)return false;
        Word prev=missing;
        return carrier.compare_exchange_strong(prev,v) || prev==v;
    }
    size_t names() const noexcept {return wordCount.load(std::memory_order_acquire);}
    size_t records() const noexcept {return rowCount.load(std::memory_order_acquire);}
    size_t pageBytes() const noexcept {return allocated.load(std::memory_order_relaxed);}
    Key lookup(std::string_view s,bool create) noexcept {
        if(s.empty())return 0;
        auto& head=heads[bucket(s)];
        if(auto id=search(head.load(std::memory_order_acquire),s))return id;
        if(!create || s.find('\0')!=s.npos || s.find_first_not_of(' ')==s.npos)return 0;
        try {
            std::lock_guard l(writer);
            const Key previous=head.load(std::memory_order_relaxed);
            if(auto id=search(previous,s))return id;
            const Key index=wordCount.load(std::memory_order_relaxed);
            if(index>=UINT32_MAX-first){++failures;return 0;}
            auto& n=symbols.reserve(index);
            n.spelling.assign(s.data(),s.size());
            n.next=previous;
            allocated.store(symbols.committed()+values.committed(),std::memory_order_relaxed);
            wordCount.store(index+1,std::memory_order_release);
            head.store(first+index,std::memory_order_release);
            return first+index;
        } catch (...) { ++failures;return 0; }
    }
    bool possible(Key key) const noexcept{
        const auto slot=(key-first)&(filterSize-1);
        return (present[slot>>6].load(std::memory_order_acquire)>>(slot&63))&1;
    }
    void associate(Key key,Word id)noexcept{
        if(key>=first && key-first<names() && id>=spill && id!=missing){
            announce(key);
            auto& n=symbols.at(key-first);
            auto prior=n.state.load(std::memory_order_acquire);
            while(!Word(prior)){
                if(n.state.compare_exchange_weak(prior,prior|id,std::memory_order_release,std::memory_order_acquire))return;
            }
            if(Word(prior)!=id)++failures;
        }
    }
    Key hints(Key key)const noexcept{
        if(key<first||key-first>=names())return 0;
        return symbols.at(key-first).state.load(std::memory_order_acquire);
    }
    Key encode(Key id,int32_t date) noexcept {
        try {
            std::lock_guard l(writer);
            if(byId(id).empty()||tag()==missing){++failures;return 0;}
            const auto v=(uint64_t(id)<<32)|uint32_t(date);
            if(auto p=tokens.find(v);p!=tokens.end())return p->second;
            const auto i=rowCount.load(std::memory_order_relaxed);
            if(i>=INT32_MAX){++failures;return 0;}
            auto& row=values.reserve(i);
            tokens.emplace(v,i+1);
            row={id,date};
            allocated.store(symbols.committed()+values.committed(),std::memory_order_relaxed);
            announce(id);
            rowCount.store(i+1,std::memory_order_release);
            if(!(symbols.at(id-first).state.load(std::memory_order_relaxed)&first))
                symbols.at(id-first).state.fetch_or(first,std::memory_order_release);
            return i+1;
        }catch(...){++failures;return 0;}
    }
    std::string_view text(Key id) const noexcept {return byId(id);}
    Value read(int32_t idx) const noexcept {return decode(idx);}

    Result find(Columns c,Key key,bool verify) {
        const auto match=tag();
        if(!c.valid()||key<first||match==missing)return {};
        Result actual;
        if(!verify && !possible(key))return {};
        const auto hint=hints(key);
        if(hint){
            const auto n=rowCount.load(std::memory_order_acquire);
            int i=0;
            if(!Word(hint) && c.size>=8){
                const auto needle=_mm_set1_epi16(short(match));
                for(;i<=c.size-8;i+=8){
                    auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(c.ids+i));
                    auto mask=unsigned(_mm_movemask_epi8(_mm_cmpeq_epi16(v,needle)))&0x5555u;
                    for(;mask;mask&=mask-1){
                        auto off=i+int(std::countr_zero(mask)/2);
                        auto token=Key(c.dates[off]);
                        if(!token||token>n){++failures;continue;}
                        const auto row=values.at(token-1);
                        if(row.name==key){actual={off,row.date,c.days[off]};break;}
                    }
                    if(actual.index>=0)break;
                }
            }
            if(actual.index<0)for(;i<c.size;++i){
                const Word id=c.ids[i];
                if(id!=match){
                    if(Word(hint) && id==Word(hint)){actual={i,c.dates[i],c.days[i]};break;}
                    continue;
                }
                Key token=Key(c.dates[i]);
                if(!token || token>n){++failures;continue;}
                const auto row=values.at(token-1);
                if(row.name==key){actual={i,row.date,c.days[i]};break;}
            }
        }
        if(verify){
            const auto q=byId(key);
            Result check;
            for(int i=0;i<c.size;++i){
                if(Word(hint)&&c.ids[i]==Word(hint)){check={i,c.dates[i],c.days[i]};break;}
                if(c.ids[i]!=match)continue;
                const auto row=decode(c.dates[i]);
                if(byId(row.name)==q&&!q.empty()){check={i,row.date,c.days[i]};break;}
            }
            ++checks;
            if(!(actual==check))++diff;
        }
        return actual;
    }
};
} // namespace perf::wide_flags
