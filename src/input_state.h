// EasyPit: what is held on one wheel, gamepad or button box, what changed since the last look, and the texts for it.
// Pure C++, no DirectInput (that is input_probe). Buttons count from 1 in all texts, like in MOZA Pit House. No axes: steering and
// pedals are never looked at. Tests: tests/test_input_probe.cpp.
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <string>
#include <vector>

namespace pitmod
{
    constexpr int kMaxButtons = 128, kMaxHats = 4;

    struct InputState
    {
        std::bitset<kMaxButtons> buttons;             // [0] is button 1
        std::array<uint32_t, kMaxHats> hats{};        // directions, dpad_input.h bits

        // raw: 128 bytes, the high bit is "down". pov: 4 DirectInput hat values. Beyond the counts nothing is taken.
        static InputState from_raw(const uint8_t *raw, const uint32_t *pov, int button_count, int hat_count);
        bool any() const;
        bool operator==(const InputState &) const = default;
    };

    std::string hat_text(uint32_t bits);              // "Up", "Up+Right", "centred"
    std::string held_text(const InputState &s);       // "button 5, 34, hat 1 Up", or "nothing"
    std::vector<std::string> input_changes(const InputState &before, const InputState &now);   // "Button 34 down", "Hat 1 Up"

    // Remembers what was let go a moment ago: the game may react to a short press only after it is over.
    class InputTrack
    {
    public:
        static constexpr uint64_t kRecentMs = 500;

        // The first state after a reset is only the start, not a change.
        std::vector<std::string> update(const InputState &now, uint64_t now_ms);
        void reset() { *this = InputTrack{}; }
        const InputState &state() const { return m_state; }
        uint32_t presses(int button) const { return m_presses[static_cast<size_t>(button - 1)]; }   // from 1; since the reset
        InputState let_go(uint64_t now_ms) const;     // not held now, but held in the last kRecentMs

    private:
        bool m_started = false;
        InputState m_state;
        std::array<uint32_t, kMaxButtons> m_presses{};
        std::array<uint64_t, kMaxButtons> m_button_at{};      // last seen down, 0 = never
        std::array<std::array<uint64_t, 4>, kMaxHats> m_hat_at{};
    };
}
