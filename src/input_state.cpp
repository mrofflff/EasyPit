#include "input_state.h"

#include <algorithm>

#include "dpad_filter.h"   // pov_to_bits

pitmod::InputState pitmod::InputState::from_raw(const uint8_t *raw, const uint32_t *pov, int button_count, int hat_count)
{
    InputState s;
    for (int i = 0; i < std::min(button_count, kMaxButtons); ++i)
        s.buttons[static_cast<size_t>(i)] = (raw[i] & 0x80) != 0;
    for (int i = 0; i < std::min(hat_count, kMaxHats); ++i)
        s.hats[static_cast<size_t>(i)] = pov_to_bits(pov[i]);
    return s;
}

bool pitmod::InputState::any() const
{
    return buttons.any() || std::any_of(hats.begin(), hats.end(), [](uint32_t h) { return h != 0; });
}

std::string pitmod::hat_text(uint32_t bits)
{
    std::string text;
    for (int i = 0; i < kDPadDirCount; ++i)
        if (const auto d = static_cast<DPadDir>(i); (bits & dpad_dir_bit(d)) != 0)
            text += (text.empty() ? "" : "+") + std::string(dpad_dir_name(d));
    return text.empty() ? "centred" : text;
}

std::string pitmod::held_text(const InputState &s)
{
    std::string text;
    for (size_t i = 0; i < s.buttons.size(); ++i)
        if (s.buttons[i])
            text += (text.empty() ? "button " : ", ") + std::to_string(i + 1);
    for (size_t i = 0; i < s.hats.size(); ++i)
        if (s.hats[i] != 0)
            text += (text.empty() ? "hat " : ", hat ") + std::to_string(i + 1) + " " + hat_text(s.hats[i]);
    return text.empty() ? "nothing" : text;
}

std::vector<std::string> pitmod::input_changes(const InputState &before, const InputState &now)
{
    std::vector<std::string> out;
    for (size_t i = 0; i < now.buttons.size(); ++i)
        if (before.buttons[i] != now.buttons[i])
            out.push_back("Button " + std::to_string(i + 1) + (now.buttons[i] ? " down" : " up"));
    for (size_t i = 0; i < now.hats.size(); ++i)
        if (before.hats[i] != now.hats[i])
            out.push_back("Hat " + std::to_string(i + 1) + " " + hat_text(now.hats[i]));
    return out;
}

std::vector<std::string> pitmod::InputTrack::update(const InputState &now, uint64_t now_ms)
{
    std::vector<std::string> out;
    if (m_started && now != m_state)
    {
        out = input_changes(m_state, now);
        for (size_t i = 0; i < m_presses.size(); ++i)
            m_presses[i] += now.buttons[i] && !m_state.buttons[i];
    }
    m_started = true;
    // "Last seen down" of a button that was just let go is this moment, not the last look.
    for (size_t i = 0; i < m_button_at.size(); ++i)
        if (now.buttons[i] || m_state.buttons[i])
            m_button_at[i] = now_ms;
    for (size_t h = 0; h < m_hat_at.size(); ++h)
        for (size_t d = 0; d < 4; ++d)
            if (((now.hats[h] | m_state.hats[h]) >> d & 1) != 0)
                m_hat_at[h][d] = now_ms;
    m_state = now;
    return out;
}

pitmod::InputState pitmod::InputTrack::let_go(uint64_t now_ms) const
{
    const auto recent = [&](uint64_t at) { return at != 0 && now_ms <= at + kRecentMs; };
    InputState s;
    for (size_t i = 0; i < m_button_at.size(); ++i)
        s.buttons[i] = !m_state.buttons[i] && recent(m_button_at[i]);
    for (size_t h = 0; h < m_hat_at.size(); ++h)
        for (size_t d = 0; d < 4; ++d)
            if ((m_state.hats[h] >> d & 1) == 0 && recent(m_hat_at[h][d]))
                s.hats[h] |= 1u << d;
    return s;
}
