"""Local-only adapters for heavy46_mods.txt. No Workshop files are changed or redistributed.

A short, unique label makes the Nyto directory resolvable even with the duplicate
local and Workshop descriptors present on the test machine. The other two adapters
guard two planet.owner scopes and bound synchronous battle dispatch in one AE build.
Only create new descriptors, and only remove the ones staged by this session.
"""
import hashlib
from pathlib import Path

NYTO = "mod/t9_nyto.mod"
GUARD = "mod/t9_ag_guard.mod"
BATTLE = "mod/t9_ag_battle.mod"
ROUTE = Path("common/decisions/!!!_ag_origin_decision.txt")
EVENTS = Path("events/ag_ancient_events.txt")
EVENTS_SHA = "e326fcf136a09c624e146656a2fb47985f9d77e7e283afb22518ed22344472b2"
ORIGINAL = "7789922f2c1b674284e03cebb38790d3a6a995ba117e5c39c28061da512791e1"
WORK = Path(__file__).resolve().parents[1] / "results" / "t9" / "adapter"
MARKER = WORK / "staged.sha256"


def decision_overlay(source):
    if hashlib.sha256(source).hexdigest() != ORIGINAL:
        raise ValueError("Ancient Empire decisions changed: review the two owner tests before using heavy46")
    result = source
    for number in (40, 96):
        test = source.splitlines()[number - 1]
        if b"owner = { has_" not in test or source.count(test) != 1:
            raise ValueError(f"unexpected Ancient Empire owner test on line {number}")
        guard = (b"        if = { limit = { exists = owner } " + test.strip()
                 + b" }\r\n        else = { always = no }")
        result = result.replace(test, guard)
    return result


def _descriptor(label, path):
    return (f'name="{label}"\nsupported_version="4.6.*"\npath="{path.as_posix()}"\n').encode("utf-8")


def battle_overlay(source):
    """The two fleets may each enter 2100, but the synchronous reverse dispatch cannot recurse.

    Generate both events locally in the original namespace/file so that file-scoped
    variables and the original scopes are retained. Never edit the Workshop copy.
    """
    if hashlib.sha256(source).hexdigest() != EVENTS_SHA:
        raise ValueError("Ancient Empire battle script changed: review the 2100 pair before using heavy46")
    lines = source.splitlines(keepends=True)
    forward = lines[11081]
    event = b"".join(lines[11023:11518])
    bounce = b"".join(lines[11079:11083])
    original, twin = b"ag_ancient.2100", b"ag_ancient.9210"
    if (event.count(original) != 2 or original not in forward or forward not in bounce
            or twin in source or b"ag_ancient_2100_mutex_" not in bounce):
        raise ValueError("unexpected Ancient Empire battle event layout")
    primary = event.replace(forward, forward.replace(original, twin))
    response = event.replace(bounce, b"").replace(original, twin)
    if (response.count(twin) != 1 or response.count(b"{") != response.count(b"}")
            or source.count(event) != 1):
        raise ValueError("invalid reverse event")
    return source.replace(event, primary + b"\r\n" + response)


def _overlay(directory, relative, contents):
    generated = WORK / directory / relative
    generated.parent.mkdir(parents=True, exist_ok=True)
    if not generated.exists():
        with generated.open("xb") as stream:
            stream.write(contents)
    if generated.read_bytes() != contents:
        raise ValueError(f"unexpected local overlay contents: {generated}")
    return WORK / directory


def stage(mods, game, docs):
    if not set(mods).intersection((NYTO, GUARD, BATTLE)):
        return
    if MARKER.exists():
        raise FileExistsError("unfinished heavy46 session: use game_session.py close first")
    workshop = Path(game).parents[1] / "workshop/content/281990"
    descriptors = {}
    if NYTO in mods:
        src = workshop / "2070082709"
        if not (src / "common/on_actions/GFnyto_on_actions.txt").is_file():
            raise FileNotFoundError(f"Nyto on_actions not found under {src}")
        descriptors[NYTO] = _descriptor("T9 Nyto 2070082709", src)
    if GUARD in mods:
        src = workshop / "2389589691" / ROUTE
        folder = _overlay("ag_guard", ROUTE, decision_overlay(src.read_bytes()))
        descriptors[GUARD] = _descriptor("T9 AE unowned check", folder)
    if BATTLE in mods:
        src = workshop / "2389589691" / EVENTS
        folder = _overlay("ag_pair", EVENTS, battle_overlay(src.read_bytes()))
        descriptors[BATTLE] = _descriptor("T9 AE bounded battle dispatch", folder)
    WORK.mkdir(parents=True, exist_ok=True)
    added = []
    try:
        for name, data in descriptors.items():
            path = Path(docs) / name
            with path.open("xb") as stream:
                stream.write(data)
            added.append((path, data))
        with MARKER.open("x", encoding="utf-8") as f:
            for path, data in added:
                f.write(f"{path.name} {hashlib.sha256(data).hexdigest()}\n")
    except BaseException:
        for path, data in added:
            if path.read_bytes() == data:
                path.unlink()
        raise


def restore(docs):
    if not MARKER.is_file():
        return
    fingerprints = dict(line.split() for line in MARKER.read_text(encoding="utf-8").splitlines())
    for name in (NYTO, GUARD, BATTLE):
        path = Path(docs) / name
        if path.name not in fingerprints or not path.is_file():
            continue
        if hashlib.sha256(path.read_bytes()).hexdigest() != fingerprints[path.name]:
            raise ValueError(f"descriptor changed outside the session; kept {path}")
        path.unlink()
    MARKER.unlink()
