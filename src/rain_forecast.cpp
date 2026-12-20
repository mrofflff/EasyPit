#include "rain_forecast.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using pitmod::RainForecast;

namespace
{
    constexpr float kDay = 86400.0f;
    constexpr float kMaxSpeed = 500.0f;
}

bool RainForecast::is_wet(const char *type_name)
{
    for (const char *wet : {"Rain", "Storm", "snow"})   // type names in the game: ..._LightRain, _Rainy, _SuperStorm, _heavy_snow
        if (std::strstr(type_name, wet) != nullptr)
            return true;
    return false;
}

void RainForecast::update(const Input &in)
{
    m_state = State::unknown;
    m_minute = -1;
    if (in.count <= 0 || in.count > kMaxPoints || in.race_seconds < 0 || !std::isfinite(in.clock))
    {
        m_have = false;
        return;
    }

    // Clock speed. A new session, a restart or a jump starts the measurement again.
    const float moved = in.clock - m_last_clock, raced = in.race_seconds - m_last_race;
    if (!m_have || moved < 0 || raced < 0 || (m_speed > 0 && std::fabs(moved - raced * m_speed) > 0.2f * raced * m_speed + 3.0f * m_speed))
    {
        m_have = true;
        m_speed = 0;
        m_clock0 = in.clock;
        m_race0 = in.race_seconds;
    }
    m_last_clock = in.clock;
    m_last_race = in.race_seconds;
    const float span = in.race_seconds - m_race0;
    if (span >= kMinMeasureSeconds)
    {
        m_speed = (in.clock - m_clock0) / span;
        if (span >= kWindowSeconds)
        {
            m_clock0 = in.clock;
            m_race0 = in.race_seconds;
        }
    }

    // Points after midnight belong to the next day.
    float time[kMaxPoints];
    float add = 0;
    for (int i = 0; i < in.count; ++i)
    {
        if (!std::isfinite(in.points[i].time))
            return;
        if (i > 0 && in.points[i].time < in.points[i - 1].time)
            add += kDay;
        time[i] = in.points[i].time + add;
    }
    const float clock = in.clock < time[0] - kDay / 2 ? in.clock + kDay : in.clock;

    int at = 0;   // last point the clock has passed
    while (at + 1 < in.count && time[at + 1] <= clock)
        ++at;
    if (in.points[at].wet || (at + 1 < in.count && in.points[at + 1].wet && clock >= time[at]))
    {
        // Wet now, or on the way from dry to wet. Coming means a dry point still lies ahead of it.
        m_state = State::raining;
        return;
    }
    for (int i = at + 1; i < in.count; ++i)
    {
        if (!in.points[i].wet)
            continue;
        if (m_speed <= 0.001f || m_speed > kMaxSpeed)
            return;   // not known how fast it comes
        m_state = State::coming;
        m_minute = (in.race_seconds + (time[i - 1] - clock) / m_speed) / 60.0f;
        return;
    }
    m_state = State::dry;
}
