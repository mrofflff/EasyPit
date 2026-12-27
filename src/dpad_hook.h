// EasyPit: keeps the D-pad ("DPadFilter", off by default) and the wheel buttons our menu uses ("HideWheelButtons", on)
// from the game while our menu is open.
//
// The game reads wheels and gamepads through DirectInput 8 (GetDeviceState with the 272-byte DIJOYSTATE2 format) and XInput
// (dev notes, v0.17.0). We put our functions in front of three entries of DirectInput's device function table and in front of the
// game's XInputGetState import, call the original first, and then only change the D-pad in what it gave back: hats to "centred",
// the four XInput D-pad bits to 0, and the buttons named in set_buttons to "not pressed", on the wheel with that VID:PID only.
// Keys, all other buttons and axes are never touched. What is really held is kept for our
// own menu (raw_mask), because the shared memory does not show it either while the game can't see it.
//
// Safety:
//   - nothing is hooked while the option is off, or outside a guarded single-player session;
//   - the filter only works while set_filtering was called in the last kStaleMs, so a stopped overlay can't leave the D-pad dead;
//   - only devices whose data format has hats are looked at, and only values that can be a hat are changed;
//   - an entry is only put back if it is still ours (something else may have hooked on top of it).
// What is hidden is decided in dpad_filter (pure). Tests: tests/test_dpad_hook.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace pitmod::dpad_hook
{
    constexpr uint64_t kStaleMs = 250;

    // All from the overlay thread.
    bool install(const char **why);              // true also if only DirectInput or only XInput could be hooked; why tells
    void uninstall();
    bool installed();
    // Every frame. hats: hide D-pads, buttons: hide those of set_buttons, except the `damage` ones, which have a switch of their own.
    void set_filtering(bool hats, uint64_t now_ms, bool buttons = false, bool damage = false);
    constexpr int kMaskButtons = 32;
    struct WheelMask
    {
        uint32_t device = 0;                     // VID << 16 | PID
        // v0.39.0: every button that our menu uses (directions, Confirm, Move left, Move right, the box buttons); numbers from 1, 0 = none.
        std::array<int, kMaskButtons> buttons{};
        uint32_t damage = 0;                     // v1.1.1: bit i = buttons[i] is the Auto damage button, hidden only while its box is shown
        bool operator==(const WheelMask &) const = default;
    };
    void set_buttons(const std::vector<WheelMask> &wheels);
    uint32_t raw_mask(uint64_t now_ms);          // directions really held (dpad_input.h bits), 0 when not installed

    struct Stats
    {
        int tables = 0;                          // different DirectInput function tables that were hooked
        bool xinput = false;
        int hats = 0;                            // devices with a hat that the game has read since install
        int wheels = 0;                          // devices the game reads that are in set_buttons
        uint32_t presses_hidden = 0;             // both only go up
        uint32_t reads_changed = 0;              // reads or buffered events in which something was hidden
    };
    Stats stats();

    // While one of these lives, this thread's own reads of a device go past the filter (input_probe).
    struct OwnRead
    {
        OwnRead();
        ~OwnRead();
        OwnRead(const OwnRead &) = delete;
        OwnRead &operator=(const OwnRead &) = delete;
    };

    // Parts for the tests.
    bool patch_device(void *device);             // hooks the function table of this IDirectInputDevice8W
    bool patch_xinput(void *module);             // hooks the XInputGetState import of this module
}
