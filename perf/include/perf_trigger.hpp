#pragma once

#include <cstdint>
#include <string>

namespace perf::trigger {

// trigger_eval: script triggers evaluated by one loop per tree instead of the engine's three calls per node.
//
// Every node of a trigger tree (`has_technology = x`, `AND = { }`, `NOT = { }`, a scripted trigger...) is an object
// whose virtual Evaluate is CTrigger::Evaluate: it reads the script profiler's switch, calls the virtual IsScopeOk
// (which calls a virtual for the class's supported-scope mask, tests it against the scope's type, calls the scope's
// virtual IsValid, a pool lookup and another virtual call, and only then knows the scope fits) and then the virtual
// ActualEvaluate; AND / OR / NOT / NAND and scripted triggers call their children's Evaluate from theirs. On a late
// save about 850,000 nodes are evaluated per game day on the main thread alone (4.4 million on the first of a month),
// and the per-node frame work is a large part of it: a typical leaf compares one field.
//
// With this on, CTrigger::Evaluate is replaced: the tree is walked by a loop that knows, per trigger class, the kind
// of node (leaf, AND, OR, NOT / NOR, NAND, scripted) and the scope mask, read once from the class vtables when the
// plugin loads. A leaf is its ActualEvaluate called directly; the scope's IsValid is asked once per tree and scope
// instead of once per node; classes that accept any scope are not checked at all. A scope change (`owner = { }`,
// CContextTrigger) is the engine's own code and starts a new tree with the scope it found valid.
//
// Everything unusual is the engine's own code, node by node: a scope whose type does not fit (the "Wrong scope for
// trigger" error and its suppression), a tree evaluated for a tooltip (the user-data map handed down by the AND
// wrapper), a class the table does not know, the script profiler (`script_profiler`: every node then goes to the
// engine). Leaves are called in the engine's order with its short-circuiting, so the results are the same.
//
//   0  off
//   1  on (profile=1 also collects per-node counts; the normal loop omits them)
//   2  verify: every tree is also evaluated by the engine alone and the two answers compared (the engine's is used).
//      Everything is evaluated twice: for testing. The statistics line then also has the mean time of a tree for the
//      loop and for the engine (they take turns at going first and only the first run of a tree is timed).
bool Install(uintptr_t base);
void SetMode(int mode, bool profile);
bool Installed();
std::string Stats(double ms_per_cycle);

}  // namespace perf::trigger
