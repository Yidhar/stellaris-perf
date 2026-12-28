// Keep a very narrow initialization history, separate from daily updates.
// A successful grant records only the real Add inputs. Never dispatch while
// inside a nested grant effect. The two direct sites must match its caller.
namespace repeat {
enum Kind : I { Daily, Grant, InitTech, Final, Other };
Count learned{},direct{},birthAdopted{},fedAdopted{},refused{};

struct Frame {
    I id{},day{},seed{},size{},rng{},mode{},ndyn{},tokens[3]{},suffix[80]{};
    bool operator==(const Frame& b) const {
        // Explicit RNG continuity is required between InitTech and Final
        // only. Real draws between the other calls are intentional.
        return id==b.id && day==b.day && seed==b.seed && mode==b.mode &&
               ndyn==b.ndyn && !memcmp(tokens,b.tokens,sizeof tokens) &&
               size==b.size && !memcmp(suffix,b.suffix,size*sizeof(I));
    }
};
struct Ticket {
    Frame tag{};
    History plan;
    I stage{};
    void clear(){stage=0;plan.sequence.clear();}
};
Ticket ticket;
History fed[128];
inline Kind kind(U ret) {
    if (caller(ret,sdk::site::AutoDefault_Daily)) return Daily;
    if (caller(ret,sdk::site::AutoDefault_BirthGive)) return Grant;
    if (caller(ret,sdk::site::AutoDefault_BirthTech)) return InitTech;
    if (caller(ret,sdk::site::AutoDefault_BirthFinal)) return Final;
    return Other;
}
inline bool allowed(I stage,Kind k,bool matches,bool continuous) {
    return (k==Grant) || (matches && ((k==InitTech && stage==2) ||
           (k==Final && stage==3 && continuous)));
}
// Fingerprint the enclosing creation, not just ResearchAllTechs, which can
// also run via a console call unrelated to creating a country.
bool stack(Kind k,U ret,Frame& out) {
    void* pcs[112]{};
    const auto n=CaptureStackBackTrace(0,112,pcs,nullptr);
    if (!n || n==112) return false;
    U r[112];unsigned count=0;
    for (unsigned i=0;i<n;i++){
        U pc=U(pcs[i]);
        if (pc-image<sdk::rt::AutoDefault_imageSize) r[count++]=pc;
    }
    if (!count || r[0]!=ret) return false;
    auto init=[](U pc){return pc==image+sdk::site::AutoDefault_BirthTechInit+sdk::rt::AutoDefault_BirthTechInitBytes;};
    I pos=1;
    if (k==Grant) {
        while (pos<count && !caller(r[pos],sdk::site::AutoDefault_BirthTechEvent)) ++pos;
        if (pos==count) return false;
        ++pos;
    }
    if (k!=Final) {
        if (pos+2>=count || !init(r[pos]) || !caller(r[pos+1],sdk::site::AutoDefault_BirthModules)) return false;
        pos+=2;
    }
    if (count<=pos || count-pos>80) return false;
    for (;pos<count;pos++) out.suffix[out.size++]=I(r[pos]-image);
    return true;
}
// A new country has not selected its final personality. The supported
// state is specifically the initialized NullObject with its canonical
// default weapon. A null pointer or an arbitrary empty key is not enough.
bool initial(U nation,Frame& out) noexcept {
    __try {
        const U person=get<U>(nation,sdk::rt::AutoDefault_personality);
        if (!person || person!=get<U>(image,sdk::glob::AutoDefault_BirthNullPersonality) ||
            !get<uint8_t>(image,sdk::glob::AutoDefault_BirthPersonalityReady) ||
            get<U>(person)!=image+sdk::vt::AutoDefault_BirthPersonality ||
            get<I>(person,sdk::rt::AutoDefault_BirthPersonalityId)!=UINT32_MAX ||
            get<U>(person,sdk::rt::CGameDatabaseObject_key+sdk::rt::AutoDefault_strLength) ||
            !get<U>(nation,sdk::rt::AutoDefault_pref)) return false;
        const auto lex=default_token::inspect(image,nation);
        if (!lex.ok() || lex.next!=readI(image+sdk::glob::CStaticLexer_Instance+sdk::rt::CStaticLexer_built) ||
            !get<U>(image+sdk::glob::CStaticLexer_Instance,sdk::rt::CStaticLexer_entries)) return false;
        const char* name=(const char*)(image+sdk::glob::AutoDefault_BirthDefaultWeapon);
        default_token::Key fallback{};
        fallback.ptr=person+sdk::rt::AutoDefault_personaKey;
        if (default_token::detail::probe(fallback,get<U>(image+sdk::glob::CStaticLexer_Instance,sdk::rt::AutoDefault_root),
                                        lex.next,lex.locale)!=default_token::hit || strcmp(fallback.text,name)) return false;
        for(I i=0;i<3;i++) {
            if(strcmp(lex.keys[i].text,name)) return false;
            out.tokens[i]=lex.keys[i].id;
        }
        out.ndyn=lex.ndyn;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline bool samePlan(const std::vector<Prediction>& a,const std::vector<Prediction>& b) {
    if (a.size()!=b.size()) return false;
    for (size_t i=0;i<a.size();++i) if (!(a[i].key==b[i].key)) return false;
    return true;
}
inline bool singleOwner(const std::vector<Prediction>& a,I id) {
    if (a.size()<minWave) return false;
    for (const auto& row:a) if (row.key.owner || row.key.actor!=id || row.key.flag ||
        (row.draws!=1 && row.draws!=2)) return false;
    return true;
}
struct Chain {
    Kind site{Daily};
    Frame key{};
    I stage{};
    bool released{};
    bool enter(Window& w,U ret) {
        key.id=w.id;key.day=w.day;key.seed=w.state;key.mode=w.mode;key.rng=counter();
        if (!stack(site,ret,key) || !initial(w.nation,key)) return false;
        const bool matches=ticket.stage && key==ticket.tag;
        if (!allowed(ticket.stage,site,matches,key.rng==ticket.tag.rng)) return false;
        if (site==Grant) {
            stage=matches && ticket.stage==1 ? 2 : 1;
            w.mode=0;
        } else stage=site==InitTech?3:4;
        return true;
    }
    void finish(Window& w) {
        const auto& items=w.actual;
        Frame post=key;
        if (!ticket.stage && stage>1) return;
        if (w.stop || failed || !singleOwner(items,w.id) || !initial(w.nation,post) ||
            !(post==key) || seed()!=key.seed || (stage>1 && !samePlan(ticket.plan.sequence,items))) return;
        if (site==Grant) learned.fetch_add(1,std::memory_order_relaxed);
        else {direct.fetch_add(1,std::memory_order_relaxed);birthAdopted.fetch_add(w.adopted,std::memory_order_relaxed);}
        if (stage!=4) {
            ticket.plan.sequence.swap(w.actual);
            ticket.tag=key;ticket.tag.rng=counter();
            ticket.stage=stage;released=true;
        }
    }
    ~Chain() {if (site!=Daily && !released) ticket.clear();}
};
constexpr I minCold=48;
History awakened;
Count coldAwake{};
bool isAwakened(U actor) noexcept {
    // Compare the database key, not the localized name or a country slot.
    // No script query and no lookup that might create a dynamic token.
    __try {
        static constexpr char key[]="awakened_fallen_empire";
        const U type=get<U>(actor,sdk::rt::Market_country_type);
        if (!type || get<uint8_t>(type,sdk::rt::CGameDatabaseObject_removed)) return false;
        const U raw=type+sdk::rt::CGameDatabaseObject_key;
        const U n=get<U>(raw,sdk::rt::AutoDefault_strLength);
        const U c=get<U>(raw,sdk::rt::AutoDefault_strCapacity);
        if (n!=sizeof(key)-1 || c<n || c<sdk::rt::AutoDefault_small) return false;
        const U text=get<U>(raw,sdk::rt::CString_text);
        return text && !memcmp((const void*)text,key,sizeof key);
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
bool home(const Prediction& entry,I id) {
    return entry.key.actor==id && !entry.key.owner && !entry.key.flag &&
        (entry.draws==1 || entry.draws==2 || entry.draws==4);
}
void remember(const Window& w) noexcept {
    if (w.birthSite || w.stop || w.actual.size()<minCold || !w.realHostAwake) return;
    size_t limit=0;
    while(limit<w.actual.size() && home(w.actual[limit],w.id))++limit;
    if (limit<minCold) return;
    try {
        awakened.sequence.assign(w.actual.begin(),w.actual.begin()+limit);
        awakened.id=w.id;
        awakened.day=w.day;
    } catch(...) {awakened.sequence.clear();}
}
// Do not let another country's list decide which hull is built. Wait for
// the actual 48th native Add and require an identical prefix (also the
// observed branch counts). The database is immutable during the fitting.
bool match(const History& donor,const Window& w,const Key& k) noexcept {
    if (!w.realHostAwake || donor.id==w.id || donor.day>w.day ||
        donor.sequence.size()<minCold || donor.sequence.size()>maxItems ||
        w.actual.size()!=minCold-1 || k.actor!=w.id || k.owner || k.flag) return false;
    for(I j=0;j<minCold;j++) {
        const auto& old=donor.sequence[j];
        const auto& now=j==minCold-1?k:w.actual[j].key;
        if (!home(old,donor.id) || now.actor!=w.id || now.owner || now.flag ||
            old.key.index!=now.index || (j<minCold-1 && old.draws!=w.actual[j].draws)) return false;
    }
    return true;
}
bool usePrior(Window& w,const Key& k) noexcept {
    if (w.birthSite || !w.hist->sequence.empty() || !match(awakened,w,k)) return false;
    try {
        auto& v=w.hist->sequence;
        v=awakened.sequence;
        // Rewrite only the executing country. No object, seed or decision
        // from the donor can be published into the receiving country.
        for(auto& p:v) p.key.actor=w.id;
    } catch(...) {w.hist->sequence.clear();return false;}
    return true;
}

void storeFederation(const Window& w) noexcept {
    if (w.stop || w.birthSite) return;
    const auto& a=w.actual;
    size_t i=0;
    while(i<a.size() && a[i].key.owner!=1) ++i;
    if(i==a.size())return;
    const I actor=a[i].key.actor;
    auto& plan=fed[actor%128];
    size_t j=i;
    while(j<a.size() && a[j].key.owner==1 && a[j].key.actor==actor)++j;
    if(j-i<minWave || j-i>maxItems)return;
    try {
        plan.sequence.assign(a.begin()+i,a.begin()+j);plan.id=actor;plan.day=w.day;
    }catch(...){plan.sequence.clear();}
}
bool borrow(Window& w,I pos,const Key& current) noexcept {
    if (w.birthSite || current.owner!=1 ||
        !w.hist->sequence.empty() || w.actual.size()!=pos) return false;
    auto& donor=fed[current.actor%128];
    // The current Add must already prove this is not a small batch.
    // Do not count any not-yet-enumerated hulls toward the cutoff.
    if (donor.id!=current.actor || donor.day>w.day || donor.sequence.size()<minWave ||
        pos+1<minCold ||
        donor.sequence.size()+pos>maxItems || !(donor.sequence.front().key==current)) return false;
    try {
        auto& v=w.hist->sequence;
        v=w.actual;v.insert(v.end(),donor.sequence.begin(),donor.sequence.end());
    }catch(...){w.hist->sequence.clear();return false;}
    return true;
}
void clear() {
    ticket.clear();
    awakened.sequence.clear();
    for(auto& p:fed) p.sequence.clear();
}
// No pointers survive. Invalidate donor lists on a changed world seed,
// a rewind or a discontinuity, including a return through the load menu.
inline bool resetClock(I game,I today) noexcept {
    static I lastGame{},lastDay{};
    const bool reset=!today || lastGame!=game || today<lastDay || today-lastDay>1;
    lastGame=game;lastDay=today;
    if (reset) clear();
    return reset;
}
} // namespace repeat
