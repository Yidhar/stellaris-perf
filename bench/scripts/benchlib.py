"""Shared helpers for the stellaris_bench scripts: the game process, the bench pipe, the perf DLL's
statistics and its ini."""
import ctypes
import ctypes.wintypes as w
import json
import mmap
import os
import struct
import time

from stellaris_paths import game_dir, require_game_dir, stellaris_data_dir  # noqa: F401

GAME_DIR = game_dir()  # None when the game is not found; scripts that need it call require_game_dir()
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def perf_dir():
    """The folder stellaris_perf.dll is loaded from, which is also where it reads config\\stellaris_perf.ini and writes logs\\:
    STELLARIS_PERF_DIR, else the folder assembled by the build (build\\plugin\\stellaris-perf), else the installed plugin
    (<Documents>\\Paradox Interactive\\Stellaris\\plugins\\stellaris-perf)."""
    env = os.environ.get("STELLARIS_PERF_DIR")
    if env:
        return env
    installed = os.path.join(stellaris_data_dir(), "plugins", "stellaris-perf")
    built = os.path.join(REPO, "build", "plugin", "stellaris-perf")
    for p in (built, installed):
        if os.path.exists(os.path.join(p, "stellaris_perf.dll")):
            return p
    return installed


PERF_DIR = perf_dir()
PERF_INI = os.path.join(PERF_DIR, "config", "stellaris_perf.ini")
PERF_LOGS = os.path.join(PERF_DIR, "logs")
BENCH_PIPE = r"\\.\pipe\stellaris_bench"

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
TH32CS_SNAPPROCESS, TH32CS_SNAPMODULE, TH32CS_SNAPMODULE32 = 0x2, 0x8, 0x10


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", w.DWORD), ("cntUsage", w.DWORD), ("th32ProcessID", w.DWORD),
                ("th32DefaultHeapID", ctypes.c_void_p), ("th32ModuleID", w.DWORD), ("cntThreads", w.DWORD),
                ("th32ParentProcessID", w.DWORD), ("pcPriClassBase", ctypes.c_long), ("dwFlags", w.DWORD),
                ("szExeFile", ctypes.c_wchar * 260)]


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", w.DWORD), ("th32ModuleID", w.DWORD), ("th32ProcessID", w.DWORD),
                ("GlblcntUsage", w.DWORD), ("ProccntUsage", w.DWORD), ("modBaseAddr", ctypes.c_void_p),
                ("modBaseSize", w.DWORD), ("hModule", ctypes.c_void_p), ("szModule", ctypes.c_wchar * 256),
                ("szExePath", ctypes.c_wchar * 260)]


kernel32.CreateToolhelp32Snapshot.restype = w.HANDLE
kernel32.Process32FirstW.argtypes = kernel32.Process32NextW.argtypes = [w.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
kernel32.Module32FirstW.argtypes = kernel32.Module32NextW.argtypes = [w.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
kernel32.CloseHandle.argtypes = [w.HANDLE]


def game_pids():
    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    e = PROCESSENTRY32W(dwSize=ctypes.sizeof(PROCESSENTRY32W))
    pids = []
    ok = kernel32.Process32FirstW(snap, ctypes.byref(e))
    while ok:
        if e.szExeFile.lower() == "stellaris.exe":
            pids.append(e.th32ProcessID)
        ok = kernel32.Process32NextW(snap, ctypes.byref(e))
    kernel32.CloseHandle(snap)
    return pids


def game_pid():
    pids = game_pids()
    if len(pids) != 1:
        raise SystemExit(f"expected exactly one stellaris.exe, found {pids}")
    return pids[0]


def module_loaded(pid, name):
    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    if snap in (None, -1, w.HANDLE(-1).value):
        return False
    e = MODULEENTRY32W(dwSize=ctypes.sizeof(MODULEENTRY32W))
    found = False
    ok = kernel32.Module32FirstW(snap, ctypes.byref(e))
    while ok:
        if e.szModule.lower() == name.lower():
            found = True
            break
        ok = kernel32.Module32NextW(snap, ctypes.byref(e))
    kernel32.CloseHandle(snap)
    return found


class Bench:
    """One persistent connection to stellaris_bench.dll; every command runs on the game's main thread."""

    def __init__(self, tries=50):
        err = None
        for _ in range(tries):
            try:
                self.f = open(BENCH_PIPE, "r+b", buffering=0)
                return
            except OSError as e:
                err = e
                time.sleep(0.1)
        raise SystemExit(f"cannot open {BENCH_PIPE}: {err} (is stellaris_bench.dll loaded?)")

    def cmd(self, line):
        self.f.write((line + "\n").encode())
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = self.f.read(1)
            if not chunk:
                raise SystemExit("bench pipe closed")
            buf += chunk
        return json.loads(buf)

    def status(self):
        return self.cmd("status")

    def close(self):
        self.f.close()


# perf_shared.hpp: SharedStats
PERF_STATS_FMT = "<IIQiiiiiiiiQQQQQQQQQQQQQQQQIIIIIIIIIIIIiiiiQQQQQQQQQiiQQQQQQQQiiQQQQQQQQQQQiiii"
PERF_STATS_FIELDS = ("magic", "size", "applied_seq", "frame_smoothing", "opinion_cache", "rule_cache",
                     "fleet_manager_cache", "fleet_manager_reinforce_ms", "flag_simd", "flag_expiry_skip", "fleet_parallel_grain1",
                     "fleet_manager_updates", "reinforce_skipped", "reinforce_passed", "fleet_power_hits",
                     "fleet_power_misses", "flag_static", "flag_dynamic", "flag_unreadable", "flag_mismatch",
                     "expiry_skipped", "expiry_passed", "alloc_hits", "alloc_misses", "alloc_evictions",
                     "alloc_rejects", "alloc_cached_bytes", "ai_heavy_tid", "ai_heavy_active", "ai_heavy_country", "ai_heavy_pad",
                     "save_tid", "save_active", "jobs_tid", "jobs_active", "monthly_tid", "monthly_active",
                     "flush_tid", "flush_active", "ui_power_cache", "tooltip_cache", "tooltip_cache_ms", "fleet_view_hooked",
                     "fleet_view_updates", "ui_power_hits", "ui_power_misses", "tooltip_kept",
                     "tooltip_built", "tooltip_bypassed", "tooltip_mismatches", "fleet_view_ns", "tooltip_build_ns",
                     "fleet_upgrade_cache", "cursor_path_cache", "upgrade_kept", "upgrade_asked", "upgrade_mismatches",
                     "upgrade_ns", "path_kept", "path_asked", "path_mismatches", "path_ns",
                     "latest_design_cache", "design_upkeep_once", "latest_kept", "latest_asked", "latest_mismatches", "latest_ns",
                     "design_value_kept", "design_value_asked", "design_value_mismatches", "design_value_ns",
                     "upkeep_once_kept", "upkeep_once_computed", "upkeep_once_mismatches",
                     "render_rate", "render_rate_hooked", "tick_render_fps", "render_cap_between_ticks")
PERF_MAGIC = 0x31465250


class PerfStats:
    """Read-only view of stellaris_perf.dll's statistics (Local\\stellaris_perf_stats_<pid>)."""

    def __init__(self, pid):
        size = struct.calcsize(PERF_STATS_FMT)
        # opening by name maps the DLL's section; a fresh (zeroed) one means the DLL is not loaded
        self.m = mmap.mmap(-1, size, tagname=f"Local\\stellaris_perf_stats_{pid}", access=mmap.ACCESS_READ)
        if self.read()["magic"] != PERF_MAGIC:
            raise SystemExit("stellaris_perf.dll statistics not found (is the current stellaris_perf.dll loaded?)")

    def read(self):
        self.m.seek(0)
        return dict(zip(PERF_STATS_FIELDS, struct.unpack(PERF_STATS_FMT, self.m.read(struct.calcsize(PERF_STATS_FMT)))))


# What write_perf_ini writes for a key the caller does not name: everything off, so a script measures only what it asks
# for. Keys that are not listed here (newer options) are left out of the file, i.e. at the plugin's default.
INI_OFF = {"opinion_prefix": 0, "frame_smoothing": -1, "name_id_guard": 0, "variable_names": 0, "sensor_storm_once": 0, "market_rule_once": 0, "fleet_manager_cache": 0,
           "galaxy_pin_batch": 0, "ship_override_span": 0,
           "fleet_daily_dead_code": 0, "ship_combat_only": 0, "startup_log_linear": 0, "startup_file_cache": 0,
           "startup_lookup_hash": 0, "startup_script_reader": 0,
           "craft_display": 0, "craft_exhaust": 0, "mesh_instances": 0, "turret_store": 0,
           "fleet_manager_reinforce_ms": 0, "ui_power_cache": 0, "fleet_upgrade_cache": 0, "cursor_path_cache": 0,
           "latest_design_cache": 0, "design_upkeep_once": 0, "tooltip_cache": 0, "tooltip_cache_ms": 250, "flag_simd": 0,
           "flag_expiry_skip": 0, "profile": 0, "rule_profile": 0, "modifier_flush": 0, "modifier_flush_max": 32,
           "species_scratch_fill": 0, "modifier_scan_simd": 0, "utility_slot_prefix": 0, "aura_fleet_chunk": 0,
           "sim_prefetch_sail": 0,
           "sim_prefetch": 0, "sim_prefetch_ship": 0, "sim_prefetch_fleet": 0, "sim_prefetch_collect": 0, "sim_prefetch_post": 0, "sim_prefetch_planet": 0, "sim_prefetch_aura": 0, "sim_prefetch_ship_deep": 0,
           "ship_parallel_chunk": 0, "scope_profile": 0, "alloc_cache": 0, "alloc_cache_mb": 8, "combat_no_copy": 0,
           "combat_target_wake": 0, "carrier_full_fastpath": 0, "participant_empty_build": 0,
           "colony_monthly_batch": 0, "pop_jobs_single_pass": 0, "pop_faction_batch": 0, "pop_jobs_node_batch": 0,
           "pop_jobs_flush_first": 0, "node_trace": 0, "modifier_cascade_gate": 0, "ai_parallel_lpt": 0,
           "ai_weight_cache": 0, "ai_nested_inline": 0, "save_fast_format": 0, "save_fast_writer": 0, "tick_render_fps": 0,
           "frame_tree_prefetch": 0, "particle_batch": 0, "particle_scale_once": 0, "particle_prefetch": 0, "system_exit_batch": 0, "craft_trail_batch": 0, "craft_lookup": 0, "frame_wait_profile": 0, "gateway_index": 0, "gateway_profile": 0, "star_sources": 0, "military_border_sources": 0, "failed_path_proof": 0, "fleet_sources": 0, "bypass_access_once": 0, "decision_prefix": 0, "border_sources": 0,
           "design_static": 0, "design_profile": 0, "design_batch": 0, "design_available": 0, "design_defaults_parallel": 0, "trigger_eval": 0, "gateway_prune": 0,
           "galaxy_decouple": 0, "galaxy_keyframe_hz": 30, "galaxy_profile": 0, "scene_thread": 0, "scene_icon_smooth": 0, "scene_create_serial": 0, "scene_pause_idle": 0, "scene_keyframe_hz": 10,
           "render_rate": 0, "ui_probe": 0, "render_cap_between_ticks": 0, "phase_profile": 0, "phase_extra": "", "phase_callers": ""}


def plugin_defaults():
    """The plugin's default settings, read from plugin\\defaults\\stellaris_perf.ini of the repository: key -> text."""
    out = {}
    with open(os.path.join(REPO, "plugin", "defaults", "stellaris_perf.ini"), encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and line[0] not in "#;[" and "=" in line:
                k, v = line.split("=", 1)
                out[k.strip()] = v.strip()
    return out


def write_perf_ini(**settings):
    """Writes config\\stellaris_perf.ini of the plugin folder: INI_OFF with `settings` over it (any key of the plugin)."""
    values = dict(INI_OFF)
    values.update(settings)
    os.makedirs(os.path.dirname(PERF_INI), exist_ok=True)
    tmp = PERF_INI + ".tmp"
    with open(tmp, "w") as f:
        f.write("[perf]\n" + "".join(f"{k}={v}\n" for k, v in values.items()))
    os.replace(tmp, PERF_INI)
