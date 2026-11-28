#pragma once

#include <cstdint>
#include <string>

namespace perf::startup {

// The game start. Only the loading of pictures, models and sounds runs on several threads; the script databases (the
// loading bar from 0 to 100%) and everything after the full bar (CGameApplication::InitGame's last dozen steps, no
// frame drawn, so the bar looks stuck at 100%) run on the main thread alone: 13 of 24 s in the plain game, 92 of 117 s
// with 24 mods (4.6.0). Much of that is the engine doing simple things slowly:
//
// startup_log_linear: the logger's line writer turns every "\n" of a message into "\r\n" with one std::string::replace
//   each, which moves the rest of the message every time: quadratic in its length. CModifier::LogDefinitions logs all
//   modifier definitions as one 4 MB message (logs/script_documentation/modifiers.log): 1.6 s vanilla, 3-4 s with
//   mods, nearly all of it moving bytes. Replaced by one pass that inserts the same '\r' bytes (same text). Any
//   message, any time. 0 = off, 1 = on.
//
// startup_file_cache: the virtual file system asks Windows about one path at a time: "does this file exist" once per
//   search root (the game folder and every mod) with GetFileAttributesExW, and to read a file it tries to open it under
//   every root in turn. With 24 mods that is 826,000 different paths and mostly failing opens. While the game starts,
//   a folder under the game folder, the Steam workshop content or the mod folder is listed once, and questions about
//   names in it are answered from the listing (same attributes, sizes, times and error codes as Windows gives); the
//   open of a file the listing does not have fails at once with the same error. Dropped at the main menu's first frame
//   (Application::Update). A file the game itself creates or writes there forgets that folder's listing; a folder it
//   creates, or a file it deletes or renames, starts the listings over. 0 = off, 1 = on, 2 = verify (Windows is asked
//   as well and its answer used; differences are counted and the first ones logged).
//
// startup_lookup_hash: linear searches answered without the search:
//   - CPdxModifier::TryReadMember, every entry of every modifier block read: which of the ~47,000 modifier definitions
//     has this token (the first one, as the scan finds);
//   - CModifier::TryAddDynamicModifier, every generated modifier (per ship size, building, job, resource): the same
//     scan to see whether the definition exists already; the same table answers;
//   - the lookup of an @variable in the global scripted variables (static arrays only; a file's own variables are
//     few and short-lived, they keep the scan);
//   - an effect instance's removal from the effect database scans its instance list from the front, although the
//     instance going away is nearly always one of the last created: scanned from the back;
//   - every destroyed trigger, effect or other scripted object makes the deferred-reference resolver walk all
//     references still waiting for their database (thousands while the databases load) for the ones that object owns.
//     Nearly no object owns any. The objects that registered a reference are remembered (the one place that appends
//     one is hooked); for any other object the walk is skipped.
//   0 = off (the scans, as the engine), 1 = on, 2 = verify (the scan as well; mismatches are counted, its answer used).
//
// startup_script_reader: the script reader's own slow spots (perf_startup_script.cpp):
//   - a trait by its key: the trait database keeps its traits per group, and the lookup compares the key with every
//     trait of every group, for every trait read (is the key taken?) and every reference to one (700,000 lookups in
//     the plain game's start, 2.5 million with large mods);
//   - a static modifier by its key, asked for every entry of every modifier block read (is this a static modifier's
//     name?): a string comparison with every static modifier, nearly always to find none.
//     Both are answered from a table key -> first object that follows the engine's arrays as they grow;
//   - the reader of an @variable reference has its own copy of the scan over the global scripted variables (after
//     startup_lookup_hash's lookup did not find the name in the reader's own): that lookup's table answers;
//   - a scripted effect or trigger that takes arguments is compiled per different call: its text with every $ARGUMENT$
//     replaced by the call's value. CMetaScriptTemplate::ProcessSourceForArguments replaces them one at a time, from
//     the last to the first, and copies the whole text three times (and measures it twice) for each. One pass builds
//     the same text. Seconds with mods made of large parametrised effects, nothing in the plain game;
//   - CString::ReplaceAll replaces one occurrence at a time with std::string::replace, which moves the rest of the text
//     whenever the lengths differ. An inline_script's text goes through it once per parameter before it is parsed (the
//     engine parses the text again at every use), a generated scripted effect's four times (the escapes). The same
//     occurrences replaced in one pass;
//   - CStaticLexer::GetString keeps a table token -> name; asked for a token past the table's end it rebuilds all of
//     it (RebuildLookup: about 10,000 static names and every dynamic one copied again). That happens after every new
//     dynamic token (a new key the script introduces). Dynamic tokens are only ever appended and keep their names, so
//     the names of the new ones are added and the rest of the table is left as it is.
//   0 = off, 1 = on, 2 = verify (the engine's way as well, on the same input; differences are counted, its result used).
//
// Installs the patches (they pass through while their mode is 0). Returns false when none could be placed.
bool Install(uintptr_t base);
void Uninstall();  // the import table entries back; MinHook's hooks go with the rest
void SetModes(int log_linear, int file_cache, int lookup_hash, int script_reader);
void OnAppUpdate();  // the main loop's first frame: the start is over, the file index ends
std::string Stats();

// startup_file_cache's half (perf_startup_files.cpp), driven by the functions above.
namespace files {
bool Install(uintptr_t base);  // stellaris.exe's imports of the file calls; answering starts at once unless the mode is 0
void Uninstall();
void SetMode(int mode);
void End(const char* why);  // stops answering for good and frees the listings
bool Ended();
std::string Stats();
}  // namespace files

// startup_script_reader's engine functions replaced whole (perf_startup_script.cpp): the trait and static modifier
// lookups, the argument substitution, ReplaceAll and the lexer's name table.
namespace script {
bool Install(uintptr_t base);  // creates the hooks and queues them: the caller's MH_ApplyQueued enables them
void NotApplied();             // that MH_ApplyQueued failed
void SetMode(int script_reader);
std::string Stats();
}  // namespace script

}  // namespace perf::startup
