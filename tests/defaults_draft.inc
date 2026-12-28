// Synthetic memory only. Reuse the available_test fake image and restore its
// database pointer. No live engine objects, callbacks or pool dispatches.
{
    namespace dd=defaults::draft;
    constexpr I floorN=br::minCold, fullN=floorN*3/2, capacity=fullN+1;
    constexpr I sourceID=17, recipientID=29;
    const auto put=[](U address,auto value) { memcpy(reinterpret_cast<void*>(address),&value,sizeof value); };
    const auto space=[](size_t bytes) { return std::vector<U>((bytes+sizeof(U)-1)/sizeof(U)); };
    auto countryMem=space(sdk::rt::Market_country_type+sizeof(U));
    auto typeMem=space(sdk::rt::CGameDatabaseObject_removed+sizeof(U));
    const U host=U(countryMem.data()), typePtr=U(typeMem.data()), label=typePtr+sdk::rt::CGameDatabaseObject_key;
    const U chars=label+sdk::rt::CString_text;
    constexpr char expectedType[]="default";
    CHECK(!dd::ordinary(host));
    put(host+sdk::rt::Market_country_type,typePtr);
    memcpy(reinterpret_cast<void*>(chars),expectedType,sizeof expectedType);
    put(label+sdk::rt::AutoDefault_strLength,U(sizeof expectedType-1));
    put(label+sdk::rt::AutoDefault_strCapacity,U(sdk::rt::AutoDefault_small-1));
    CHECK(dd::ordinary(host));
    put(typePtr+sdk::rt::CGameDatabaseObject_removed,uint8_t{1});
    CHECK(!dd::ordinary(host));
    put(typePtr+sdk::rt::CGameDatabaseObject_removed,uint8_t{0});
    put(chars+sizeof expectedType-1,uint8_t{'X'});
    CHECK(!dd::ordinary(host)); // exact key including the terminator
    put(chars,U(expectedType));
    put(label+sdk::rt::AutoDefault_strCapacity,U(sdk::rt::AutoDefault_small));
    CHECK(dd::ordinary(host));
    put(label+sdk::rt::AutoDefault_strLength,U(sizeof expectedType));
    CHECK(!dd::ordinary(host));
    put(label+sdk::rt::AutoDefault_strLength,U(sizeof expectedType-1));

    auto dbMem=space(sdk::rt::TPdxRefDatabase_capacity+sizeof(U));
    auto slotMem=space(capacity*sdk::rt::TPdxRefDatabase_slot_size);
    constexpr size_t designStride=sdk::ent::CShipDesign::ship_owner_type+sizeof(I);
    auto designMem=space(capacity*designStride);
    auto stagesMem=space(2*capacity*sdk::rt::AutoDefault_stageStride);
    auto hullMem=space(capacity*(sdk::rt::CShipSize_flags+sizeof(U)));
    std::vector<U> hulls(capacity);
    std::vector<I> refList(capacity);
    const U dbPtr=U(dbMem.data()), entriesPtr=U(slotMem.data());
    const U rootPtr=image+sdk::glob::TPdxRef_CShipDesign_pDatabase;
    const U savedDb=get<U>(rootPtr);
    put(rootPtr,dbPtr);
    const U listPtr=host+sdk::ent::CCountry::ship_design_collection+sdk::ent::CShipDesignCollection::ship_design;
    put(listPtr+sdk::rt::CPdxArray_data,U(refList.data()));
    put(listPtr+sdk::rt::CPdxArray_count,fullN);
    put(dbPtr+sdk::rt::TPdxRefDatabase_slots,entriesPtr);
    put(dbPtr+sdk::rt::TPdxRefDatabase_capacity,capacity);
    const auto designAt=[&](I j){return U(designMem.data())+j*designStride;};
    const auto lastSize=[&](I j){return U(stagesMem.data())+(2*j+1)*sdk::rt::AutoDefault_stageStride+sdk::rt::CShipGrowthStage_ship_size;};
    constexpr I generation=I(sdk::rt::TPdxRef_index_mask)+1;
    for (I j=0;j<capacity;++j) {
        refList[j]=j|generation;
        hulls[j]=U(hullMem.data())+j*(sdk::rt::CShipSize_flags+sizeof(U));
        put(entriesPtr+j*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object,designAt(j));
        put(designAt(j),U(image+sdk::vt::AutoDefault_design));
        put(designAt(j)+sdk::rt::CShipDesign_id,refList[j]);
        put(designAt(j)+sdk::rt::CShipDesign_stages,U(stagesMem.data())+2*j*sdk::rt::AutoDefault_stageStride);
        put(designAt(j)+sdk::rt::AutoDefault_stageCount,I{2});
        const U dbKey=hulls[j]+sdk::rt::CGameDatabaseObject_key;
        put(dbKey+sdk::rt::AutoDefault_strLength,U{1});
        put(dbKey+sdk::rt::AutoDefault_strCapacity,U(sdk::rt::AutoDefault_small-1));
        put(dbKey+sdk::rt::CString_text,char('A'+j));
        put(lastSize(j),hulls[j]); // the earlier stage does not identify this hull
    }
    const auto checkOwn=[&](I expected) {
        dd::Owned cache{};
        const bool ok=dd::collect(host,cache);
        CHECK(ok==bool(expected));
        if (ok) CHECK(cache.size==expected);
    };
    checkOwn(fullN);
    put(lastSize(1),hulls[0]);checkOwn(fullN-1);put(lastSize(1),hulls[1]);
    put(designAt(0)+sdk::ent::CShipDesign::ship_owner_type,I{1});checkOwn(fullN-1);
    put(designAt(0)+sdk::ent::CShipDesign::ship_owner_type,I{0});
    refList[0]^=generation;checkOwn(0);refList[0]^=generation; // same slot, stale full ID
    put(lastSize(0),U{});checkOwn(0);put(lastSize(0),hulls[0]);
    put(designAt(0)+sdk::rt::AutoDefault_stageCount,I{});checkOwn(0);
    put(designAt(0)+sdk::rt::AutoDefault_stageCount,I{2});
    put(listPtr+sdk::rt::CPdxArray_count,I(maxItems+1));checkOwn(0);
    put(listPtr+sdk::rt::CPdxArray_count,I(floorN-1));checkOwn(0);
    put(listPtr+sdk::rt::CPdxArray_count,fullN);

    defaults::Window observed{};
    observed.data=U(hulls.data());observed.length=capacity;observed.index=floorN;observed.id=sourceID;
    for (I j=0;j<floorN;++j) observed.actual.push_back({{j,sourceID,0,0},j==1?4u:2u});
    auto savedHints=std::move(dd::bank);dd::bank.clear();
    dd::remember(observed);CHECK(dd::bank.empty());
    observed.ordinary=true;observed.stop=true;dd::remember(observed);CHECK(dd::bank.empty());
    observed.stop=false;observed.birthSite=true;dd::remember(observed);CHECK(dd::bank.empty());
    observed.birthSite=false;--observed.index;dd::remember(observed);CHECK(dd::bank.empty());
    ++observed.index;
    observed.actual[2].key.flag=1;observed.actual[3].draws=1;observed.actual[4].key.owner=1;
    dd::remember(observed);
    CHECK(dd::bank.size()==capacity);
    if (dd::bank.size()==capacity) {
        CHECK(dd::bank[0].source==sourceID && dd::bank[1].draws==4);
        CHECK(!dd::bank[2].draws && !dd::bank[3].draws && !dd::bank[4].draws && !dd::bank[5].draws);
        observed.actual[2].key.flag=0;observed.actual[3].draws=2;observed.actual[4].key.owner=0;
        dd::remember(observed);
        defaults::History blank{};
        defaults::Window nextDraft{};
        nextDraft.nation=host;nextDraft.hist=&blank;nextDraft.ordinary=true;
        nextDraft.id=recipientID;nextDraft.length=capacity;nextDraft.data=U(hulls.data());
        CHECK(dd::prepare(nextDraft) && nextDraft.draft.size()==floorN); // exactly 2/3
        if (nextDraft.draft.size()==floorN) {
            CHECK(nextDraft.draft[1].key.actor==recipientID && nextDraft.draft[1].draws==4);
            CHECK(nextDraft.draft[1].key.owner==0 && nextDraft.draft[1].key.flag==0);
        }
        nextDraft.draft.clear();
        put(listPtr+sdk::rt::CPdxArray_count,capacity);
        CHECK(!dd::prepare(nextDraft) && nextDraft.draft.empty()); // 48/73
        put(listPtr+sdk::rt::CPdxArray_count,floorN);
        put(hulls[0]+sdk::rt::CShipSize_flags,I(sdk::rt::AutoDefault_templateMask));
        CHECK(!dd::prepare(nextDraft) && nextDraft.draft.empty()); // below 48
        put(hulls[0]+sdk::rt::CShipSize_flags,I{});
        dd::bank[0].key[0]='X';
        CHECK(!dd::prepare(nextDraft) && nextDraft.draft.empty());
        dd::bank[0].key[0]='A';
        nextDraft.id=sourceID;
        CHECK(!dd::prepare(nextDraft) && nextDraft.draft.empty());
        nextDraft.id=recipientID;
        blank.sequence=observed.actual;
        CHECK(!dd::prepare(nextDraft) && nextDraft.draft.empty()); // a hot batch never borrows
        blank.sequence.clear();
        CHECK(dd::prepare(nextDraft) && nextDraft.draft.size()==floorN);
    }
    dd::bank=std::move(savedHints);
    put(rootPtr,savedDb);
}
{
    namespace dd=defaults::draft;
    // Prime empty, fully computed wave entries. No path below can dispatch:
    // misses either run off the tail, fall in a hole or trip the breaker.
    const auto primed=[](I count) {
        defaults::Window w{};
        w.id=37;w.mode=1;w.ordinary=w.active=w.drafting=true;
        w.wave.resize(count);
        for (I j=0;j<count;++j) {
            w.draft.push_back({{2*j,w.id,0,0},2});
            w.wave[j].spec=w.draft.back();w.wave[j].origin=100+2*j;
        }
        return w;
    };
    for (I cause=0;cause<3;++cause) {
        auto w=primed(minWave);
        Key alien=w.draft.front().key;
        if (!cause) ++alien.actor;
        if (cause==1) ++alien.owner;
        if (cause==2) ++alien.flag;
        CHECK(!dd::take(w,alien,100) && !w.active && !w.drafting && w.wave.empty());
    }
    {
        auto w=primed(minWave);
        CHECK(dd::take(w,w.draft.front().key,100)==&w.wave[0]);
        CHECK(!dd::take(w,w.draft[1].key,103)); // next cursor should be 102
        CHECK(w.next==1 && w.breaks==1 && w.wave.empty() && !w.active && !w.drafting);
    }
    {
        auto w=primed(2*minWave);
        w.streak=dd::consecutive-1;
        for (I j=0;j<minWave;++j) CHECK(dd::take(w,w.draft[j].key,100+2*j)==&w.wave[j]);
        CHECK(!w.streak);
        // A real Add falls inside a hole: discard, advance only beyond
        // smaller ordinals, wait for another true Add instead of guessing.
        CHECK(!dd::take(w,{2*minWave-1,w.id,0,0},100+2*minWave));
        CHECK(w.broken && w.active && w.drafting && w.next==minWave && w.breaks==1 && w.wave.empty());
    }
    for (I cause=0;cause<2;++cause) {
        auto w=primed(2*minWave);
        if (cause) w.streak=dd::consecutive-1;
        else w.breaks=dd::maxBreaks-1;
        CHECK(!dd::take(w,{1,w.id,0,0},100));
        CHECK(w.broken && !w.active && !w.drafting && w.wave.empty() && !w.planned);
    }
}
