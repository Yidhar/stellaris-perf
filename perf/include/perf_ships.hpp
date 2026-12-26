#pragma once

#include <cstdint>
#include <string>

namespace perf::ships {

// ship_combat_only: the per-ship step of the micro update run only for the ships that fight (experimental, off).
//
// Ten times a game day CGameState::MicroUpdate calls UpdateShipParallel: it draws one random number per ship of the
// game into an array, then starts a parallel-for over every ship that looks the ship's fleet up, copies the fleet's
// combat participants and calls CShip::MicroUpdateParallel(ship, its number, the participants), which returns at once
// unless the ship's fleet is in combat. On a late save that is 17,600 ships per tick of which 50 to 300 fight.
//
// With this on, the function is replaced: one pass over the ship array asks the engine's own CShip::HasCombat (the
// test the per-ship function returns on) once per fleet; the ships that fight get their random numbers from the
// engine's generator with its counter set to the ship's index (number k of a batch is a function of the seed and
// counter + k, so each is the number the batch would have held; many fighting ships take theirs out of one batch),
// the counter then ends where the batch would have left it; and the engine's own per-chunk function runs over those
// ships alone: on the main thread for up to `serial_max` of them, as the engine does when its task threads are off,
// and through the engine's parallel-for with one ship per chunk above that. With the random log or history on (a
// multiplayer desync diagnostic) the tick is the engine's.
//
// Measured (bench/RESULTS.md): exact, and no faster than the engine's parallel-for with a good chunk size
// (ship_parallel_chunk): the pass over the ships costs what the engine's region costs when it has nothing to do.
//
//   0  off
//   1  on
//   2  verify: every tick is the engine's; before it the ships that fight and every ship's number are predicted, and
//      the engine's calls of the per-ship function are compared with the prediction (each ship once, its number, whether
//      it fights, the counter afterwards)
//   3  measurement: the engine's tick, timed
//   4  measurement: every tick takes the next of a list of chunk sizes (and this option's own path), each timed apart;
//      afterwards ship_parallel_chunk is in effect again
// `chunk` is that setting, for mode 4 to put back.
bool Install(uintptr_t base);
void SetMode(int mode, int serial_max, int chunk, bool verify_participants = false);
bool BodyEnabled();
bool Installed();
std::string Stats(double ms_per_cycle);

}  // namespace perf::ships
