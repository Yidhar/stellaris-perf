// stellaris_perf.dll entry: a stellaris-launcher plugin (plugin spec v2, docs/PLUGINS.md of the launcher).
//
// The plugin lives in one folder, <Documents>\Paradox Interactive\Stellaris\plugins\stellaris-perf\, which the DLL finds
// from its own module (not from the game or working folder):
//   config\stellaris_perf.ini   the settings; re-read while the game runs, whenever the file's modification time changes
//   logs\stellaris_perf.log     statistics every 30 seconds and on every change; logs\stellaris_perf_rules.csv (rule_profile)
// A missing settings file means the built-in defaults. Nothing is written into the game folder. An old
// stellaris_perf.ini next to stellaris.exe is copied into config\ once, when config\ has none yet, and ignored after that.
//
// DllMain only makes the unload event and starts the worker thread; everything else happens on the worker.
//
// Unloading: never FreeLibrary this DLL from outside while the game runs; a game thread may be inside a detour. Signal the
// event Local\stellaris_perf_unload_<pid> instead (bench/scripts/dllctl.py unload perf): the worker removes the
// hooks, waits for in-flight calls to drain and unloads the DLL itself.
#include "perf_state.hpp"
#include "perf_ai.hpp"
#include "perf_autodesign.hpp"
#include "perf_exhaust.hpp"
#include "perf_micro.hpp"
#include "perf_gateway.hpp"
#include "perf_fault.hpp"
#include "perf_galaxy.hpp"
#include "perf_scene.hpp"
#include "perf_tweaks.hpp"
#include "perf_startup.hpp"
#include "perf_name_ids.hpp"
#include "perf_name_wide.hpp"

#include <windows.h>
#include <atomic>
#include <string>

namespace {

HMODULE g_module = nullptr;
HANDLE g_unload_event = nullptr;

// The folder this DLL was loaded from.
std::wstring PluginDir() {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)&PluginDir, &self)) {
        return L"";
    }
    std::wstring path(32768, L'\0');
    const DWORD n = GetModuleFileNameW(self, path.data(), (DWORD)path.size());
    if (n == 0 || n >= path.size()) return L"";
    path.resize(n);
    return path.substr(0, path.find_last_of(L"\\/"));
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

// The old place of the settings: next to stellaris.exe. Copied once when config\ has no file; never read afterwards.
void MigrateGameFolderIni(const std::wstring& config_dir, const std::wstring& config_file) {
    if (GetFileAttributesW(config_file.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    std::wstring exe(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, exe.data(), (DWORD)exe.size());
    if (n == 0 || n >= exe.size()) return;
    exe.resize(n);
    const std::wstring old_ini = exe.substr(0, exe.find_last_of(L"\\/") + 1) + L"stellaris_perf.ini";
    if (GetFileAttributesW(old_ini.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    CreateDirectoryW(config_dir.c_str(), nullptr);
    if (CopyFileW(old_ini.c_str(), config_file.c_str(), TRUE)) {
        perf::Log("settings: copied %s from the game folder to %s (the game folder copy is ignored from now on)",
                  Utf8(old_ini).c_str(), Utf8(config_file).c_str());
    } else {
        perf::Log("settings: could not copy %s (error %lu)", Utf8(old_ini).c_str(), GetLastError());
    }
}

// What identifies one version of the settings file.
struct FileStamp {
    bool exists = false;
    FILETIME written{};
    DWORD size = 0;
    bool operator==(const FileStamp& o) const {
        return exists == o.exists && written.dwLowDateTime == o.written.dwLowDateTime &&
               written.dwHighDateTime == o.written.dwHighDateTime && size == o.size;
    }
};

FileStamp StampOf(const std::wstring& path) {
    FileStamp s;
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) {
        s.exists = true;
        s.written = d.ftLastWriteTime;
        s.size = d.nFileSizeLow;
    }
    return s;
}

// Every key has its built-in default here, so a missing file or a missing key just means the default.
perf::Settings ReadIni(const std::wstring& path) {
    perf::Settings s;
    const wchar_t* p = path.c_str();
    s.frame_smoothing = GetPrivateProfileIntW(L"perf", L"frame_smoothing", -1, p);
    // The loader reads twice on startup. Even old files with explicit zeros get just one notice.
    static bool warned = false;
    const auto legacy = [p](const wchar_t* key) {
        wchar_t value[2]{};
        GetPrivateProfileStringW(L"perf", key, L"\x1f", value, 2, p);
        return value[0] != L'\x1f';
    };
    if (!warned && (legacy(L"opinion_cache") || legacy(L"rule_cache"))) {
        perf::Log("settings: opinion_cache and rule_cache retired; legacy keys ignored");
        warned = true;
    }
    s.opinion_cache = false;
    s.rule_cache = 0;
    s.sensor_storm_once = GetPrivateProfileIntW(L"perf", L"sensor_storm_once", 1, p);
    if (s.sensor_storm_once < 0 || s.sensor_storm_once > 2) s.sensor_storm_once = 0;
    s.fleet_manager_cache = GetPrivateProfileIntW(L"perf", L"fleet_manager_cache", 1, p) != 0;
    s.fleet_manager_reinforce_ms = GetPrivateProfileIntW(L"perf", L"fleet_manager_reinforce_ms", 1000, p);
    s.ui_power_cache = GetPrivateProfileIntW(L"perf", L"ui_power_cache", 1, p) != 0;
    s.fleet_upgrade_cache = GetPrivateProfileIntW(L"perf", L"fleet_upgrade_cache", 1, p);
    s.cursor_path_cache = GetPrivateProfileIntW(L"perf", L"cursor_path_cache", 1, p);
    s.latest_design_cache = GetPrivateProfileIntW(L"perf", L"latest_design_cache", 1, p);
    s.design_upkeep_once = GetPrivateProfileIntW(L"perf", L"design_upkeep_once", 1, p);
    s.startup_log_linear = GetPrivateProfileIntW(L"perf", L"startup_log_linear", 1, p);
    s.startup_file_cache = GetPrivateProfileIntW(L"perf", L"startup_file_cache", 1, p);
    s.startup_lookup_hash = GetPrivateProfileIntW(L"perf", L"startup_lookup_hash", 1, p);
    s.startup_script_reader = GetPrivateProfileIntW(L"perf", L"startup_script_reader", 1, p);
    s.tooltip_cache = GetPrivateProfileIntW(L"perf", L"tooltip_cache", 1, p);
    s.tooltip_cache_ms = GetPrivateProfileIntW(L"perf", L"tooltip_cache_ms", 250, p);
    s.wide_flags = GetPrivateProfileIntW(L"perf", L"wide_flags", 1, p);
    s.variable_names = GetPrivateProfileIntW(L"perf", L"variable_names", 1, p);
    s.name_id_guard = GetPrivateProfileIntW(L"perf", L"name_id_guard", 1, p) == 1;
    s.flag_simd = GetPrivateProfileIntW(L"perf", L"flag_simd", 1, p);
    s.flag_expiry_skip = GetPrivateProfileIntW(L"perf", L"flag_expiry_skip", 1, p) != 0;
    s.profile = GetPrivateProfileIntW(L"perf", L"profile", 0, p) != 0;
    s.rule_profile = GetPrivateProfileIntW(L"perf", L"rule_profile", 0, p) != 0;
    s.modifier_flush = GetPrivateProfileIntW(L"perf", L"modifier_flush", 0, p);
    // fleet_parallel_grain1 is this setting's old name (0 or 1)
    s.sim_prefetch = GetPrivateProfileIntW(L"perf", L"sim_prefetch", 1, p);
    s.sim_prefetch_ship = GetPrivateProfileIntW(L"perf", L"sim_prefetch_ship", 8, p);
    s.sim_prefetch_fleet = GetPrivateProfileIntW(L"perf", L"sim_prefetch_fleet", 8, p);
    s.sim_prefetch_collect = GetPrivateProfileIntW(L"perf", L"sim_prefetch_collect", 16, p);
    s.sim_prefetch_post = GetPrivateProfileIntW(L"perf", L"sim_prefetch_post", 8, p);
    s.sim_prefetch_planet = GetPrivateProfileIntW(L"perf", L"sim_prefetch_planet", 4, p);
    s.sim_prefetch_aura = GetPrivateProfileIntW(L"perf", L"sim_prefetch_aura", 16, p);
    s.sim_prefetch_sail = GetPrivateProfileIntW(L"perf", L"sim_prefetch_sail", 1, p);
    s.sim_prefetch_ship_deep = GetPrivateProfileIntW(L"perf", L"sim_prefetch_ship_deep", 1, p);
    s.ship_parallel_chunk = GetPrivateProfileIntW(L"perf", L"ship_parallel_chunk", -1, p);
    if (s.ship_parallel_chunk < 0) s.ship_parallel_chunk = GetPrivateProfileIntW(L"perf", L"fleet_parallel_grain1", 1, p) != 0 ? 16 : 0;
    s.fleet_daily_dead_code = GetPrivateProfileIntW(L"perf", L"fleet_daily_dead_code", 1, p) != 0;
    s.scope_profile = GetPrivateProfileIntW(L"perf", L"scope_profile", 0, p) != 0;
    s.modifier_flush_max = GetPrivateProfileIntW(L"perf", L"modifier_flush_max", 32, p);
    s.alloc_cache = GetPrivateProfileIntW(L"perf", L"alloc_cache", 1, p) != 0;
    s.alloc_cache_mb = GetPrivateProfileIntW(L"perf", L"alloc_cache_mb", 8, p);
    s.combat_no_copy = GetPrivateProfileIntW(L"perf", L"combat_no_copy", 1, p) != 0;
    s.combat_target_wake = GetPrivateProfileIntW(L"perf", L"combat_target_wake", 1, p) == 1;
    s.carrier_full_fastpath = GetPrivateProfileIntW(L"perf", L"carrier_full_fastpath", 1, p);
    s.participant_empty_build = GetPrivateProfileIntW(L"perf", L"participant_empty_build", 1, p);
    s.colony_monthly_batch = GetPrivateProfileIntW(L"perf", L"colony_monthly_batch", 2, p);
    s.pop_jobs_single_pass = GetPrivateProfileIntW(L"perf", L"pop_jobs_single_pass", 1, p) != 0;
    s.pop_faction_batch = GetPrivateProfileIntW(L"perf", L"pop_faction_batch", 2, p);
    s.pop_jobs_node_batch = GetPrivateProfileIntW(L"perf", L"pop_jobs_node_batch", 2, p);
    s.pop_jobs_flush_first = GetPrivateProfileIntW(L"perf", L"pop_jobs_flush_first", 0, p);
    s.node_trace = GetPrivateProfileIntW(L"perf", L"node_trace", 0, p);
    s.modifier_cascade_gate = GetPrivateProfileIntW(L"perf", L"modifier_cascade_gate", 2, p);
    s.ai_parallel_lpt = GetPrivateProfileIntW(L"perf", L"ai_parallel_lpt", 0, p) != 0;
    s.ai_weight_cache = GetPrivateProfileIntW(L"perf", L"ai_weight_cache", 1, p) != 0;
    s.ai_nested_inline = GetPrivateProfileIntW(L"perf", L"ai_nested_inline", 0, p) != 0;
    s.opinion_prefix = GetPrivateProfileIntW(L"perf", L"opinion_prefix", 1, p);
    s.trigger_eval = GetPrivateProfileIntW(L"perf", L"trigger_eval", 1, p);
    s.gateway_index = GetPrivateProfileIntW(L"perf", L"gateway_index", 1, p);
    s.gateway_profile = GetPrivateProfileIntW(L"perf", L"gateway_profile", 0, p);
    s.star_sources = GetPrivateProfileIntW(L"perf", L"star_sources", 1, p);
    s.military_border_sources = GetPrivateProfileIntW(L"perf", L"military_border_sources", 1, p);
    s.failed_path_proof = GetPrivateProfileIntW(L"perf", L"failed_path_proof", 1, p);
    s.fleet_sources = GetPrivateProfileIntW(L"perf", L"fleet_sources", 1, p);
    s.bypass_access_once = GetPrivateProfileIntW(L"perf", L"bypass_access_once", 1, p);
    s.decision_prefix = GetPrivateProfileIntW(L"perf", L"decision_prefix", 1, p);
    s.border_sources = GetPrivateProfileIntW(L"perf", L"border_sources", 1, p);
    s.design_static = GetPrivateProfileIntW(L"perf", L"design_static", 1, p);
    s.design_profile = GetPrivateProfileIntW(L"perf", L"design_profile", 0, p);
    s.ship_override_span = GetPrivateProfileIntW(L"perf", L"ship_override_span", 1, p);
    s.design_batch = GetPrivateProfileIntW(L"perf", L"design_batch", 1, p);
    s.market_rule_once = GetPrivateProfileIntW(L"perf", L"market_rule_once", 1, p);
    s.species_scratch_fill = GetPrivateProfileIntW(L"perf", L"species_scratch_fill", 1, p);
    s.modifier_scan_simd = GetPrivateProfileIntW(L"perf", L"modifier_scan_simd", 1, p);
    s.utility_slot_prefix = GetPrivateProfileIntW(L"perf", L"utility_slot_prefix", 1, p);
    s.aura_fleet_chunk = GetPrivateProfileIntW(L"perf", L"aura_fleet_chunk", 1, p);
    s.design_defaults_parallel = GetPrivateProfileIntW(L"perf", L"design_defaults_parallel", 1, p);
    s.design_available = GetPrivateProfileIntW(L"perf", L"design_available", 1, p);
    s.gateway_prune = GetPrivateProfileIntW(L"perf", L"gateway_prune", 1, p);
    s.ship_combat_only = GetPrivateProfileIntW(L"perf", L"ship_combat_only", 0, p);
    s.ship_combat_only_max = GetPrivateProfileIntW(L"perf", L"ship_combat_only_max", 16, p);
    s.save_fast_format = GetPrivateProfileIntW(L"perf", L"save_fast_format", 1, p) != 0;
    s.save_fast_writer = GetPrivateProfileIntW(L"perf", L"save_fast_writer", 1, p) != 0;
    s.render_rate = GetPrivateProfileIntW(L"perf", L"render_rate", 60, p);
    if (s.render_rate < -1) s.render_rate = 0;
    s.galaxy_decouple = GetPrivateProfileIntW(L"perf", L"galaxy_decouple", 1, p) == 1;
    s.galaxy_keyframe_hz = GetPrivateProfileIntW(L"perf", L"galaxy_keyframe_hz", 10, p);
    if (s.galaxy_keyframe_hz != 20 && s.galaxy_keyframe_hz != 30 && s.galaxy_keyframe_hz != 60) s.galaxy_keyframe_hz = 10;
    s.galaxy_profile = GetPrivateProfileIntW(L"perf", L"galaxy_profile", 0, p) == 1;
    s.galaxy_pin_batch = GetPrivateProfileIntW(L"perf", L"galaxy_pin_batch", 1, p);
    s.scene_create_serial = GetPrivateProfileIntW(L"perf", L"scene_create_serial", 0, p) == 1;
    s.scene_icon_smooth = GetPrivateProfileIntW(L"perf", L"scene_icon_smooth", 1, p) == 1;
    s.scene_thread = GetPrivateProfileIntW(L"perf", L"scene_thread", 1, p) == 1;
    s.scene_pause_idle = GetPrivateProfileIntW(L"perf", L"scene_pause_idle", 1, p) == 1;
    s.scene_keyframe_hz = GetPrivateProfileIntW(L"perf", L"scene_keyframe_hz", 10, p);
    if (s.scene_keyframe_hz != 20 && s.scene_keyframe_hz != 30 && s.scene_keyframe_hz != 60) s.scene_keyframe_hz = 10;
    s.system_exit_batch = GetPrivateProfileIntW(L"perf", L"system_exit_batch", 1, p);
    s.craft_trail_batch = GetPrivateProfileIntW(L"perf", L"craft_trail_batch", 1, p);
    s.craft_lookup = GetPrivateProfileIntW(L"perf", L"craft_lookup", 1, p);
    s.craft_display = GetPrivateProfileIntW(L"perf", L"craft_display", PERF_CRAFT_DISPLAY, p);
    s.craft_exhaust = GetPrivateProfileIntW(L"perf", L"craft_exhaust", 1, p);
    const auto number = [&](const wchar_t* key, float& v, float least, float most) {   // out of range: the nearest value allowed
        wchar_t t[32], *end = nullptr;
        if (!GetPrivateProfileStringW(L"perf", key, L"", t, 32, p)) return;
        const float x = wcstof(t, &end);
        if (end != t && x == x) v = x < least ? least : x > most ? most : x;
    };
    number(L"flock_spacing", s.flock.spacing, .5f, 40.f);
    number(L"flock_separation", s.flock.separation, 0.f, 5.f);
    number(L"flock_alignment", s.flock.alignment, 0.f, 5.f);
    number(L"flock_cohesion", s.flock.cohesion, 0.f, 5.f);
    number(L"flock_chase", s.flock.chase, .2f, 5.f);
    number(L"flock_turn", s.flock.turn, 20.f, 720.f);
    number(L"flock_accel", s.flock.accel, 10.f, 1000.f);
    number(L"flock_cruise", s.flock.cruise, 1.f, 100.f);
    number(L"flock_orbit", s.flock.orbit, 1.f, 80.f);
    number(L"flock_leash", s.flock.leash, 2.f, 200.f);
    number(L"flock_bank", s.flock.bank, 0.f, 4.f);
    s.turret_store = GetPrivateProfileIntW(L"perf", L"turret_store", 1, p);
    s.turret_store_from = GetPrivateProfileIntW(L"perf", L"turret_store_from", perf::turrets::kLeastDefault, p);
    s.mesh_instances = GetPrivateProfileIntW(L"perf", L"mesh_instances", 1, p);
#ifdef PERF_TEST_FAULTS
    perf::fault::Set(GetPrivateProfileIntW(L"perf", L"test_faults", 0, p));
#endif
    s.frame_tree_prefetch = GetPrivateProfileIntW(L"perf", L"frame_tree_prefetch", 1, p);
    s.particle_batch = GetPrivateProfileIntW(L"perf", L"particle_batch", 1, p);
    s.particle_scale_once = GetPrivateProfileIntW(L"perf", L"particle_scale_once", 1, p);
    s.particle_prefetch = GetPrivateProfileIntW(L"perf", L"particle_prefetch", 1, p);
    s.tick_render_fps = GetPrivateProfileIntW(L"perf", L"tick_render_fps", 0, p);
    s.ui_probe = GetPrivateProfileIntW(L"perf", L"ui_probe", 0, p) != 0;
    s.render_cap_between_ticks = GetPrivateProfileIntW(L"perf", L"render_cap_between_ticks", 0, p) != 0;
    s.phase_profile = GetPrivateProfileIntW(L"perf", L"phase_profile", 0, p) != 0;
    s.frame_wait_profile = GetPrivateProfileIntW(L"perf", L"frame_wait_profile", 0, p) != 0;
    wchar_t extra[2048] = {};
    GetPrivateProfileStringW(L"perf", L"phase_extra", L"", extra, (DWORD)(sizeof extra / sizeof extra[0]), p);
    s.phase_extra = Utf8(extra);
    wchar_t callers[64] = {};
    GetPrivateProfileStringW(L"perf", L"phase_callers", L"", callers, (DWORD)(sizeof callers / sizeof callers[0]), p);
    s.phase_callers = Utf8(callers);
    return s;
}

[[noreturn]] void Unload() {
    if (perf::name_ids::wide::Retained()) {
        // InitGame may be in progress even before the first private ID.
        perf::Log("variable_names: InitGame hook installed; unload deferred until process exit");
        ExitThread(0);
    }
    if (!perf::scene::Drain()) {
        perf::Log("scene_thread: recorder or ImGui still active; unload deferred until process exit");
        ExitThread(0);
    }
    perf::galaxy::Drain();
    perf::Uninstall();
    perf::Log("stellaris_perf.dll unloading");
    CloseHandle(g_unload_event);
    FreeLibraryAndExitThread(g_module, 0);
}

DWORD WINAPI Worker(LPVOID) {
    perf::state::SetDisplayReader(perf::state::ReadDisplays);
    const std::wstring dir = PluginDir();
    perf::SetLogDirectory(dir.empty() ? L"" : dir + L"\\logs");
    const uintptr_t base = (uintptr_t)GetModuleHandleA(nullptr);
    int startupNames=0,startupFlags=0;
    bool startupGuard=false;
    perf::Log("stellaris_perf.dll loaded, image base 0x%llX, plugin folder %s", (unsigned long long)base,
              dir.empty() ? "(unknown: no log file, built-in defaults)" : Utf8(dir).c_str());
    {
        // the game-start patches act while the other hooks are still being placed (seconds): their modes first
        const perf::Settings early = dir.empty() ? perf::Settings{} : ReadIni(dir + L"\\config\\stellaris_perf.ini");
        perf::PrepareDecision(early.decision_prefix);
        perf::gateway::PrepareFleet(early.fleet_sources,early.bypass_access_once);
        perf::gateway::PrepareStar(early.star_sources);
        perf::gateway::PrepareMilitary(early.military_border_sources);
        startupNames=early.variable_names;
        startupGuard=early.name_id_guard;
        if(startupNames && (!startupGuard || (startupNames!=1 && startupNames!=2)))
            perf::state::Note(perf::state::Id::VariableNames,perf::state::Level::Locked,
                              !startupGuard ? "requires_name_id_guard" : "invalid_mode");
        perf::name_ids::Request(early.name_id_guard);
        perf::name_ids::wide::Request(early.name_id_guard ? early.variable_names : 0);
        startupFlags=early.wide_flags;
        perf::name_ids::wide::RequestFlags(startupFlags);
        perf::PrepareSensorStorm(early.sensor_storm_once);
        perf::micro::SetTargetWake(early.combat_target_wake);
        perf::autodesign::Apply(early.design_static,early.design_profile,early.design_batch,early.design_available);
        perf::autodesign::SetDefaults(early.design_defaults_parallel);
        perf::autodesign::SetMarket(early.market_rule_once);
        perf::startup::SetModes(early.startup_log_linear, early.startup_file_cache, early.startup_lookup_hash,
                                early.startup_script_reader);
    }
    if (!perf::Install(base)) {
        perf::Log("perf_state load=0 locked=1[plugin(install_failed#1)] see preceding installation errors");
        perf::Log("hooks not installed; the DLL stays idle");
        WaitForSingleObject(g_unload_event, INFINITE);
        Unload();
    }
    const std::wstring config_dir = dir.empty() ? L"" : dir + L"\\config";
    const std::wstring config_file = dir.empty() ? L"" : config_dir + L"\\stellaris_perf.ini";
    if (!dir.empty()) MigrateGameFolderIni(config_dir, config_file);

    perf::Settings settings;  // the built-in defaults until a file is read
    FileStamp stamp;
    bool first = true;
    int ticks = 0;
    for (;;) {
        // The settings are read when the file changed (also: appeared, or went away), checked every 2 s.
        const FileStamp now = config_file.empty() ? FileStamp{} : StampOf(config_file);
        if (first || !(now == stamp)) {
            if (now.exists) {
                settings = ReadIni(config_file);
                perf::Log("settings file %s read", Utf8(config_file).c_str());
            } else {
                settings = perf::Settings{};
                perf::Log("no settings file%s%s: the built-in defaults apply", config_file.empty() ? "" : " at ",
                          Utf8(config_file).c_str());
            }
            // These settings describe the live session; a hot edit cannot change either.
            if(settings.wide_flags!=startupFlags || settings.variable_names!=startupNames || settings.name_id_guard!=startupGuard)
                perf::Log("name_id_guard, variable_names and wide_flags take effect on restart");
            settings.variable_names=startupNames;
            settings.wide_flags=startupFlags;
            settings.name_id_guard=startupGuard;
            stamp = now;
            first = false;
        }
        const bool changed = perf::SetUserSettings(settings);
        perf::galaxy::Service();
        perf::exhaust::Service();
        perf::state::Dependency(perf::state::Id::AiContext, perf::ai::ContextEnabled(), "ai_context_off");
        perf::state::Service(settings, GetTickCount64());
        perf::name_ids::Service();
        perf::name_ids::wide::Service();
        perf::Publish();
        if (changed || ++ticks % 15 == 0) {
            perf::Log("%s", perf::StatsLine().c_str());
        }
        if (WaitForSingleObject(g_unload_event, 2000) == WAIT_OBJECT_0) break;
    }
    perf::name_ids::Report();
    perf::name_ids::wide::Service(true);
    perf::Log("unload requested: %s", perf::StatsLine().c_str());
    Unload();
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    switch (reason) {
    case DLL_PROCESS_ATTACH: {
        DisableThreadLibraryCalls(module);
        g_module = module;
        char name[64];
        wsprintfA(name, "Local\\stellaris_perf_unload_%lu", GetCurrentProcessId());
        g_unload_event = CreateEventA(nullptr, TRUE, FALSE, name);
        if (!g_unload_event) return FALSE;
        // The worker releases the injector's reference with FreeLibraryAndExitThread.
        HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
        break;
    }
    case DLL_PROCESS_DETACH:
        perf::Log("stellaris_perf.dll unloaded");
        break;
    }
    return TRUE;
}
