#include "pad_map.h"

#include <algorithm>
#include <cctype>

namespace
{
    struct Name { const char *token, *xbox, *playstation; };
    constexpr Name kNames[pitmod::kPadButtons] = {
        {"A", "A", "Cross"}, {"B", "B", "Circle"}, {"X", "X", "Square"}, {"Y", "Y", "Triangle"}, {"LB", "LB", "L1"}, {"RB", "RB", "R1"},
        {"Back", "Back", "Share"}, {"Start", "Start", "Options"}, {"LS", "LS", "L3"}, {"RS", "RS", "R3"}, {"LT", "LT", "L2"}, {"RT", "RT", "R2"},
        {"Guide", "Guide", "PS"}, {"Touch", "Touchpad", "Touchpad"}, {"Mute", "Mute", "Mute"}};
    constexpr const char *kDirs[4] = {"Up", "Down", "Left", "Right"};
    // DirectInput button 1, 2, ... of a DualShock 4 and a DualSense.
    constexpr int kPlayStation[pitmod::kPadButtons] = {pitmod::kPadX, pitmod::kPadA, pitmod::kPadB, pitmod::kPadY, pitmod::kPadLB, pitmod::kPadRB, pitmod::kPadLT,
        pitmod::kPadRT, pitmod::kPadBack, pitmod::kPadStart, pitmod::kPadLS, pitmod::kPadRS, pitmod::kPadGuide, pitmod::kPadTouch, pitmod::kPadMute};
    // XINPUT_GAMEPAD_*, by pad code (the D-pad is the low four bits, the same as in dpad_input.h).
    constexpr uint16_t kXInput[pitmod::kPadButtons] = {0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0x0020, 0x0010, 0x0040, 0x0080, 0, 0, 0, 0, 0};
    constexpr int kTriggerDown = 64, kTriggerUp = 40;

    bool is_dir(int code) { return code >= pitmod::kHatCode && code < pitmod::kHatCode + 4; }
}

bool pitmod::is_playstation(uint16_t vid, uint16_t pid)
{
    // DualShock 4 (two versions and the wireless adapter), DualSense, DualSense Edge.
    return vid == 0x054C && (pid == 0x05C4 || pid == 0x09CC || pid == 0x0BA0 || pid == 0x0CE6 || pid == 0x0DF2);
}

pitmod::PadKind pitmod::pad_kind(uint16_t vid, uint16_t pid, const std::string &path)
{
    std::string upper = path;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (upper.find("IG_") != std::string::npos || (vid == 0x28DE && pid == 0x11FF))     // the second: the controller that Steam makes
        return PadKind::xinput;
    return is_playstation(vid, pid) ? PadKind::playstation : PadKind::other;
}

uint16_t pitmod::xinput_bit(int code)
{
    return is_dir(code) ? static_cast<uint16_t>(1u << (code - kHatCode)) : code >= 1 && code <= kPadButtons ? kXInput[code - 1] : uint16_t{0};
}

pitmod::InputState pitmod::pad_from_xinput(uint16_t buttons, uint8_t left, uint8_t right, const InputState &before)
{
    InputState s;
    for (int i = 0; i < kPadButtons; ++i)
        s.buttons[static_cast<size_t>(i)] = (buttons & kXInput[i]) != 0;
    s.buttons[kPadLT - 1] = left >= (before.down(kPadLT) ? kTriggerUp : kTriggerDown);
    s.buttons[kPadRT - 1] = right >= (before.down(kPadRT) ? kTriggerUp : kTriggerDown);
    s.hats[0] = buttons & 0xFu;
    return s;
}

pitmod::InputState pitmod::pad_from_playstation(const InputState &di)
{
    InputState s;
    for (int i = 0; i < kPadButtons; ++i)
        s.buttons[static_cast<size_t>(kPlayStation[i] - 1)] = di.buttons[static_cast<size_t>(i)];
    s.hats[0] = di.hats[0];
    return s;
}

int pitmod::playstation_button(int code)
{
    if (is_dir(code))
        return code;
    for (int i = 0; i < kPadButtons; ++i)
        if (kPlayStation[i] == code)
            return i + 1;
    return 0;
}

std::string pitmod::pad_name(int code, PadNames names)
{
    if (is_dir(code))
        return std::string("D-pad ") + kDirs[code - kHatCode];
    if (code < 1 || code > kPadButtons)
        return "Btn " + std::to_string(code);
    const Name &n = kNames[code - 1];
    const std::string xbox = n.xbox, playstation = n.playstation;
    return names == PadNames::xbox || xbox == playstation ? xbox : names == PadNames::playstation ? playstation : xbox + " / " + playstation;
}

const char *pitmod::pad_token(int code) { return is_dir(code) ? kDirs[code - kHatCode] : code >= 1 && code <= kPadButtons ? kNames[code - 1].token : nullptr; }

int pitmod::pad_code_of_token(const std::string &token)
{
    for (int i = 0; i < kPadButtons; ++i)
        if (token == kNames[i].token)
            return i + 1;
    for (int i = 0; i < 4; ++i)
        if (token == kDirs[i])
            return kHatCode + i;
    return 0;
}

bool pitmod::key_usable(int vk) { return vk >= 8 && vk < 0xFF && vk != 0x1B && vk != 0x5B && vk != 0x5C; }

std::string pitmod::key_name(int vk, uint32_t letter)
{
    struct Key { int vk; const char *name; };
    static constexpr Key names[] = {{0x08, "Backspace"}, {0x09, "Tab"}, {0x0D, "Enter"}, {0x10, "Shift"}, {0x11, "Ctrl"}, {0x12, "Alt"}, {0x13, "Pause"},
        {0x14, "Caps Lock"}, {0x20, "Space"}, {0x21, "Page Up"}, {0x22, "Page Down"}, {0x23, "End"}, {0x24, "Home"}, {0x25, "Left"}, {0x26, "Up"},
        {0x27, "Right"}, {0x28, "Down"}, {0x2C, "Print"}, {0x2D, "Insert"}, {0x2E, "Delete"}, {0x5D, "Menu"}, {0x6A, "Num *"}, {0x6B, "Num +"},
        {0x6D, "Num -"}, {0x6E, "Num ."}, {0x6F, "Num /"}, {0x90, "Num Lock"}, {0x91, "Scroll Lock"}, {0xA0, "Left Shift"}, {0xA1, "Right Shift"},
        {0xA2, "Left Ctrl"}, {0xA3, "Right Ctrl"}, {0xA4, "Left Alt"}, {0xA5, "Right Alt"}};
    for (const Key &k : names)
        if (k.vk == vk)
            return std::string("Key ") + k.name;
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z'))
        return std::string("Key ") + static_cast<char>(vk);
    if (vk >= 0x60 && vk <= 0x69)
        return "Key Num " + std::to_string(vk - 0x60);
    if (vk >= 0x70 && vk <= 0x87)
        return "Key F" + std::to_string(vk - 0x6F);
    if (letter > 0x20 && letter < 0x7F)
        return std::string("Key ") + static_cast<char>(letter);
    if (letter >= 0xA1 && letter < 0x800)                    // UTF-8, two bytes
        return std::string("Key ") + static_cast<char>(0xC0 | letter >> 6) + static_cast<char>(0x80 | (letter & 0x3F));
    return "Key " + std::to_string(vk);
}

pitmod::InputState pitmod::both_of(const InputState &a, const InputState &b)
{
    InputState s = a;
    s.buttons |= b.buttons;
    for (size_t i = 0; i < s.hats.size(); ++i)
        s.hats[i] |= b.hats[i];
    return s;
}

pitmod::InputState pitmod::FreshHold::update(const InputState &now)
{
    if (!m_started)
        m_ignore = now;
    m_started = true;
    InputState s = now;
    m_ignore.buttons &= now.buttons;
    s.buttons &= ~m_ignore.buttons;
    for (size_t i = 0; i < s.hats.size(); ++i)
    {
        m_ignore.hats[i] &= now.hats[i];
        s.hats[i] &= ~m_ignore.hats[i];
    }
    return s;
}
