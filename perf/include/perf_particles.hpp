#pragma once
#include <cstdint>
#include <string>

// Particle drawing in large battles.
//
// particle_batch: the engine stages the instances of one particle type and draws them together, but starts a new
//   batch whenever an emitter's scale is not bit-equal to the batch's. The scale is a square root of a rotated
//   matrix, so ships of one design differ in the last bits and almost every emitter became its own draw call.
//   Scales within 4 float steps join the batch with the batch's value. Only for types all of whose layers were seen
//   bound, in this same pass, as purely additive without depth writes: there the order of layers does not matter.
// particle_scale_once: the entity update computes the scale of an attached emitter twice per frame, the first time
//   from the matrix it is about to replace; nothing reads that value.
// particle_prefetch: the draw loop over a type's emitters spends most of its time waiting for memory. The CPU is
//   asked in advance for what the next few emitters point to; nothing else changes (0 or 1).
//
// 0 = off (the engine's code runs untouched), 1 = on, 2 = on, with every decision checked.
namespace perf::particles {
void Install(uintptr_t base);
void Apply(int batch, int scale_once, int prefetch);
std::string Stats(double ms_per_cycle);
}  // namespace perf::particles
