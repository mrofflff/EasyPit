#include "dpad_input.h"

namespace pitmod
{
    const char *dpad_dir_name(DPadDir d)
    {
        switch (d)
        {
        case DPadDir::up: return "Up";
        case DPadDir::down: return "Down";
        case DPadDir::left: return "Left";
        case DPadDir::right: return "Right";
        }
        return "?";
    }

    uint32_t dpad_dir_bit(DPadDir d)
    {
        return 1u << static_cast<uint32_t>(d);   // Up 0x1, Down 0x2, Left 0x4, Right 0x8
    }

    DPadInput::Presses DPadInput::update(uint32_t raw_mask, uint64_t now_ms)
    {
        Presses out;
        const uint32_t mask = raw_mask & kDPadMask;
        const uint32_t rising = mask & ~m_last_raw;
        m_last_raw = mask;

        for (int i = 0; i < kDPadDirCount; ++i)
        {
            const DPadDir d = static_cast<DPadDir>(i);
            if ((rising & dpad_dir_bit(d)) == 0)
                continue;
            // now_ms going backwards is treated like "inside the window" rather than wrapping around.
            if (m_seen_press[i] && (now_ms < m_last_press_ms[i] || now_ms - m_last_press_ms[i] < m_debounce_ms))
            {
                ++m_bounces;
                continue;
            }
            m_seen_press[i] = true;
            m_last_press_ms[i] = now_ms;
            ++m_count[i];
            m_has_last = true;
            m_last_dir = d;
            out.dir[out.count++] = d;
        }
        return out;
    }

    void DPadInput::reset()
    {
        m_last_raw = 0;
    }
}
