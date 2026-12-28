# Measured effect (Stellaris 4.5.2 to 4.6.2)

The first comparison is game days played per wall-clock time under the defaults at the time ("all on") against the same plugin with
every optimization switched off ("all off"), in one game session per group, measured with
[`scripts/ab_setting.py`](scripts/ab_setting.py) (ABBA / BAAB segments, the game reloaded for every group).
The effect is estimated by [`scripts/regress_ab.py`](scripts/regress_ab.py): a log-linear model with a fixed effect per
group and per segment position, because the time per day changes a lot between positions in one run (a battle weakens,
month starts cost more). Raw per-segment numbers are in [`data/overall-4.5.2/`](data/overall-4.5.2/).

"All off" sets `fleet_manager_cache`, `fleet_manager_reinforce_ms`, `flag_simd`, `flag_expiry_skip`,
`fleet_parallel_grain1`, `alloc_cache`, `combat_no_copy` and `tick_render_fps` to `0`; `frame_smoothing` is the same in
both. Plugin build: commit `9293e1c`.

## All options on against all off

| Save | Setup | Wall time per game day | Process CPU per game day |
|---|---|---|---|
| Late game (2344 autosave) | 8 groups, 6 days per segment, 30 days warm-up | **-6.2 %** (95 % CI -9.8 .. -2.5) | -2.0 % (-16.5 .. +15.2), inconclusive |
| Arena (16k ships in one battle) | 6 groups, 4 days per segment, 5 days warm-up | **-23.1 %** (-34.1 .. -10.1) | **-22.3 %** (-32.0 .. -11.2) |

- Arena: wall time went down in all 6 groups (-7.7 % .. -35.8 %), CPU time in 5 of 6.
- Late game: wall time went down in 6 of 8 groups; the two others were +6.9 % and +4.7 %. The CPU difference per group
  ranged from -39 % to +20 %, so no CPU saving is claimed there.
- The runs compare the whole set with nothing, so they do not split the gain by option.

## One option at a time

Measured as the options were added, each against the same build with only that option off.

| Option | Save | Wall time | Process CPU |
|---|---|---|---|
| `alloc_cache` (large-block recycler) | arena | -7 .. -8 % | -16 .. -27 % |
| `tick_render_fps` (30) | late game | -4.4 % (-7.1 .. -1.7) | -9.3 % (-20.0 .. +2.8), inconclusive |
| `combat_no_copy` | arena | works, but the gain overlaps `alloc_cache`'s (same allocations) | |

## Choosing the in-tick frame cap (`tick_render_fps`)

Late-game save (an autosave of 2347, pinned as a normal save so autosave rotation cannot delete it), everything else at
the defaults. The main thread was sampled for 100 s per setting (about 39k samples each, stack unwound from the exe's
unwind info); the table is the share of samples inside `RenderFrame`.

| `tick_render_fps` | `RenderFrame` share of the main thread | Wall time per game day |
|---|---|---|
| 30 | 18.9 % | 250 ms |
| 10 | 14.3 % | 251 ms (sampled) |
| 5 | 14.0 % | 242 ms (sampled) |

The sampled wall times are within the noise. Frames are already scarce at about one or two per game day (one frame
costs tens of milliseconds late in the game), so the cap only binds for the frames above that; 10 and 5 save the same
4.6 points. Interleaved A/B runs (8 groups each) of 30 against 10 gave -0.7 % (95 % CI -7.3 .. +6.4) and of 30 against
5 gave -13.1 % (-19.6 .. -6.1): both are compatible with the roughly 5 % the profile predicts, the second one is
probably a lucky draw. The default at the time was 10; the two caps are now off (see the 4.6.2 frame timings below).

## Frame cap between ticks (`render_cap_between_ticks`)

At full speed in the late-game save the engine's frame function (RVA 0x332EF0: input, GUI update, tick, GUI draw) runs
about 20 times a second, two ticks each; the ticks take 75 to 80 % of its time and the GUI update and draw the rest.
`RenderFrame` is also called from the main loop between ticks, which `tick_render_fps` did not cover.

| Change | Save | Wall time | Process CPU |
|---|---|---|---|
| Cap those calls too, while the simulation runs (8 groups, 6 days per segment, 40 days warm-up) | late game | **-9.9 %** (95 % CI -15.1 .. -4.3) | -12.9 % (-26.1 .. +2.6), inconclusive |
| the same, first 8-group run (30 days warm-up, build without the "simulation is running" condition) | late game | -5.5 % (-12.7 .. +2.3) | -2.6 % (-18.8 .. +16.7) |

Main-thread samples (60 s each, two repeats): `RenderFrame` 14.4 / 15.1 % without it, 6.0 / 6.4 % with it.
Tried and rejected: dropping the draw step (RVA 0x334160) of each loop iteration at 10 fps. The game got slower
(231 to about 280 ms per day): the engine then ran the GUI update (RVA 0x9293a0, 0x1c0a7a0, 0x1A4D610) and `RenderFrame`
more than twice as often (their samples went from 6.3 / 3.4 / 2.7 % to 15.5 / 8.7 / 7.5 %).

## Frame rate during play (Stellaris 4.6.2)

DX11, 1920×1080 windowed, 60 Hz, VSync off, no mods. Two saves (`base_2200`, `b46_2350`), each at speeds 3
and 5. Two windows of about 10 seconds per cell. The bench DLL's `timings start` / `timings stop` timestamped
each DXGI Present at entry, without reading back the image. The 48 windows covered 482.3 seconds, 10,212 frame
intervals and 2,234 game days. fps is Present calls per second, not monitor scan-out. P95 and P99 are intervals
in ms, pooled within a cell without joining frames across windows. The percentages count intervals, not time.

A–E ran in one session per save, in order A C B E D / E D B C A. F was a separate load. No refresh override in
any row. In order `frame_smoothing` / `tick_render_fps` / `render_cap_between_ticks`:

- A: `-1 / 10 / 1` (old defaults). B: `-1 / 10 / 0` (cap inside ticks only).
- C: `-1 / 0 / 0` (neither extra cap). D: `1 / 0 / 0` (force smoothing on). E: `0 / 0 / 0` (force it off).
- F: game with the bench DLL only. Smoothing was on at load, and checked at each window boundary.

| Save | Speed | Config | fps | P95 | P99 | ≥50 ms | ≥100 ms | ms/day |
|---|---:|---|---:|---:|---:|---:|---:|---:|
| 2200 | 3 | A | 24.09 | 63.7 | 89.4 | 9.7% | 0.4% | 200.5 |
| 2200 | 3 | B | 25.59 | 46.6 | 68.7 | 4.7% | 0.4% | 198.5 |
| 2200 | 3 | C | 26.49 | 40.7 | 42.3 | 0.2% | 0.0% | 200.4 |
| 2200 | 3 | D | 26.11 | 41.6 | 43.4 | 0.2% | 0.0% | 204.4 |
| 2200 | 3 | E | 21.21 | 79.8 | 96.1 | 25.8% | 0.9% | 201.4 |
| 2200 | 3 | F | 26.57 | 40.2 | 53.5 | 1.3% | 0.2% | 201.3 |
| 2200 | 5 | A | 21.96 | 63.4 | 90.0 | 23.6% | 0.7% | 104.6 |
| 2200 | 5 | B | 22.69 | 62.4 | 92.8 | 17.5% | 0.9% | 125.6 |
| 2200 | 5 | C | 25.83 | 41.9 | 45.8 | 0.8% | 0.0% | 108.4 |
| 2200 | 5 | D | 25.51 | 42.1 | 60.4 | 1.4% | 0.0% | 116.7 |
| 2200 | 5 | E | 18.52 | 82.0 | 150.5 | 42.6% | 2.7% | 109.5 |
| 2200 | 5 | F | 25.73 | 41.5 | 43.9 | 0.0% | 0.0% | 109.4 |
| 2350 | 3 | A | 15.17 | 106.6 | 174.6 | 55.3% | 17.1% | 455.4 |
| 2350 | 3 | B | 16.73 | 102.7 | 134.6 | 44.0% | 12.5% | 436.6 |
| 2350 | 3 | C | 21.77 | 56.0 | 99.5 | 8.7% | 1.1% | 489.5 |
| 2350 | 3 | D | 22.86 | 50.0 | 79.2 | 4.8% | 0.7% | 445.3 |
| 2350 | 3 | E | 9.88 | 235.2 | 376.5 | 63.4% | 27.8% | 460.9 |
| 2350 | 3 | F | 21.91 | 58.4 | 122.9 | 9.1% | 1.6% | 542.7 |
| 2350 | 5 | A | 14.86 | 105.8 | 142.8 | 61.9% | 17.4% | 428.2 |
| 2350 | 5 | B | 16.82 | 104.7 | 146.3 | 42.0% | 12.1% | 418.5 |
| 2350 | 5 | C | 22.69 | 50.6 | 96.0 | 5.7% | 1.1% | 417.8 |
| 2350 | 5 | D | 23.44 | 51.5 | 96.3 | 5.5% | 0.8% | 372.1 |
| 2350 | 5 | E | 9.51 | 214.7 | 477.8 | 78.0% | 35.6% | 318.8 |
| 2350 | 5 | F | 22.60 | 51.2 | 106.8 | 6.2% | 1.1% | 477.2 |

At speed 5 in 2350 the old caps reduced 22.69 fps to 14.86 and put 52 of 299 intervals at or above 100 ms
instead of 5 of 455. Removing both caps improved fps and P95 in all four cases. That is why the extra limits
are now opt-in. The two short windows per configuration and other CPU work on this machine do not establish
a consistent effect on ms/day. Even C and D, with the same effective settings, differ by 46 ms/day in that case.

Three things determine the spacing here:

1. On this machine the game read `refreshRate=60`, `refreshCap=0`. Its shared refresh test uses
   `min(max(30, refreshRate), max(30, refreshCap))`, i.e. 30 Hz. With the 1 ms allowance it waits about
   32.3 ms from the **end** of the previous Present before starting another draw. This is not a 30 fps guarantee.
2. The main thread also runs the simulation. It can insert frames only where the engine checks for them.
   Long stretches without such checks still cause long gaps. Turning off smoothing made these worse.
3. The plugin's optional cap drops inserted `RenderFrame` calls, not ordinary outer draws. In a separate late-game
   speed-5 timing, the old limits allowed 8.79 inserted frames/s inside ticks and 0.19 between ticks, plus 6.62
   ordinary draws/s. That is why the result was not a hard 10 fps limit.

### Changing the refresh timer (`render_rate`, Stellaris 4.6.2)

A second run on those two saves with the same display settings, no mods, smoothing left on (`-1`).
Here **A** is the engine timer (`render_rate=0`), **B** 60 Hz (new default), **C** 120 Hz, **D** 60 Hz with the old
`tick_render_fps=10`, `render_cap_between_ticks=1` limits. A–C have neither extra limit.
Within each save and speed, four rounds in order ABDC / BCAD / CDBA / DACB. Each window targeted
60 days in 2200 at speed 3, 90 at speed 5 and 30 in 2350 at either speed. The 64 windows covered
3,361 game days and 29,900 Present intervals. Other CPU work varied during these tests, so compare
configurations within a run, not absolute times across runs.

The first four measures use the whole window. The last four use `phase_profile` on complete days strictly
inside each window: inserted frames (`RenderFrame` inside and between ticks), time per insertion, their share
of the main thread's elapsed time, and exclusive simulation time (tick, micro, daily, monthly, yearly, AI).
The last column excludes inserted frames. All times in ms.

| Save | Speed | Config | fps | P95 | ≥100 ms | ms/day | Inserted/s | ms/insert | Share | Sim/day |
|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 2200 | 3 | A | 27.78 | 38.0 | 0.00% | 199.5 | 9.87 | 4.31 | 4.3% | 54.7 |
| 2200 | 3 | B | 52.00 | 21.3 | 0.00% | 199.4 | 18.90 | 4.33 | 8.2% | 51.8 |
| 2200 | 3 | C | 91.60 | 12.8 | 0.00% | 199.8 | 37.03 | 4.33 | 16.0% | 51.7 |
| 2200 | 3 | D | 47.48 | 33.1 | 0.09% | 199.1 | 6.78 | 4.39 | 3.0% | 52.4 |
| 2200 | 5 | A | 27.16 | 38.9 | 0.00% | 72.8 | 22.88 | 4.05 | 9.3% | 50.9 |
| 2200 | 5 | B | 50.18 | 21.3 | 0.00% | 77.2 | 41.98 | 3.91 | 16.4% | 50.1 |
| 2200 | 5 | C | 85.28 | 13.3 | 0.00% | 97.3 | 72.03 | 4.07 | 29.3% | 52.9 |
| 2200 | 5 | D | 36.71 | 45.7 | 0.43% | 69.6 | 8.80 | 3.95 | 3.5% | 49.5 |
| 2350 | 3 | A | 24.16 | 49.0 | 0.67% | 311.1 | 22.46 | 6.65 | 14.9% | 225.0 |
| 2350 | 3 | B | 40.95 | 28.4 | 0.48% | 338.6 | 38.96 | 6.39 | 24.9% | 223.5 |
| 2350 | 3 | C | 66.06 | 18.9 | 0.13% | 398.1 | 63.91 | 6.02 | 38.5% | 213.8 |
| 2350 | 3 | D | 23.52 | 101.0 | 6.12% | 277.7 | 9.19 | 7.05 | 6.5% | 220.7 |
| 2350 | 5 | A | 24.54 | 45.4 | 0.44% | 311.7 | 22.65 | 6.63 | 15.0% | 230.5 |
| 2350 | 5 | B | 41.12 | 28.8 | 0.29% | 354.2 | 38.18 | 6.59 | 25.1% | 234.9 |
| 2350 | 5 | C | 65.22 | 19.8 | 0.00% | 438.7 | 60.48 | 6.47 | 39.1% | 229.9 |
| 2350 | 5 | D | 23.29 | 100.9 | 6.76% | 285.8 | 9.01 | 7.47 | 6.7% | 220.7 |

At speed 3 in 2200, all four held about 200 ms/day. At speed 5 in 2350, B cost 42.5 ms/day more than A
(paired differences by round: +20.1, +34.8, +58.1, +57.2); C cost 127.0 ms/day more. Inserted frames alone
took 46.7, 90.8 and 174.2 ms/day in A, B and C. Raising the timer improved P95 but did not eliminate stalls:
B's longest gap at speed 3 in 2350 was 660 ms. D saved time compared with B but restored long gaps.

**Default: 60 Hz (B), with both extra caps off.** This prioritizes smooth motion while watching the map.
At speed 3 in 2200, 27.8 fps became 52.0 without a measurable change in ms/day. At speed 5 in 2350,
24.5 fps became 41.1 for about 14% more time per game day. The 120 Hz setting reached 65.2 fps there
but cost about 41% more time per day than A. Higher rates and following the display (`-1`) are opt-in.
Use `render_rate=0` to prioritize simulation speed.

## 2D tree prefetch (Stellaris 4.6.2)

At speed 5, `render_rate=60`, smoothing on and both extra caps off, 7,161 of 32,189 main-thread samples in
85 seconds on `b46_2350` were inside an inserted frame. Of these, 14.2% went to 2D list submission, 12.5% to
ship graphics, 9.9% to map icons, 9.6% to GUI input and 9.4% to walking the 2D tree. The last one follows
sibling links across separately allocated objects. Two other prefetch trials (ship discovery and GUI controls)
did not reduce the times of those paths and were removed.

`frame_tree_prefetch` hints the addresses visited 24 positions ahead in the previous inserted frame. The game
still visits the current nodes in its own order and computes the visibility, clip and draw list. In audit mode,
with a 38-ship fleet selected and a system tooltip visible across the month change, 314,216 of 6,730,014
comparable positions changed address. These are changed predictions, not wrong answers: no previous node
is read through or used as a result.

Off vs on at speed 5 and 60 Hz, same session per run, windows of 30 days in 2350, 60 in 2200, 10 in the sustained
battle. No mods except the stress mod for the battle. Alternating ABBA and BAAB groups, with a second 2350 run
starting with the opposite order. Other CPU work used about 13–14 logical cores. No frame trace or stack sampler
during timing. Each cell pools Present intervals within windows. Day timing uses total elapsed time / days
advanced. Insertions are timed over complete interior days by `phase_profile`. Tree/insert includes both GUI
layers and only the outermost call of each recursive walk. Times in ms.

| Save | Setting | Tree/insert | Inserts/s | ms/insert | Inserted/day | ms/day | fps | P50 | P95 | P99 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| b46_2350 | off | 0.613 | 35.90 | 7.94 | 135.47 | 471.10 | 38.65 | 24.04 | 31.18 | 71.28 |
| b46_2350 | on | 0.321 | 36.20 | 7.64 | 128.25 | 460.42 | 39.20 | 23.76 | 30.87 | 66.25 |
| base_2200 | off | 0.548 | 39.42 | 4.94 | 18.92 | 97.07 | 47.75 | 20.65 | 22.31 | 31.20 |
| base_2200 | on | 0.261 | 41.33 | 4.58 | 17.92 | 94.81 | 48.72 | 20.35 | 21.87 | 24.76 |
| stress46_s | off | 0.677 | 26.86 | 9.20 | 316.60 | 1222.60 | 27.35 | 29.36 | 75.25 | 158.62 |
| stress46_s | on | 0.364 | 28.56 | 8.73 | 316.90 | 1193.69 | 29.00 | 28.50 | 63.70 | 152.64 |

On minus off, means of within-group differences with approximate 95% Student t intervals over four-window groups.
The windows, not individual frames or days, are the units used to form a group.

| Save | Groups | Tree/insert | ms/insert | Inserted/day | ms/day | fps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| b46_2350 | 12 | -0.292 [-0.300, -0.283] | -0.296 [-0.589, -0.003] | -7.22 [-13.18, -1.26] | -10.68 [-24.88, +3.52] | +0.55 [+0.13, +0.98] |
| base_2200 | 4 | -0.286 [-0.321, -0.251] | -0.362 [-0.761, +0.037] | -1.00 [-4.31, +2.32] | -2.26 [-15.13, +10.60] | +0.93 [-0.88, +2.73] |
| stress46_s | 4 | -0.311 [-0.335, -0.287] | -0.437 [-0.684, -0.190] | +0.30 [-25.60, +26.19] | -28.90 [-110.30, +52.50] | +1.38 [-1.34, +4.11] |

In 2350, the two runs separately saved 9.54 and 4.91 ms/day in inserted frames; the full day's estimates were
10.72 and 10.63 ms shorter. The pooled reduction in time spent in inserted frames is clearer than the change in
whole-day throughput: the latter interval includes zero. P95 and P99 did not show a clear regression; the
within-group differences were -0.35 ms [-0.93, +0.24] and -1.21 ms [-9.27, +6.85]. In the battle, cheaper
insertions came more often, with no net saving in inserted time per day. These measurements do not justify
raising the refresh timer.

**Default: on.** The tree walk itself took roughly half as long across the three saves.
The main-thread probe only issues memory hints. It never reads data through a predicted address.
The plugin checks the loop bytes and visibility call against the SDK before installing it.

## Waiting and inserted frames (Stellaris 4.6.2)

`b46_2350`, speed 5, no mods, 60 Hz timer, smoothing on, no extra caps, tree prefetch off.
Two runs of 209 complete days. The second run paired every inserted frame with one DXGI Present
using QPC timestamps (3,671 matches in 103.47 s). The rest were ordinary frames. The first run
had 3,693 inserted frames in 105.43 s. Other processes used about 13–14 logical cores.

| Where the game drew (second run) | Count | Frames/s | ms/frame | ms/day |
|---|---:|---:|---:|---:|
| Between tick phases | 106 | 1.02 | 8.44 | 4.28 |
| Micro update, serial | 717 | 6.93 | 7.99 | 27.40 |
| Daily update, serial | 1,258 | 12.16 | 7.88 | 47.43 |
| Monthly update, serial | 147 | 1.42 | 8.13 | 5.72 |
| Between ticks (session and GUI) | 199 | 1.92 | 7.83 | 7.46 |
| After a chunk, ships | 714 | 6.90 | 9.29 | 31.75 |
| After a chunk, countries | 116 | 1.12 | 9.84 | 5.46 |
| After a chunk, other | 220 | 2.13 | 8.53 | 8.98 |
| AI steal / join loop | 140 | 1.35 | 8.53 | 5.71 |
| Ship steal / join loop | 0 | 0 | — | 0 |
| Other steal / join loops | 54 | 0.52 | 7.91 | 2.04 |

A chunk boundary is not a wait. The shared callback is called before claiming the next range.
The main thread still took an average of 4.48 countries per AI phase. After the last country
started on any thread and the main thread finished its own countries, 19.72 ms/day remained
until the last worker finished. Insertions already overlapped 8.82 ms/day of that tail. This
is concurrent time, not a measured saving against a run without rendering.

Successive polls at the same steal loop, excluding rendering, work callbacks and gaps above
50 microseconds, accounted for 13.22 ms/day: AI 10.84, ships 0.13, others 2.24. Tightening
the cutoff to 2 microseconds gives 13.13 ms/day. Blocking task joins in the simulation took
another 22.00 ms/day but have no frame check. These are wall-time estimates, not CPU cycles
guaranteed to be available. The longest observed ship poll burst was 0.25 ms.

For each of 2,228 serial in-tick insertions, replay the measured Present gap plus the time from
the end of that frame to the next observed polling interval. Keep the work and frame costs fixed,
exclude intervening frames, and allow 25 ms (1.5 periods). Only 60 partial overlaps fit, **no
whole frame**. Even granting all the partial overlaps would hide about 0.02 ms/day. This is a
trace model, not a live test of a scheduler. Do not defer frames on this evidence.

A further 24 windows of 18 days, six ABBA / BAAB groups with less background CPU work, varied only
`frame_tree_prefetch` (both arms traced). Per inserted frame the tree itself took 0.488 vs 0.244 ms.
Simulation (six phases) + inserted rendering averaged 307.41 vs 305.61 ms/day; the paired difference
was -1.80 ms/day (approximate 95% t interval -55.07 to +51.47). Of 204 complete days per arm, replay
found zero whole serial frames that fit with prefetch off and two with it on. Even granting partial
overlaps, this projects only 0.15 and 0.19 ms/day respectively, not a measured scheduling gain.

`frame_wait_profile=1` requires `phase_profile=1`. In the CSV, begin and end are TSC values.
H gives TSC frequency, AI/ship/after-chunk refresh return sites and QPC frequency. D records
day and tick count. F gives the frame return site, two callers (image-relative), parent phase
plus one and QPC bounds. P gives a poll site, count and sums of gaps up to 2 and 10 microseconds;
exclude serial sites. J is a blocking join with caller, initial state and phase plus one.
A gives the main thread ID and country count; C gives each country's thread and index. A and C
are published after the join; use timestamps, not file order. Check the log for dropped records.

Keep wait profiling off by default. Of 5,329 serial insertions replayed across the two QPC runs,
only two could fit entirely into a later wait within 25 ms. No frame-deferral switch is planned.
The roughly 22 ms/day spent in blocking joins without a draw opportunity is a separate research item.

## Inserted-frame queries: tried and removed (Stellaris 4.6.2)

At speed 5 with `render_rate=60`, an earlier sample of the late save attributed 12.48% of inserted-frame
time to ship graphics, 9.93% to map icons and 14.24% to 2D list submission. Ships still interpolate and
update effects between simulation steps. System icons also rotate through updates by frame number. Drawing
can change the font atlas and rotate graphics buffers. None of these passes can be skipped just because
the game date, camera and mouse did not change.

Three narrower call sites accounted for 88, 122 and 45 of 7,161 sampled stacks respectively (3.56% combined,
including work that must still run). We tested the following shortcuts. These names identify the test
build only; none is a current setting:

- `frame_ship_cull`: reject ships whose current origin cannot match the current system when looking for
  new graphics objects. Existing objects still update.
- `frame_mega_position`: resolve no planet for a megastructure type that needs neither the planet's
  position nor its scale. Still compute the current coordinates and run the type-specific adjustment.
- `frame_glyph_hint`: under the existing atlas lock, recheck a slot from this frame against the current
  bucket, font, character and preceding key. No cached pointer, texture or draw command.

All three off vs all three on. Same session per save, speed 5, 60 Hz timer, `frame_tree_prefetch=1`,
no extra cap, original camera, no image capture or stack sampling during timing. No mods except the
stress mod in the last save. Six adjacent pairs per save, three in each order, interleaved with single-setting
contrasts. Windows of 30, 60 and 10 days respectively. Other work used about 3.9 / 4.7 / 3.7 logical cores respectively.
Times in ms; fps and percentiles pool Present intervals within windows. Full ms/day is wall time over days
advanced. Inserted time and the six exclusive simulation phases use complete interior days only.
For example, the stress test uses 54 interior days vs 60 elapsed per arm; one average is not a subset of the other.

| Save | Three settings | Inserts/s | ms/insert | Inserted/day | Sim/day | Sim + inserted/day | ms/day | fps | P50 | P95 | P99 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| b46_2350 | off | 39.65 | 6.010 | 78.44 | 215.90 | 294.34 | 328.34 | 42.23 | 22.10 | 27.72 | 65.02 |
| b46_2350 | on | 39.51 | 5.937 | 75.44 | 214.77 | 290.21 | 320.39 | 41.96 | 22.15 | 27.76 | 62.87 |
| base_2200 | off | 41.86 | 3.521 | 10.11 | 45.08 | 55.19 | 68.64 | 51.03 | 19.25 | 20.72 | 31.61 |
| base_2200 | on | 42.47 | 3.581 | 10.61 | 44.57 | 55.19 | 69.73 | 51.19 | 19.29 | 21.12 | 28.13 |
| stress46_s | off | 32.03 | 6.531 | 161.83 | 570.35 | 732.18 | 731.38 | 34.23 | 23.56 | 50.66 | 111.58 |
| stress46_s | on | 32.69 | 6.456 | 170.49 | 596.93 | 767.42 | 771.98 | 34.76 | 23.38 | 54.72 | 102.95 |

On minus off: mean paired window differences with approximate 95% Student t intervals. A mean of window
percentiles need not match the pooled percentile above.

| Save | Inserts/s | ms/insert | Inserted/day | Sim/day | Sim + inserted/day | ms/day |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| b46_2350 | -0.11 [-1.90, +1.69] | -0.090 [-0.924, +0.743] | -3.00 [-10.68, +4.68] | -1.13 [-14.64, +12.38] | -4.13 [-17.41, +9.14] | -7.95 [-25.91, +10.01] |
| base_2200 | +0.54 [-1.47, +2.55] | +0.041 [-0.134, +0.216] | +0.50 [-0.77, +1.78] | -0.51 [-3.18, +2.16] | -0.00 [-3.67, +3.66] | +1.09 [-4.78, +6.96] |
| stress46_s | +0.60 [-0.03, +1.23] | -0.047 [-0.513, +0.418] | +8.66 [-29.60, +46.93] | +26.58 [-84.24, +137.40] | +35.24 [-111.32, +181.81] | +40.59 [-108.89, +190.08] |

| Save | fps | P50 | P95 | P99 |
| --- | ---: | ---: | ---: | ---: |
| b46_2350 | -0.25 [-1.51, +1.01] | +0.06 [-0.26, +0.38] | -0.18 [-2.21, +1.85] | -0.27 [-16.90, +16.36] |
| base_2200 | +0.20 [-0.81, +1.21] | +0.06 [-0.13, +0.25] | +0.15 [-0.52, +0.82] | -2.07 [-7.04, +2.90] |
| stress46_s | +0.23 [-0.76, +1.22] | -0.44 [-1.68, +0.80] | +1.60 [-5.00, +8.19] | -1.49 [-12.51, +9.53] |

For individual switches, two complete eight-setting blocks inside the same 24 windows per save, in reverse
order of one another. Eight pairs per switch, holding the other two fixed. First column after the save:
time inside the ship graphics update, not the whole frame. The remaining columns measure the entire insertion.

| Save | Ship graphics per insert (ship switch) | ms/insert (ship) | ms/insert (mega) | ms/insert (glyph) |
| --- | ---: | ---: | ---: | ---: |
| b46_2350 | +0.133 [+0.054, +0.213] | +0.248 [-0.394, +0.890] | -0.439 [-1.238, +0.360] | +0.096 [-0.407, +0.598] |
| base_2200 | +0.045 [+0.022, +0.069] | +0.106 [-0.130, +0.342] | +0.022 [-0.052, +0.097] | +0.009 [-0.227, +0.245] |
| stress46_s | +0.147 [+0.086, +0.209] | +0.284 [-0.469, +1.037] | -0.230 [-0.759, +0.299] | +0.214 [-0.414, +0.842] |

Separate verification windows crossed month starts with the original system camera. Additional checks used
a selected fleet, system hover and a fleet in combat. In total, 26,444,240 ship decisions, 1,525,361 three-float
coordinates and 4,101,651 glyph pointers were compared with the engine, with no discrepancies observed.
Game back-buffer thumbnails with the shortcuts off and on showed moving fleet markers, changing combat
effects and icon highlights responding to hover. These sparse samples cannot exclude brief flicker.

In 2350, the point estimate for inserted rendering was 3.00 ms/day lower with all three settings on,
but its interval includes zero, as do those for full ms/day and fps. At the narrower ship timer, changing
only the ship switch **increased** time in all three saves. In the late save 98.2% of the ship checks
could reject early, 87.8% of the megastructure queries could omit the planet and 78.3% of the glyph
hints hit. A high hit rate did not translate into a saving: the engine already rejected most ships
early, and the extra checks still had to scan objects and read their coordinates. Neither of the other
switches showed a reliable improvement in cost per insertion. All three experiments and their dedicated
SDK rules were removed. These results do not support increasing the refresh timer.

## Script errors and the old stress workload (Stellaris 4.6.2)

Separate observations, **not a speed comparison**. Loaded b46_2350 at speed 5 with either the old sustained
stress mod or the 24-descriptor playset. A temporary observer counted script diagnostics from the first
simulation tick, the in-memory scope dumps in CContextTrigger, and calls to the log file's byte sink. Excluding
the two partial days left 181 days per run. One failed switch can also report an undefined target; one
message can span many lines. Writes below are for the invalid switches only.

| Workload | Script messages/day | Invalid switches/day | Switch messages written / attempted | Writer appends/switch |
| --- | ---: | ---: | ---: | ---: |
| Old stress mod | 5,382.97 | 2,281.08 | 376 / 412,875 | 3,205.5 |
| 24 descriptors | 2,497.94 | 2,392.94 | 433,099 / 433,122 | 53.1 |

The old mod's ship loop accounted for 411,135 failed switches. The game serialized a scope of 9,380 to
14,281 bytes each time. Bounded formatting failed, the logger received the literal format string, and only
one copy reached the byte sink. Counting visible errors alone pointed at buildings instead. In the other run,
433,104 switches came from the owner checks on lines 40 and 96 of `!!!_ag_origin_decision.txt`; random state
in the serialized scopes made nearly every message different.

The generator now switches scope **after** resolving the guarded dynamic key. On the same starting save,
the regenerated default and sustained workloads ran for 124 and 94 days respectively without a runtime
diagnostic from the stress scripts. Earlier stress results above describe the old workload. The optional
`--script_errors` event reproduced 123 and 2,400 failed switches per active day, on the main thread.
It does not reproduce the thread distribution of decision checks. No diagnostic suppression or engine-side
optimization was added.

## The GUI caches (`ui_power_cache`, `fleet_upgrade_cache`, `cursor_path_cache`, `tooltip_cache`)

Stellaris 4.5.4, the `fmbase` save (year 2343), no mods, 1280x720 window. The player's largest fleet (139 destroyers) is
selected with the bench DLL's `select`, so the fleet window is open on it; the mouse is the bench DLL's `mouse` (the
engine's own position query answered with a fixed point), on a system in the galaxy view unless stated. Measured by the
plugin's counters over windows of 10 s (`bench/scripts/gui_check.py`). The game was paused; its main loop then runs
the GUI update about 200 to 330 times a second on this machine.

What the engine recomputes on every GUI update in that scene, and what it costs each time:

| asked for by | engine work | ms per GUI update |
|---|---|---|
| the fleet window entry's update (all of it) | name, power, hull / armor / shields, orders, upgrade button, ship list | 0.91 to 1.00 |
| of which the upgrade button's `CanAffordUpgrade` | every ship's upgrade cost against the treasury, with the cost text | 0.41 to 0.45 |
| of which the power string | every ship's stats from scratch | about 0.2 |
| the cursor's `CalcCanMoveTo` (one selected fleet) | a path search to the hovered system | 0.15 to 0.25 |
| the hovered system's tooltip | built again, to be compared with the text on screen | 0.20 |
| a ship row's tooltip in the fleet window | built again | 0.10 |
| the leader portrait's tooltip | built again | 0.19 |

With the four caches on (two alternations, 10 s each):

| | caches off | caches on |
|---|---|---|
| fleet window entry update | 0.907 / 0.997 ms | 0.325 / 0.351 ms |
| GUI updates in 10.2 s | 2220 / 1948 | 3368 / 3106 |
| upgrade checks computed | every update | 40 / 62 |
| path checks computed | every update | 20 / 20 |
| tooltips built | every update | 70 / 90 |

One GUI update of that scene takes about 4.9 ms without and 3.2 ms with the caches. While the game runs at speed 3 the
entry update takes 1.25 ms without and 0.65 ms with them (the caches are refilled on every game day).

Verify modes (`tooltip_cache=2`, `fleet_upgrade_cache=2`, `cursor_path_cache=2`: the engine answers every time and
the kept answer is compared with it):

| | comparisons | mismatches |
|---|---|---|
| paused, mouse on a system, a ship row, the leader: tooltips | 6398 | 0 |
| paused: upgrade check | 6487 | 0 |
| paused, mouse on a system: path check | 2665 | 0 |
| running at speed 3 for 122 days, mouse on a system: tooltips | 683 | 2 |
| running: upgrade check | 712 | 0 |
| running: path check | 933 | 0 |

The two tooltip mismatches are the hovered system's tooltip changing inside a game day (fleets moving in and out): the
kept text was 47 and 140 ms old, which is the staleness `tooltip_cache_ms` bounds.

Also measured there: in the system view the cursor update's object picking (`GetSelectableAt`) is 0.1 % of the main
thread, so nothing was done about it; the fleet map icons ask for the cheap sum of per-ship values, not the full
recomputation.

## Which design is the latest (`latest_design_cache`, `design_upkeep_once`)

Stellaris 4.6.0, a save of year 2350 (huge galaxy, 30 + 30 AI empires), no mods, paused, the player's largest fleet
(38 ships) selected with the bench DLL, the mouse (the bench DLL's) on the map. `bench/scripts/gui_check.py`, windows of
10 s, every GUI cache switched together:

| | fleet window entry's update | upgrade check | latest design | design values |
|---|---|---|---|---|
| caches off | 0.58 to 0.59 ms | every update | every update | every update |
| caches on | 0.16 to 0.20 ms | 10 or 11 asked, 7,600 to 10,600 kept (0.24 to 0.27 ms each) | 41 to 45 asked, 22,800 to 31,800 kept | 175 to 191 evaluated |

Verify modes in the same scene, two windows: 0 mismatches in 136,000 latest-design answers, 389,000 design values and
778,000 category multiplier sets (1.72 million more reused), 0 in 16,900 upgrade checks and 8,400 tooltips. With the
verify modes on, the engine's own lookup takes 0.005 ms and one design evaluation 0.005 ms; the upgrade check as a whole
0.19 to 0.20 ms.

A start save does not show any of it: with the three starting corvettes selected the GUI never asks for a latest
design (one design per ship size). In the running game (the same save, 25 s at speed 5) `design_upkeep_once` reused
65,800 category multiplier sets and computed 41,400.

## The game start (`startup_log_linear`, `startup_file_cache`, `startup_lookup_hash`, `startup_script_reader`)

Stellaris 4.6.0, `stellaris.exe -dx11` started directly, the plugin injected 5 s after the start (as the launcher
loads it), timed by the engine's own "Startup real time" line in `time.log`; two starts each way, alternating.
"Ancient Empire" is that mod alone, the playset has 22 mods, the last column adds Ancient Empire and one more large mod
to it.

| engine start-up time, s | vanilla | Ancient Empire | 22 mods | 24 mods |
|---|---|---|---|---|
| no plugin | 23.2 | 53.4 | 54.9 | 118.1 |
| plugin | 16.0 | 26.9 | 25.4 | 47.4 |
| plugin, `startup_script_reader=0` | 18.5 | 32.0 | 30.5 | 54.0 |
| main thread, script databases and after: reader off / on | 8.5 / 7.0 | 20.3 / 15.9 | 16.9 / 14.0 | 37.3 / 30.9 |

The two rows with the plugin are one session; the row without it was measured earlier the same day. The first start
after a change of the mod set is slow before the script databases load (the asset loading phase, which the plugin does
not touch): that is most of the vanilla and 22-mod difference between the reader off and on, where the comparable
starts differ by about 0.5 and 2.5 s. The main-thread row does not have that problem.

Verify modes (`startup_file_cache=2`, `startup_lookup_hash=2`, `startup_script_reader=2`), one start per mod set, no
mismatch in any. With the 24 mods: 2.85 million file answers, 264,000 modifier lookups, 126,000 skipped walks of the
pending references, 2.48 million trait lookups, 134,000 static modifier lookups, 134,000 generated texts (1.27 million
arguments, 119 MB), 213,000 `ReplaceAll` calls (1.81 million occurrences), 102 extensions of the lexer's name table
(132,000 tokens), 108,000 reader scans of the global variables. The script documentation logs
(`logs/script_documentation`) are byte for byte the same with and without the plugin; `error.log` has the same number
of lines, and the lines that differ are of the same kinds and number as between two starts without the plugin.

What is left of a 24-mod start with the plugin (47 s): about 17 s before the script databases (half of it waiting for
the parallel asset loading), 12 s in the script databases, 19 s after the full bar, most of it the compilation of
scripted triggers and effects for every different set of arguments.

## Script triggers, the per-ship update, the fleets' daily update (Stellaris 4.6.2)

Saves: `b46_2350` (year 2350, huge galaxy, 30 + 30 AI empires, no mods; 270 ms per game day with the plugin) and
`stress46_s`, the same save with the stress mod's sustained scene (see the [bench README](README.md#stress-test-mod):
about 2,000 ships in one battle, three times the AI pops; 600 to 700 ms per game day). Sampled before the changes
(120 s, every thread): `CTrigger::Evaluate` inclusive is 14.8 % of the main thread on `b46_2350` and 23.7 % in the
stress scene, `UpdateShipParallel` 4.3 % and 6.5 %, `CFleet::DailyUpdateSerial` 2.7 %.

**`trigger_eval`.** The verify mode evaluates every tree both ways; the two take turns at going first and only the
first run of a tree is timed, so both sums are over like trees with a cold cache:

| scene | trees compared | mismatches | a tree, the engine | a tree, the loop | |
|---|---|---|---|---|---|
| `b46_2350`, 40 days at speed 5 | 37.0 million | 0 | 0.327 us | 0.275 us | -15.9 % |
| stress scene, 40 days | 52.5 million | 0 | 0.430 us | 0.385 us | -10.5 % |
| `b46_2350` paused with a fleet window open, then 25 days | 22.4 million | 0 | 0.106 us | 0.087 us | -17.5 % |

Times the share of trigger evaluation that is about 2 % of the main thread on the late save and 2.5 % in the stress
scene. In the stress scene 39,000 nodes had a scope of the wrong type and went to the engine's error path. What the
loop does not buy: the node objects are separate allocations, and the cache misses of walking them only moved from
the engine's AND loop into the plugin's (the sampled self time of the engine's AND body was 3 % of the main thread and
looked removable; it was those misses). The scope's `IsValid` is asked 0.6 times per tree instead of once per node that has a scope mask, and not at all for
the trees a scope change starts (`CContextTrigger` has just asked).

**`ship_parallel_chunk`.** The main thread's time in `UpdateShipParallel` per tick, with the chunk size changing at
every tick (the plugin's measurement mode `ship_combat_only=4`), so that every size sees the same battle; means of
three or four rounds of 300 to 400 ticks:

| ships per chunk | `b46_2350` (17,600 ships, 50 to 330 fighting) | battle (19,300 ships, 1,300 to 2,200 fighting) |
|---|---|---|
| the engine's (`ships / tasks / 3`, about 180) | 0.63 ms | 13.2 to 16.1 ms |
| 1 (the plugin's default until now) | 0.92 ms | 4.7 to 5.8 ms |
| 4 | 0.62 ms | 4.8 to 5.6 ms |
| 8 | 0.53 ms | 5.0 to 5.4 ms |
| 16 | 0.38 ms | 4.9 to 6.1 ms |
| 32 | 0.62 ms | 5.1 to 5.9 ms |
| 64 | 0.41 ms | 5.7 to 6.8 ms |
| 128 | 0.45 ms | 7.3 to 8.7 ms |
| the fighting ships alone (`ship_combat_only`) | 0.55 ms | 4.7 to 6.2 ms |

Outside a battle the numbers scatter (the waiting main thread may draw a frame), but one ship per chunk is the worst
there by a wide margin: 17,600 claims of one ship. In a battle everything from 1 to 32 is the same and the engine's
own chunk is three times slower. 16 is the default: 0.5 ms per tick less than before on the late save (5 ms per game
day), the same as before in a battle.

**`ship_combat_only`** (off). Exact: its verify mode predicts, before the engine's tick, which ships fight and every
ship's random number, and compares with the engine's calls of the per-ship function: 6.8 million ship updates on
`b46_2350` and 7.9 million in the stress scene, every number, the fighting set, the call count and the random counter
equal. Not faster: the pass over the ship array is 0.16 to 0.23 ms per tick (the fleet handle of 17,600 ships, a cache
miss each), a fighting ship's step 4.5 to 8 us, and a parallel region costs the main thread about 0.3 ms to start and
wait for however little it holds, so few fighting ships run serially (below about 60) and many run as the engine's
region would with a good chunk size.

**`fleet_daily_dead_code`.** From the samples: `CFleet::GetLeader` called from the daily update is 0.23 % of the main
thread, the unread ship array 0.07 %, together about 0.8 ms per game day.

**All three against the settings before them** (`trigger_eval=0 ship_parallel_chunk=1 fleet_daily_dead_code=0`
against the defaults), `scripts/phase_ab.py`, blocks of 10 game days alternating in one run:

| scene | days per arm | simulation phases, before | after | difference (95 % interval) | medians |
|---|---|---|---|---|---|
| `b46_2350` | 200 | 221.3 ms | 210.2 ms | -11.1 ms +/- 9.0 (-5.0 %) | 209.4 / 197.3 |
| stress scene | 100 | 726.5 ms | 718.3 ms | -8.3 ms +/- 44 (-1.1 %) | 718.2 / 692.6 |

On the late save the wall time per normal day went from 289 to 278 ms (medians 268 / 253), the daily AI phase from
22.6 to 21.3 ms. In the stress scene only the AI phase's change (27.7 to 22.4 ms, +/- 3.6) is outside the noise of a
day there.

**Measured and left alone.** The cloak check at the end of `CCountry::CanSee(CFleet)`: the whole function is 0.3 % of
the main thread (28,000 calls a day). `CModifierNodeManager::CollectInvalid` and the AI's fleet sort by distance: not
among the first forty functions of the worker threads, no samples on the main thread.

## The simulation options new in 0.10.2 (Stellaris 4.6.2)

`sim_prefetch`, `market_rule_once`, `sensor_storm_once`, `species_scratch_fill`, `modifier_scan_simd`,
`utility_slot_prefix`, `aura_fleet_chunk`, `design_batch` and `design_available` switched off and on together, three
nine-day pieces a month in the order off/on/off, then on/off/on, for twelve months of one session. Galaxy map, speed 5,
the default settings otherwise. Days around the first of a month are left out; the interval is over six two-month blocks.

| ms per game day | off | on | saved, 95 % interval | shown frames/s off / on |
|---|---:|---:|---:|---:|
| `b46_2350`, no mods | 223.6 | 208.1 | 15.6 [4.2, 26.9], 7 % | 59.6 / 59.6 |
| `heavy46_2280`, 14 mods | 811.5 | 583.0 | 228.4 [192.3, 264.5], 28 % | 59.9 / 59.8 |

The longest main-loop frame of the heavy save outside the first of a month went from 2,278 to 958 ms. Released 0.10.1 in
sessions of its own, over the same dates: 228.8 and 871.1 ms.

`combat_target_wake` alone, twelve months of the heavy save: 552.4 off, 545.7 on, saved 6.7 [-17.1, 30.5], which a whole
day cannot resolve. Timed directly it saves 0.5 (`b46_2350`) to 1.3 ms a day (`heavy46_2280`).

Every option that has a check mode ran in it for 40 days (`b46_2350`) and 36 days (`heavy46_2280`): no difference. Three
saves of one paused moment with the options on, off and on again were identical byte for byte, on both saves.

Big battles with the same options off and on in turn: 100 ships with 53,200 turrets 14.5 and 14.3 frames/s, a strike
craft battle (`stress46_h`) 11.5 and 11.9; longest frames alike. `turret_store` switched off and on twice while the
turrets fired: no fault.

One stop is still there: on the first of some month the heavy save halts for several seconds (7.5 s in the session above,
17 s with 0.10.1).

Data: [`simulation-0.10.2`](data/simulation-0.10.2).

## The inside of a system on its own thread (`scene_thread`, Stellaris 4.6.2)

`scene_thread` switched off and on in turn within one session, every other option on in both, speed 5, 1920x1080 at
60 Hz, Ryzen 9 7950X. Shown frames are counted at the swap chain. The ratio compares each piece with its two neighbours.

| Scene | ms per game day, off / on | ratio | shown frames/s, off / on | longest gap in ms, off / on |
|---|---:|---:|---:|---:|
| strike craft battle (`stress46_h`), from start to end, two battles | 1,390 / 949 | 0.64, 0.76 | 16 / 60 | 123 / 37 |
| 100 ships with 53,200 turrets against 230 ships | 1,064 / 840 | 0.80 | 15 / 60 | 475 / 23 |
| ordinary battle, 225 ships | 177 / 158 | 0.88 | 35 / 60 | 45 / 21 |
| calm system, `b46_2350` | 274 / 220 | 0.80 | 44 / 60 | 304 / 19 |
| the same in another session, the last build but one | 282 / 232 | 0.82 | 44 / 60 | 111 / 20 |

A strike craft battle never runs the same way twice and gets cheaper towards its end, so one of its two battles began with
the option off and the other with it on. The ordinary battle was run in one order only.

What is not drawing gets slower while the option is on: 5 % for the turret scene, 1 and 24 % for the two strike craft
battles. The likely reason, not verified, is memory bandwidth shared with the thread that draws. Two or three helper
threads instead of five made no difference.

Three saves of one paused moment with the option on, off and on again were identical byte for byte (strike craft battle
twice, calm system three times). Pictures of the paused scene differ from the game's own as much as two of the game's own
differ from each other.

Other plug-ins' hooks on `IDXGISwapChain::Present`: none of their calls came from the drawing thread in two minutes of a
calm system and one of the strike craft battle; the main thread made one for every frame handed over. A command of the MCP
bridge took 81 ms on average instead of 13, because the game hands over ten frames a second.

Loading a save from the game's own menu while a system is in view (paused, running, in the middle of a battle, with 14
mods), going to the main menu and quitting were each tried at least once with the released code or the build before it.
Not tried: a real switch to exclusive fullscreen, displays other than 60 Hz, recorders and overlays that hook `Present` only.

Data: [`scene-thread-0.11.0`](data/scene-thread-0.11.0).

## 0.12.0 against 0.11.0 (Stellaris 4.6.2)

Four sessions per save in the order old, new, new, old: the same save, galaxy map, speed 5, default settings, 59 days
timed from the first change of date. Ryzen 9 7950X, 1920x1080 at 60 Hz. The frames are those of the game's main loop.

| Save | ms per game day, 0.11.0 / 0.12.0 | saved | main-loop frames/s |
|---|---:|---:|---:|
| `b46_2350`, no mods | 238 / 233 | 2 % | 45.5 / 45.8 |
| `heavy46_2280`, 14 mods | 602 / 504 | 16 % | 17.2 / 19.9 |

One of the two old heavy sessions had a single frame of 5.8 s that no other session had. It is left out above; with it the
old version takes 652 ms a day. Two sessions a side are too few for an interval: the two pairs of the heavy save differ by
106 and 92 ms a day, those of the other save by 4 and 6. Big battles were not measured for this version.

What the options save by themselves, each measured by its own direct timing or by switching it within one session, with 95 %
intervals where there are any. They were measured at different times and do not add up to the table above.

| Option | `b46_2350`, ms a day | `heavy46_2280`, ms a day |
|---|---:|---:|
| `design_defaults_parallel` | 0.3, interval includes 0 | 93.0 [45.4, 140.5] |
| `fleet_sources` | | 18.0 [3.2, 32.9] |
| `failed_path_proof` | 2.20 [2.09, 2.31] | 3.94 [-0.07, 7.96] |
| `galaxy_pin_batch` | 0.97 ± 0.28 | 1.83 ± 0.28 |
| `ship_override_span` | 0.70 [0.65, 0.74] | 0.35 [0.32, 0.38] |
| `sim_prefetch_sail` | 0.31 [0.17, 0.46] | 0.17 [0.03, 0.31] |
| `opinion_prefix` | | 0.33 [0.09, 0.57] |
| `decision_prefix` | | 6.9 [4.6, 9.2] of worker threads' time |

`bypass_access_once`: a fleet's path search in the heavy save takes 108 instead of 224 µs where the country's access table
is short. `star_sources` and `military_border_sources` save 127 and 88 µs per search there; replaying the recorded
searches, the last country finishes about 14 ms a day earlier. Founding a country in the heavy save: a frame of 4.9 instead
of 7.4 s (`design_defaults_parallel`); the first month after loading spends 2.9 instead of 3.5 s on default designs.

`variable_names`: with these 14 mods the engine's table of 65,535 names is full while the scripts still load, and every name
after that gets the same invalid number, so different variables overwrite one another. With variables in a table of their own the
engine's holds 58,600 names after loading and 59,050 after 360 days, the other one 40,391 variables. Flags and event
targets still share the 16-bit table. A save written with the full table has already lost the variables without a number, and
what a mod sets only once stays missing in it: `heavy46_2280` logs 344 lines about four `giga_ai_savings_*_fraction`
variables that 0.11.0 did not log, because it read another variable's value instead.

`opinion_prefix`, `star_sources`, `military_border_sources`, `failed_path_proof` and `variable_names` ran together in check
mode for 30 days of the heavy save: 370,642, 5,493, 4,413, 1,370 and 463,368 comparisons, no difference. Saves of one paused moment
of `b46_2350` with 0.11.0, 0.12.0 and 0.12.0 with everything off were identical byte for byte.

The first game day after each start of the game halts about 0.4 s longer than with 0.11.0, once: several options install their
hooks then, one after the other.

Data: [`simulation-0.12.0`](data/simulation-0.12.0).

## 0.12.1: script flags beyond the 16-bit name table (Stellaris 4.6.2)

0.12.0 gave script variables a table of their own, but flags still shared the engine's 65,535 names with the event targets.
About 49,000 of the 58,600 names of `heavy46_2280` (14 mods) are flags the scripts register while they load, so more mods
fill the table again, and a flag without a number is never set. With `wide_flags`, new flag names go to a table of the
plugin once 60,000 names are in use; the rest of the engine's table stays free for event targets.

Tested with a mod that only adds names:

| | `wide_flags=0` | `wide_flags=1` |
|---|---:|---:|
| `heavy46_2280` and 40,000 more names: names in the engine's table | 65,535 (full) | 60,846 |
| flags in the plugin's table | | 39,085 |
| test flags in the save (30 kinds of objects, static and `flag@scope`, timed, 1,000 on one object) | 0 | 1,176 |

- A save of one paused moment is the same byte for byte with 40,000 unused names more and without them, on or off. The same
  holds for `b46_2350` (no mods) with 55,000.
- Check mode compares every lookup with the spelling: 162 million lookups in 360 days with the table overflowing, no
  difference. The plugin's table grew by 128 KB in that year.
- The limit crossed in play (59,947 names after loading, crossed on the third day), and while a save is read: both work.
- Cost of the `has_*_flag` lookups while overflowing, per game day: main thread 2.86 to 2.75 ms, all worker threads
  together 12.5 to 14.0 ms, one session of 30 days each. Below 60,000 names nothing changes.

Not tried in the game: flags on ideologies and in the DLC recommendations, and multiplayer. A flag an old save has already
lost does not come back. Without the plugin, the names beyond the engine's table are lost as before.

Data: [`wide-flags-0.12.1`](data/wide-flags-0.12.1).

## Tried, no measurable effect (not shipped)

| Idea | Save | Wall time | Process CPU |
|---|---|---|---|
| Outliner update every 500 ms instead of the engine's 100 ms while the simulation runs (hook on `CCountryTabbedOutliner::Update`, the function is two wall-clock timers and nothing else) | late game, 8 groups | -0.1 % (-4.4 .. +4.5) | -9.4 % (-20.6 .. +3.4), inconclusive |

The static sweep estimated 2 to 4 % of the main thread for the outliner; with the frame cap already on, the interval
change was not distinguishable from noise, so the hook was dropped.

## Where the time goes, per kind of day (`phase_profile`)

Late-game save `late_base` (2347.01.01, pinned), the plugin's defaults plus `phase_profile=1`, 400 game days at speed 4,
no mods, machine otherwise idle. The plugin times the engine's phases with rdtsc at their entry points and keeps one
record per game day (`bench/scripts/phase_report.py`, raw data in [`data/phases-late-4.5.2/`](data/phases-late-4.5.2/)).
Means over the days of each kind; incomplete days and outliers (wall time above 3x the group's median) are left out.
Milliseconds per game day; the share is of that day's wall time.

| | normal day (387 days) | 1st of a month (11) | 1 January | 1 July |
|---|---|---|---|---|
| wall time | 211 (median 193) | 699 | 1435 | 1550 |
| micro update (10 ticks) | 65 (31 %) | 68 | 69 | 63 |
| daily update | 79 (38 %) | 84 | 74 | 122 |
| monthly update | - | 422 (60 %) | 375 | 420 |
| yearly update | - | - | 10 | - |
| AI update, including the wait for the workers | 16 (7 %) | 24 | 15 | 37 |
| autosave: game-state dump on the main thread (`CSaveGameTaskManager::Update`) | - | - | 622 (43 %) | 636 (41 %) |
| frames drawn inside ticks | 12 (6 %, 1.9 frames) | 57 (5.8 frames) | 63 (7 frames) | 58 (7 frames) |
| frames drawn between ticks | 0.4 (0.1 frames) | 0 | 161 (27 frames, while the save waits) | 179 (28 frames) |
| the frame function's own GUI update and draw (5 iterations a day) | 37 (18 %) | 43 | 44 | 35 |
| unaccounted | 0.5 | 0.4 | 1.7 | 0 |

- The accounting is complete: the phases add up to the wall time within about 1 ms.
- A game year on this save: 348 normal days at 211 ms = 73 s, twelve month starts about 8 s (the monthly update alone
  about 5 s), two autosaves about 1.6 s. The spikes are about 8 % of the wall time, but they are all of the hitching.
- The frame function runs five times a game day (two ticks per iteration at this speed); with the frame caps only about
  two frames a day are drawn on a normal day.
- An earlier run of the same 400 days measured normal days at 201 ms (median 187): the machine's load moves the absolute
  numbers by about 10 % between runs, the shares stay.

## The monthly update, decomposed (`phase_extra`)

`phase_extra` hooks any functions of the exe (by RVA, function starts only) while the game runs and times them like the
fixed phases, so a phase can be split level by level without rebuilding. Four rounds on the same save, five month starts
each: every round hooked the direct callees of the previous round's biggest items. The settings of the last round are in
[`data/phases-late-4.5.2/monthly_r6_settings.ini`](data/phases-late-4.5.2/monthly_r6_settings.ini), the records next to it.
A first-of-month day is 620 to 710 ms (a normal day about 200); `CGameState::MonthlyUpdate` is about 415 ms of it.
Exclusive time per leaf, ms per month start, 4.5.2 RVAs:

| Leaf | ms | calls x each | What it is |
|---|---|---|---|
| Pop-group size changes (growth, decline, migration landing) | ~135 | | `CColony::ApplyMonthlyGrowth` -> `AccessOrAddPopGroupAddSize` -> `CPopGroup::AddSize` / `MoveSizeFrom` |
| &nbsp;&nbsp;`CModifierNodeBase::Update` (0x238300): modifier nodes recomputed | 61 | 45.8k x 1.3 us | every size change invalidates the colony's nodes, the next read recomputes; a normal day has 9.6k calls, 1.6 ms |
| &nbsp;&nbsp;`CPopGroup::MoveSizeFrom` (0x67E240) | 38 | 1650 x 23 us | migration categories, ethics attraction, species deconversion, Robin-Hood tables |
| &nbsp;&nbsp;invalidation helper 0xDB0D20 (modifier manager AddInvalid, InvalidateChildren) | 31 | 800 x 39 us | |
| `COnActionDatabase::PerformEvent` (0x3F9F50) | 70-89 | 2500 x 28-35 us | on_pop_growth and the like: the trigger of every event attached to the on_action is evaluated (`CEvent::IsValid`), most do not fire. Normal days: 325-440 calls, 6-7 ms (3 %) |
| Pop job assignment: `NPlanetJobs::UpdatePopJobs` -> 0xB36CC0 (the AssignPopsToJobs core) and its callees | 45-75 | 8-9 calls | the core's own part 17-47 ms (includes the wait for its parallel part), 0xB358B0 12, 0xB340B0 8, 0xB34790 5 |
| Parallel phases the main thread waits for: 0x2ADC10 (a country monthly phase), ship upkeep (0x1B4D690) | 24 + 20 | 1 each | the slowest chunk |
| `on_monthly` on_action (0xE1C3F0) | 19 | 1 | script events |
| Armies (`NPlanetArmies`, 0x945C60) | 14 | 446 x 31 us | |
| Leader cost and cap per country (0x775220) | 10 | 78 x 134 us | |
| Remaining own time: `MonthlyUpdate` itself 6-36, country serial update 15, colony update 10, `UpdatePopJobs` 10, 0xDBADC0 11, assembly 6, decline 5, ... | ~80 | | |

On a month start the daily update also costs 15-20 ms more than usual and 5.8 frames are drawn inside the long tick
(+45 ms). Candidates, by value against risk: batching the modifier invalidation over a colony's monthly pass (up to about
-70 ms, needs the callers of the 45.8k node updates checked first, since growth code may read the intermediate values);
skipping the second pop-job pass when the first changed nothing (-30 to -40 ms, semantics to confirm); longest-first
ordering of the parallel phases (up to -20 ms). The on_action cost is script trigger evaluation and has no safe shortcut
in the plugin.

**Where the 45k `CModifierNodeBase::Update` calls come from** (`phase_callers=0x238300`, call sites recorded per day
kind, [`monthly_r7_modnode_update_call_sites.json`](data/phases-late-4.5.2/monthly_r7_modnode_update_call_sites.json);
times here are inclusive of nested node updates, so they overlap):

| On a month start (per month start) | calls | inclusive | each |
|---|---|---|---|
| the modifier manager's flush loop (0x231B20): every invalidated node recomputed on demand | 29k | 64 ms | 2.2 us |
| inside the pop-group add path (0xDB0BB0) | 500 | 17 ms | 34 us |
| pop-group helpers 0xDAFAB8 / 0xDAFB10 | 1230 / 730 | 12 / 8.5 ms | 10-12 us |
| pop job assignment (0xB35F30), `UpdatePopJobs` | 370 / 1130 | 8 / 7 ms | 22 / 6 us |
| 0xDB0C60 (pop-group removal path) | 240 | 8 ms | 33 us |

The 10-34 us calls are each a flush: a pop-group change invalidates the colony's modifier subtree and the next modifier
read, inside the same change or the next step of the colony's monthly pass, recomputes it, about 2,900 times per month
start. On a normal day the whole thing is 1.4 ms (0.6 ms from `CCountry::DailyUpdateSerial`, 0.4 ms from the flush
loop).

**The colony pass's modifier work (`colony_monthly_batch`).** Read out of `CColony::MonthlyUpdateSerial` (0xDC43E0)
and its helpers: the pass applies amounts the parallel demography pass computed beforehand (migration, growth,
assembly, decline), one pop group at a time; after each change `CColony::OnAddPops` / `OnRemovePops` force the colony's
node up to date (`CModifierNodeBase::Update` at 0xDAFAD3 / 0xDAFB55), recompute the cached values
(`MicroUpdateCachedValues` at 0xDAFAE2 / 0xDAFB64) and invalidate the node again when they changed, and a new pop
group's node is refreshed at creation (0xDB0C34, 0xDB0CF0 / 0xDB0CF9). Nothing in the pass needs those intermediate
refreshes (the amounts are precomputed), so the first version skipped them for the colony whose pass is running and did
them once at its end: measured in one continuous run with the setting alternating from month start to month start (24
month starts, [`colony_batch_interleave_24m.json`](data/phases-late-4.5.2/colony_batch_interleave_24m.json), the mode
of each in `..._modes.json`), 37.9k forced refreshes skipped, monthly update 380.7 ms on against 378.6 ms off: nothing.
`Update` only works when the node's dirty flag (+0x108) is set, and the events fired by every change (2,400
`PerformEvent` calls per month start) read the colony's modifiers in between, so the node was rebuilt on demand before
the forced refresh ran; the invalidation (`CColony::InvalidateModifier` 0xDACEF0: dirty flag, `InvalidateChildren`
0x238430, `AddInvalid`) and the reads drive the rebuilds. What does save: `1` additionally holds the modifier
manager's flush while a colony's pass runs (about 14 per month start fall inside the passes; the next flush after the
pass rebuilds the dirty nodes once; on-demand readers are unaffected), `2` also freezes the colony's node during its own
pass (about 1,300 reads of it per month start from inside the pass get the pre-pass node; it is rebuilt once at the end
and the colony invalidated again). Three-way run, 36 month starts
([`colony_batch_interleave3_36m.json`](data/phases-late-4.5.2/colony_batch_interleave3_36m.json)): monthly update
369.7 ms off, 358.3 ms with `1`, 345.2 ms with `2` (medians 366 / 356 / 345); a second run of 72 month starts
([`colony_batch_interleave3_72m.json`](data/phases-late-4.5.2/colony_batch_interleave3_72m.json), the autosave days
spread over the modes): 397.3 / 387.1 / 349.3 ms (medians 403 / 361 / 356). `2` takes 25-48 ms off the month-start
monthly update (-7 to -12 %), about -1 ms per day averaged; `1` alone is within the noise of these runs (-3 to -10 ms
means, -10 to -42 ms medians). 124k forced refreshes skipped, 1,051 flushes held and 31k reads of a frozen node over
the 72 months, no mismatch reported by the engine.

**The second pop-job pass (`pop_jobs_single_pass`).** `NColonyUpdate::MonthlyUpdate` (0xE3BFA0) calls
`NPlanetJobs::UpdatePopJobs(date, span of all colonies)` (0xB25DF0) twice in a row with the same arguments (calls at
0xE3C189 and 0xE3C1AE; the cheat-mode daily variant 0xE3BF20 has the same pair). Per month start on the late save
(`phase_callers=0xB25DF0`): the first call 64 ms, the second 32 ms, inclusive of their parallel weight phases; the
daily single-colony path (0xB264A0, colonies whose buildings changed) 3-4 calls a day of 0.3 ms. What the second pass
does, read out of `AssignPopsToJobs`: it rebuilds everything from the first pass's output. The first pass's promotion
tail moves a promoted pop group into the job's category and re-adds it to the job (`CPopJob::AddPopGroup`), so
promoted pops are not left jobless; what the second pass can change is what the first's modifier invalidations (job
checksums -> `UpdateEconomicResources` -> `CCountry::InvalidateModifier`) move in job slots and workforce, and the job
weights that read the assignment (11 of the 365 vanilla jobs: the four zoo animals' `num_assigned_jobs`, healthcare's
and five others' `free_amenities`, one `free_jobs`). The engine's own daily recompute is a single pass. The option
skips the second call (both pairs); the month's assignment is then the first pass's, one iteration behind the engine's
where those inputs changed, until the next recompute. Measured in one run with the setting alternating from month start
to month start (36 month starts,
[`pop_jobs_single_pass_interleave_36m.json`](data/phases-late-4.5.2/pop_jobs_single_pass_interleave_36m.json)): monthly
update 346.0 ms off, 309.5 ms on (medians 335.8 / 298.0), -36 ms or -11 % of the month-start monthly update, about
-1.2 ms per day averaged; 18 second passes skipped, no error.

**The first pop-job pass, sampled.** The plugin flags the pass's window in its shared statistics (`jobs_tid` /
`jobs_active`; the month start likewise as `monthly_*`) and the sampler outside the game takes the main thread
(`sample_thread.py ... jobs`; 17 month starts, 2,123 samples; the pass 73 ms by the plugin's own timer). Of the pass:
the promotion tail of `AssignPopsToJobs` (0xB35F30) 47 %, of which `CPopGroup::MoveSizeFrom` 24 %, the creation of
the new groups 11 % and their two synchronous node updates 10 %; the assignment body (0xB36CC0) 27.5 %, of which the
assignment and checksum loop with the country invalidation cascade 10 %, the parallel weight phase 6 %, the sort 3 %;
the `UpdateModifier` loop at the start 14 % (the colony nodes are dirty again after the monthly colony pass: a
country-level invalidation late in it dirties every colony); the precalc flags, `UpdateAvailableJobs` and
`BuildUpdateData` 10 %. Across all of it, the scripted trigger evaluation of the modifier updates (triggered modifiers)
34 %, and `CPopFaction::UpdateSupportAndApproval` 19 %: every move of pops between groups runs it for each faction the
group belongs to (`AddStat<CFactionsStat>` and `ValidateStats` in `MoveSizeFrom`), `CalcSupport` then `CalcApproval`
over the faction type's demands (scripted triggers), then the member groups invalidated when the approval changed.
Over the whole month start (`CGameState::MonthlyUpdate`, 20 month starts, 14,840 samples): `NColonyUpdate::MonthlyUpdate`
61 % (the colony pass 34.5 %, the pop-job pass 18 %, the parallel colony phase 7 %), spin-waits on parallel jobs 12 %,
on_action events 7.5 %, the faction recomputation 6 %, scripted trigger evaluation 32 % in all.

**`pop_faction_batch`.** `CPopFaction::UpdateSupportAndApproval` (0x699D60) is hooked; inside a window its calls are
recorded per faction and run once each when the window ends, in order of first appearance: `1` the window is each
pass of `UpdatePopJobs`, `2` the whole `NColonyUpdate::MonthlyUpdate` (0xE3BFA0, hooked for the window; growth,
migration, decline, assembly, the passes). Nothing in either window reads a faction's support or approval: the
promotion loop decides by precomputed category flags, the job scripts and the growth and migration code do not read
factions, the factions' own monthly update and the vanilla `on_pop_growth` / `on_pop_assembly` / `on_pop_group_added`
events do not either. The values are those of the same final state; what differs is that a faction whose values
changed and changed back inside the window is not invalidated or flagged then, and a mod script reading them inside
the window would see the values from before it. Verify modes `3` / `4` run the engine's calls and at the end of the
window of `1` / `2` recompute every touched faction from the final state and compare the stored 24 bytes: 547 checks
over 10 passes and 869 over 15 month starts, 0 mismatches. On the late save a pass has 325 calls for 55 factions, a
month start 404 for 58; the engine's calls take 14 ms per pass. By the plugin's pass timer the first pass is 69 ms
with the engine's calls, 57 ms with `1`, 51 ms with `2` (the recomputation then 2.8 ms at the end of the monthly
update). 36 months alternating monthly ([`pop_faction_batch1_interleave_36m.json`](data/phases-late-4.5.2/pop_faction_batch1_interleave_36m.json),
[`pop_faction_batch2_interleave_36m.json`](data/phases-late-4.5.2/pop_faction_batch2_interleave_36m.json)): the
month-start monthly update 338.4 ms off, 319.6 ms with `1` (medians 338.2 / 325.8; 18 / 12 regular month starts, the
autosave months all on `1` in that cycle) and 345.0 ms off, 334.8 ms with `2` (medians 326.0 / 312.7; 15 / 15, the
cycle `2,0,0,2` splits the autosaves). The phase measurement is noisy (a month start varies by 40 ms); the pass timer
is the precise number. Default `2`.

**`pop_jobs_node_batch`.** The promotion loop at the end of each pass (0xB35F30) has
`CColony::AccessOrAddPopGroupMoveSizeFrom` inlined: a move into an existing group is `CPopGroup::MoveSizeFrom` alone,
a move into a new group is followed by `CModifierNodeBase::Update` of the source group's node and of the new group's
(0xB364C1 / 0xB364CA; `Update` returns at once when the node's dirty byte at +0x108 is clear, so these are forced
rebuilds, not checks). In the pass samples that edge is 9.9 % of the first pass, and 52 % of it is the chain group
rebuild → inherit parent → `Update` of the colony's node → its rebuild (0xDAD840) → the planet's (0xE04060): both are
dirty at every new group, because a group's rebuild invalidates them again (with a mask that leaves the groups
clean: at the end of a pass all 4,808 group nodes refreshed were still clean). The refreshes are deferred through
`perf_colony`'s hook of `Update` (the return address names the site) in a window `perf_jobs` opens around each pass.
Replaying them once each at the end of the pass (mode `1`) gains nothing: 5.9 ms of replay against the engine's 6.1 ms,
pass 48.6 against 49.8 ms. Mode `3` skips them like `2` and watches the nodes until the next pass: of 4,918 deferred
calls over 18 passes, 36 % of the nodes were rebuilt on demand inside the monthly update, 6 % outside it, 10 % by the
modifier manager's flush (clean at the next pass with no rebuild seen), and 48 % were still dirty at the next pass,
never read in the month (the source groups emptied by a whole-group promotion, flagged dead by
`CColony::RemovePopGroup`, and groups nobody consults); the rebuilds on demand take 2.3 ms per month start, against the
6.1 ms the engine's refreshes took (the colony and planet are mostly clean by then). From the same load: the first
pass 49.8 ms with the engine's refreshes (267 calls per pass, 6.1 ms; 18 passes), 42.4 ms in mode `3` (18) and
41.4 ms in mode `2` (26). 36 months alternating monthly, cycle `2,0,0,2`
([`pop_jobs_node_batch2_interleave_36m.json`](data/phases-late-4.5.2/pop_jobs_node_batch2_interleave_36m.json)): the
month-start monthly update 301.3 ms off, 295.8 ms on (medians 297.7 / 299.6; 15 / 15 regular month starts), all
month starts 301.9 / 292.4 (medians 295.4 / 290.5): a 5 ms effect is inside that measurement's noise, the pass timer
and the reader timing are the numbers. Default `2`.

**The pass's colony refresh loop (`pop_jobs_flush_first`: no gain).** `UpdatePopJobs` starts with
`CColony::UpdateModifier` for every colony of the span (0xB25E20: `CModifierNodeBase::Update` of the node at +0x120,
or `Clear` when bit 2 of +0x1088 is set), 13.7 % of the first pass in the samples, two thirds of it the planet
rebuilds (0xE04060) the colony rebuilds (0xDAD840) pull in first. The pass timer with the loop's call hooked: 560
colonies per pass, 317 of them rebuilt with their planets, 8.3 to 8.8 ms of a 42 to 44 ms pass. Why they are all
dirty: `CColony::InvalidateModifier` invalidates the node's children and then the carrier (the planet,
`CPlanet::InvalidateModifier`, which invalidates its children, the colony among them); the colony's rebuild inherits
the planet's node, and the planet's rebuild (two parents, three masked `InvalidateChildren`) marks the colony again.
`1` runs the modifier manager's flush (`CModifierNodeManager::Update`, hooked anyway; the manager pointer is the one
the hook last saw) before the pass: the loop drops to 1.0 ms and the pass to 34.9 ms, but the flush, which rebuilds
every dirty node of the game, takes 13.4 ms on the main thread. `2` skips the loop's `Update` calls: the pass drops to
32.5 to 34.8 ms, and the colony and planet rebuilds, hooked and counted by context (`node_rebuilds_colony` /
`node_rebuilds_planet` in the statistics line: the pass on its thread, the pass on a worker, the rest of the monthly
update, elsewhere), show where the work goes. Per month on the late save with the engine's loop: colonies 317 in the
pass, 1,258 in the rest of the monthly update, 151 a day; planets 317, 3,248 and 1,258 a day (14.5 ms of thread time
a day). With `2`: 39 in the pass and none on the workers, i.e. the pass does not rebuild the colonies on demand (it
works from their last rebuilt state, so the result is not the engine's), 1,422 in the rest of the month start and 206
a day for the colonies, 3,077 and 1,667 a day for the planets: a quarter more colony and a third more planet rebuilds
over the month, almost all of them in the daily flush. Switched back to `0`, the counts return (303 per pass, 1,297
planets a day). Both modes stay as measurement options, off.

**The country-wide cascade (`modifier_cascade_gate`).** Measured with the plugin's `node_trace` (every invalidation
by call site and cascade root, every rebuild by category through the calc delegate each node holds, the flush's wall
time), on the late save over 30 normal days: the modifier manager's flush rebuilds 304,000 nodes, 10,100 a day
(57,000 pop groups, 47,000 fleets, 104,000 ships, 58,000 planets, 89 % of them uncolonized, 44,000 armies, 10,000
starbases, 8,500 spy networks, 7,600 megastructures, 6,200 colonies), 126 ms of thread time and 15.3 ms of wall time
a day, 93 % of the rebuilds producing the modifier the node already had; 93 % of the nodes were marked dirty only by a
cascade, never invalidated themselves, and 74 % of the cascaded nodes descend from the country's main node
(`CCountry::InvalidateModifier` 0x23EFA0, the node at +0x3150), 11 % from the relay network node (+0x2CF0, a parent
of every planet). The country node is invalidated 6 to 11 times a day across the empires: the country's daily update
(0x6F1530, when the flag at +0x1268 says a faction's support or approval moved; it rebuilds the node at once
afterwards), `UpdateRelayNetwork` (0x752D60, a parallel task, when the set of systems in the network changed), the
daily pop-job recompute (`AssignPopsToJobs`), a planet's daily update, leader and starbase changes; its rebuilt
modifier is identical in 86 to 93 % of them. The content is compared as sets of entries (value, type) and source
records (multiplier, category, the source name through the name object's own `CalcHash`): an order-sensitive hash
calls a rebuild that lists the same entries in another order a change, and the name objects are made anew at every
rebuild. The gate holds `InvalidateChildren` at the three call sites (0x23EFD7, 0x574E06, 0x752EF8), hashes the node,
lets the engine register it, rebuilds it at once through `CModifierNodeBase::Update` after the registration
(`perf_tweaks`'s `AddInvalid` hook), drops the masked cascades the rebuild makes itself (they find no linked child in
the engine either, which unlinks the children at the invalidation), and after the rebuild (the delegate hooked:
0x77D8B0 for `CCountry`'s nodes, 0xAD5910 for the relay manager's) invalidates the children with the engine's own
`InvalidateChildren(node, -1)` when the hash differs. Count only (`3`): 5,157 invalidations in 466 days, 3,906
unchanged. Mode `1` (main-thread invalidations): 3,725 of 6,581 held, the flush 226,000 rebuilds and 11.5 ms a day.
Mode `2` (every thread): 7,304 held, 6,774 unchanged (93 %), the immediate rebuilds 2.4 ms a day on the invalidating
thread (the engine's daily path already spent about 1 ms of it), the flush 104,000 to 132,000 rebuilds, 47 to 59 ms
of thread time and 7.5 to 8.5 ms of wall time a day. 36 months alternating monthly, cycle `2,0,0,2`
([`modifier_cascade_gate2_interleave_36m.json`](data/phases-late-4.5.2/modifier_cascade_gate2_interleave_36m.json)):
a normal day's `daily` phase 75.2 → 67.3 ms (medians 57.1 / 53.2; 530 / 494 days), the day 195.9 → 188.3 ms (medians
179.3 / 175.2), the regular month starts' monthly update 294.1 → 283.5 ms (medians 284.6 / 281.3; 15 / 15). The
deviation from the engine, measured in count-only mode as the cascade-only rebuilds whose cascading parents were all
rebuilt unchanged and whose own content still changed: 215 per 30 days, 0.07 % of the flush's rebuilds (colonies
losing or changing two entries, a system's four planets losing their three entries at once, three ships, two pop
groups): nodes whose inputs changed without an invalidation of their own, refreshed by the engine through the next
country-wide cascade and by the gate at their next invalidation or the country's next change. Default `2`.

**The daily AI phase is one country's update (`ai_parallel_lpt`: no gain).** `UpdateAIParallel` (0xB86900) is a
parallel-for over the `CCountryAI` array (78 entries on the late save): tasks take entries one by one from a shared
counter and call vtable slot 7 (0xB6EF20: skips countries without an AI, 34 of the 78, then the base update, which runs
the AI through slot 8 and more). Hooking slot 7 per class and timing each country with rdtsc: up to 16 countries in
flight at once, all updates together 55-58 ms of thread time, the heaviest country 16.5-18 ms, the phase 17-18 ms,
i.e. the phase is that one empire's update, taken in the first wave in array order anyway; the rest is finished by
12 ms. The longest-processing-time order therefore changes nothing: in one run alternating it every month (36 months,
[`ai_parallel_lpt_interleave_36m.json`](data/phases-late-4.5.2/ai_parallel_lpt_interleave_36m.json)) the `ai` phase of
a normal day is 14.67 ms off and 14.80 ms on (medians 13.65 / 13.05). What the waiting main thread needs is a shorter
update for the biggest empire, which is work inside one country's AI (its ministers' and economic plans' script
evaluation), not scheduling. The per-country measurement stays in the plugin (the stats line: phase, heaviest, sum).

**Inside the heaviest country's update** (sampled from outside the game while it runs, 886 samples; the plugin
publishes the thread in its shared statistics, `research/ai_heavy_country_profile.md` in the research repository):
ship building and design 30 % (`CAIInteriorMinister::GetOrRequestDesign` -> `CCountry::CreateShipDesign` 19 %),
economic strategy 18 %, planet buildings and districts 8 %, military stratagems 5 %, espionage 4.5 %, diplomatic
acceptance 4.4 %; about 37 % of all of it inside script trigger evaluation. `CreateShipDesign` runs, per growth stage,
the weapon and utility passes twice (`AddWeaponsToGrowthStage` -> `AddWeaponsToShipDesignSection` -> a chooser per
slot, `AddUtilities`, three `RemoveNonPoweredComponentsInShipDesign`) and then `UpgradeComponents`; every chooser
evaluates each candidate component's `CanBeBuiltBy`, `IsAllowed`, `IsRestricted` and `CalcAIWeight`, the last one
`CMeanTimeToHappen::GetRawFactor(weight, out, country scope)`.

**Scripted weights memoised within a phase (`ai_weight_cache`).** `GetRawFactor` (0x3BC290: hidden 8-byte return
buffer, the factor list at +0x8B8 writes the base and the modifiers scale it) hooked with a per-thread table keyed by
(weight, scope identity: self / from / root / prev objects, no parameters or saved event targets), valid for one AI
phase and used only inside a country's update. 36 months alternating monthly
([`ai_weight_cache_interleave_36m.json`](data/phases-late-4.5.2/ai_weight_cache_interleave_36m.json)): 2,600
evaluations per phase, 90.6 % hits; the `ai` phase of a normal day 15.54 ms off, 15.35 ms on (medians 13.54 / 13.20,
90th percentile 28.65 / 27.03). Exact and cheap, so on, but small: the repeats are few (about 30 per country), and the
component choosers' own loops and the other checks cost more than the weight factors.

**Nested parallel-fors of the AI update run inline (`ai_nested_inline`: within noise).** About 36 parallel-fors per
phase are started from inside a country's update (the economic forecast among them); their tasks queue behind the
other workers' countries and the forking thread spin-waits (5 % of the heaviest empire's update in the sampled
profile). The parallel-for descriptor's constructor (0x1B50060; the Windows build ignores the max-task argument) is
hooked and a descriptor built inside a country's update gets its task count at +0x14 set to 1, which makes
`CPdxTaskScheduler::CreateTasks` take its serial path. 36 months alternating monthly
([`ai_nested_inline_interleave_36m.json`](data/phases-late-4.5.2/ai_nested_inline_interleave_36m.json)): the `ai`
phase of a normal day 15.58 ms off, 15.54 ms on (medians 14.43 / 14.07, 90th percentile 27.40 / 26.61, 95th 31.3 /
32.9): the work the thread now runs itself replaces the wait almost one for one. Kept, off.

## The autosave spike: the serialization, sampled

The half-yearly autosave costs the main thread a `save` phase of 600-670 ms on the late save: `CSaveGameTaskManager::Update`
(0xA89AD0) waits for the serialization task (on a worker thread; the compression and the write are another task it
does not wait for) while drawing frames. The serializing thread sampled from outside the game (the plugin flags the
window in its shared statistics, `sample_thread.py ... save` in the research repository picks the busiest thread; 1,234
samples of one autosave): `CWriter::WriteTopLevelList` recursing through the serializers; of the time, the C
runtime's printf engine 22-25 % (every number goes through the engine's `sprintf` / `snprintf` thunks: `CToken(int)`
`"%d"`, `CToken(unsigned)` `"%u"`, `CWriter::Write(CToken)` `"%s%lld.%0.5d"`, `CToken(CFixedPoint)` `"%0*lld"` and
`"%lld.%s"`), `CBlob` growth copies 9 % (only the first save of a process grows the buffer; later ones keep it), the
per-token `CFile::WriteData` path 12 % exclusive, quoted strings with two `ReplaceAll` each 10 %.

**`save_fast_format`.** The two thunks (0xD38AA0 `sprintf`, 0x1B486D0 `snprintf`, both into
`__stdio_common_vsprintf`) are hooked; the eight formats above plus `"%s"` and `"%lld"` are produced by plain
integer-to-decimal code with printf's precision and zero-padding rules and snprintf's C99 truncation, everything else
goes to the runtime unchanged. At install every fast format is compared with the runtime byte for byte on a battery of
values (8 of 8 match on 4.5.2). 72 months with the setting alternating per autosave
([`save_fast_format_interleave_72m.json`](data/phases-late-4.5.2/save_fast_format_interleave_72m.json)): the `save`
phase 617 ms off, 572 ms on per autosave (medians 613 / 569, 6 autosaves each), 20 million numbers through the fast
paths. What was left in the serialization was the writer itself: next.

**`save_fast_writer`.** The writer's own machinery, reversed on the Windows build: every piece of text (indentation,
key, `=`, value, newline) becomes a temporary `CToken` (the token table's string copied into a 256-byte hybrid array
after a grow check; `CWriter::WriteToken` 0x16AA50, `WriteIndent` 0x1BB4510 which writes the tab token `depth` times,
`Write(CString)` 0x1BB57F0 for keys), goes through `CWriter::Write(CToken)` 0x1BB46D0, which in text mode is
`CFile::Write(const char*)` (strlen, then slot 9), and lands in `CMemoryFile::WriteData` 0x1B49F40, which asks the file
its size through slot 16, calls `CBlob::Append` 0x1B4B6A0, which calls `Reserve` 0x16B140 and the runtime's memcpy, then
advances the position: 31 million such writes of a few bytes per late save. `CWriter::WriteString` 0x1BB3FF0 copies a
quoted string into a `CString` and runs two `ReplaceAll` (a memchr scan each) before writing it between two quote writes.
Five hooks: `WriteData` appends in place when the file is a memory file over a blob with room (position at the end,
capacity enough; the engine's path otherwise); a token, a key and the indentation are written straight from the engine's
token table through slot 9 with the known length (the table's strings come from C strings), the indentation as one run
of tabs; a quoted string with no quote or backslash is written with its quotes in one piece, with an escape it takes the
engine's path. Binary writers and files whose slot 6 is not the plain `CFile::Write(const char*)` keep the engine's
path. Bytes checked from one paused game (`save_compare.py`, the bench DLL's new `save` command): off and on identical,
gamestate 100,635,333 bytes, meta 1,005. 72 months with the setting alternating per autosave, `save_fast_format` on in
both arms ([`save_fast_writer_interleave_72m.json`](data/phases-late-4.5.2/save_fast_writer_interleave_72m.json)): the
`save` phase 677 ms off, 375 ms on per autosave (medians 669 / 361, 6 autosaves each), the autosave day's wall time
1543 ms to 1245 ms; per autosave 31 million appends, 14 million tokens, 7 million indentations, 4 million keys and
1 million quoted strings through the fast paths. What is left: the number tokens still each build a temporary `CToken`
before `Write(CToken)`, and the recursion of `WriteTopLevelList` itself.

Two runs of the same save cannot be compared save for save: the engine reseeds a loaded game from the clock unless its
`UseSavedRandom` console variable is set (`stellaris_bench.dll` now sets it), and even with the seed kept two runs of
`late_base` differ in 70k places of the gamestate after six months (the engine's own threading), which also puts
+-50-90 ms of world noise on any month start compared across runs. A/B measurements of month starts are therefore done
inside one run, alternating the setting (the ini is re-read every 2 s).

## Caveats

- The arena save is a stress case (16k ships fighting); the late-game save is closer to a normal long game and shows the
  smaller gain. Expect gains between the two, and less on a small early game.
- The engine is not deterministic in the arena save (two runs with the same settings diverge by day 5 to 10), so these
  are timing comparisons, not result comparisons.
- Small differences (under about 5 %) need many groups to see; the late-game interval is still wide.
