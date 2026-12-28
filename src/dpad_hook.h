// EasyPit: keeps the buttons that our menu uses from the game while our menu is open: the D-pad ("DPadFilter"), and buttons of wheels and
// gamepads and keys of the keyboard ("HideWheelButtons", on).
//
// The game reads wheels, gamepads and the keyboard through DirectInput 8 (GetDeviceState, for the keyboard mostly GetDeviceData) and XInput
// (dev notes, v0.17.0 and v1.1.24). We put our functions in front of three entries of DirectInput's device function table and in front of the
// game's XInputGetState import, call the original first, and then only change what is in Masks in what it gave back: hats to "centred",
// buttons and keys to "not pressed". All other buttons and keys, and all axes (also a gamepad's triggers) are never touched.
//
// Safety:
//   - nothing is hooked while the option is off, or outside a guarded single-player session;
//   - the filter only works while set_filtering was called in the last kStaleMs, so a stopped overlay can't leave the D-pad dead;
//   - only values that can be a hat are changed, and keys only on a device that says it is a keyboard;
//   - an entry is only put back if it is still ours (something else may have hooked on top of it).
// What is hidden is decided in dpad_filter (pure). Tests: tests/test_dpad_hook.cpp.
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <vector>

namespace pitmod::dpad_hook
{
    constexpr uint64_t kStaleMs = 250;

    // All from the overlay thread.
    bool install(const char **why);              // true also if only DirectInput or only XInput could be hooked; why tells
    void uninstall();
    bool installed();
    // Every frame. hats: hide D-pads, buttons: hide the buttons and keys of the masks, except the `damage` ones, which have a switch of their own.
    void set_filtering(bool hats, uint64_t now_ms, bool buttons = false, bool damage = false);
    constexpr int kMaskButtons = 32;
    struct WheelMask
    {
        uint32_t device = 0;                     // VID << 16 | PID
        // v0.39.0: every button that our menu uses (directions, Confirm, Move left, Move right, the box buttons); numbers from 1, 0 = none.
        std::array<int, kMaskButtons> buttons{};
        uint32_t damage = 0;                     // v1.1.1: bit i = buttons[i] is the Auto damage button, hidden only while its box is shown
        uint32_t hats = 0xF, hats_damage = 0;    // four bits (dpad_input.h) per hat
        bool operator==(const WheelMask &) const = default;
    };
    struct Masks
    {
        std::vector<WheelMask> wheels;           // everything that is read with DirectInput
        uint32_t other_hats = 0xF;               // hat 1 of a device that is not in wheels
        uint32_t pad = 0xF, pad_damage = 0;      // XInput: XINPUT_GAMEPAD_ bits
        std::bitset<256> keys, keys_damage;      // DirectInput's key numbers
        bool operator==(const Masks &) const = default;
    };
    void set_masks(const Masks &masks);
    void set_buttons(const std::vector<WheelMask> &wheels);      // only these, and the whole D-pad
    uint32_t raw_mask(uint64_t now_ms);          // directions really held (dpad_input.h bits), 0 when not installed

    struct Stats
    {
        int tables = 0;                          // different DirectInput function tables that were hooked
        bool xinput = false;
        int hats = 0;                            // devices with a hat that the game has read since install
        int wheels = 0;                          // devices the game reads that are in the masks
        bool keyboard = false;                   // the game read its keyboard while keys were in the masks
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
