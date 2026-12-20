// EasyPit: race minute at which the next rain starts, from the game's own forecast (Step 9).
//
// The game keeps weather points: a time of day in seconds and a weather type. Between two points it blends from one type
// to the other, so rain starts at the last dry point before a wet one (dev notes, race with v0.8.0: blend from minute 2.6, first
// drops at 2.8). The weather clock runs faster than the race, and its speed is measured here.
// Pure C++, tested offline with the numbers logged in that race (tests/test_rain_forecast.cpp).
#pragma once

#include <cstdint>

namespace pitmod
{
    class RainForecast
    {
    public:
        static constexpr int kMaxPoints = 24;
        static constexpr float kMinMeasureSeconds = 5.0f;    // of race time before the clock speed is trusted
        static constexpr float kWindowSeconds = 60.0f;

        struct Point
        {
            float time = 0;      // seconds of the day
            bool wet = false;
        };
        struct Input
        {
            int count = 0;
            Point points[kMaxPoints];
            float clock = 0;             // weather clock, seconds of the day
            float race_seconds = -1;     // stands still while paused, < 0 = unknown
        };

        enum class State : uint8_t { unknown, dry, coming, raining };   // dry: no rain in the forecast any more

        void update(const Input &in);
        void reset() { *this = RainForecast{}; }
        State state() const { return m_state; }
        float rain_minute() const { return m_state == State::coming ? m_minute : -1.0f; }
        float speed() const { return m_speed; }                          // weather seconds per race second, 0 = unknown

        static bool is_wet(const char *type_name);

    private:
        bool m_have = false;
        float m_clock0 = 0, m_race0 = 0;    // start of the running measurement
        float m_last_clock = 0, m_last_race = 0;
        float m_speed = 0, m_minute = -1;
        State m_state = State::unknown;
    };
}
