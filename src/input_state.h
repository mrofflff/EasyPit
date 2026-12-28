// EasyPit: what is held on one wheel, gamepad or button box, what changed since the last look, and the texts for it.
// Pure C++, no DirectInput (that is input_probe). Buttons count from 1 in all texts, like in MOZA Pit House. Pedals (v1.1.25) are
// buttons too: pressed far enough or not. Never steering. Tests: tests/test_input_probe.cpp.
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <string>
#include <vector>

namespace pitmod
{
    constexpr int kMaxButtons = 128, kMaxHats = 4;
    // One number for everything that can be pressed: 1 to 128 are buttons (keyboard: the virtual key code, up to 256), and from kHatCode
    // the directions of the hats: hat 1 Up, Down, Left, Right, hat 2 Up, ...
    constexpr int kMaxKeys = 256, kHatCode = kMaxKeys + 1, kMaxCodes = kMaxKeys + kMaxHats * 4;

    // Numbers 129 to 144 of a device: its axes as buttons. Axis 1 pressed when its value goes up, axis 1 when it goes down, axis 2 up, ...
    constexpr int kMaxAxes = 8, kAxisCode = kMaxButtons + 1, kAxisCodes = kMaxAxes * 2;
    constexpr bool is_axis_code(int code) { return code >= kAxisCode && code < kAxisCode + kAxisCodes; }

    struct InputState
    {
        std::bitset<kMaxKeys> buttons;                // [0] is button 1
        std::array<uint32_t, kMaxHats> hats{};        // directions, dpad_input.h bits

        // raw: 128 bytes, the high bit is "down". pov: 4 DirectInput hat values. Beyond the counts nothing is taken.
        static InputState from_raw(const uint8_t *raw, const uint32_t *pov, int button_count, int hat_count);
        bool any() const;
        bool down(int code) const;
        bool operator==(const InputState &) const = default;
    };

    std::string hat_text(uint32_t bits);              // "Up", "Up+Right", "centred"
    std::string held_text(const InputState &s);       // "button 5, 34, hat 1 Up", or "nothing"
    std::vector<std::string> input_changes(const InputState &before, const InputState &now);   // "Button 34 down", "Hat 1 Up"

    // Pedals as buttons, only for the axes that are asked for. Which way a pedal goes is taken from the end where it is when the reading starts,
    // only for picking: a bind keeps its direction. Steering and sticks are in the middle then and can't be picked.
    // DirectInput can say 0 or the middle for an axis until it first moves; that jump is no press.
    class AxisButtons
    {
    public:
        static constexpr float kDown = 0.5f, kLetGo = 0.25f; // of the way from the end where it is let go
        static constexpr uint32_t kAll = (1u << kMaxAxes) - 1;
        // value: 0 to 65535, DirectInput's own range. axes: bit n = axis n + 1 is asked for; the others are forgotten, not looked at.
        // Sets the axis codes in s. Pressed when the reading starts: not down before it was let go once.
        void update(const std::array<int32_t, kMaxAxes> &value, uint32_t axes, uint64_t now_ms, InputState *s);
        uint32_t pickable() const;                           // bit n: code kAxisCode + n
        std::array<uint64_t, kAxisCodes> let_go_at() const;  // when each code was last below kLetGo, 0 = never
        void reset() { *this = AxisButtons{}; }

    private:
        struct Way
        {
            bool down = false, armed = false;
            uint64_t let_go_at = 0;
        };
        struct Axis
        {
            bool seen = false, moved = false;
            float at = 0.0f;
            int rest = 0;                                    // 1 the low end, 2 the high end, 0 neither
            std::array<Way, 2> way;                          // up, down
        };
        std::array<Axis, kMaxAxes> m_axis;
    };
    // In the pit box a pedal counts only if it was let go while the car stands there (0 = it does not): a foot that is still on it is no press.
    constexpr bool pedal_counts(uint64_t standing_since, uint64_t let_go_at) { return standing_since != 0 && let_go_at > standing_since; }

    // Remembers what was let go a moment ago: the game may react to a short press only after it is over.
    class InputTrack
    {
    public:
        static constexpr uint64_t kRecentMs = 500;

        // The first state after a reset is only the start, not a change.
        std::vector<std::string> update(const InputState &now, uint64_t now_ms);
        void reset() { *this = InputTrack{}; }
        const InputState &state() const { return m_state; }
        uint32_t presses(int code) const { return m_presses[static_cast<size_t>(code - 1)]; }   // since the reset
        InputState let_go(uint64_t now_ms) const;     // not held now, but held in the last kRecentMs

    private:
        bool m_started = false;
        InputState m_state;
        std::array<uint32_t, kMaxCodes> m_presses{};
        std::array<uint64_t, kMaxKeys> m_button_at{};      // last seen down, 0 = never
        std::array<std::array<uint64_t, 4>, kMaxHats> m_hat_at{};
    };
}
