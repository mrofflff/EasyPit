// EasyPit: one set of names for the buttons of every gamepad, whichever way Windows gives it to us (XInput, or DirectInput for a
// PlayStation controller), and the names of keyboard keys. Pure C++. Tests: tests/test_wheel_layout.cpp.
//
// All gamepads together are one device here (kPadDevice): a controller that shows up twice (XInput and DirectInput, or a real one
// next to the one Steam makes of it) is then still one press, and a bind keeps working when another controller is plugged in.
#pragma once

#include <cstdint>
#include <string>

#include "input_state.h"

namespace pitmod
{
    // In the place of VID << 16 | PID; no USB device has VID 0.
    constexpr uint32_t kPadDevice = 1, kKeyDevice = 2;       // kKeyDevice: the button is a Windows virtual key code

    enum PadButton : int { kPadA = 1, kPadB, kPadX, kPadY, kPadLB, kPadRB, kPadBack, kPadStart, kPadLS, kPadRS, kPadLT, kPadRT, kPadGuide, kPadTouch, kPadMute };
    constexpr int kPadButtons = kPadMute;
    
    enum class PadKind { other, playstation, xinput };       // other: a wheel, a button box, or a gamepad we have no names for
    // path: DirectInput's device path. Windows puts "IG_" in it for every device that XInput reads too.
    PadKind pad_kind(uint16_t vid, uint16_t pid, const std::string &path);
    bool is_playstation(uint16_t vid, uint16_t pid);

    // before: the last state of the same pad; a trigger goes down at 64 of 255 and up again at 40.
    InputState pad_from_xinput(uint16_t buttons, uint8_t left_trigger, uint8_t right_trigger, const InputState &before);
    InputState pad_from_playstation(const InputState &di);
    int playstation_button(int pad_code);                    // its button in DirectInput; hats stay as they are; 0 = none
    uint16_t xinput_bit(int pad_code);                       // 0 for the triggers and what XInput has not got

    enum class PadNames { both, xbox, playstation };         // both: "B / Circle"
    std::string pad_name(int pad_code, PadNames names);
    const char *pad_token(int pad_code);                     // "B", "Up": in ReShade.ini; nullptr = not one of ours
    int pad_code_of_token(const std::string &token);         // 0 = none

    bool key_usable(int vk);                                 // not a mouse button, Esc or a Windows key
    // letter: what Windows says is printed on it (keys like the Danish AE differ per layout); 0 = not known.
    std::string key_name(int vk, uint32_t letter = 0);

    // What was held on a controller when we first saw it is no press until it was let go once.
    class FreshHold
    {
    public:
        InputState update(const InputState &now);
        void reset() { *this = FreshHold{}; }

    private:
        bool m_started = false;
        InputState m_ignore;
    };
    InputState both_of(const InputState &a, const InputState &b);
}
