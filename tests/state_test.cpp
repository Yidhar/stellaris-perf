// No game or device: feed the real service simulated load events and a monotonic clock.
#include "perf_tweaks.hpp"
#include "perf_state.hpp"
#include "perf_resource_retry.hpp"
#include "perf_retry.hpp"
#include <cstdio>
#include <cstdarg>
#include <vector>
#include <cstdlib>

namespace {
std::vector<std::string> lines;
int checks;
void check(bool condition,int line) {
    ++checks;
    if (!condition) { std::fprintf(stderr,"state_test failed at %d\n",line); std::exit(1); }
}
#define CHECK(x) check((x),__LINE__)
bool has(const char* text){return !lines.empty() && lines.back().find(text)!=std::string::npos;}
}
void perf::Log(const char* fmt,...) {
    char text[8192];
    va_list args;
    va_start(args,fmt);
    int n=std::vsnprintf(text,sizeof text,fmt,args);
    va_end(args);
    CHECK(n>0 && size_t(n)<sizeof(text));
    lines.emplace_back(text);
}
int main() {
    using namespace perf::state;
    perf::Settings s;
    s.ship_override_span=0; // explicitly test both arms, irrespective of package defaults
    SetDisplayReader(ReadDisplays);
    Service(s,1000);
    CHECK(lines.empty());
    auto load=[](uintptr_t a){
        for (int i=0;i<3;i++) ObserveGame(1,a);
    };
    load(10);Service(s,1001);
    CHECK(lines.size()==1 && has("load=1") && has("locked=0 partial=0 waiting=0") && has("normal="));
    Service(s,301001);
    CHECK(lines.size()==1);
    Note(Id::MeshThread,Level::Waiting,"thread");
    Service(s,601000);
    CHECK(lines.size()==1);
    Service(s,601001);
    CHECK(lines.size()==2 && has("waiting=1[mesh_instances(thread#1)]"));
    Note(Id::MeshThread,Level::Waiting,"thread");
    Service(s,901001);
    CHECK(lines.size()==2); // same reason, count only
    Clear(Id::MeshThread);
    Service(s,1201001);
    CHECK(lines.size()==3 && has("waiting=0"));
    Note(Id::NodeLimit,Level::Partial,"full48");
    Note(Id::NodesDelegate,Level::Partial,"unhooked");
    Note(Id::NodesGate,Level::Partial,"probes");
    Note(Id::TargetWake,Level::Locked,"pool");
    Note(Id::Override,Level::Locked,"mismatch");
    Note(Id::AiLimit,Level::Partial,"class_limit");
    Note(Id::AiInstall,Level::Locked,"entry");
    Note(Id::Species,Level::Locked,"sig");
    Note(Id::Modifier,Level::Locked,"install");
    Note(Id::Utility,Level::Locked,"rng");
    Note(Id::Aura,Level::Locked,"verification");
    Note(Id::SimPF,Level::Locked,"sail");
    Note(Id::MicroCarrier,Level::Locked,"bits");
    Note(Id::MicroParticipant,Level::Locked,"key");
    ObserveGame(0,0);
    Service(s,1501001);
    CHECK(lines.size()==3);
    load(10);Service(s,1501002);
    CHECK(lines.size()==4 && has("load=2") && has("combat_target_wake(pool#1)"));
    CHECK(has("modifier_cascade_gate(unhooked#1+probes#1+full48#1)"));
    CHECK(has("ai_weight_cache(entry#1+class_limit#1)") && has("carrier_full_fastpath(bits#1)"));
    CHECK(has("aura_fleet_chunk(verification#1)") && has("sim_prefetch(sail#1)"));
    CHECK(!has("ship_override_span(mismatch"));
    s.ship_override_span=1;
    SetDisplayReader(+[](Status& a,Status& b) noexcept {a={Level::Waiting,"latency",2};b={Level::Locked,"foreign",1};});
    load(11);Service(s,1501003);
    CHECK(has("load=3") && has("ship_override_span(mismatch#1)") && has("scene_thread(foreign#1)"));
    CHECK(has("galaxy_decouple(latency#2)") && !has("unlinked"));
    Service(s,1801003);CHECK(lines.size()==5);
    // An independent enable recovery must not clear a fault in the permanent path.
    s.craft_display=1; s.turret_store=1; s.craft_exhaust=1;
    s.ship_combat_only=2; s.participant_empty_build=2;
    Note(Id::ShipBody,Level::Locked,"verify_body_hook");
    Note(Id::Flock,Level::Locked,"craft_fault");
    Note(Id::FlockEnable,Level::Locked,"enable");
    Note(Id::Turret,Level::Locked,"walk_fault");
    Note(Id::TurretEnable,Level::Locked,"mesh_pass");
    Note(Id::MeshRest,Level::Waiting,"map");
    Note(Id::ExhaustRest,Level::Waiting,"graphics");
    Note(Id::ExhaustThread,Level::Waiting,"worker");
    Note(Id::ExhaustFilm,Level::Waiting,"instance");
    Note(Id::PinDevice,Level::Waiting,"device");
    Note(Id::Format,Level::Partial,"format_selftest");
    Clear(Id::FlockEnable);Clear(Id::TurretEnable);
    Service(s,2101003);
    CHECK(has("craft_display(craft_fault#1)") && has("turret_store(walk_fault#1)"));
    CHECK(has("ship_combat_only(verify_body_hook#1)") && has("participant_empty_build(key#1+verify_body_hook#1)"));
    CHECK(has("mesh_instances(map#1)") && has("craft_exhaust(instance#1+worker#1+graphics#1)"));
    CHECK(has("galaxy_pin_batch(device#1)") && has("save_fast_format(format_selftest#1)"));
    Clear(Id::ExhaustThread);Clear(Id::PinDevice);Clear(Id::ExhaustRest);
    Note(Id::ExhaustFilm,Level::Partial,"layers");
    Note(Id::ExhaustEvent,Level::Partial,"emitter");
    Note(Id::MeshPair,Level::Partial,"shader");
    Note(Id::GalaxyShader,Level::Locked,"compile");
    Service(s,2401003);
    CHECK(has("galaxy_decouple(compile#1+latency#2)") && has("mesh_instances(shader#1+map#1)"));
    CHECK(has("craft_exhaust(layers#2+emitter#1)") && !has("worker#"));
    s.craft_exhaust=0;
    Note(Id::ExhaustDrain,Level::Waiting,"pending_game_thread_ack");
    Service(s,2701003);
    CHECK(has("craft_exhaust_drain(pending_game_thread_ack#1)"));
    Clear(Id::ExhaustDrain);
    Service(s,3001003);
    CHECK(!has("craft_exhaust_drain"));
    ObserveGame(0,0);Note(Id::LoadObserver,Level::Locked,"no_load_hooks");
    Service(s,2401004);
    CHECK(has("load=0") && has("load_observer(no_load_hooks#1)"));
    using perf::resource::Retry;
    for (bool shader : {false,true}) {
        Retry state;
        uint64_t at=10;
        for (int i=0;i<3;i++){
            CHECK(state.due(at));
            CHECK(shader ? state.shaderFail(at) : state.fail(at));
            at += shader ? (i==0?5000:i==1?20000:60000):(i==0?2000:i==1?8000:30000);
            CHECK(!state.due(at-1) && state.due(at));
        }
        CHECK(!(shader?state.shaderFail(at):state.fail(at)));
        CHECK(state.exhausted() && !state.due(UINT64_MAX));
        state.reset();CHECK(!state.exhausted() && state.due(at));
    }
    // Real publisher, reader and owner retry tier. No live engine, display
    // objects or sleeps. Do not change the five-minute service cadence.
    for (unsigned i=0; i<unsigned(Id::Count); ++i) At(Id(i)).level.store(Level::Normal);
    perf::Settings defaults;
    CHECK(defaults.fleet_sources==1 && defaults.decision_prefix==1 && defaults.bypass_access_once==1);
    SetDisplayReader(ReadDisplays);
    galaxyDisplay.Reset();
    systemDisplay.Reset();
    load(12);
    uint64_t ms=4000000;
    Service(defaults,ms);
    CHECK(has("locked=0 partial=0 waiting=0 paused=0") && !has("unlinked"));
    CHECK(has("sim_prefetch_sail") && has("ship_override_span") && has("design_defaults_parallel") && has("galaxy_pin_batch"));
    CHECK(has("fleet_sources") && has("decision_prefix") && has("bypass_access_once"));
    auto at=lines.size();
    auto report=[&]{ ms+=300000; Service(defaults,ms); };
    perf::retry::Backoff clock;
    char temporary[]="display: secondary Present (0x80004005)";
    galaxyDisplay.Fail(temporary,clock.Fail(0));
    temporary[0]=0;
    Service(defaults,ms+299999);
    CHECK(lines.size()==at);
    report();
    CHECK(lines.size()==at+1 && has("waiting=1[galaxy_decouple(present#1:retry=2s)]"));
    report();
    CHECK(lines.size()==at+1);
    uint64_t now=2000;
    for(unsigned tier : {4u,8u,16u,32u,60u}) {
        const auto prev=lines.size();
        galaxyDisplay.Fail("display: secondary Present",clock.Fail(now));
        now+=tier*1000;
        report();
        CHECK(lines.size()==prev+1 && has(("retry="+std::to_string(tier)+"s").c_str()));
    }
    galaxyDisplay.Pause(true);
    systemDisplay.Pause(false);
    report();
    CHECK(has("paused=2[galaxy_decouple(occluded#") && has("scene_thread(window_hidden#") && has("waiting=0"));
    galaxyDisplay.Resume();
    systemDisplay.Fail("another thread uses the engine's context");
    systemDisplay.Pause(true);
    systemDisplay.Resume();
    report();
    CHECK(has("locked=1[scene_thread(foreign_context#") && has("paused=0"));
    systemDisplay.Reset();
    systemDisplay.Fail("the system is short of memory",4);
    galaxyDisplay.Fail("display: latency timeout (0x887A0027)",16);
    report();
    CHECK(has("latency_timeout") && has("scene_thread(memory#1:retry=4s)") && has("waiting=2"));
    systemDisplay.Resume();
    galaxyDisplay.Fail("unsupported back buffer");
    galaxyDisplay.Resume();
    report();
    CHECK(has("locked=1[galaxy_decouple(") && has("waiting=0") && !has("unlinked"));
    galaxyDisplay.Reset();
    Check(Id::FleetSources,false,"gateway_hook");
    Check(Id::BypassAccess,false,"fleet_hooks");
    BypassProof(false,false,false);
    CHECK(Read(Id::BypassGuards).level==Level::Normal);
    Check(Id::DecisionPrefix,false,"not_prepared");
    report();
    CHECK(has("locked=4[") && has("military_border_sources(gateway_hook#1)") && has("fleet_sources(gateway_hook#1)") && has("decision_prefix(not_prepared#1)") && has("bypass_access_once(fleet_hooks#1)"));
    Note(Id::FleetSources,Level::Locked,"write_mismatch");
    Note(Id::DecisionPrefix,Level::Locked,"answer_mismatch");
    Note(Id::BypassAccess,Level::Locked,"write_mismatch");
    report();
    CHECK(has("fleet_sources(write_mismatch#2)") && has("decision_prefix(answer_mismatch#2)") && has("bypass_access_once(write_mismatch#2)"));
    defaults.fleet_sources=defaults.decision_prefix=defaults.bypass_access_once=0;
    report(); CHECK(has("locked=1[military_border_sources(write_mismatch#2)]"));
    defaults.military_border_sources=0;
    report(); CHECK(has("locked=0") && !has("write_mismatch"));
    defaults.military_border_sources=1;
    defaults.fleet_sources=defaults.decision_prefix=defaults.bypass_access_once=1;
    report(); CHECK(has("locked=4") && has("write_mismatch"));
    Clear(Id::FleetSources);Clear(Id::DecisionPrefix);Clear(Id::BypassAccess);
    BypassProof(true,false,false);
    report(); CHECK(has("locked=0 partial=1[bypass_access_once(paired_wormhole_guard#1)]") && !has("closed_borders_guard"));
    defaults.bypass_access_once=0;
    report(); CHECK(has("partial=0") && !has("paired_wormhole_guard"));
    defaults.bypass_access_once=1;
    Clear(Id::BypassGuards);
    BypassProof(true,true,false);
    report(); CHECK(has("locked=0 partial=1[bypass_access_once(closed_borders_guard#2)]"));
    Note(Id::BypassAccess,Level::Locked,"write_mismatch");
    report(); CHECK(has("locked=1[bypass_access_once(write_mismatch#3+closed_borders_guard#2)] partial=0"));
    Clear(Id::BypassAccess); Clear(Id::BypassGuards);
    BypassProof(true,true,true);
    report(); CHECK(has("locked=0 partial=0 waiting=0 paused=0"));
    Dependency(Id::AiContext,false,"ai_context_off");
    Dependency(Id::AiContext,false,"ai_context_off");
    report();CHECK(has("waiting=5") && has("star_sources(ai_context_off#1)") &&
                   has("military_border_sources(ai_context_off#1)"));
    Dependency(Id::AiContext,true,"ai_context_off");
    Dependency(Id::FleetVerify,false,"gateway_verify");
    report();CHECK(has("waiting=3") && has("failed_path_proof(gateway_verify#1)") && !has("ai_context_off"));
    Dependency(Id::FleetVerify,true,"gateway_verify");
    CHECK(defaults.design_defaults_parallel==1);
    Note(Id::DefaultsCooldown,Level::Waiting,"pool_offline_30d");
    report(); CHECK(has("locked=0 partial=0 waiting=1[design_defaults_parallel(pool_offline_30d#1)]"));
    const auto beforeRepeat=lines.size();
    report(); CHECK(lines.size()==beforeRepeat);
    Clear(Id::DefaultsCooldown);
    report(); CHECK(has("locked=0 partial=0 waiting=0 paused=0"));
    Note(Id::DefaultsCooldown,Level::Waiting,"pool_busy_30d");
    report(); CHECK(has("waiting=1[design_defaults_parallel(pool_busy_30d#2)]"));
    defaults.design_defaults_parallel=0;
    report(); CHECK(has("waiting=0") && !has("pool_busy_30d"));
    defaults.design_defaults_parallel=1;
    Note(Id::Defaults,Level::Locked,"failed_see_batch_log");
    report(); CHECK(has("locked=1[design_defaults_parallel(failed_see_batch_log#1+pool_busy_30d#2)] partial=0 waiting=0"));
    Clear(Id::DefaultsCooldown);
    report(); CHECK(has("locked=1[design_defaults_parallel(failed_see_batch_log#1)] partial=0 waiting=0"));
    Clear(Id::Defaults);
    CHECK(defaults.opinion_prefix==1 && defaults.star_sources==1 && defaults.military_border_sources==1);
    CHECK(defaults.failed_path_proof==1 && defaults.name_id_guard && defaults.variable_names==1 && defaults.wide_flags==1);
    defaults.opinion_prefix=defaults.star_sources=defaults.military_border_sources=2;
    defaults.failed_path_proof=defaults.variable_names=2;
    report(); CHECK(has("locked=0 partial=0 waiting=0 paused=0"));
    defaults.trigger_eval=2;
    report(); CHECK(has("waiting=1[opinion_prefix(requires_trigger_eval_1#1)]"));
    defaults.trigger_eval=1; defaults.profile=true;
    report(); CHECK(has("waiting=1[opinion_prefix(profile#1)]"));
    Note(Id::OpinionPrefix,Level::Locked,"answer_or_proof_mismatch");
    report(); CHECK(has("locked=1[opinion_prefix(answer_or_proof_mismatch#1+profile#1)]"));
    defaults.profile=false;
    report(); CHECK(has("locked=1[opinion_prefix(answer_or_proof_mismatch#1)]"));
    defaults.opinion_prefix=0;
    report(); CHECK(!has("answer_or_proof_mismatch"));
    defaults.opinion_prefix=1;
    report(); CHECK(has("answer_or_proof_mismatch"));
    Clear(Id::OpinionPrefix);
    Check(Id::Trigger,false,"hook_or_layout");
    report(); CHECK(has("locked=2[") && has("opinion_prefix(hook_or_layout#1)"));
    Clear(Id::Trigger);
    RouteModes(0,1,0);
    report(); CHECK(has("waiting=1[military_border_sources(requires_gateway_index_1#1)]"));
    RouteModes(1,2,0);
    report(); CHECK(has("waiting=1[military_border_sources(gateway_prune_verify#1)]"));
    RouteModes(1,1,1);
    report(); CHECK(has("waiting=2[") && has("military_border_sources(gateway_profile#1)") &&
                    has("failed_path_proof(gateway_profile#1)"));
    RouteModes(1,1,0);
    Dependency(Id::ProofFleetVerify,false,"fleet_verify");
    report(); CHECK(has("waiting=1[failed_path_proof(fleet_verify#1)]"));
    Dependency(Id::ProofFleetVerify,true,"fleet_verify");
    Dependency(Id::ScriptProfiler,false,"script_profiler");
    report(); CHECK(has("waiting=4[") && has("opinion_prefix(script_profiler#1)"));
    Dependency(Id::ScriptProfiler,true,"script_profiler");
    Note(Id::StarSources,Level::Locked,"write_mismatch");
    Note(Id::MilitaryBorder,Level::Locked,"route_mismatch");
    Note(Id::FailedPath,Level::Locked,"findpath_succeeded");
    report(); CHECK(has("locked=3[") && has("star_sources(write_mismatch#1)") &&
                    has("military_border_sources(route_mismatch#1)") && has("failed_path_proof(findpath_succeeded#1)"));
    Clear(Id::StarSources);Clear(Id::MilitaryBorder);Clear(Id::FailedPath);
    Note(Id::NameGuard,Level::Locked,"fingerprint");
    report(); CHECK(has("locked=3[") && has("wide_flags(fingerprint#1)") &&
                    has("variable_names(fingerprint#1)") && has("name_id_guard(fingerprint#1)"));
    defaults.wide_flags=0;
    report(); CHECK(has("locked=2[") && !has("wide_flags(fingerprint#1)"));
    defaults.wide_flags=1;
    Clear(Id::NameGuard);
    defaults.star_sources=defaults.military_border_sources=defaults.failed_path_proof=defaults.variable_names=1;
    report(); CHECK(has("locked=0 partial=0 waiting=0 paused=0"));
    Note(Id::SimPF,Level::Locked,"fingerprint");
    report();CHECK(has("sim_prefetch_sail(fingerprint#"));
    defaults.sim_prefetch_sail=0;
    report();CHECK(!has("sim_prefetch_sail(") && has("sim_prefetch(fingerprint#"));
    Clear(Id::SimPF);
    Note(Id::TurretAhead,Level::Partial,"ahead_read_fault");
    Note(Id::TurretAheadSwitch,Level::Partial,"switch");
    Clear(Id::TurretAheadSwitch);
    defaults.turret_store=1; defaults.scene_thread=true;
    report();CHECK(has("turret_store(ahead_read_fault#1)"));
    defaults.scene_thread=false;
    report();CHECK(!has("ahead_read_fault"));
    Note(Id::TrailRest,Level::Waiting,"sleep");
    defaults.craft_trail_batch=1;
    report();CHECK(has("craft_trail_batch(sleep#1)"));
    defaults.craft_trail_batch=2;
    report();CHECK(!has("craft_trail_batch(sleep"));
    defaults.pop_jobs_flush_first=1;
    Note(Id::PopFlush,Level::Locked,"site");
    report();CHECK(!has("pop_jobs_flush_first(site"));
    defaults.pop_jobs_flush_first=2;
    report();CHECK(has("pop_jobs_flush_first(site#1)"));
    defaults.ship_combat_only=2;
    Note(Id::ShipsRecords,Level::Locked,"records");
    report();CHECK(has("ship_combat_only(records#1)"));
    defaults.ship_combat_only=1;
    report();CHECK(!has("ship_combat_only(records"));


    CHECK(defaults.variable_names==1);
    Note(Id::VariableNames,Level::Partial,"missed_InitGame");
    report();CHECK(has("variable_names(missed_InitGame#1)"));
    Clear(Id::VariableNames);
    report();CHECK(!has("variable_names(missed_InitGame"));
    Note(Id::VariableNames,Level::Locked,"width_fingerprint");
    report();CHECK(has("variable_names(width_fingerprint#2)") && has("wide_flags(width_fingerprint#2)"));
    std::printf("state: %d checks, %zu reports, no failures\n",checks,lines.size());
}
