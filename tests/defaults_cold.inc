{
    defaults::Window first{}, next{};
    defaults::History historyX{};
    first.id=27;first.day=100;first.realHostAwake=true;
    next.hist=&historyX;next.id=38;next.day=100;next.realHostAwake=true;
    for (I j=0;j<64;++j) first.actual.push_back({{j,27,0,0},2,j==51});
    for (I j=0;j<47;++j) next.actual.push_back({{j,38,0,0},2});
    Key k{47,38,0,0};
    CHECK(!br::usePrior(next,k));
    br::remember(first);
    CHECK(!br::usePrior(next,{48,38,0,0}));
    CHECK(!br::usePrior(next,{47,38,1,0}));
    next.day=99; CHECK(!br::usePrior(next,k));next.day=100;
    next.realHostAwake=false;CHECK(!br::usePrior(next,k));next.realHostAwake=true;
    next.actual[8].draws=4;CHECK(!br::usePrior(next,k));next.actual[8].draws=2;
    next.actual[6].key.index=0;CHECK(!br::usePrior(next,k));next.actual[6].key.index=6;
    CHECK(br::usePrior(next,k));
    CHECK(historyX.sequence.size()==64 && historyX.sequence[51].boundary &&
          historyX.sequence[37].key.actor==38 && br::awakened.sequence[37].key.actor==27);
    next.awPlan=true;next.mode=1;next.active=true;next.ordinal=47;
    next.wave.resize(2);next.wave[0].origin=91;
    CHECK(!defaults::select(next,{k,2},47,95) && next.wave.empty() && next.declined && !next.active && !next.retriesUsed);
    next.declined=false;next.active=true;next.awPlan=false;next.fedPlan=true;
    CHECK(!defaults::select(next,{{47,39,0,0},2},47,91) && next.declined && !next.active && !next.retriesUsed);
    br::clear();
    CHECK(br::awakened.sequence.empty());
}
{
    defaults::Window outer{}; outer.active=true;outer.wave.resize(1);
    defaults::Demand pending{};
    defaults::Result scores{};
    defaults::batch=&outer;defaults::demand=&pending;defaults::record=&scores;
    br::ticket.stage=2;
    auto nested=defaults::group(0,0,[&]() -> U {
        CHECK(!defaults::demand && !defaults::record && outer.stop && !br::ticket.stage);
        return defaults::request(0,0,0,0,[]() -> U {return 91;});
    });
    CHECK(nested==91 && outer.veto==14 && !outer.index && outer.wave.size()==1);
    CHECK(defaults::demand==&pending && defaults::record==&scores);
    defaults::demand=nullptr;defaults::record=nullptr;
    outer.stop=false;
    try {
        defaults::group(0,0,[&]() -> U {
            CHECK(outer.stop && !defaults::demand && !defaults::record);
            throw 1;
        });
        CHECK(false);
    } catch (int value) {CHECK(value==1 && !defaults::demand && !defaults::record);}
    defaults::batch=nullptr;
}
{
    CHECK(br::resetClock(123,310));
    CHECK(!br::resetClock(123,310) && !br::resetClock(123,311));
    br::awakened.sequence.push_back({{1,5,0,0},2});
    CHECK(br::resetClock(123,309) && br::awakened.sequence.empty());
    CHECK(br::resetClock(999,310) && br::resetClock(999,312));
}
