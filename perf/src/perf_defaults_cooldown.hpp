// Included in the main-thread-only default-fitting code after fail/bypass.
// This gate can never reset the process-wide mismatch/exception fuse.
namespace pool_cooldown {
constexpr I unavailable=63, busy=64, cooling=65;
struct State {
    I misses{},mode{},state{},day{},since{};
    void reset() noexcept {
        if (misses==3) ::perf::state::Clear(::perf::state::Id::DefaultsCooldown);
        *this={};
    }
    void tick(I newMode,I newSeed,I now,bool boundary=true) noexcept {
        if (!misses) return;
        // A disabled option, a new game, or a discontinuous clock starts
        // a fresh observation. No pointer into the loaded game is retained.
        if (!newMode || newMode!=mode || newSeed!=state || !now ||
            now<day || (boundary && now-day>1) || (misses==3 && now-since>=30)) {
            reset();return;
        }
        day=now;
    }
    bool blocked(const Window& w) noexcept {
        if (!misses) return false;
        // Dates can advance while the enclosing tick is still executing.
        tick(w.mode,w.state,w.day,false);
        return misses==3;
    }
    void miss(const Window& w,I code) noexcept {
        if (!misses) { mode=w.mode;state=w.state; }
        day=w.day;
        if (misses<3 && ++misses==3) {
            since=day;
            // This is a reversible refusal before dispatch, never a Defaults fuse.
            ::perf::state::Note(::perf::state::Id::DefaultsCooldown,::perf::state::Level::Waiting,
                code==3 ? "pool_offline_30d" : "pool_busy_30d");
        }
    }
};
State gate;

bool clean(const Item* a,I n) noexcept {
    for (I i=0;i<n;++i) {
        const auto& x=a[i];
        if (x.left.object || x.right.object || x.left.error || x.right.error ||
            x.left.unexpected || x.right.unexpected) return false;
    }
    return true;
}
bool canRetry(const Window& w,const default_tasks::Stats& s,const Item* a,I n,I pass,bool twins) noexcept {
    if ((s.code!=3 && s.code!=4) || s.dispatched || s.actualLanes || s.tickets || s.done ||
        s.mainJobs || s.nThreads || !a || !n || n>maxItems || !w.day || !w.mode || w.mode>3 ||
        batch!=&w || !w.active || w.stop || failed.load(std::memory_order_relaxed) ||
        privateEval || demand || record || fitDepth || currentFit || memo.active || research ||
        w.created!=w.discarded+w.adopted) return false;
    // A joined shadow pass has already destroyed its objects. A suffix
    // retry may also have adopted/released a prefix, never a pending owner.
    if (pass && (pass!=1 || w.mode!=2 || twins || !w.waves)) return false;
    if (twins && (n!=1 || w.mode!=2)) return false;
    if (!clean(a,n) || !clean(w.wave.data(),I(w.wave.size()))) return false;
    for (I i=0;i<n;++i)
        if (bool(a[i].left.thread)!=bool(pass) || a[i].right.thread) return false;
    return true;
}

void reject(Window& w,const default_tasks::Stats& s,const Item* a,I n,I pass,bool twins,bool unchanged) {
    if (unchanged && canRetry(w,s,a,n,pass,twins)) {
        gate.miss(w,s.code);
        bypass(w,s.code==3?unavailable:busy);
        Log("design_defaults_parallel serial: pool_code=%u reason=%s day=%u country=%u index=%u mode=%u pass=%u "
            "retries=%u consecutive=%u cooldown_days=%u",s.code,s.code==3?"offline":"busy",
            w.day,w.id,w.index,w.mode,pass,w.retriesUsed,gate.misses,gate.misses==3?30u:0u);
        return;
    }
    char why[224];
    snprintf(why,sizeof why,"pool_code=%u dispatched=%d tickets=%u lanes=%u done=%u pass=%u unchanged=%d "
             "created=%u adopted=%u discarded=%u",s.code,int(s.dispatched),s.tickets,s.actualLanes,s.done,
             pass,int(unchanged),w.created,w.adopted,w.discarded);
    fail(w,"join",why);
}
} // namespace pool_cooldown
