// Same TU as the live pool adapter; no game calls, live threads or hooks.
{
    namespace pt=perf::default_tasks;
    namespace cool=defaults::pool_cooldown;
    const auto enable=image+pt::impl::enabled;
    const auto scheduler=image+pt::impl::scheduler;
    alignas(8) unsigned char body[pt::impl::workerCount+sizeof(I)]{};
    auto& on=*reinterpret_cast<unsigned char*>(enable);
    auto& pool=*reinterpret_cast<U*>(scheduler);
    auto& workersHere=*reinterpret_cast<I*>(body+pt::impl::workerCount);
    const auto oldEnable=on;const U oldPool=pool;
    // Real pre-dispatch classifier, same function as run() after the image check.
    pt::Stats down{},busy{},wrongCount{},badAccess{},unjoined{};
    on=0;
    CHECK(!pt::impl::acquire(image,down) && down.code==3);
    on=1;pool=0;
    CHECK(!pt::impl::acquire(image,down) && down.code==3);
    pool=U(body);workersHere=0;
    CHECK(!pt::impl::acquire(image,down) && down.code==3 && !down.dispatched);
    workersHere=257;
    CHECK(!pt::impl::acquire(image,wrongCount) && wrongCount.code==2);
    pool=1; // guarded SEH, not a null or offline pool
    CHECK(!pt::impl::acquire(image,badAccess) && badAccess.code==6);
    pool=U(body);workersHere=15;
    pt::Stats owner{};
    CHECK(pt::impl::acquire(image,owner)==U(body));
    CHECK(!pt::impl::acquire(image,busy) && busy.code==4 && !busy.dispatched);
    CHECK(pt::impl::busy.test(std::memory_order_acquire)); // did not clear another dispatcher's flag
    pt::impl::busy.clear(std::memory_order_release);
    on=oldEnable;pool=oldPool;
    // The native placeholder returns without running any tickets. The pool
    // adapter must flag this as post-dispatch even when every count is zero.
    auto empty=[](const pt::impl::Descriptor*,pt::impl::List**,U,U){};
    auto unused=[](void*,unsigned) noexcept {};
    unjoined.driver=GetCurrentThreadId();
    CHECK(!pt::impl::dispatch(empty,U(body),8,4,false,nullptr,unused,unjoined));
    CHECK(unjoined.dispatched && unjoined.code==5 && unjoined.tickets==0 && unjoined.done==0);

    defaults::Window trial{};
    defaults::batch=&trial;
    auto prepare=[&](unsigned mode) {
        trial={};trial.mode=mode;trial.day=100;trial.state=77;
        trial.id=46;trial.active=true;trial.wave.resize(1);
    };
    auto& g=cool::gate;
    auto refuse=[&](const pt::Stats& s,bool soft,unsigned pass=0,bool twins=false,bool unchanged=true) {
        cool::reject(trial,s,trial.wave.data(),1,pass,twins,unchanged);
        CHECK(!trial.active && trial.stop);
        CHECK(failed.load()!=soft);
        if(soft) CHECK(trial.veto==(s.code==3?cool::unavailable:cool::busy));
        else {CHECK(!trial.veto);failed=false;} // independent new-process fixture only
    };
    g.reset();failed=false;
    namespace health=::perf::state;
    const auto cooling=[] { return health::Read(health::Id::DefaultsCooldown); };
    const auto count=cooling().count;
    CHECK(cooling().level==health::Level::Normal);
    prepare(1);refuse(down,true);CHECK(g.misses==1);
    prepare(1);CHECK(!g.blocked(trial));refuse(busy,true);CHECK(g.misses==2);
    CHECK(cooling().level==health::Level::Normal && cooling().count==count);
    prepare(1);CHECK(!g.blocked(trial));refuse(down,true);CHECK(g.misses==3);
    for(unsigned j=0;j<30;++j){
        prepare(1);trial.day+=j;
        CHECK(defaults::guard(trial)==cool::cooling);
        CHECK(g.misses==3 && !failed.load());
        CHECK(cooling().level==health::Level::Waiting && cooling().count==count+1);
        CHECK(!std::strcmp(cooling().reason,"pool_offline_30d"));
        CHECK(health::Read(health::Id::Defaults).level==health::Level::Normal);
    }
    ++trial.day;CHECK(!g.blocked(trial) && !g.misses);
    CHECK(cooling().level==health::Level::Normal);
    // Check third refusal busy, then all the existing early reset boundaries.
    for (unsigned j=0;j<6;++j) {
        for (unsigned i=0;i<3;++i) { prepare(1);refuse(busy,true); }
        CHECK(cooling().level==health::Level::Waiting && cooling().count==count+2+j);
        CHECK(!std::strcmp(cooling().reason,"pool_busy_30d"));
        if (j==0) g.tick(0,77,100);
        if (j==1) g.tick(2,77,100);
        if (j==2) g.tick(1,78,100);
        if (j==3) g.tick(1,77,99);
        if (j==4) g.tick(1,77,102);
        if (j==5) g.tick(1,77,0);
        CHECK(!g.misses && cooling().level==health::Level::Normal);
    }
    prepare(1);refuse(busy,true);g.reset(); // successful completed wave
    prepare(1);refuse(down,true);CHECK(g.misses==1);
    g.tick(2,77,100);CHECK(!g.misses);
    prepare(2);refuse(busy,true,0,true);g.tick(0,77,100);CHECK(!g.misses);
    prepare(1);refuse(down,true);g.tick(1,77,99);CHECK(!g.misses);
    prepare(1);refuse(down,true);g.tick(1,78,100);CHECK(!g.misses);
    prepare(1);refuse(down,true);g.tick(1,77,102);CHECK(!g.misses);
    prepare(1);refuse(down,true);g.tick(1,77,0);CHECK(!g.misses);
    prepare(3);trial.retriesUsed=2;trial.created=10;trial.adopted=8;trial.discarded=2;
    refuse(busy,true);CHECK(trial.retriesUsed==2);g.reset();
    prepare(3);trial.created=3;trial.discarded=2;refuse(busy,false);
    prepare(2);trial.waves=1;trial.wave.front().left.thread=12;
    refuse(down,true,1);g.reset(); // previous shadow pass was joined and released
    prepare(2);trial.waves=1;trial.wave.front().left.object=1;
    refuse(down,false,1);
    prepare(2);trial.waves=1;trial.wave.front().left.thread=12;
    trial.wave.front().left.unexpected=1;refuse(busy,false,1);
    prepare(2);trial.waves=1;refuse(busy,false,1);
    prepare(2);trial.waves=1;trial.wave.front().left.thread=12;refuse(busy,false,1,true);
    prepare(1);trial.wave.front().right.object=1;refuse(down,false);
    prepare(1);trial.wave.front().right.error=9;refuse(busy,false);
    prepare(1);refuse(down,false,0,false,false);
    prepare(1);defaults::Demand outer{};defaults::demand=&outer;refuse(busy,false);defaults::demand=nullptr;
    prepare(1);refuse(wrongCount,false);
    prepare(1);refuse(badAccess,false);
    prepare(1);refuse(unjoined,false);
    auto stale=down;stale.dispatched=true;
    prepare(1);refuse(stale,false);
    stale=busy;stale.tickets=1;
    prepare(1);refuse(stale,false);
    stale=down;stale.done=1;
    prepare(1);refuse(stale,false);
    stale=down;stale.code=1;
    prepare(1);refuse(stale,false);
    prepare(1);cool::reject(trial,unjoined,trial.wave.data(),1,0,false,true);
    g.reset();g.tick(0,0,0);CHECK(failed.load()); // never rearm an integrity failure
    CHECK(cooling().count==count+7 && cooling().level==health::Level::Normal);
    defaults::batch=nullptr;failed=false;
}
