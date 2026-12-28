// EasyPit: what is pressed on the connected wheels, gamepads and button boxes, and on the keys that the driver chose.
//
// Read only: our own DirectInput devices, non-exclusive and in the background, with no window; and XInput. No force feedback, no
// steering, no mouse; pedals and the two triggers of a gamepad only as buttons, nothing is kept but the state of now.
// The keyboard: only the state of the keys in set_keys, only while the game's window is in front and ReShade's menu is closed. Never logged.
//
// All gamepads we know are one Pad (View::gamepad, see pad_map.h): XInput ones are read there and not a second time in DirectInput.
//
// Everything that calls DirectInput runs on a thread of its own. Never call DirectInput while drawing: ReShade holds its input lock
// then, and DirectInput waits for its own mouse thread, which waits for that lock (the freeze of v0.19.0, see the dev notes).
// Nothing here waits for that thread, except stop() for as long as it is told to.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "input_state.h"
#include "pad_map.h"

namespace pitmod::input_probe
{
    struct Pad
    {
        std::string name;                            // UTF-8
        uint16_t vid = 0, pid = 0;
        int buttons = 0, hats = 0;
        PadKind kind = PadKind::other;               // not other: its presses are in View::gamepad
        bool ok = false;                             // it answers
        InputTrack track;
        uint32_t pedals = 0;                         // AxisButtons::pickable: what may be picked, and how it is pressed
        std::array<uint64_t, kAxisCodes> let_go_at{};   // of its pedals, see pedal_counts
    };
    struct View
    {
        bool looked = false;                         // the list is there (it may be empty)
        uint64_t at = 0;                             // when it was read
        std::vector<Pad> pads;                       // everything in DirectInput
        Pad gamepad;                                 // all XInput and PlayStation controllers together, with the buttons of pad_map.h
        InputTrack keys;                             // button N: virtual key code N
        PadNames names = PadNames::both;             // what is printed on the connected gamepads
    };

    // All from the overlay thread.
    void want(uint64_t now_ms, bool log_presses);    // every frame while wanted; starts the thread. Not called any more: it stops reading
    void set_keys(const std::vector<int> &keys, bool allowed);   // virtual key codes; allowed: ReShade's menu is closed
    // The pedals to look at: device (wheel_layout.h device_id) and axis code. picking: all of them, to find one. Never logged.
    void set_pedals(const std::vector<std::pair<uint32_t, int>> &picked, bool picking);
    // The numbers of a key in the game's own keyboard reads (DirectInput), for dpad_hook. Keys that are there twice (Enter, Shift) give both.
    std::vector<int> game_key_numbers(int vk);
    uint32_t key_letter(int vk);                     // what is printed on it, see key_name; 0 = none
    bool stop(uint32_t wait_ms);                     // lets the devices go and ends the thread; false if it is not done yet
    void rescan();
    bool failed();                                   // DirectInput could not be used until the game is started again; XInput and keys still work
    const char *stuck(uint64_t now_ms);              // what DirectInput has not finished for kStuckMs, or nullptr
    const View &view();                              // the newest there is
    std::string held_line(uint64_t now_ms);          // "R3 Racing Wheel: button 34 | Pad: nothing (just let go: hat 1 Up)"

    // For other code that has to call DirectInput while drawing (dpad_hook::install): only with this lock, and if it is not free, try
    // again in the next frame. Our thread may be waiting inside DirectInput for the drawing to end, with DirectInput's own locks held.
    std::unique_lock<std::mutex> try_quiet();

    constexpr uint64_t kStuckMs = 2000;
}
