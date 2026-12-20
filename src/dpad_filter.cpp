#include "dpad_filter.h"

namespace pitmod
{
    bool pov_valid(uint32_t pov) { return (pov & 0xFFFF) == 0xFFFF || pov < 36000; }

    uint32_t pov_to_bits(uint32_t pov)
    {
        if ((pov & 0xFFFF) == 0xFFFF || pov >= 36000)
            return 0;
        static constexpr uint32_t kBits[8] = {
            kDPadBitUp, kDPadBitUp | kDPadBitRight, kDPadBitRight, kDPadBitDown | kDPadBitRight,
            kDPadBitDown, kDPadBitDown | kDPadBitLeft, kDPadBitLeft, kDPadBitUp | kDPadBitLeft};
        return kBits[(pov + 2250) / 4500 % 8];
    }

    uint32_t bits_to_pov(uint32_t bits)
    {
        const int y = ((bits & kDPadBitUp) != 0) - ((bits & kDPadBitDown) != 0);
        const int x = ((bits & kDPadBitRight) != 0) - ((bits & kDPadBitLeft) != 0);
        if (x == 0)
            return y > 0 ? 0u : y < 0 ? 18000u : kPovCentred;
        if (x > 0)
            return y > 0 ? 4500u : y < 0 ? 13500u : 9000u;
        return y > 0 ? 31500u : y < 0 ? 22500u : 27000u;
    }

    uint32_t HoldFilter::apply(uint32_t raw, bool filtering) { return apply_bits(raw & kDPadMask, filtering); }

    uint32_t HoldFilter::apply_bits(uint32_t raw, bool filtering)
    {
        const uint32_t pressed = raw & ~m_raw;
        m_raw = raw;
        if (filtering)
        {
            for (uint32_t b = pressed; b != 0; b &= b - 1)
                ++m_presses;
            m_hidden = raw;
        }
        else
            m_hidden &= raw;
        return raw & ~m_hidden;
    }

    uint32_t HoldFilter::apply_pov(uint32_t pov, bool filtering)
    {
        if (!pov_valid(pov))
            return pov;             // not a hat value: never touch it
        const uint32_t raw = pov_to_bits(pov);
        const uint32_t seen = apply(raw, filtering);
        return seen == raw ? pov : bits_to_pov(seen);
    }

    void HoldFilter::reset() { m_raw = m_hidden = 0; }
}
