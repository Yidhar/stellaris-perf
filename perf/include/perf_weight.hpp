#pragma once

#include <cstdint>
#include <string>

namespace perf::weight {

// ai_weight_cache: script weight factors memoised within one daily AI phase, and
// optionally within a single Create or standalone Populate.
//
// The AI's choices (ship design components, buildings and districts, techs, resolutions, operations) are scored by
// scripted weights (`ai_weight`, `weight`, `ai_will_do` blocks: a base and modifiers with triggers), all evaluated by
// CMeanTimeToHappen::GetRawFactor(weight, out, scope). One ship design alone evaluates every candidate component's
// weight for every slot it could go into, twice, so the same (weight, scope) pair is evaluated many times in one
// country's update. A phase can span multiple designs and reuse the same address for different local objects.
// Outside those two windows, phase caching therefore requires all four scope slots to have no local object.
// The hash only selects a set; hits must match the complete key, including the weight address.
// Each window uses a separate TLS generation, never the AI phase. Scopes with parameters or saved
// event targets bypass both paths. AI statistics include AI fittings; design_batch statistics count non-AI fittings.
bool Install(uintptr_t base);
void SetEnabled(bool on);
// design_batch: 0 off, 1 use the same content-keyed cache during one top-level
// CreateShipDesign or standalone Populate, 2 verify all hits (including AI) and use the native result.
void SetDesignMode(int mode);
int DesignMode();
// A verify slot must finish with native values even during an INI reload.
inline thread_local bool checkingComponents=false;
bool Installed();
bool Enabled();
std::string Stats();

}  // namespace perf::weight
