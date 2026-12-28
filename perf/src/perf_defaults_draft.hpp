// Only a hint about ordering and branch length, never a design, a role
// or a gameplay decision. Only the tick thread touches these structures.
namespace draft {
constexpr I maxBreaks=4, consecutive=2;
struct Hint { I source{},draws{},length{}; char key[96]{}; };
// Match the database name as well as the ordinal. Never keep a game
// address in the draft bank, even across loads at the same date.
bool identify(U hull,Hint& key) noexcept {
    __try {
        if (!hull) return false;
        const U k=hull+sdk::rt::CGameDatabaseObject_key;
        const U n=get<U>(k,sdk::rt::AutoDefault_strLength), cap=get<U>(k,sdk::rt::AutoDefault_strCapacity);
        if (!n || n>cap || n>=sizeof key.key) return false;
        const U s=k+sdk::rt::CString_text;
        const U ptr=cap<sdk::rt::AutoDefault_small?s:get<U>(s);
        if (!ptr || get<char>(ptr,n)) return false;
        memcpy(key.key,(const void*)ptr,n);
        key.length=I(n);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
std::vector<Hint> bank;
Count accepted{},issued{},rejoins{},breaks{};

bool ordinary(U country) noexcept {
    __try {
        constexpr char label[]="default";
        const U type=get<U>(country,sdk::rt::Market_country_type);
        if (!type || get<uint8_t>(type,sdk::rt::CGameDatabaseObject_removed)) return false;
        const U k=type+sdk::rt::CGameDatabaseObject_key;
        const U n=get<U>(k,sdk::rt::AutoDefault_strLength), cap=get<U>(k,sdk::rt::AutoDefault_strCapacity);
        if (n!=sizeof label-1 || n>cap) return false;
        const U s=k+sdk::rt::CString_text;
        const U ptr=cap<sdk::rt::AutoDefault_small?s:get<U>(s);
        return ptr && !memcmp((const void*)ptr,label,sizeof label);
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Owned {
    U hulls[maxItems];
    I size{};
    bool contains(U hull) const {
        for (I i=0;i<size;++i) if (hulls[i]==hull) return true;
        return false;
    }
};
// Intersect with ships already registered to this country. Require the
// actual last stage's exact size, not just a class or a size multiplier.
// Only read the collection; no second call to the scripted eligibility test.
bool collect(U country,Owned& own) noexcept {
    __try {
        const U refs=country+sdk::ent::CCountry::ship_design_collection+sdk::ent::CShipDesignCollection::ship_design;
        const I n=get<I>(refs,sdk::rt::CPdxArray_count);
        const U ids=get<U>(refs,sdk::rt::CPdxArray_data);
        const U db=get<U>(image,sdk::glob::TPdxRef_CShipDesign_pDatabase);
        if (!db || !ids || n<repeat::minCold || n>maxItems) return false;
        const U slots=get<U>(db,sdk::rt::TPdxRefDatabase_slots);
        const I count=get<I>(db,sdk::rt::TPdxRefDatabase_capacity);
        if (!slots || count>sdk::rt::TPdxRef_index_mask+1) return false;
        for (I j=0;j<n;++j) {
            const I id=get<I>(ids,j*sizeof(I));
            const I ix=id&sdk::rt::TPdxRef_index_mask;
            if (ix>=count) return false;
            const U d=get<U>(slots,ix*sdk::rt::TPdxRefDatabase_slot_size+sdk::rt::TPdxRefDatabase_slot_object);
            if (!d || get<U>(d)!=image+sdk::vt::AutoDefault_design || get<I>(d,sdk::rt::CShipDesign_id)!=id) return false;
            if (get<I>(d,sdk::ent::CShipDesign::ship_owner_type)) continue;
            const U stages=get<U>(d,sdk::rt::CShipDesign_stages);
            const I m=get<I>(d,sdk::rt::AutoDefault_stageCount);
            if (!m || m>64 || !stages) return false;
            const U hull=get<U>(stages+(m-1)*sdk::rt::AutoDefault_stageStride,sdk::rt::CShipGrowthStage_ship_size);
            if (!hull) return false;
            if (!own.contains(hull)) own.hulls[own.size++]=hull;
        }
        return own.size>=repeat::minCold;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void remember(const Window& w) noexcept {
    if (w.stop || w.birthSite || !w.ordinary || w.actual.size()<repeat::minCold || w.actual.size()!=w.index) return;
    if (bank.size()!=w.length) {
        try { bank.assign(w.length,Hint{}); } catch(...) {bank.clear();return;}
    }
    for (const auto& p:w.actual) {
        if (p.key.owner || p.key.actor!=w.id) break;
        if (p.key.index>=bank.size() || p.key.flag) continue;
        // Only native Add requests enter actual, even on a speculative miss.
        auto& h=bank[p.key.index];
        h={};
        if ((p.draws==2 || p.draws==4) && identify(hullAt(w,p.key.index),h)) {
            h.source=w.id;h.draws=p.draws;
        }
    }
}
bool prepare(Window& w) noexcept {
    if (!w.ordinary || !w.hist->sequence.empty() || bank.size()!=w.length) return false;
    Owned own;
    if (!collect(w.nation,own)) return false;
    auto& order=w.draft;
    try {
        order.reserve(own.size);
        for (I i=0;i<w.length;++i) {
            const auto& hint=bank[i];
            const U hull=hullAt(w,i);
            if (!hull || !own.contains(hull)) continue;
            Hint current{};
            if (!hint.draws || hint.source==w.id || !identify(hull,current) ||
                hint.length!=current.length || memcmp(hint.key,current.key,hint.length) ||
                (get<I>(hull,sdk::rt::CShipSize_flags)&sdk::rt::AutoDefault_templateMask)) {
                // A previously unseen neighbour may replace its predecessor
                // (e.g. alternative colony hulls). Require an actual Add for
                // the last known hull before launching the next wave.
                if (order.size()>1) order[order.size()-2].boundary=true;
                continue;
            }
            order.push_back({{i,w.id,0,0},hint.draws});
        }
    } catch (...) {order.clear();return false;}
    // Small or atypical rosters do not amortize an abandoned suffix.
    if (order.size()<repeat::minCold || order.size()*3<own.size*2) {
        order.clear();return false;
    }
    return true;
}
void leave(Window& w) {
    clear(w);
    w.drafting=false;
    if (w.mode!=2) w.active=false;
}
// The monotone database ordinal is the only search key. Verify *all*
// Add inputs and the live random cursor again before transferring ownership.
Item* take(Window& w,const Key& key,I origin) {
    auto& v=w.draft;
    auto& i=w.next;
    if (w.stop || !w.active || !w.drafting) return nullptr;
    if (key.actor!=w.id || key.owner || key.flag) {leave(w);return nullptr;}
    if (i>=v.size()) {leave(w);return nullptr;}
    if (!w.wave.empty() && i>=w.ordinal && i-w.ordinal<w.wave.size()) {
        auto& item=w.wave[i-w.ordinal];
        if (item.spec.key==key && item.origin==origin) {
            ++i;
            if (i-w.ordinal>=minWave) w.streak=0;
            return &item;
        }
        // A changed list or extra name draws: discard *all* unused objects.
        // Never shift a computed result to a different random position.
        clear(w);
        w.broken=true;
        ++w.breaks;
        if (w.stop || ++w.streak>=consecutive || w.breaks>=maxBreaks) {leave(w);return nullptr;}
    }
    while (i<v.size() && v[i].key.index<key.index) ++i;
    if (i+minWave>v.size()) {leave(w);return nullptr;}
    if (!(v[i].key==key)) return nullptr;
    // Leave short islands to the engine and try again after the boundary.
    for (I j=i;j+1<i+minWave;++j) if (v[j].boundary) return nullptr;
    if (!prepareWave(w,i,origin)) {leave(w);return nullptr;}
    w.planned+=I(w.wave.size());
    if (w.broken) {++w.rejoins;w.broken=false;}
    ++i;
    return &w.wave.front();
}
void publish(const Window& w) {
    if (!w.planned) return;
    accepted.fetch_add(w.draftUsed,std::memory_order_relaxed);
    issued.fetch_add(w.planned,std::memory_order_relaxed);
    rejoins.fetch_add(w.rejoins,std::memory_order_relaxed);
    breaks.fetch_add(w.breaks,std::memory_order_relaxed);
}
} // namespace draft
