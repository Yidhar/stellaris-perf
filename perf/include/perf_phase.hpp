#pragma once

#include <cstdint>
#include <string>

namespace perf::phase {
inline thread_local int override_stage = -1;

// Phase timing per game day, bucketed by the kind of day (phase_profile=1).
//
// The main thread's time is split into the engine's phases with rdtsc at their entry points: the tick and its parts
// (micro update, daily, monthly and yearly update, the AI update including the wait for the worker threads, the
// autosave), the frames drawn inside a tick and between ticks, and the per-iteration GUI update and draw of the engine's
// frame function. Every phase gets its exclusive time (a nested phase's time is taken out of its parent's); everything
// inside RenderFrame counts as rendering. A record per game day (date, ticks, wall time, the phases) is kept and written
// to logs\stellaris_perf_phases.json, so days can be grouped: a normal day, the first of a month, the 1st of January or
// July (the half-yearly autosave). bench/scripts/phase_report.py prints the table. Measurement only; nothing changes.
enum Phase : int {
    kTick,         // CGameState::HandleTurnTick, exclusive of the phases below
    kMicro,        // CGameState::MicroUpdate
    kDaily,        // CGameState::DailyUpdate
    kMonthly,      // CGameState::MonthlyUpdate
    kYearly,       // CGameState::YearlyUpdate
    kAi,           // CGameState::ProcessAI: creates AIs, runs them on the workers and waits
    kSave,         // CSaveGameTaskManager::Update: the game-state dump of a queued (auto)save, run between ticks
    kRenderTick,   // RenderFrame called inside a tick (frame smoothing)
    kRenderFrame,  // RenderFrame called between ticks
    kFrame,        // the engine's frame function, exclusive: input, the main loop's own work
    kGui,          // in-game idler update (per frame)
    kGui2,         // GUI framework update (per frame)
    kApp,          // application update (per frame)
    kDraw,         // the draw step (per frame)
    kCount
};
extern const char* const kNames[kCount];
// Extra entry points from the ini (phase_extra = "0xRVA[=name], ..."): functions of the exe hooked while the game runs
// and timed like the fixed phases (exclusive time and call count, nested wherever they are called). Only the start of a
// function of the exe (its exception-directory entry) is accepted; a hook stays until unload and is just ignored when
// its RVA leaves the list. Main-thread calls only; the parts that run on the worker threads are not timed.
constexpr int kExtra = 128;

// Hooks the entry points that no other module hooks (each checked against its first bytes; one that does not match is
// skipped). The tick, RenderFrame and the frame function report through Enter/Exit from their own detours.
bool Install(uintptr_t base);
void SetEnabled(bool on);
bool Enabled();
void SetExtra(const char* spec);
// phase_callers = "0xRVA": for that timed function (a fixed phase's or an extra one), count its calls and cycles per
// call site (return address), separately for normal days and first-of-month days; written to the JSON as "callers".
void SetCallers(const char* spec);
// Main thread only (calls from other threads are ignored). Enter returns whether a phase was opened; Exit must get that
// value back. Inside RenderFrame every phase is swallowed, so all of it counts as rendering. p is a Phase or
// kCount + an extra slot.
bool Enter(int p);
int CurrentPhase(int up = 0);  // on the tick thread; 1 requests the parent
// Inclusive costs within RenderFrame, reported separately, not subtracted from rendering.
enum WalkPart { kShipWalk, kInputWalk, kTreeWalk, kWalkCount };
uint64_t BeginWalk();
void EndWalk(WalkPart part, uint64_t start);
void Exit(bool opened);
// The GUI context of the calling thread: how deep it is inside the per-frame GUI updates (the in-game idler's update
// and the GUI framework's, hooked here whether or not the profile is on), 0 everywhere else and inside a simulation
// tick. Caches that may only answer the GUI ask this.
int GuiDepth();
// Marks the calling thread as running GUI code for its lifetime (the tooltip providers, called outside those updates).
struct GuiContext {
    GuiContext();
    ~GuiContext();
};
// The tick detour brackets the simulation with these: a tick is never "inside the GUI", the frames it draws are again.
int SuspendGui();
void ResumeGui(int depth);
// Whether commands are kept out of the GUI context. CSession::Update runs the queued commands (the players' orders
// and the simulation's day); the application's update calls it, and so does the in-game idler's update when several
// ticks fit into one frame, which is inside the GUI context. Its hook suspends the context for the call (the frames a
// tick draws open it again), so no command is answered from a cache meant for the display. False when the hook could
// not be placed: caches that a command could ask stay off then.
bool CommandsOutsideGui();
// After HandleTurnTick returned: attributes the tick to its game day and closes the day when the date moved on.
void OnTickEnd();
// Written by the plugin's worker thread every few seconds while enabled: logs\stellaris_perf_phases.json.
void WriteJson();
// One line for the statistics log: the mean of the last days, normal days against first-of-month days.
std::string Summary();

}  // namespace perf::phase
