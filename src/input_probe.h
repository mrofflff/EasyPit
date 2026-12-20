// EasyPit: shows which buttons and hats are pressed on the connected wheels, gamepads and button boxes (tab "Controls").
//
// Read only: our own DirectInput devices, non-exclusive and in the background, with no window. No force feedback, no axes (steering
// and pedals are not looked at), no keyboard and no mouse, nothing is kept but the state of now.
//
// Everything that calls DirectInput runs on a thread of its own. Never call DirectInput while drawing: ReShade holds its input lock
// then, and DirectInput waits for its own mouse thread, which waits for that lock (the freeze of v0.19.0, see the dev notes).
// Nothing here waits for that thread, except stop() for as long as it is told to.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "input_state.h"

namespace pitmod::input_probe
{
    struct Pad
    {
        std::string name;                            // UTF-8
        uint16_t vid = 0, pid = 0;
        int buttons = 0, hats = 0;
        bool ok = false;                             // it answers
        InputTrack track;
    };
    struct View
    {
        bool looked = false;                         // the list is there (it may be empty)
        uint64_t at = 0;                             // when it was read
        std::vector<Pad> pads;
    };

    // All from the overlay thread.
    void want(uint64_t now_ms, bool log_presses);    // every frame while wanted; starts the thread. Not called any more: it stops reading
    bool stop(uint32_t wait_ms);                     // lets the devices go and ends the thread; false if it is not done yet
    void rescan();
    bool failed();                                   // DirectInput could not be used, off until the game is started again
    const char *stuck(uint64_t now_ms);              // what DirectInput has not finished for kStuckMs, or nullptr
    const View &view();                              // the newest there is
    std::string held_line(uint64_t now_ms);          // "R3 Racing Wheel: button 34 | Pad: nothing (just let go: hat 1 Up)"

    // For other code that has to call DirectInput while drawing (dpad_hook::install): only with this lock, and if it is not free, try
    // again in the next frame. Our thread may be waiting inside DirectInput for the drawing to end, with DirectInput's own locks held.
    std::unique_lock<std::mutex> try_quiet();

    constexpr uint64_t kStuckMs = 2000;
}
