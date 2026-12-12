"""The plugin's phase timing (phase_profile=1) of two settings, alternated in one running game.

    python phase_ab.py <blocks> <days per block> <out.json> --a key=value ... [--b key=value ...] [--base key=value ...]
                       [--warm 5] [--speed 5]

The plugin must be loaded and the game paused with a save loaded (game_session.py). Blocks go A B B A A B B A ...; the
ini is rewritten at every change (the plugin's defaults, then --base, then the arm; phase_profile=1 is added), the first
day of a block is left out. Afterwards the plugin's record per game day (logs\\stellaris_perf_phases.json) is split by
arm: per kind of day, the mean milliseconds per game day of every phase with its calls per day, A against B. Without
--b it is one profile run. phase_extra / phase_callers go in --base (or in an arm), e.g.

    --base phase_extra=0x2EF450=ship_par,0x352980=runA phase_callers=0x2EF450

Incomplete days (not 10 ticks) and outliers (wall above 3x the kind's median) are left out, as in phase_report.py.
"""
import argparse
import json
import os
import statistics
import sys
import time

import benchlib
from benchlib import Bench, PerfStats, PERF_LOGS, game_pid

EPOCH = 5000 * 365  # the bench DLL counts days from the engine's year -5000, the plugin's records from year 0
KINDS = [("normal day", lambda doy: doy % 30 != 0),
         ("1st of month (not Jan/Jul)", lambda doy: doy % 30 == 0 and doy not in (0, 180)),
         ("1 Jan / 1 Jul (autosave)", lambda doy: doy in (0, 180))]


def parse(pairs, known):
    out = {}
    for p in pairs:
        k, v = p.split("=", 1)
        if k not in known:
            raise SystemExit(f"unknown setting {k}")
        out[k] = v
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("blocks", type=int)
    ap.add_argument("days", type=int)
    ap.add_argument("out")
    ap.add_argument("--again", action="store_true",
                    help="no run: print the tables of <out.json> again (blocks and days are ignored)")
    ap.add_argument("--a", nargs="*", default=[])
    ap.add_argument("--b", nargs="*", default=None)
    ap.add_argument("--base", nargs="*", default=[])
    ap.add_argument("--warm", type=int, default=5)
    ap.add_argument("--speed", type=int, default=5)
    ap.add_argument("--min-ms", type=float, default=0.05, help="phases below this in both arms are not printed")
    args = ap.parse_args()

    if args.again:
        with open(args.out, encoding="utf-8") as f:
            R = json.load(f)
        report(R, args.min_ms)
        return 0

    defaults = dict(benchlib.plugin_defaults(), ui_probe="0")
    base = dict(defaults)
    base.update(parse(args.base, defaults))
    base["phase_profile"] = "1"
    arms = {"A": dict(base, **parse(args.a, defaults))}
    if args.b is not None:
        arms["B"] = dict(base, **parse(args.b, defaults))

    pid = game_pid()
    bench = Bench()
    stats = PerfStats(pid)
    current = [None]

    def apply(arm):
        if current[0] == arm:
            return
        first = current[0] is None
        current[0] = arm
        seq = stats.read()["applied_seq"]
        benchlib.write_perf_ini(**arms[arm])
        t = time.time()
        while stats.read()["applied_seq"] == seq:
            if time.time() - t > 15:
                if first:  # the plugin may already run these settings
                    return
                raise SystemExit("the plugin did not apply the settings (is it loaded?)")
            time.sleep(0.1)

    def advance(days):
        d0 = bench.status()["day"]
        bench.cmd("pause 0")
        t0 = time.time()
        while True:
            st = bench.status()
            if st["paused"]:
                bench.cmd("pause 0")
            if st["day"] >= d0 + days or time.time() - t0 > 1800:
                break
            time.sleep(0.1)
        bench.cmd("pause 1")
        return d0, bench.status()["day"]

    bench.cmd("pause 1")
    bench.cmd(f"speed {args.speed}")
    apply("A")
    advance(args.warm)
    order = []
    for i in range(args.blocks):
        order.append("A" if len(arms) == 1 else "ABBA"[i % 4])
    blocks = []
    t_run = time.time()
    for i, arm in enumerate(order):
        apply(arm)
        d0, d1 = advance(args.days)
        blocks.append({"arm": arm, "first": d0, "last": d1})
        print(f"  block {i:2d} {arm}: days {d0}..{d1}", flush=True)
    wall = time.time() - t_run
    time.sleep(13)  # the plugin writes the records every ~10 s
    bench.close()

    path = os.path.join(PERF_LOGS, "stellaris_perf_phases.json")
    with open(path, encoding="utf-8") as f:
        J = json.load(f)
    k = len(J["names"])
    arm_of = {}
    for b in blocks:  # the first day of a block ran partly under the previous settings
        for d in range(b["first"] + 2, b["last"] + 1):
            arm_of[d - EPOCH] = b["arm"]
    rows = {arm: [] for arm in arms}
    for d in J["days"]:
        arm = arm_of.get(d[0])
        if arm and len(d) >= 4 + 2 * k:
            rows[arm].append(d)
    R = {"arms": arms, "blocks": blocks, "names": J["names"], "fixed": J.get("fixed", 14),
         "tsc_per_sec": J["tsc_per_sec"], "rows": rows, "callers": J.get("callers"), "wall_s": wall}
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(R, f)
    if not any(rows.values()):
        days = [d[0] for d in J["days"]]
        raise SystemExit(f"no recorded day matches the blocks (records {days[:1]}..{days[-1:]}, blocks {blocks[:1]})")
    report(R, args.min_ms)
    print(f"\nwritten {args.out}")
    return 0


def report(R, min_ms):
    names, fixed, rows = R["names"], R["fixed"], R["rows"]
    ms = 1000.0 / R["tsc_per_sec"]
    k = len(names)
    for title, pred in KINDS:
        per = {}
        for arm, rr in rows.items():
            sel = [d for d in rr if pred(d[1]) and d[2] == 10]
            if len(sel) >= 3:
                med = statistics.median(d[3] for d in sel)
                sel = [d for d in sel if d[3] <= 3 * med]
            per[arm] = sel
        if not all(per.values()):
            continue
        print(f"\n== {title}: " + ", ".join(f"{arm} {len(sel)} days" for arm, sel in per.items()))
        head = f"  {'':<18}" + "".join(f"{arm + ' ms/day':>11}{'calls/day':>11}{'us each':>9}" for arm in per)
        print(head + (f"{'B - A ms':>10}" if len(per) == 2 else ""))

        def line(label, idx):
            vals = []
            for arm, sel in per.items():
                n = len(sel)
                if idx is None:
                    t, c = sum(d[3] for d in sel) * ms / n, None
                else:
                    t, c = sum(d[4 + idx] for d in sel) * ms / n, sum(d[4 + k + idx] for d in sel) / n
                vals.append((t, c))
            if idx is not None and all(t < min_ms for t, _ in vals):
                return
            out = f"  {label:<18}"
            for t, c in vals:
                out += f"{t:11.2f}" + (f"{c:11.1f}{t / c * 1000:9.1f}" if c else f"{'':>20}")
            if len(vals) == 2:
                # Welch 95 % interval of the difference of the daily means
                xs = [[(d[3] if idx is None else d[4 + idx]) * ms for d in sel] for sel in per.values()]
                se = sum(statistics.variance(x) / len(x) for x in xs if len(x) > 1) ** 0.5
                out += f"{vals[1][0] - vals[0][0]:+10.2f} +/-{1.96 * se:6.2f}"
            print(out)

        line("wall", None)
        for i, nm in enumerate(names):
            line(("+ " if i >= fixed else "") + nm, i)
        if len(per) == 2:  # the simulation alone (no frames): what a setting of the simulation can change
            sim = [names.index(x) for x in ("tick", "micro", "daily", "monthly", "yearly", "ai") if x in names]
            xs = [[sum(d[4 + i] for i in sim) * ms for d in sel] for sel in per.values()]
            ma, mb = statistics.mean(xs[0]), statistics.mean(xs[1])
            se = sum(statistics.variance(x) / len(x) for x in xs if len(x) > 1) ** 0.5
            print(f"  {'simulation':<18}{ma:11.2f}{'':>20}{mb:11.2f}{'':>20}{mb - ma:+10.2f} +/-{1.96 * se:6.2f}"
                  f"   ({(mb / ma - 1) * 100:+.1f}%; medians {statistics.median(xs[0]):.1f} / {statistics.median(xs[1]):.1f})")
        if len(per) == 2:
            a = [d[3] * ms for d in per["A"]]
            b = [d[3] * ms for d in per["B"]]
            print(f"  wall median: A {statistics.median(a):.1f}  B {statistics.median(b):.1f}")
    c = R.get("callers")
    if c:
        print(f"\n== call sites of {c['of']} (whole recording, both arms)")
        for kind in ("normal", "month"):
            rr = sorted(c.get(kind, []), key=lambda r: -r[2])
            tot_c = sum(r[1] for r in rr) or 1
            for site, calls, cyc in rr[:12]:
                print(f"  {kind:<6} site 0x{site:X}  {calls:9d} calls {100 * calls / tot_c:5.1f}%  {cyc * ms:9.1f} ms  {cyc / calls * ms * 1000:8.2f} us each")


if __name__ == "__main__":
    sys.exit(main())
