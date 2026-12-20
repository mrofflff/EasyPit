// EasyPit: wheel D-pad press detection (Step 3).
//
// Pure C++, no game, Windows or ReShade dependency, so it is unit-tested offline (tests/test_dpad_input.cpp).
// Feed it the shared-memory mDPad bitmask and a millisecond timestamp once per poll. It reports a press on the
// rising edge of each direction bit only: holding a direction gives one press (no auto-repeat), and a new rising
// edge of the same direction within the debounce window after its last accepted press is ignored as switch bounce.
// Two directions going down in the same poll each give their own press, in the order Up, Down, Left, Right.
//
// Reading shared memory never blocks the game's own D-pad bindings. The "consuming" flag only decides whether
// presses are forwarded to the menu (set by the menu while it is open, from Step 4 on).
#pragma once

#include <cstdint>

namespace pitmod
{
    enum class DPadDir : uint8_t { up = 0, down = 1, left = 2, right = 3 };

    constexpr int kDPadDirCount = 4;

    // mDPad bits, measured on a MOZA R3 in Step 2.
    constexpr uint32_t kDPadBitUp = 0x1;
    constexpr uint32_t kDPadBitDown = 0x2;
    constexpr uint32_t kDPadBitLeft = 0x4;
    constexpr uint32_t kDPadBitRight = 0x8;
    constexpr uint32_t kDPadMask = kDPadBitUp | kDPadBitDown | kDPadBitLeft | kDPadBitRight;

    const char *dpad_dir_name(DPadDir d);   // "Up", "Down", "Left", "Right"
    uint32_t dpad_dir_bit(DPadDir d);

    class DPadInput
    {
    public:
        static constexpr uint64_t kDefaultDebounceMs = 60;

        struct Presses
        {
            DPadDir dir[kDPadDirCount];
            int count = 0;
        };

        explicit DPadInput(uint64_t debounce_ms = kDefaultDebounceMs) : m_debounce_ms(debounce_ms) {}

        // One poll. Bits outside kDPadMask are ignored. Returns the new presses of this poll.
        Presses update(uint32_t raw_mask, uint64_t now_ms);

        // Forget the held state (e.g. after the reader lost the game). A direction still held at the next
        // update counts as a new press unless it is inside its debounce window.
        void reset();

        void set_debounce_ms(uint64_t ms) { m_debounce_ms = ms; }
        uint64_t debounce_ms() const { return m_debounce_ms; }

        // Set by the menu while it is open; when false, presses are detected and counted but not forwarded.
        void set_consuming(bool on) { m_consuming = on; }
        bool consuming() const { return m_consuming; }

        uint32_t last_raw() const { return m_last_raw; }
        uint64_t press_count(DPadDir d) const { return m_count[static_cast<int>(d)]; }
        uint64_t bounces_ignored() const { return m_bounces; }
        bool has_last_press() const { return m_has_last; }
        DPadDir last_press() const { return m_last_dir; }

    private:
        uint64_t m_debounce_ms;
        bool m_consuming = false;
        uint32_t m_last_raw = 0;
        bool m_seen_press[kDPadDirCount] = {};
        uint64_t m_last_press_ms[kDPadDirCount] = {};
        uint64_t m_count[kDPadDirCount] = {};
        uint64_t m_bounces = 0;
        bool m_has_last = false;
        DPadDir m_last_dir = DPadDir::up;
    };
}
