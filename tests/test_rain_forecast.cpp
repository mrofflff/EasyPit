// Offline tests for src/rain_forecast: the forecast and clock values logged in the race of 2026-12-12, and made-up cases.
#include "rain_forecast.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>

using pitmod::RainForecast;
using State = RainForecast::State;

namespace
{
    int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                                                    \
    do                                                                                 \
    {                                                                                  \
        ++g_checks;                                                                    \
        if (!(cond))                                                                   \
        {                                                                              \
            ++g_failed;                                                                \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                              \
    } while (0)

    RainForecast::Input input(std::initializer_list<RainForecast::Point> points, float clock, float race)
    {
        RainForecast::Input in;
        for (const auto &p : points)
            in.points[in.count++] = p;
        in.clock = clock;
        in.race_seconds = race;
        return in;
    }

    // Spielberg, 15 minutes, Clear / LightRain / Rain / Storm. The real rain started at race minute 2.84.
    RainForecast::Input spielberg(float clock, float race)
    {
        return input({{28800, false}, {31261.613f, false}, {32400, true}, {33242.598f, true}, {36000, true}, {38889.391f, true}, {39600, true}, {42470.617f, true}}, clock, race);
    }

    void recorded_race()
    {
        RainForecast r;
        // Weather clock from the log, race seconds from the session countdown in the recording of the same race, so the two
        // are independent. The recording has a row every 0.2 s; the age of the row is added. Every 30 s, with a pause in the middle that stops both.
        const float log[][2] = {{28800.002f, 0}, {29093.0898f, 18.29f}, {29573.0898f, 48.29f}, {30053.0898f, 78.29f}, {30238.6895f, 89.92f}, {30285.3301f, 92.82f}, {30765.3301f, 122.82f}, {31245.3301f, 152.82f}};
        bool first = true;
        for (const auto &p : log)
        {
            r.update(spielberg(p[0], p[1]));
            if (first)
                CHECK(r.state() == State::unknown && r.rain_minute() < 0);   // the speed is not known yet
            else
            {
                CHECK(r.state() == State::coming && std::fabs(r.speed() - 16.0f) < 0.1f);
                CHECK(std::fabs(r.rain_minute() - 2.565f) < 0.03f && std::fabs(r.rain_minute() - 2.84f) < 0.5f);
            }
            first = false;
        }
        r.update(spielberg(31672.13f, 179.5f));
        CHECK(r.state() == State::raining && r.rain_minute() < 0);
        r.update(spielberg(36169.24f, 460.6f));
        CHECK(r.state() == State::raining);
    }

    void dry_and_second_rain()
    {
        RainForecast r;
        auto at = [](float race) { return input({{3600, true}, {3900, true}, {4200, false}, {5000, false}, {5300, true}}, 3600 + race, race); };
        r.update(at(0));
        r.update(at(100));
        CHECK(r.state() == State::raining);
        r.update(at(700));                       // dry again, next rain from 5000 = race second 1400
        r.update(at(710));
        CHECK(r.state() == State::coming && std::fabs(r.rain_minute() - 1400.0f / 60) < 0.05f);

        RainForecast d;
        for (float t : {0.0f, 10.0f, 20.0f})
            d.update(input({{3600, false}, {7200, false}}, 3600 + t, t));
        CHECK(d.state() == State::dry && d.rain_minute() < 0);
        d.update(input({{3600, false}}, 3700, 100));
        CHECK(d.state() == State::dry);
    }

    void past_midnight()
    {
        for (float start : {85000.0f, 100.0f})   // before and after midnight
        {
            RainForecast r;
            for (float t : {0.0f, 10.0f})
                r.update(input({{84600, false}, {600, false}, {1200, true}}, start + t, t));
            const float left = start > 600 ? 86400 + 600 - start : 600 - start;
            CHECK(r.state() == State::coming && std::fabs(r.rain_minute() - left / 60) < 0.05f);
        }
    }

    void standing_clock_jumps_and_bad_data()
    {
        RainForecast r;
        for (float t : {0.0f, 10.0f, 20.0f})
            r.update(spielberg(28800, t));       // weather that does not move: no time can be given
        CHECK(r.state() == State::unknown);

        RainForecast j;
        j.update(spielberg(28800, 0));
        j.update(spielberg(28960, 10));
        CHECK(j.state() == State::coming);
        j.update(spielberg(28960, 10));          // paused
        CHECK(j.state() == State::coming && std::fabs(j.rain_minute() - 2.565f) < 0.03f);
        j.update(spielberg(28800, 0));           // restart
        CHECK(j.state() == State::unknown);
        j.update(spielberg(28800 + 80, 10));     // now at half the speed
        CHECK(j.state() == State::coming && std::fabs(j.speed() - 8) < 0.1f);

        RainForecast::Input bad = spielberg(28800, 0);
        bad.points[3].time = std::nanf("");
        j.update(bad);
        CHECK(j.state() == State::unknown);
        bad.count = 0;
        j.update(bad);
        CHECK(j.state() == State::unknown);
        bad.count = 99;
        j.update(bad);
        CHECK(j.state() == State::unknown);
        j.update(spielberg(28800, -1));
        CHECK(j.state() == State::unknown);
    }

    void type_names()
    {
        for (const char *n : {"General_Weather_LightRain", "General_Weather_Rain", "General_Weather_Storm", "General_Weather_SuperStorm", "General_Weather_heavy_snow"})
            CHECK(RainForecast::is_wet(n));
        for (const char *n : {"General_Weather_Clear1", "General_Weather_HeavyCloud", "General_Weather_Overcast", "General_Weather_Foggy", ""})
            CHECK(!RainForecast::is_wet(n));
    }
}

int main()
{
    recorded_race();
    dry_and_second_rain();
    past_midnight();
    standing_clock_jumps_and_bad_data();
    type_names();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
