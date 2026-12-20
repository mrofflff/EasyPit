// EasyPit: Step 5 memory hunt for the pit-menu tyre choice. READ-ONLY: never writes game memory.
//
// Runs inside the game process (the add-on is loaded there), so it needs no admin rights and no external tool.
// A guided, Cheat-Engine-style "unknown initial value" scan over the game's writable memory, 4-byte aligned:
//   1  pit-stop tyre = FIRST compound   full snapshot to disk
//   2  tyre = SECOND                    keep changed       (candidates move into memory)
//   3  change nothing, wait             keep unchanged
//   4  move the cursor, keep SECOND     keep unchanged     (drops cursor/highlight variables)
//   5  tyre = FIRST                     keep value == step 1
//   6  tyre = SECOND                    keep value == step 2
//   7  tyre = THIRD (skippable)         keep value new
//   8  tyre = FIRST                     keep value == step 1
// Then it writes EasyPit_hunt\candidates_*.txt and shows the survivors' live values in a panel.
// Each step is started with Ctrl+Shift+H in the game window (Ctrl+Shift+K skips a skippable step), or by writing
// "next", "skip", "reset" or "dump" into EasyPit_hunt\command.txt. The scan runs on a background thread.
//
// After the last step it also looks for pointers to the survivors and watches those (changes go to the log).
// Inspection commands for command.txt, also read-only, results in EasyPit_hunt\inspect.txt:
//   peek <hex addr> <len> | find <hex bytes, ?? = any> | ptr <hex addr> [range] | links
//   watch <hex addr> ... | unwatch
#pragma once

#include <string>

namespace pitmod::hunt
{
    void init(const std::wstring &folder);
    void shutdown();
    // Every overlay frame. in_session: the session guard is active (single-player session on track).
    // game_context: one line of game state (game/pit mode/schedule/fitted compound), logged with every step.
    void on_frame(bool in_session, const char *game_context);
    void draw_settings_tab();
}

#ifdef PITMOD_HUNT_TEST
#include <cstdint>
namespace pitmod::hunt::test
{
    bool run_next(bool skip);   // runs the next step synchronously; true if it passed
    uint64_t count();
    int step();
    bool contains(uint64_t addr);
    void reset();
    bool linked(uint64_t at, uint64_t target);   // a pointer at `at` to candidate `target` was found
    uint64_t inspect(const char *line);          // hits, ~0 on failure
}
#endif
