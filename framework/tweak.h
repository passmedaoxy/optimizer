// tweak.h: The shape of one tweak's row: everything about a tweak that isn't code. Plain data, with
// no Windows or library types, so an app's window and its test tools can read the same table its
// engine runs (Optimizer's rows: shared/tweak_defs.h). What a tweak changes is the app's code, kept
// under the same key; the store (fw.h) puts it back.
#pragma once

namespace fw {

// How a tweak applies: what a session does with it
enum class How : unsigned char {
    Store,     // Windows settings, through the store: noted first, put back when the last owner lets go
    Game,      // the game's own process (priority, CPU sets...): ends with the game, nothing to put back
    Action,    // something that runs during the session and has its own end step (a timer, a paused scan)
    Once,      // a one-off at the start, nothing to undo (a memory clean)
    Launch,    // read by Windows when a game starts: kept in place while the app runs, for every listed game
    Setting,   // an app setting listed with the tweaks: never part of a preset
};

// Game: only makes sense while a game runs. PC: a Windows setting that outlives the game.
enum class Scope : unsigned char { Game, PC };

// Which built-in presets turn it on
struct Presets { bool safe = false, balanced = false, aggressive = false; };

// What the PC needs for the tweak to be offered at all; 0 / false is "no requirement". The app
// checks these against its hardware info and words the reason ("Needs 8+ cores, you have 6").
struct Needs {
    int  cores = 0;        // physical cores, at least
    int  ccds = 0;         // CPU dies (CCDs), at least
    bool hybrid = false;   // performance and efficiency cores
    bool wifi = false;     // a Wi-Fi adapter
    int  build = 0;        // Windows build, at least
    int  gpus = 0;         // physical graphics cards, at least
    bool nvidia = false;   // an NVIDIA card, with its driver's API
};

// One tweak. Written with designated initializers, in this order (C++20).
struct TweakDef {
    const char* key;       // never changes: presets, per-game overrides and history store it
    const char* name;
    const char* desc;      // one line, under the name
    const char* perf;      // what it does for performance (shown when the row is opened)
    const char* cost;      // the trade-off, "" when there is none worth mentioning
    int cat = 0;           // the app's own grouping
    Presets presets;
    How how = How::Store;
    Scope scope = Scope::Game;
    const char* keep = nullptr;   // PC tweaks that can also be kept on, game or not: the app's id for the
                                  // setting that does that (Optimizer: its Always on item), so both are one switch
    Needs needs;
};

}   // namespace fw
