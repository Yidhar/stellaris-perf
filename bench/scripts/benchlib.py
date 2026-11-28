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
PERF_STATS_FMT = "<IIQiiiiiiiiQQQQQQQQQQQQQQQQIIIIIIIIIIIIiiiiQQQQQQQQQiiQQQQQQQQiiQQQQQQQQQQQ"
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
                     "upkeep_once_kept", "upkeep_once_computed", "upkeep_once_mismatches")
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


def write_perf_ini(frame_smoothing=-1, opinion_cache=0, rule_cache=0, fleet_manager_cache=0,
                   fleet_manager_reinforce_ms=0, flag_simd=0, flag_expiry_skip=0, profile=0, rule_profile=0,
                   modifier_flush=0, modifier_flush_max=32, fleet_parallel_grain1=0,
                   scope_profile=0, alloc_cache=0, alloc_cache_mb=8, combat_no_copy=0, colony_monthly_batch=0, pop_jobs_single_pass=0, pop_faction_batch=0,
                   pop_jobs_node_batch=0, pop_jobs_flush_first=0, node_trace=0, modifier_cascade_gate=0, ai_parallel_lpt=0, ai_weight_cache=0, ai_nested_inline=0, save_fast_format=0, save_fast_writer=0, tick_render_fps=0, ui_probe=0,
                   render_cap_between_ticks=0, phase_profile=0, phase_extra="", phase_callers="",
                   ui_power_cache=0, tooltip_cache=0, tooltip_cache_ms=250, fleet_upgrade_cache=0, cursor_path_cache=0,
                   latest_design_cache=0, design_upkeep_once=0):
    os.makedirs(os.path.dirname(PERF_INI), exist_ok=True)
    with open(PERF_INI, "w") as f:
        f.write("[perf]\n"
                f"frame_smoothing={frame_smoothing}\n"
                f"opinion_cache={opinion_cache}\n"
                f"rule_cache={rule_cache}\n"
                f"fleet_manager_cache={fleet_manager_cache}\n"
                f"fleet_manager_reinforce_ms={fleet_manager_reinforce_ms}\n"
                f"ui_power_cache={ui_power_cache}\n"
                f"fleet_upgrade_cache={fleet_upgrade_cache}\n"
                f"cursor_path_cache={cursor_path_cache}\n"
                f"latest_design_cache={latest_design_cache}\n"
                f"design_upkeep_once={design_upkeep_once}\n"
                f"tooltip_cache={tooltip_cache}\n"
                f"tooltip_cache_ms={tooltip_cache_ms}\n"
                f"flag_simd={flag_simd}\n"
                f"flag_expiry_skip={flag_expiry_skip}\n"
                f"profile={profile}\n"
                f"rule_profile={rule_profile}\n"
                f"modifier_flush={modifier_flush}\n"
                f"modifier_flush_max={modifier_flush_max}\n"
                f"fleet_parallel_grain1={fleet_parallel_grain1}\n"
                f"scope_profile={scope_profile}\n"
                f"alloc_cache={alloc_cache}\n"
                f"alloc_cache_mb={alloc_cache_mb}\n"
                f"combat_no_copy={combat_no_copy}\n"
                f"colony_monthly_batch={colony_monthly_batch}\n"
                f"pop_jobs_single_pass={pop_jobs_single_pass}\n"
                f"pop_faction_batch={pop_faction_batch}\n"
                f"pop_jobs_node_batch={pop_jobs_node_batch}\n"
                f"pop_jobs_flush_first={pop_jobs_flush_first}\n"
                f"node_trace={node_trace}\n"
                f"modifier_cascade_gate={modifier_cascade_gate}\n"
                f"ai_parallel_lpt={ai_parallel_lpt}\n"
                f"ai_weight_cache={ai_weight_cache}\n"
                f"ai_nested_inline={ai_nested_inline}\n"
                f"save_fast_format={save_fast_format}\n"
                f"save_fast_writer={save_fast_writer}\n"
                f"tick_render_fps={tick_render_fps}\n"
                f"ui_probe={ui_probe}\n"
                f"render_cap_between_ticks={render_cap_between_ticks}\n"
                f"phase_profile={phase_profile}\n"
                f"phase_extra={phase_extra}\n"
                f"phase_callers={phase_callers}\n")
