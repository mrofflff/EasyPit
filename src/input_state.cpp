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

bool pitmod::InputState::down(int code) const
{
    if (code >= 1 && code <= kMaxKeys)
        return buttons[static_cast<size_t>(code - 1)];
    const int d = code - kHatCode;
    return d >= 0 && d < kMaxHats * 4 && (hats[static_cast<size_t>(d / 4)] >> (d % 4) & 1) != 0;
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
    for (size_t i = 0; i < kMaxButtons; ++i)                 // not the axes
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
    for (size_t i = 0; i < kMaxButtons; ++i)
        if (before.buttons[i] != now.buttons[i])
            out.push_back("Button " + std::to_string(i + 1) + (now.buttons[i] ? " down" : " up"));
    for (size_t i = 0; i < now.hats.size(); ++i)
        if (before.hats[i] != now.hats[i])
            out.push_back("Hat " + std::to_string(i + 1) + " " + hat_text(now.hats[i]));
    return out;
}

void pitmod::AxisButtons::update(const std::array<int32_t, kMaxAxes> &value, uint32_t axes, uint64_t now, InputState *s)
{
    for (size_t i = 0; i < m_axis.size(); ++i)
    {
        Axis &a = m_axis[i];
        if ((axes >> i & 1) == 0)
        {
            a = {};
            continue;
        }
        const float at = static_cast<float>(std::clamp(value[i], 0, 65535)) / 65535.0f;
        if (!a.seen)
            a.rest = at <= 0.1f ? 1 : at >= 0.9f ? 2 : 0;
        else if (!a.moved && at != a.at)
        {
            a.moved = true;
            // Its first real value. No foot goes from one end to the other, or out of the exact middle, between two looks.
            const bool from_middle = a.at > 0.4999f && a.at < 0.5001f && (at < 0.35f || at > 0.65f);
            if (from_middle || at > a.at + 0.85f || at < a.at - 0.85f)
            {
                a.rest = at < 0.5f ? 1 : 2;
                a.way = {};
            }
        }
        a.seen = true;
        a.at = at;
        for (size_t w = 0; w < 2; ++w)
        {
            Way &way = a.way[w];
            const float far = w == 0 ? at : 1.0f - at;
            way.down = far >= (way.down ? kLetGo : kDown);
            if (far < kLetGo)
            {
                way.armed = true;
                way.let_go_at = now;
            }
            s->buttons[static_cast<size_t>(kAxisCode - 1) + i * 2 + w] = way.down && way.armed;
        }
    }
}

uint32_t pitmod::AxisButtons::pickable() const
{
    uint32_t bits = 0;
    for (size_t i = 0; i < m_axis.size(); ++i)
        if (m_axis[i].rest != 0)
            bits |= 1u << (i * 2 + (m_axis[i].rest == 2 ? 1 : 0));
    return bits;
}

std::array<uint64_t, pitmod::kAxisCodes> pitmod::AxisButtons::let_go_at() const
{
    std::array<uint64_t, kAxisCodes> out{};
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = m_axis[i / 2].way[i % 2].let_go_at;
    return out;
}

std::vector<std::string> pitmod::InputTrack::update(const InputState &now, uint64_t now_ms)
{
    std::vector<std::string> out;
    if (m_started && now != m_state)
    {
        out = input_changes(m_state, now);
        for (int code = 1; code <= kMaxCodes; ++code)
            m_presses[static_cast<size_t>(code - 1)] += now.down(code) && !m_state.down(code);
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
