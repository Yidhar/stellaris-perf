"""Restarts Stellaris straight into a save and prepares it for a benchmark, without the menus.

    python game_session.py load <save name> [--folder "15_-1971600504"] [--mods none|<file>|<list>] [--timeout 400]
    python game_session.py load --menu [--mods <file>] [--no-perf]  # new campaign through the bridge
    python game_session.py close          # close the game `load` started and put the user's files back
    python game_session.py restore        # put the user's continue_game.json and dlc_load.json back

`load`: closes the game a previous `load` started (it refuses while any other stellaris.exe runs), points
continue_game.json at the save, sets the playset when --mods is given, starts `stellaris.exe -dx11 --continuelastsave`
(the engine's own "continue" path) from the game directory, loads stellaris_perf.dll 5 s after the start (as the
launcher does) and the bench DLL once the engine has finished starting, waits until the save is in game, then pauses
at speed 4. The first `load` keeps copies of the user's continue_game.json and dlc_load.json (*.perfbench_backup);
`restore` / `close` put them back and delete the copies.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time

import ctypes
import ctypes.wintypes as w

import dllctl
import heavy46_setup
from benchlib import Bench, PerfStats, game_pids, require_game_dir, stellaris_data_dir

user32 = ctypes.WinDLL("user32", use_last_error=True)
VK = {"F9": 0x78, "z": 0x5A}
KEYEVENTF_KEYUP, KEYEVENTF_SCANCODE, INPUT_KEYBOARD = 0x2, 0x8, 1


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", w.WORD), ("wScan", w.WORD), ("dwFlags", w.DWORD), ("time", w.DWORD),
                ("dwExtraInfo", ctypes.c_void_p)]


class INPUT(ctypes.Structure):
    class _U(ctypes.Union):
        _fields_ = [("ki", KEYBDINPUT), ("pad", ctypes.c_byte * 32)]
    _anonymous_ = ("u",)
    _fields_ = [("type", w.DWORD), ("u", _U)]


def game_window(pid):
    found = []

    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def cb(hwnd, _):
        owner = w.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd) and not user32.GetWindow(hwnd, 4):  # GW_OWNER
            found.append(hwnd)
        return True
    user32.EnumWindows(cb, 0)
    return found[0] if found else None


def press(pid, key):
    """Brings the game window to the front and sends one key press (scan codes, as the game reads raw input)."""
    hwnd = game_window(pid)
    if not hwnd:
        return False
    user32.keybd_event(0x12, 0, 0, 0)  # an Alt tap lets this process move the foreground
    user32.keybd_event(0x12, 0, KEYEVENTF_KEYUP, 0)
    user32.ShowWindow(hwnd, 9)  # SW_RESTORE
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.3)
    scan = user32.MapVirtualKeyW(VK[key], 0)
    for flags in (KEYEVENTF_SCANCODE, KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP):
        inp = INPUT(type=INPUT_KEYBOARD, ki=KEYBDINPUT(wVk=0, wScan=scan, dwFlags=flags, time=0, dwExtraInfo=None))
        user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
        time.sleep(0.05)
    return True


def open_fleet_manager(pid, tries=4):
    """F9 opens the military view (fleet manager / designer tabs); `z` selects the fleet manager tab.
    Open means CFleetManagerView::Update runs (stellaris_perf.dll's statistics)."""
    perf = PerfStats(pid)

    def updating():
        a = perf.read()["fleet_manager_updates"]
        time.sleep(1.0)
        return perf.read()["fleet_manager_updates"] - a > 5

    if updating():
        return True
    for i in range(tries):
        press(pid, "F9" if i % 2 == 0 else "z")
        time.sleep(1.0)
        if updating():
            return True
    return False

DOCS = stellaris_data_dir()
CONTINUE = os.path.join(DOCS, "continue_game.json")
DLC_LOAD = os.path.join(DOCS, "dlc_load.json")
BACKUP = CONTINUE + ".perfbench_backup"
DLC_BACKUP = DLC_LOAD + ".perfbench_backup"
PID_FILE = os.path.join(DOCS, "perfbench_game.pid")  # the game this script started, the only one it closes
TIME_LOG = os.path.join(DOCS, "logs", "time.log")


def own_pid():
    try:
        with open(PID_FILE, encoding="ascii") as f:
            return int(f.read().strip())
    except (OSError, ValueError):
        return None


def close_game(timeout=60):
    """Closes the game `load` started. A stellaris.exe this script did not start (the user's own session) is never
    touched: the call stops instead."""
    pids = game_pids()
    if not pids:
        if os.path.exists(PID_FILE):
            os.remove(PID_FILE)
        return
    mine = own_pid()
    if pids != [mine]:
        raise SystemExit(f"stellaris.exe {pids} was not started by game_session.py (started: {mine}); close it yourself first")
    for key in ("perf", "bench"):
        try:
            dllctl.unload(mine, key)
        except Exception as e:  # the game may already be gone
            print(f"unload {key}: {e}")
    subprocess.run(["taskkill", "/F", "/PID", str(mine)], capture_output=True)
    deadline = time.time() + timeout
    while game_pids() and time.time() < deadline:
        time.sleep(0.5)
    if game_pids():
        raise SystemExit("stellaris.exe did not exit")
    os.remove(PID_FILE)


def point_continue_at(folder, name):
    if not os.path.exists(BACKUP) and os.path.exists(CONTINUE):
        shutil.copyfile(CONTINUE, BACKUP)
    path = os.path.join(DOCS, "save games", folder, name + ".sav")
    if not os.path.exists(path):
        raise SystemExit(f"no save {path}")
    with open(CONTINUE, "w", encoding="utf-8") as f:
        json.dump({"title": f"save games/{folder}/{name}", "desc": name, "date": ""}, f, ensure_ascii=False, indent="\t")


def read_mods(spec):
    """`none`, or a file with mod descriptors (mod/ugc_123.mod; commas, spaces or newlines between them), or the
    descriptors themselves, comma separated."""
    if spec in (None, "", "none"):
        return []
    text = spec
    if os.path.exists(spec):
        with open(spec, encoding="utf-8") as f:
            text = f.read()
    return [m.strip() for m in text.replace(",", " ").split() if m.strip()]


def set_mods(mods):
    """The playset of the next start. The user's dlc_load.json is kept once (restore puts it back)."""
    if not os.path.exists(DLC_BACKUP) and os.path.exists(DLC_LOAD):
        shutil.copyfile(DLC_LOAD, DLC_BACKUP)
    try:
        with open(DLC_LOAD, encoding="utf-8") as f:
            conf = json.load(f)
    except (OSError, ValueError):
        conf = {"disabled_dlcs": []}
    conf["enabled_mods"] = mods
    with open(DLC_LOAD, "w", encoding="utf-8") as f:
        json.dump(conf, f, separators=(",", ":"))


def restore():
    """Puts the user's continue_game.json and dlc_load.json back and forgets the copies, so the next `load` keeps
    whatever the user has by then."""
    for backup, path in ((BACKUP, CONTINUE), (DLC_BACKUP, DLC_LOAD)):
        if os.path.exists(backup):
            shutil.copyfile(backup, path)
            os.remove(backup)
            print(f"restored {path}")
    heavy46_setup.restore(DOCS)


def wait_started(proc_alive, t0, deadline):
    """Until the engine wrote "Startup real time" to time.log. The bench DLL hooks Present through the swap chain's
    vtable: loaded before the game created its device (a modded start is slower than 5 s), the Steam overlay hooks over
    it afterwards and the two recurse into a stack overflow."""
    while True:
        if not proc_alive():
            raise SystemExit("the game exited during startup")
        if time.time() > deadline:
            raise SystemExit("the game did not finish starting in time")
        try:
            if os.path.getmtime(TIME_LOG) >= t0:
                with open(TIME_LOG, encoding="utf-8", errors="replace") as f:
                    if "Startup real time" in f.read():
                        return
        except OSError:
            pass
        time.sleep(0.5)


def load(name, folder, timeout, fleet_manager=False, mods=None, perf=True, menu=False):
    if menu:
        if game_pids() or any(os.path.exists(p) for p in (PID_FILE, BACKUP, DLC_BACKUP)):
            raise SystemExit("A game or unfinished benchmark session exists; refusing to start another")
        # The first save in a new campaign rewrites Continue even if the menu start does not.
        if os.path.exists(CONTINUE):
            shutil.copyfile(CONTINUE, BACKUP)
    else:
        close_game()
        point_continue_at(folder, name)
    game = require_game_dir()
    if mods is not None:
        selected = read_mods(mods)
        try:
            heavy46_setup.stage(selected, game, DOCS)
            set_mods(selected)
        except BaseException:
            restore()
            raise
    t0 = time.time()
    args = [os.path.join(game, "stellaris.exe"), "-dx11"]
    if not menu:
        args.append("--continuelastsave")
    proc = subprocess.Popen(args, cwd=game,
                            creationflags=subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP)
    pid = proc.pid
    with open(PID_FILE, "w", encoding="ascii") as f:
        f.write(str(pid))
    deadline = t0 + timeout
    time.sleep(5)  # the launcher loads plugins 5 s after the start
    if perf and not dllctl.load(pid, "perf"):
        raise SystemExit("could not load perf")
    wait_started(lambda: proc.poll() is None, t0, deadline)
    print(f"startup {time.time() - t0:.1f} s")
    time.sleep(2)
    if menu:
        # The new-game bridge drives Present. Do not stack the bench DLL's
        # vtable patch on the same swap chain (overlay recursion).
        print(f"started at the menu: pid {pid}; verify get_screen before starting a game")
        return
    if not dllctl.load(pid, "bench"):
        raise SystemExit("could not load bench")
    bench = Bench(tries=200)
    last, stable = None, 0
    while time.time() < deadline:
        if proc.poll() is not None:
            raise SystemExit(f"the game exited while loading (code {proc.returncode})")
        try:
            st = bench.status()
        except SystemExit:
            st = {"ok": False}
        if st.get("ok") and st.get("in_game") and st.get("hours", 0) > 0:
            stable = stable + 1 if st["hours"] == last else 0
            last = st["hours"]
            if stable >= 3:  # in game, date not moving (loaded games start paused)
                break
        time.sleep(1)
    else:
        raise SystemExit("the save did not finish loading in time")
    bench.cmd("pause 1")
    bench.cmd("speed 4")
    if fleet_manager and not open_fleet_manager(pid):
        raise SystemExit("could not open the fleet manager (F9 / z)")
    st = bench.status()
    bench.close()  # the bench pipe serves one client at a time
    print(f"loaded {name}: day {st['day']} paused={st['paused']} speed={st['speed']}")
    return st


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=["load", "close", "restore"])
    ap.add_argument("name", nargs="?")
    ap.add_argument("--folder", default="15_-1971600504")
    ap.add_argument("--timeout", type=float, default=400)
    ap.add_argument("--fleet-manager", action="store_true", help="open the fleet manager after loading (F9)")
    ap.add_argument("--mods", default=None,
                    help="the playset of this start: none, a file with mod descriptors, or mod/a.mod,mod/b.mod "
                         "(default: dlc_load.json as it is)")
    ap.add_argument("--no-perf", action="store_true", help="do not load stellaris_perf.dll (the bench DLL alone)")
    ap.add_argument("--menu", action="store_true", help="load without a save; stop at the menu for a new game")
    a = ap.parse_args()
    if a.action == "restore":
        restore()
        return 0
    if a.action == "close":
        close_game()
        restore()
        return 0
    if a.menu and (a.name or a.fleet_manager):
        ap.error("--menu takes no save name or --fleet-manager")
    if not a.name and not a.menu:
        raise SystemExit("load needs a save name")
    load(a.name, a.folder, a.timeout, a.fleet_manager, a.mods, not a.no_perf, menu=a.menu)
    return 0


if __name__ == "__main__":
    sys.exit(main())
