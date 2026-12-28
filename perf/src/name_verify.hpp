// Included in the name table component only. Persistent string oracle for
// verification mode. Never initialize it from a table that we are checking.
// Track the backing array (not the wrapper): moves preserve that identity.
// First insert and whole copies start a NEW lifetime even if the allocator
// reused the same address. Shared empty storage never carries a shadow.
namespace perf::name_ids::wide {
namespace {
class Oracle {
    std::mutex mutex;
    std::unordered_map<const void*,Shadow> live;
    // Unobserved destruction may leave unused records. Cap diagnostics;
    // exceeding the cap disqualifies verification, not the simulation.
    static constexpr size_t maxMaps=250000;
    bool failed=false;
    void fail(){
        if(!failed) {
            failed=true;
            ++totals.shadowFail;
            Log("variable_names: shadow coverage lost (lifetime or capacity)");
        }
    }
    void save(Table table,Shadow&& record) {
        if(!table.size())return;
        if(!record.available() || live.size()>=maxMaps){fail();return;}
        live.insert_or_assign(table.data(),std::move(record));
    }
    template<class F> void locked(F fn) noexcept {
        try {
            std::lock_guard lock(mutex);
            if(!failed)fn();
        }catch(...){++totals.shadowFail;}
    }
public:
    struct Before { const void* p; uint32_t count; };
    static Before snapshot(Table table){return {table.data(),table.size()};}
    void check(Table t,std::string_view name,bool found,Value value) {
        locked([&]{
            if(!t.size()){
                compare(Shadow{}.compare(name,found,value),"empty");
                return;
            }
            auto it=live.find(t.data());
            if(it==live.end()){fail();return;}
            compare(it->second.compare(name,found,value),"lookup");
        });
    }
    template<class F> void change(Before old,Table t,F mutation){
        locked([&]{
            Shadow current;
            if(old.count){
                auto it=live.find(old.p);
                if(it==live.end()){fail();return;}
                current=std::move(it->second);
                live.erase(it);
            }
            if(!mutation(current)){fail();return;}
            if(old.p!=t.data() || !t.size())compare(current.verify(t,resolve),"growth or empty");
            save(t,std::move(current));
        });
    }
    void copied(Table src,Table dst) {
        locked([&]{
            Shadow fresh;
            if(src.size()){
                auto it=live.find(src.data());
                if(it==live.end()||!fresh.copy_from(it->second)){fail();return;}
            }
            compare(fresh.verify(dst,resolve),"copy");
            save(dst,std::move(fresh));
        });
    }
};
Oracle* oracle;
}
}
