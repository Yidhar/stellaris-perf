// One invocation of the weekly military minister, one worker. This is the
// COUNTRY distance search (not the fleet request or the sector hop search).
// Only intercept a real miss in the engine's table. Never store a negative.
namespace military {
std::atomic<int> requested{};
std::atomic<bool> failed{};
Counter runs{},matched{},checked{},copied{},falls{},bad{},writeCount{},nodes{};
struct Bank {
    struct Entry {Ptr from;Id id; border::Prefix path;};
    static constexpr int ways=32;
    Entry* slots[ways]{};
    unsigned used=0;
    Ptr owner=nullptr,cache=nullptr,lock=nullptr;
    const void* allowed=nullptr;
    Id length=0;
    bool invalid=false;
    ~Bank(){for(unsigned j=0;j<used;++j)delete slots[j];}
    border::Prefix* select(Ptr a,Id key){
        for(unsigned j=0;j<used;++j){
            const auto p=slots[j];
            if(p->from==a||p->id==key){
                if(p->from==a&&p->id==key)return &p->path;
                invalid=true;return nullptr;
            }
        }
        if(used>=ways)return nullptr;
        auto p=new(std::nothrow) Entry;
        if(!p)return nullptr;
        p->from=a;p->id=key;p->path.clear();slots[used++]=p;
        return &p->path;
    }
};
struct Check {
    Ptr from,to,owner,cache,lock,path;
    border::Prefix* line;
    border::Node* prediction=nullptr;
    bool seen=false,built=false,wrong=false,later=false;
    void probe(){
        if(line->matches(from,owner,cache,lock))prediction=line->lookup(slot(to),to);
        later=false;
    }
    void finish(Ptr output,Ptr target,Ptr tab,Ptr guard,Ptr arr,const uint8_t* state,unsigned n){
        if(seen || output!=path || tab!=cache || guard!=lock){wrong=true;return;}
        seen=true;
        if(later)probe();
        if(prediction)return;
        built=line->take(arr,state,n,target,slot(from),slot(to),from,to,owner,cache,lock);
    }
};
thread_local Check* active=nullptr;
} // namespace military
