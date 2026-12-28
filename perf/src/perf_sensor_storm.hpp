// Joined daily sensor pass only. Validate the effective rule tree before sharing
// a storm query across countries. No reuse for other scripts or other call sites.
namespace sensor_storm {
using Rule = bool (*)(const void*, const void*); // MSVC reads rcx and rdx, not incoming r8
using Country = void (*)(void*);
using Dispatch = void (*)(void*, uintptr_t, unsigned, uintptr_t);
Rule native_rule;
Country native_country;
Dispatch native_dispatch;
uintptr_t image;
std::atomic<unsigned> dispatchChanges{}, fallbackPasses{}, activePasses{};
std::atomic<int> setting{};
std::atomic<bool> broken{};
constexpr unsigned capacity = 65536;
static_assert(std::atomic<uint64_t>::is_always_lock_free);
alignas(64) std::atomic<uint64_t> table[capacity]{}; // 31 epoch | 32 full ID | 1 answer
uint32_t serial; // main thread only
enum Counter { Calls, Hit, Miss, Checked, Mismatch, Bypass, Raced, Random, Worker, Serial, Seeds, Blocks, SeedRace, N };
using Counts = ThreadCounts<struct SensorCounts, N>;
struct Round;
struct Local {
    uint64_t n[N]{};
    int mode;
    uint64_t epoch;
    const void* null_system;
    const void* rules;
    Round* fill;
};
thread_local Local* current{};
struct Round {
    uint64_t epoch;
    int mode;
    const void* null_system;
    const void* rules;
    const uint32_t* refs;
    uintptr_t slots;
    unsigned limit, size;
    alignas(64) std::atomic<unsigned> next{0};
};
std::atomic<Round*> published{};

uint32_t Rng() {
    return *reinterpret_cast<volatile const uint32_t*>(image + sdk::glob::CRandom_counter);
}
template<class T> T Read(uintptr_t p) {
    T value;
    memcpy(&value, reinterpret_cast<const void*>(p), sizeof value);
    return value;
}
bool Head(uintptr_t rva, uint64_t bytes) {
    return Read<uint64_t>(image + rva) == bytes;
}
bool Call(uintptr_t site, uintptr_t target) {
    return Read<uint8_t>(image + site) == sdk::rt::Sensor_CallOpcode &&
           site + sdk::rt::Sensor_CallSize + Read<int32_t>(image + site + sdk::rt::Sensor_CallDisplacement) == target;
}

// The MSVC game-rule selector is a read-only leaf. Use the *active* slot; the
// address of the normal slot is not enough when a script overrides a rule.
struct Tree {
    uintptr_t rule{}, vt{}, eval{}, body{}, childVt{}, leaf{}, storm{};
    uint32_t count{};
    const void* rules{};
    char key[48]{};
};
enum Check { Good, Missing, WrongRule, WrongRoot, NotSingle, NotStorm, NotSolar, Unreadable, NoToken, NoDB, OtherMode };
int Validate(Tree& t) {
    __try {
        t.rules = Read<const void*>(image + sdk::glob::CGameRules_Instance);
        if (!t.rules) return Missing;
        using Lookup = uintptr_t (*)(uintptr_t, int);
        auto lookup = reinterpret_cast<Lookup>(image + sdk::fn::CGameRules_Lookup);
        t.rule = lookup(uintptr_t(t.rules) + sdk::rt::CGameRules_rule_table, int(sdk::rt::Sensor_RuleIndex));
        if (!t.rule || Read<int32_t>(t.rule + sdk::rt::CScriptedRule_index) != sdk::rt::Sensor_RuleIndex) return WrongRule;
        const auto root = t.rule + sdk::rt::CScriptedRule_tree;
        t.vt = Read<uintptr_t>(root);
        if (t.vt != image + sdk::rt::CAndTrigger_vtable) return WrongRoot;
        t.eval = Read<uintptr_t>(t.vt + sizeof(void*) * sdk::vt::CTrigger_Evaluate);
        t.body = Read<uintptr_t>(t.vt + sizeof(void*) * sdk::vt::CTrigger_ActualEvaluate);
        if (t.eval != image + sdk::fn::CTrigger_Evaluate || t.body != image + sdk::fn::CAndTrigger_ActualEvaluate ||
            Read<uint8_t>(root + sdk::rt::CTrigger_owns_map) || Read<uintptr_t>(root + sdk::rt::CTrigger_map))
            return WrongRoot;
        t.count = Read<uint32_t>(root + sdk::rt::CTrigger_children + sdk::rt::CPdxArray_count);
        if (t.count != 1) return NotSingle;
        const auto kids = Read<uintptr_t>(root + sdk::rt::CTrigger_children + sdk::rt::CPdxArray_data);
        if (!kids) return NotSingle;
        const auto child = Read<uintptr_t>(kids);
        if (!child) return NotStorm;
        t.childVt = Read<uintptr_t>(child);
        if (t.childVt != image + sdk::rt::CIsInsideStormTrigger_vtable) return NotStorm;
        t.leaf = Read<uintptr_t>(t.childVt + sizeof(void*) * sdk::vt::CTrigger_ActualEvaluate);
        if (t.leaf != image + sdk::fn::CIsInsideStormTrigger_ActualEvaluate ||
            Read<uintptr_t>(t.childVt + sizeof(void*) * sdk::vt::CTrigger_IsScopeOk) != image + sdk::fn::CTrigger_IsScopeOk ||
            Read<uintptr_t>(t.childVt + sizeof(void*) * sdk::vt::CTrigger_Evaluate) != image + sdk::fn::CTrigger_Evaluate ||
            Read<uint8_t>(child + sdk::rt::CTrigger_owns_map) || Read<uintptr_t>(child + sdk::rt::CTrigger_map))
            return NotStorm;
        t.storm = Read<uintptr_t>(child + sdk::rt::CIsInsideStormTrigger_argument);
        if (!t.storm) return NotSolar;
        const auto& key = reinterpret_cast<const EngineString*>(t.storm + sdk::rt::CGameDatabaseObject_key)->text;
        constexpr char wanted[] = "solar_storm";
        if (!key.size() || key.size() >= sizeof t.key || key.capacity() < key.size()) return NotSolar;
        memcpy(t.key, key.data(), key.size());
        return key.size() == sizeof(wanted) - 1 && memcmp(t.key, wanted, sizeof(wanted)) == 0 ? Good : NotSolar;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return Unreadable;
    }
}

// Called at the first eligible rule call on a country job, with its real rules object.
// Jobs cooperate without waiting for a barrier. Resolve the same refs (including the
// generation check) as the country loop. An unfinished cell takes the native path.
void Fill(Local& x, const void* rules) {
    Round& r = *x.fill;
    x.fill = nullptr;
    constexpr unsigned chunk = 16;
    while (r.next.load(std::memory_order_relaxed) < r.size) {
        unsigned first = r.next.fetch_add(chunk, std::memory_order_relaxed);
        if (first >= r.size) break;
        ++x.n[Blocks];
        for (unsigned j = first; j < first + chunk && j < r.size; ++j) {
            const uint32_t id = r.refs[j];
            const unsigned index = id & sdk::rt::TPdxRef_index_mask;
            if (index >= capacity || index >= r.limit) continue;
            const uintptr_t slot = r.slots + index * sdk::rt::TPdxRefDatabase_slot_size;
            const auto system = Read<const void*>(slot + sdk::rt::TPdxRefDatabase_slot_object);
            if (!system || system == r.null_system || Read<uint32_t>(uintptr_t(system) + sdk::rt::CGalacticObject_id) != id)
                continue;
            auto& cell = table[index];
            const uint64_t tag = r.epoch | (uint64_t(id) << 1);
            uint64_t old = cell.load(std::memory_order_relaxed);
            if ((old & ~1ull) == tag) continue;
            const auto before = x.mode == 2 ? Rng() : 0;
            const bool answer = native_rule(rules, system);
            ++x.n[Seeds]; // extra engine evaluations, never counted as hits
            if (x.mode == 2 && before != Rng()) ++x.n[Random];
            if (!cell.compare_exchange_strong(old, tag | uint64_t(answer), std::memory_order_relaxed) &&
                (old & ~1ull) == tag) {
                ++x.n[SeedRace];
                if (x.mode == 2 && bool(old & 1) != answer) ++x.n[Mismatch];
            }
        }
    }
}

// Only the sensor loop, itself inside one of the two daily country paths.
// In particular: no graphics or load-time cache, even during a reentrant update.
bool Evaluate(const void* rules, const void* system) {
    Local* x = current;
    if (!x || uintptr_t(_ReturnAddress()) != image + sdk::site::Sensor_Rule + sdk::rt::Sensor_CallSize)
        return native_rule(rules, system);
    ++x->n[Calls];
    if (!x->mode) return native_rule(rules, system);
    if (rules != x->rules) {
        ++x->n[Bypass];
        return native_rule(rules, system);
    }
    if (x->fill) Fill(*x, rules);
    if (!system || system == x->null_system) {
        ++x->n[Bypass];
        return native_rule(rules, system);
    }
    const uint32_t id = Read<uint32_t>(uintptr_t(system) + sdk::rt::CGalacticObject_id);
    const unsigned index = id & sdk::rt::TPdxRef_index_mask;
    if (index >= capacity) {
        ++x->n[Bypass];
        return native_rule(rules, system);
    }
    const uint64_t tag = x->epoch | (uint64_t(id) << 1);
    auto& cell = table[index];
    uint64_t old = cell.load(std::memory_order_relaxed);
    const bool found = (old & ~1ull) == tag;
    ++x->n[found ? Hit : Miss];
    if (found && x->mode == 1) return (old & 1) != 0;

    const uint32_t before = x->mode == 2 ? Rng() : 0;
    const bool answer = native_rule(rules, system);
    if (x->mode == 2 && before != Rng()) ++x->n[Random];
    bool compare = found;
    if (!found) {
        // No waits. A concurrent first evaluation still counts as a miss.
        if (!cell.compare_exchange_strong(old, tag | uint64_t(answer), std::memory_order_relaxed)
            && (old & ~1ull) == tag) {
            ++x->n[Raced];
            compare = true;
        }
    }
    if (compare && x->mode == 2) {
        ++x->n[Checked];
        if (bool(old & 1) != answer) {
            ++x->n[Mismatch];
            ::perf::state::Note(::perf::state::Id::Storm, ::perf::state::Level::Locked, "verification");
            if (!broken.exchange(true)) Log("sensor_storm_once divergence id=%u epoch=%llu expected=%d engine=%d",
                id, x->epoch >> 33, int(old & 1), int(answer));
        }
    }
    return answer;
}

void Update(void* country) {
    const uintptr_t ret = uintptr_t(_ReturnAddress()) - image;
    const bool task = ret == sdk::site::Sensor_Worker + sdk::rt::Sensor_CallSize;
    Round* r = published.load(std::memory_order_acquire);
    Local* prior = current;
    if (!r || (!task && ret != sdk::site::Sensor_Serial + sdk::rt::Sensor_CallSize)) {
        current = nullptr;
        native_country(country);
        current = prior;
        return;
    }
    Local x{};
    x.epoch = r->epoch;
    // Exclude serial fallback and all calls made with global RNG enabled.
    x.mode = task && Read<uint8_t>(image + sdk::glob::CRandom_Forbidden) ? r->mode : 0;
    x.rules = r->rules;
    x.null_system = r->null_system;
    if (x.mode && r->next.load(std::memory_order_relaxed) < r->size) x.fill = r;
    current = &x;
    native_country(country);
    current = prior;
    ++x.n[task ? Worker : Serial];
    for (int k = 0; k != N; ++k)
        if (x.n[k]) Counts::Add(k, x.n[k]);
}

void Parallel(void* range, uintptr_t b, unsigned count, uintptr_t d) {
    const int request = setting.load(std::memory_order_relaxed);
    if (!request || broken.load(std::memory_order_relaxed) ||
        uintptr_t(_ReturnAddress()) != image + sdk::site::Sensor_Daily + sdk::rt::Sensor_CallSize || published.load()) {
        native_dispatch(range, b, count, d);
        return;
    }
    const auto game = Read<uintptr_t>(image + sdk::glob::g_CurrentGameState);
    if (!game || Read<uint8_t>(image + sdk::glob::g_ScriptProfiler)) {
        native_dispatch(range, b, count, d);
        return;
    }
    if (serial == INT32_MAX) {
        Log("sensor_storm_once: epoch exhausted, using native calls");
        broken.store(true);
        ::perf::state::Note(::perf::state::Id::Storm, ::perf::state::Level::Locked, "epoch_exhausted");
        native_dispatch(range, b, count, d);
        return;
    }
    const int systems = Read<int>(game + sdk::rt::Sensor_SystemCount);
    Round round{};
    Tree tree{};
    char name[128]{};
    int gate = RuleName(int(sdk::rt::Sensor_RuleIndex), name, sizeof name) &&
               !strcmp(name, "can_force_see_fleets_in_system") ? Validate(tree) : NoToken;
    if (g_rule_on.load(std::memory_order_relaxed)) gate = OtherMode;
    round.rules = tree.rules;
    round.epoch = uint64_t(++serial) << 33;
    round.null_system = Read<const void*>(image + sdk::glob::TPdxNullObject_CGalacticObject_pInstance);
    const auto db = Read<uintptr_t>(image + sdk::glob::TPdxRef_CGalacticObject_pDatabase);
    if (db && systems > 0 && unsigned(systems) <= capacity) {
        round.refs = Read<const uint32_t*>(game + sdk::rt::Sensor_Systems);
        round.slots = Read<uintptr_t>(db + sdk::rt::TPdxRefDatabase_slots);
        round.limit = Read<uint32_t>(db + sdk::rt::TPdxRefDatabase_capacity);
        if (round.refs && round.slots && round.limit) round.size = unsigned(systems);
    }
    if (!round.size && gate == Good) gate = NoDB;
    static int lastGate = -1;
    if (gate != lastGate) {
        Log("sensor_storm_once: gate=%d (%s)", gate, gate == Good ? "solar_storm" : "native");
        lastGate = gate;
    }
    if (gate != Good) {
        ++fallbackPasses;
        native_dispatch(range, b, count, d);
        return;
    }
    ++activePasses;
    round.mode = request;
    const uint32_t before = request == 2 ? Rng() : 0;
    published.store(&round, std::memory_order_release);
    native_dispatch(range, b, count, d); // returns after the last job has joined
    published.store(nullptr, std::memory_order_release);
    if (request == 2) {
        if (before != Rng()) ++dispatchChanges;
        if (dispatchChanges.load() || Counts::Sum(Mismatch) || Counts::Sum(Random)) {
            broken.store(true);
            ::perf::state::Note(::perf::state::Id::Storm, ::perf::state::Level::Locked, "verification");
            Log("sensor_storm_once: verification failed, using native calls");
        }
    }
}

bool Install(uintptr_t base) {
    image = base;
    const auto rule = sdk::fn::CGameRules_CanForceSeeFleetsInSystem;
    const auto update = sdk::fn::CCountry_UpdateFleetsInSensorRange;
    const auto task = sdk::fn::Sensor_ParallelFor;
    if (!Head(rule, sdk::rt::Sensor_RuleHead) || !Head(update, sdk::rt::Sensor_UpdateHead) ||
        !Head(task, sdk::rt::Sensor_ParallelHead) || !Call(sdk::site::Sensor_Rule, rule) ||
        !Call(sdk::site::Sensor_Serial, update) || !Call(sdk::site::Sensor_Worker, update) ||
        !Call(sdk::site::Sensor_Daily, task) || !Call(sdk::site::Sensor_Lookup, sdk::fn::CGameRules_Lookup) ||
        !Call(sdk::site::Sensor_Evaluate, sdk::fn::CScriptedRule_Evaluate) || !Head(sdk::fn::CGameRules_Lookup, sdk::rt::CGameRules_Lookup_head)) {
        Log("sensor_storm_once fingerprint failed; native");
        return false;
    }
    auto hook = [=](uintptr_t rva, void* fn, void** trampoline) {
        auto target = reinterpret_cast<void*>(base + rva);
        return MH_CreateHook(target, fn, trampoline) == MH_OK && perf::EnableHook(target) == MH_OK;
    };
    // The only hook that publishes a pass is installed last. Partial setup is inert.
    if (!hook(rule, (void*)Evaluate, (void**)&native_rule) ||
        !hook(update, (void*)Update, (void**)&native_country) ||
        !hook(task, (void*)Parallel, (void**)&native_dispatch)) {
        Log("sensor_storm_once hook failure; native");
        return false;
    }
    Log("sensor_storm_once: dispatch, country and rule sites validated");
    return true;
}

void SetMode(int mode) {
    setting.store(mode == 1 || mode == 2 ? mode : 0, std::memory_order_relaxed);
}

std::string Stats() {
    char s[512];
    snprintf(s, sizeof s, "sensor_storm_once=%d(calls=%llu hits=%llu misses=%llu checked=%llu mismatch=%llu "
             "bypass=%llu raced=%llu rng=%llu worker=%llu serial=%llu seeds=%llu blocks=%llu seedrace=%llu rng_dispatch=%u active=%u fallback=%u disabled=%d)", setting.load(),
             Counts::Sum(Calls), Counts::Sum(Hit), Counts::Sum(Miss), Counts::Sum(Checked), Counts::Sum(Mismatch),
             Counts::Sum(Bypass), Counts::Sum(Raced), Counts::Sum(Random), Counts::Sum(Worker), Counts::Sum(Serial),
             Counts::Sum(Seeds), Counts::Sum(Blocks), Counts::Sum(SeedRace),
             dispatchChanges.load(), activePasses.load(), fallbackPasses.load(), int(broken.load()));
    return s;
}
} // namespace sensor_storm
