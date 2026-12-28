// EasyPit: what the game may see of the D-pad while our menu is open.
//
// Pure C++, no game or Windows dependency, tested offline (tests/test_dpad_filter.cpp). dpad_hook.cpp sits between the game and
// DirectInput / XInput and asks this part what to pass on.
//
// While filtering, every direction is hidden. A direction that is still held when the filter goes off stays hidden until it is let
// go, so the press that confirmed a tyre never reaches the game as a new press. Directions are the same bits as in mDPad
// (dpad_input.h), which are also the XInput ones.
#pragma once

#include <bitset>
#include <cstdint>

#include "dpad_input.h"

namespace pitmod
{
    constexpr uint32_t kPovCentred = 0xFFFFFFFFu;

    // A DirectInput hat: hundredths of a degree clockwise from up, or centred (only the low 16 bits count for that).
    bool pov_valid(uint32_t pov);                // centred or an angle below 360 degrees
    uint32_t pov_to_bits(uint32_t pov);          // the nearest of eight directions; a diagonal gives two bits; centred or invalid 0
    uint32_t bits_to_pov(uint32_t bits);         // opposite directions cancel out

    // One hat or one gamepad D-pad.
    class HoldFilter
    {
    public:
        // raw: what is really held. Returns what the game may see.
        uint32_t apply(uint32_t raw, bool filtering);
        // The same for any 32 bits (wheel buttons, one bit each), not only the four directions.
        uint32_t apply_bits(uint32_t raw, bool filtering) { return apply_some(raw, filtering ? ~0u : 0u); }
        // v1.1.1: only the bits in `hide` are filtered now; each bit has its own hold, so one group can end while another goes on.
        uint32_t apply_some(uint32_t raw, uint32_t hide);
        // The same for a hat value. If nothing is hidden the value is passed on exactly as it came.
        uint32_t apply_pov(uint32_t pov, bool filtering) { return apply_pov_some(pov, filtering ? kDPadMask : 0u); }
        uint32_t apply_pov_some(uint32_t pov, uint32_t hide);

        uint32_t raw() const { return m_raw; }
        uint32_t hidden() const { return m_hidden; }        // held and kept from the game
        uint32_t presses_hidden() const { return m_presses; }   // goes up with every direction pressed while hidden
        void reset();                                       // device lost: nothing is held any more

    private:
        uint32_t m_raw = 0, m_hidden = 0, m_presses = 0;
    };

    // The same for the keys of a keyboard, by number (0 to 255).
    class KeyFilter
    {
    public:
        bool apply(int key, bool down, bool hide);          // may the game see it down?
        const std::bitset<256> &hidden() const { return m_hidden; }
        uint32_t presses_hidden() const { return m_presses; }
        void reset() { m_raw.reset(); m_hidden.reset(); }

    private:
        std::bitset<256> m_raw, m_hidden;
        uint32_t m_presses = 0;
    };
}
