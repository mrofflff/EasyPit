// Offline unit tests for src/fuel_model (Step 7). Run with ctest --preset release; with --print the recorded races are
// also printed lap by lap.

#include "fuel_model.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "recording_csv.h"

using pitmod::FuelModel;
using Q = FuelModel::Quality;
using Z = FuelModel::Zone;

namespace
{
    int g_failed = 0, g_checks = 0;
    bool g_print = false;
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
#define NEAR(a, b, tol) CHECK(std::fabs((a) - (b)) <= (tol))

    // A made-up car on a 5 km track: 100 s and 3 L per lap.
    struct Sim
    {
        FuelModel m;
        FuelModel::Sample s;
        double dist = 0, fuel = 60, per_lap = 3, lap_seconds = 100;
        double leader_ahead = 0;   // laps
        Sim()
        {
            s.session = 5;
            s.race_state = 1;
            s.track_len = 5000;
            s.capacity = 100;
            s.fuel = 60;
            m.update(s);
            s.race_state = 2;
            s.ms = 200;
            m.update(s);
        }
        void drive(double laps)
        {
            const int steps = static_cast<int>(std::lround(laps * lap_seconds / 0.2));
            for (int i = 0; i < steps; ++i)
            {
                s.ms += 200;
                dist += laps / steps;
                fuel -= laps / steps * per_lap;
                if (s.duration > 0 && s.time_left >= 0)
                {
                    s.time_left -= 0.2f;
                    if (s.time_left < 0)
                        s.time_left = -1;
                }
                feed();
            }
        }
        void feed()
        {
            const double d = dist + 1e-7, l = d + leader_ahead;
            s.laps = static_cast<uint32_t>(d);
            s.lap_dist = static_cast<float>((d - std::floor(d)) * s.track_len);
            s.leader_laps = static_cast<uint32_t>(l);
            s.leader_dist = static_cast<float>((l - std::floor(l)) * s.track_len);
            s.fuel = static_cast<float>(fuel);
            m.update(s);
        }
    };

    void no_numbers_before_driving()
    {
        FuelModel m;
        CHECK(m.outlook().quality == Q::none && m.outlook().zone == Z::unknown && m.laps_to_go() < 0);
        Sim x;
        x.drive(0.2);
        CHECK(x.m.outlook().quality == Q::none);
        x.drive(0.1);
        const auto o = x.m.outlook();
        CHECK(o.quality == Q::estimated);
        NEAR(o.per_lap, 3.0f, 0.05f);
        NEAR(o.lap_time, 100.0f, 1.5f);
    }

    void first_lap_is_not_clean()
    {
        Sim x;
        x.per_lap = 5;   // standing start costs more
        x.drive(1.0);
        CHECK(x.m.clean_laps() == 0);
        x.per_lap = 3;
        x.drive(1.0);
        CHECK(x.m.clean_laps() == 1 && x.m.quality() == Q::measured);
        NEAR(x.m.per_lap(), 3.0f, 0.02f);
        NEAR(x.m.lap_time(), 100.0f, 0.3f);
    }

    void average_follows_the_last_laps()
    {
        Sim x;
        x.drive(4.0);
        x.per_lap = 2;   // saving fuel
        x.drive(1.0);
        CHECK(x.m.per_lap() < 2.99f && x.m.per_lap() > 2.0f);
        x.drive(4.0);
        CHECK(x.m.clean_laps() == FuelModel::kLapWindow);
        NEAR(x.m.per_lap(), 2.0f, 0.02f);
    }

    void pit_lane_yellow_and_refuelling_do_not_count()
    {
        Sim x;
        x.drive(2.0);
        CHECK(x.m.clean_laps() == 1);
        x.drive(0.5);
        x.s.flag = 6;
        x.drive(0.1);
        x.s.flag = 0;
        x.drive(0.4);
        CHECK(x.m.clean_laps() == 1);   // yellow flag lap
        x.drive(0.9);
        x.s.pit_mode = 1;
        x.drive(0.15);                  // into the pits, over the line
        x.s.pit_mode = 2;
        x.fuel += 40;
        x.feed();
        x.s.pit_mode = 3;
        x.drive(0.05);
        x.s.pit_mode = 0;
        x.drive(0.9);
        CHECK(x.s.laps == 5 && x.m.clean_laps() == 1);   // in-lap and out-lap
        x.drive(1.0);
        CHECK(x.m.clean_laps() == 2);
        NEAR(x.m.per_lap(), 3.0f, 0.02f);
        x.s.yellow_state = 2;           // full course yellow
        x.drive(1.0);
        CHECK(x.m.clean_laps() == 2);
    }

    void short_local_yellow_counts()
    {
        Sim x;
        x.drive(1.5);
        for (int i = 0; i < 2; ++i)         // 2 + 2 s
        {
            x.s.flag = 7;
            x.drive(0.02);
            x.s.flag = 0;
            x.drive(0.1);
        }
        x.drive(0.26);
        CHECK(x.m.clean_laps() == 1);
        NEAR(x.m.lap_time(), 100.0f, 0.5f);
        NEAR(x.m.per_lap(), 3.0f, 0.02f);
        for (uint32_t bad : {5u, 0u})       // red flag, full course yellow: never
        {
            x.s.flag = bad;
            x.s.yellow_state = bad == 0 ? 1 : 0;
            x.drive(0.02);
            x.s.flag = 0;
            x.s.yellow_state = 0;
            x.drive(0.98);
            CHECK(x.m.clean_laps() == 1);
        }
    }

    void blue_flag_lap_counts()
    {
        Sim x;
        x.drive(1.5);
        x.s.flag = 2;
        x.drive(0.5);
        CHECK(x.m.clean_laps() == 1);
    }

    void pause_does_not_spoil_the_lap()
    {
        Sim x;
        x.drive(1.5);
        x.s.playing = false;
        for (int i = 0; i < 100; ++i)
        {
            x.s.ms += 200;
            x.feed();
        }
        x.s.playing = true;
        x.drive(0.5);
        CHECK(x.m.clean_laps() == 1);
        NEAR(x.m.lap_time(), 100.0f, 0.6f);
        NEAR(x.m.race_seconds(), 200.0f, 1.0f);
    }

    // Read at 60 Hz the lap distance can jump back one read before the lap count goes up, or one read after.
    void line_crossing_in_two_reads()
    {
        for (int order = 0; order < 2; ++order)
        {
            Sim x;
            x.drive(1.5);
            x.drive(0.499);
            x.dist += 0.002;
            x.fuel -= 0.006;
            x.s.ms += 200;
            const auto laps = x.s.laps;
            const float dist = x.s.lap_dist;
            FuelModel::Sample half = x.s;
            half.laps = order == 0 ? laps : laps + 1;
            half.lap_dist = order == 0 ? 5.0f : dist + 5.0f;
            x.m.update(half);
            x.s.ms += 16;
            x.feed();
            CHECK(x.m.clean_laps() == 1);
        }
    }

    void jumps_and_restarts()
    {
        Sim x;
        x.drive(2.5);
        x.dist += 0.3;   // teleported
        x.feed();
        x.drive(0.2);
        CHECK(x.m.clean_laps() == 1);
        x.s.race_state = 1;   // race restarted
        x.dist = 0;
        x.feed();
        CHECK(x.m.clean_laps() == 0 && x.m.quality() == Q::none);
    }

    void fuel_after_retiring_is_ignored()
    {
        Sim x;
        x.drive(2.5);
        x.s.race_state = 5;
        x.fuel = 5;
        x.feed();
        x.drive(0.5);
        NEAR(x.m.per_lap(), 3.0f, 0.02f);
    }

    void lap_race()
    {
        Sim x;
        x.s.laps_in_event = 10;
        x.s.add_laps = 1;   // already in laps_in_event
        x.drive(3.5);
        NEAR(x.m.laps_to_go(), 6.5f, 0.01f);
        const auto o = x.m.outlook();
        NEAR(o.needed, 19.5f, 0.1f);
        CHECK(o.has_target && o.zone == Z::green);
        NEAR(o.laps, (60 - 10.5f) / 3, 0.1f);
        NEAR(o.race_minutes, (350 + 16.5f * 100) / 60, 0.3f);
    }

    void zones()
    {
        Sim x;
        x.s.laps_in_event = 12;
        x.drive(2.0);   // 10 laps, 30 L to go
        CHECK(x.m.outlook(28.4f).zone == Z::red);
        CHECK(x.m.outlook(28.6f).zone == Z::yellow);
        CHECK(x.m.outlook(30.5f).zone == Z::yellow);
        CHECK(x.m.outlook(30.7f).zone == Z::green);
        x.m.set_settings({0.10f, 0.0f, 0.5f});
        CHECK(x.m.outlook(27.2f).zone == Z::yellow && x.m.outlook(30.2f).zone == Z::green);
    }

    void rain_marker_target()
    {
        Sim x;
        x.s.laps_in_event = 50;
        x.drive(3.0);   // 5 minutes in
        const auto o = x.m.outlook(18.0f, 15.0f);   // rain at minute 15: 10 minutes = 6 laps = 18 L
        NEAR(o.target_laps, 6.0f, 0.05f);
        NEAR(o.needed, 18.0f, 0.2f);
        CHECK(o.zone == Z::yellow && x.m.outlook(18.0f).zone == Z::red);
        CHECK(x.m.outlook(5.0f, 2.0f).needed == 0.0f);   // marker already passed
    }

    void litres_to_the_rain()
    {
        Sim x;
        x.s.laps_in_event = 30;
        CHECK(x.m.pit_litres_rain(0.0f) == -1);                     // no rain marker
        x.fuel = 20;
        x.drive(3.0);                                               // 5 minutes in, 11 L left
        const auto o = x.m.outlook(-1, 15.0f);                      // 6 laps
        const int rain = x.m.pit_litres_rain(15.0f), finish = x.m.pit_litres();
        CHECK(rain > 0 && rain < finish);
        const float after = x.s.fuel + static_cast<float>(rain);
        CHECK(after >= o.green_above && after < o.green_above + 1.0f && o.green_above >= o.needed);
        CHECK(x.m.pit_litres_rain(4.0f) == -1 && x.m.pit_litres_rain(4.9f) == -1);   // already raining
        CHECK(x.m.pit_litres_rain(7.0f) == 0);                      // enough in the tank
        CHECK(x.m.pit_litres_rain(200.0f) == -1);                   // after the finish
        for (float minute = 5.5f; minute < 60.0f; minute += 0.5f)
            CHECK(x.m.pit_litres_rain(minute) <= finish);
        Sim p;                                                      // practice
        p.s.session = 1;
        p.drive(2.0);
        CHECK(p.m.pit_litres_rain(15.0f) == -1);
    }

    void rain_target_is_rounded_to_the_line()
    {
        Sim x;
        x.s.laps_in_event = 50;
        x.drive(3.0);
        NEAR(x.m.outlook(50.0f, 14.5f).target_laps, 6.0f, 0.05f);   // 570 s = 5.7 laps: pit after the 6th
        x.drive(0.5);
        NEAR(x.m.outlook(50.0f, 14.5f).target_laps, 5.5f, 0.05f);
    }

    void estimate_needs_more_for_green()
    {
        Sim x;
        x.s.laps_in_event = 10;
        x.drive(0.5);   // 9.5 laps, about 28.5 L to go
        CHECK(x.m.quality() == Q::estimated);
        CHECK(x.m.outlook(40.0f).zone == Z::yellow && x.m.outlook(45.0f).zone == Z::green && x.m.outlook(26.0f).zone == Z::red);
        x.drive(0.4);   // 0.9 laps: still 50%
        CHECK(x.m.quality() == Q::estimated && x.m.outlook(27.3f * 1.45f).zone == Z::yellow && x.m.outlook(27.3f * 1.55f).zone == Z::green);
        x.drive(0.2);   // a full lap driven, none of them clean yet: 20%
        CHECK(x.m.quality() == Q::estimated && x.m.outlook(26.7f * 1.15f).zone == Z::yellow && x.m.outlook(26.7f * 1.25f).zone == Z::green);
    }

    void leader_pit_lap_does_not_change_the_length()
    {
        Sim x;
        x.s.duration = 1000;
        x.s.time_left = 1000;
        x.s.leader_last_lap = 100;
        x.drive(3.3);
        const float before = x.m.laps_to_go();
        x.s.leader_last_lap = 160;
        x.feed();
        NEAR(x.m.laps_to_go(), before, 0.01f);
    }

    // Silverstone 2026-12-15: the leader did 126.5 s and then 128.6 s, and the laps to go went from 15 to 13 in one lap.
    void leader_lap_times_that_vary_do_not_jump()
    {
        Sim x;
        x.s.duration = 3000;
        x.s.time_left = 3000;
        x.leader_ahead = 0.33;
        float before = -1;
        for (int lap = 0; lap < 9; ++lap)
        {
            x.s.leader_last_lap = lap % 2 == 0 ? 99.0f : 101.6f;   // 100 s on average, as fast as we are
            x.drive(1.0);
            const float to_go = x.m.laps_to_go();
            if (lap >= 1)
                NEAR(to_go, before - 1.0f, 0.02f);
            before = to_go;
        }
    }

    void timed_race()
    {
        Sim x;
        x.s.duration = 1000;
        x.s.time_left = 1000;
        x.s.add_laps = 1;
        x.s.leader_last_lap = 100;
        x.drive(2.5);   // 750 s left = 7.5 laps: zero on the line; clock just after it, so that lap is finished too
        NEAR(x.m.race_seconds(), 250.0f, 0.5f);
        x.drive(0.25);  // at 2.75, 725 s left: runs out during lap 11 (10.0) or at the line
        const float to_go = x.m.laps_to_go();
        CHECK(std::fabs(to_go - (11 - 2.75f)) < 0.02f || std::fabs(to_go - (12 - 2.75f)) < 0.02f);
        x.drive(7.0);   // at 9.75 and 25 s left: the clock runs out at 10.0
        x.drive(0.5);   // 10.25: run out
        const float end = x.m.laps_to_go() + 10.25f;
        CHECK(std::fabs(end - 11) < 0.02f || std::fabs(end - 12) < 0.02f);
    }

    void lapped_car_finishes_after_the_leader()
    {
        Sim x;
        x.s.laps_in_event = 10;
        x.leader_ahead = 1.4;
        x.s.leader_last_lap = 100;
        x.drive(3.0);   // leader at 4.4 has 5.6 laps to go; we are at 8.6 then and stop at 9
        NEAR(x.m.laps_to_go(), 6.0f, 0.02f);
    }

    // v1.1.16: the safety margin on and off, for each of the three (2%, 20%, 50%): the zones, "Back to pits" and the litres together.
    void safety_margin_on_and_off()
    {
        const struct { float laps; Q quality; float margin; } cases[] = {{4.0f, Q::measured, 0.02f}, {1.2f, Q::estimated, 0.2f}, {0.5f, Q::estimated, 0.5f}};
        for (const auto &c : cases)
            for (float extra : {0.0f, 1.0f, 2.5f})
            {
                Sim x;
                x.s.laps_in_event = 25;
                x.drive(c.laps);
                x.fuel = 20;
                x.feed();
                auto set = x.m.settings();
                CHECK(set.safety_margin);                               // on by default
                set.cooldown_laps = extra;
                x.m.set_settings(set);
                const auto on = x.m.outlook();
                CHECK(on.quality == c.quality && on.has_target);
                NEAR(on.margin, c.margin, 1e-5f);
                NEAR(x.m.pit_target(), on.needed * (1 + c.margin) + extra * on.per_lap, 0.01f);   // v1.1.21: none on the extra laps
                const int litres_on = x.m.pit_litres();
                set.safety_margin = false;
                x.m.set_settings(set);
                const auto off = x.m.outlook();
                CHECK(off.margin == 0.0f && off.needed == on.needed && off.green_above == off.needed && off.red_below == on.red_below);
                NEAR(x.m.pit_target(), off.needed + extra * off.per_lap, 0.01f);
                CHECK(x.m.pit_litres() == std::min(100, static_cast<int>(std::ceil(x.m.pit_target() - 20.0f))) && x.m.pit_litres() < litres_on);
            }
    }

    void litres_for_the_stop()
    {
        Sim x;
        x.s.laps_in_event = 20;
        CHECK(x.m.pit_litres() == 100);      // nothing known yet: full tank
        x.drive(4.0);                        // 48 L left, 16 laps need 48 L, and + 2%, and one lap after the finish
        CHECK(x.m.pit_litres() >= 4 && x.m.pit_litres() <= 5);
        x.fuel = 20;
        x.feed();
        CHECK(x.m.pit_litres() >= 32 && x.m.pit_litres() <= 33);
        x.s.laps_in_event = 200;             // more than fits
        x.feed();
        CHECK(x.m.pit_litres() == 100);
        x.s.laps_in_event = 5;               // already enough
        x.feed();
        CHECK(x.m.pit_litres() == 0);
        x.s.laps_in_event = 0;               // race without a known end
        x.feed();
        CHECK(x.m.pit_litres() == 100);
        x.s.session = 1;                     // practice: left alone
        x.feed();
        CHECK(x.m.pit_litres() == -1);

        Sim e;                               // only an estimate: half as much again, on the finish, not on the cooldown lap (v1.1.21)
        e.s.laps_in_event = 20;
        e.drive(0.5);
        CHECK(e.m.quality() == Q::estimated);
        NEAR(static_cast<float>(e.m.pit_litres()), std::max(0.0f, 19.5f * 3 * 1.5f + 3 - 58.5f), 1.1f);
    }

    // A test stop of 2026-12-27 (Toyota GT-One, Spielberg, v1.1.19): 2.59 laps to go, 11.05 L a lap (an estimate after a full lap,
    // 20%), 13.13 L in the tank. It asked for 35 L, with the 20% also on the lap back to the pits; now 33 (32.3, whole litres).
    void gt_one_spielberg()
    {
        FuelModel m;
        FuelModel::Sample s;
        s.session = 5;
        s.race_state = 1;
        s.track_len = 4000;
        s.capacity = 100;
        s.laps_in_event = 5;
        s.fuel = 60;
        s.flag = 0;
        m.update(s);
        s.race_state = 2;
        double dist = 0;
        while (dist < 2.41 - 1e-6)
        {
            dist += 0.002;
            s.ms += 200;
            s.fuel -= 11.05f * 0.002f;
            s.laps = static_cast<uint32_t>(dist + 1e-7);
            s.lap_dist = static_cast<float>((dist + 1e-7 - s.laps) * 4000);
            s.pit_mode = dist > 1.5 && dist < 1.51 ? 1 : 0;      // no clean lap yet
            m.update(s);
        }
        s.fuel = 13.13f;
        m.update(s);
        const auto o = m.outlook();
        CHECK(o.quality == Q::estimated && o.has_target);
        NEAR(o.target_laps, 2.59f, 0.01f);
        NEAR(o.per_lap, 11.05f, 0.05f);
        NEAR(o.margin, 0.2f, 1e-5f);
        NEAR(m.pit_target(), 2.59f * 11.05f * 1.2f + 11.05f, 0.3f);              // 45.4 L in the tank
        CHECK(m.pit_litres() == 33);
        auto set = m.settings();
        set.cooldown_laps = 0;                                                   // Checkered flag
        m.set_settings(set);
        CHECK(m.pit_litres() == 22);
        set.safety_margin = false;
        m.set_settings(set);
        CHECK(m.pit_litres() == 16);
        set.cooldown_laps = 1;
        m.set_settings(set);
        CHECK(m.pit_litres() == 27);
    }

    // Finish + 1 lap, whatever is still to drive: short or long, measured or estimated.
    void always_a_lap_after_the_finish()
    {
        for (uint32_t race : {3u, 5u, 10u, 20u, 30u})
            for (double driven : {0.5, 1.2, 2.5})
            {
                Sim x;
                x.s.laps_in_event = race;
                x.drive(driven);
                const auto o = x.m.outlook();
                const float after = x.s.fuel + static_cast<float>(x.m.pit_litres());
                CHECK(o.has_target && x.m.pit_litres() >= 0);
                CHECK(after >= o.needed + o.per_lap - 0.01f && after >= o.green_above - 0.01f);
            }
    }

    // 2026-12-12: the stop for wet tyres on lap 3 added no fuel. What the mod would ask for now, when the tyre is picked.
    void recorded_rain_race()
    {
        if (recording_missing(TEST_DATA_DIR "/race_spielberg_15_min_rain.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_spielberg_15_min_rain.csv");
        CHECK(rows.size() > 1000);
        FuelModel m;
        int picked = 0;
        for (const auto &s : rows)
        {
            const uint64_t at = s.ms;
            m.update(s);
            const bool first = picked == 0 && at >= 248000, second = picked == 1 && at >= 843000;
            if (!first && !second)
                continue;
            ++picked;
            const int litres = m.pit_litres();
            if (g_print)
                std::printf("Spielberg pick %d: lap %u, tank %.1f L, %.1f laps to go, add %d L\n", picked, s.laps, s.fuel, m.laps_to_go(), litres);
            // The race really ended after 8 laps (the car was lapped); the use was 9.5 to 12 L per lap.
            const float really_needed = (8.0f - static_cast<float>(s.laps) - s.lap_dist / s.track_len) * 10.5f;
            CHECK(s.fuel + static_cast<float>(litres) >= really_needed && litres > 0 && litres <= 60);
        }
        CHECK(picked == 2);
    }

    // 2026-12-12, v0.8.0: both picks came after one normal lap with 1.3 s of double yellow in it.
    void recorded_fuel_fix_race()
    {
        if (recording_missing(TEST_DATA_DIR "/race_spielberg_fuel_fix.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_spielberg_fuel_fix.csv");
        CHECK(rows.size() > 1000);
        FuelModel m;
        int picked = 0;
        for (const auto &s : rows)
        {
            m.update(s);
            if (picked == 2 || s.ms < (picked == 0 ? 277800u : 312000u))
                continue;
            ++picked;
            CHECK(m.quality() == Q::measured && m.clean_laps() == 1);
            const int litres = m.pit_litres();
            if (g_print)
                std::printf("Spielberg 2 pick %d: lap %u, tank %.1f L, %.1f laps to go at %.2f L, add %d L\n", picked, s.laps, s.fuel, m.laps_to_go(), m.per_lap(), litres);
            // From the second pick to the finish the car used 66 L.
            CHECK(s.fuel + static_cast<float>(litres) > 70.0f && litres < 40);
        }
        CHECK(picked == 2);
    }

    // 2026-12-12, test B: picked on lap 2 with only an estimate. It asked for 76 L with the 50% margin, the car ended with 50 L.
    void recorded_stop_on_lap_2()
    {
        if (recording_missing(TEST_DATA_DIR "/race_spielberg_10_min_rain.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_spielberg_10_min_rain.csv");
        CHECK(rows.size() > 1000);
        FuelModel m;
        int litres = -1;
        float tank = 0, used = 0, before = -1;
        for (const auto &s : rows)
        {
            m.update(s);
            if (litres < 0 && s.ms >= 728700)
            {
                CHECK(m.quality() == Q::estimated && s.laps == 1);
                litres = m.pit_litres();
                tank = s.fuel;
            }
            else if (litres >= 0 && s.race_state == 2 && s.fuel < before)
                used += before - s.fuel;
            before = s.fuel;
        }
        if (g_print)
            std::printf("Spielberg 3 pick: tank %.1f L, add %d L, used to the finish %.1f L\n", tank, litres, used);
        // v1.1.21: the 50% margin is only on the finish, not on the cooldown lap: 66 L (72 L from v0.45 on).
        CHECK(litres >= 62 && litres <= 70 && used > 35.0f && tank + static_cast<float>(litres) > used + 10.0f);
    }

    // Every recorded race, from the first full lap on: need plus 20% covers what the car really used per lap later.
    void margin_after_a_lap_is_enough()
    {
        for (const char *file : {"/race_gateway_9_laps.csv", "/race_hungaroring_25_min.csv", "/race_spielberg_15_min_rain.csv",
                 "/race_spielberg_fuel_fix.csv", "/race_spielberg_10_min_rain.csv", "/race_spielberg_10_min_rain_early.csv"})
        {
            if (recording_missing(std::string(TEST_DATA_DIR) + file))
                continue;
            const auto rows = load_recording(std::string(TEST_DATA_DIR) + file);
            double dist = 0, fuel = 0;                // driven on track, as the model counts it
            std::vector<std::pair<double, double>> at;
            const double track = rows.empty() ? 0 : rows.back().track_len;
            for (size_t i = 1; i < rows.size(); ++i)
            {
                const auto &a = rows[i - 1], &b = rows[i];
                const double d = b.lap_dist - a.lap_dist + (static_cast<double>(b.laps) - a.laps) * track, f = a.fuel - b.fuel;
                if (a.race_state == 2 && b.race_state == 2 && a.pit_mode == 0 && b.pit_mode == 0 && d >= 0 && d < 500 && f >= 0 && f < 1)
                {
                    dist += d;
                    fuel += f;
                    at.emplace_back(dist, fuel);
                }
            }
            double worst = -1;
            for (const auto &p : at)
                if (p.first >= track && dist - p.first > 0.9 * track)
                    worst = std::max(worst, (fuel - p.second) / (dist - p.first) / (p.second / p.first) - 1);
            if (g_print)
                std::printf("%s: use later at most %+.1f%% against the estimate\n", file, worst * 100);
            CHECK(worst > -1 && worst < 0.2);
        }
    }

    // Silverstone, 50 minutes, Ferrari 296 GT3, one stop (2026-12-15): at every line the laps to go are one less than at the last
    // line, or the same (the leader got nearer, or we lost a lap to it). Before v0.28.0 they went from 15 to 13 at lap 10.
    void recorded_silverstone_counts_down_one_by_one()
    {
        if (recording_missing(TEST_DATA_DIR "/race_silverstone_50_min.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_silverstone_50_min.csv");
        FuelModel m;
        float before = -1;
        uint32_t laps = 0;
        for (const auto &s : rows)
        {
            m.update(s);
            if (s.laps == laps || s.race_state != 2)
                continue;
            laps = s.laps;
            const float to_go = m.laps_to_go();
            if (g_print)
                std::printf("Silverstone: lap %2u, %.2f laps to go\n", laps, to_go);
            if (before >= 0)
                CHECK(to_go <= before + 0.02f && to_go >= before - 1.02f);
            before = to_go;
        }
        CHECK(laps == 11);
    }

    void print_row(const FuelModel &m, const FuelModel::Sample &s, const char *what)
    {
        if (!g_print)
            return;
        const auto o = m.outlook();
        std::printf("  %6.1fs %-9s laps %2u  fuel %6.2f L  %-9s %6.2f L/lap  lap %6.1f s  lasts %5.1f laps, to %5.1f min | to go %5.2f laps, needs %6.1f L, %s\n",
            static_cast<double>(s.ms) / 1000, what, s.laps, s.fuel, pitmod::fuel_quality_name(o.quality), o.per_lap, o.lap_time, o.laps, o.race_minutes,
            o.has_target ? o.target_laps : -1.0f, o.needed, pitmod::fuel_zone_name(o.zone));
    }

    // Gateway, 9 laps, one lap down: 8 laps driven. Checks every prediction against what really happened later.
    void recorded_lap_race()
    {
        if (recording_missing(TEST_DATA_DIR "/race_gateway_9_laps.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_gateway_9_laps.csv");
        CHECK(rows.size() > 500);
        float fuel_end = 0;
        uint32_t laps_end = 0;
        for (const auto &s : rows)
            if (s.race_state == 3)
            {
                fuel_end = s.fuel;
                laps_end = s.laps;
                break;
            }
        CHECK(laps_end == 8);
        if (g_print)
            std::printf("Gateway, 9 laps\n");
        FuelModel m;
        uint32_t laps = 0;
        int checked = 0;
        for (const auto &s : rows)
        {
            m.update(s);
            if (s.laps == laps || s.race_state != 2)
                continue;
            laps = s.laps;
            print_row(m, s, "line");
            if (laps < 3)
                continue;
            ++checked;
            const auto o = m.outlook();
            CHECK(o.quality == Q::measured);
            NEAR(o.target_laps, static_cast<float>(laps_end - laps), 0.05f);
            NEAR(o.needed, s.fuel - fuel_end, 0.15f);   // litres really used from here to the flag
        }
        CHECK(checked == 5);
        NEAR(m.per_lap(), 4.07f, 0.02f);
    }

    // Hungaroring, 25 minutes + 1 lap, AI driver who pits every lap: there is no clean lap, only the estimate.
    void recorded_timed_race()
    {
        if (recording_missing(TEST_DATA_DIR "/race_hungaroring_25_min.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_hungaroring_25_min.csv");
        CHECK(rows.size() > 1000);
        if (g_print)
            std::printf("Hungaroring, 25 min + 1 lap\n");
        FuelModel m;
        uint32_t laps = 0, pit = 0;
        for (const auto &s : rows)
        {
            m.update(s);
            if (s.race_state == 2 && s.laps != laps)
            {
                laps = s.laps;
                print_row(m, s, "line");
                CHECK(m.quality() == Q::estimated);
                if (laps < 11)   // later the car had a mechanical problem and drove slowly
                {
                    CHECK(m.per_lap() > 14.0f && m.per_lap() < 16.5f);
                    CHECK(m.outlook().has_target);
                }
            }
            if (s.pit_mode != pit)
            {
                pit = s.pit_mode;
                if (pit == 3)
                    print_row(m, s, "refuelled");
            }
        }
        CHECK(m.clean_laps() == 0);
    }
}

namespace
{
    // v0.34: before the first lap, under the safety car: the fuel burned since the start over the distance, yellow included.
    void estimate_from_the_start_under_yellow()
    {
        Sim y;
        y.s.flag = 7;
        y.s.yellow_state = 1;
        y.per_lap = 2;                              // slow behind the safety car
        y.drive(0.28);
        CHECK(y.m.quality() == Q::none && !y.m.safety_car_estimate());   // under 30% of a lap
        y.drive(0.05);
        // v0.36: all of it behind the safety car: not trusted, so no estimate (a full tank asked for), and it says why.
        CHECK(y.m.quality() == Q::none && !y.m.from_start() && y.m.safety_car_estimate());
        CHECK(y.m.pit_litres() == 100 && !y.m.outlook().has_target);

        Sim mix;                                    // v0.36: mostly green, then the safety car: trusted, yellow included
        mix.per_lap = 3;
        mix.drive(0.2);
        CHECK(mix.m.quality() == Q::none);
        mix.s.flag = 7;
        mix.s.yellow_state = 1;
        mix.per_lap = 1.5;
        mix.drive(0.15);                            // 0.2 of 0.35 laps green (57%)
        CHECK(mix.m.quality() == Q::estimated && mix.m.from_start() && !mix.m.safety_car_estimate());
        NEAR(mix.m.per_lap(), (0.2f * 3 + 0.15f * 1.5f) / 0.35f, 0.05f);
        const auto o = mix.m.outlook();
        CHECK(o.has_target == false || o.green_above >= o.needed * 1.49f);   // the estimate margin (50%) applies
        mix.drive(0.05);                            // 0.2 of 0.4 laps: still half green
        CHECK(mix.m.from_start());
        mix.drive(0.05);                            // 0.2 of 0.45: mostly yellow now
        CHECK(mix.m.quality() == Q::none && mix.m.safety_car_estimate());

        Sim little;                                 // 30% of a lap but under 0.3 L burned: not yet
        little.s.flag = 7;
        little.s.yellow_state = 1;
        little.per_lap = 0.5;
        little.drive(0.5);
        CHECK(little.m.quality() == Q::none);

        Sim g;                                      // green running wins as soon as there is 0.25 laps of it
        g.s.flag = 7;
        g.s.yellow_state = 1;
        g.per_lap = 2;
        g.drive(0.4);
        CHECK(g.m.safety_car_estimate() && g.m.quality() == Q::none);
        g.s.flag = 0;
        g.s.yellow_state = 0;
        g.per_lap = 3;
        g.drive(0.3);
        CHECK(g.m.quality() == Q::estimated && !g.m.from_start() && !g.m.safety_car_estimate());
        NEAR(g.m.per_lap(), 3.0f, 0.05f);
        g.drive(2.0);
        CHECK(g.m.quality() == Q::measured && !g.m.from_start());

        Sim pit;                                    // the pit lane and the refuelling do not count
        pit.s.flag = 7;
        pit.s.yellow_state = 1;
        pit.per_lap = 2;
        pit.drive(0.2);
        pit.s.pit_mode = 1;
        pit.drive(0.2);
        CHECK(pit.m.quality() == Q::none);
    }

    // The two recorded stops on lap 0: Formula C at Donington (green, the old estimate) and the Porsche at Brands Hatch (safety car:
    // v0.34 made 1.55 L/lap of it, about half the real use; v0.36 does not trust it).
    void recorded_lap0_stops()
    {
        struct
        {
            const char *file;
            bool trusted;
            float lo, hi;
        } const cases[] = {{"/race_formula_c_10_min_lap0_stop.csv", true, 1.0f, 2.5f}, {"/race_brands_hatch_10_min_lap0_stop_safety_car.csv", false, 0, 0}};
        for (const auto &c : cases)
        {
            if (recording_missing(std::string(TEST_DATA_DIR) + c.file))
                continue;
            const auto rows = load_recording(std::string(TEST_DATA_DIR) + c.file);
            CHECK(rows.size() > 200);
            FuelModel m;
            bool seen = false;
            for (const auto &s : rows)
            {
                m.update(s);
                if (s.pit_mode == 1 && !seen)
                {
                    seen = true;
                    if (c.trusted)
                        CHECK(m.quality() == Q::estimated && !m.from_start() && !m.safety_car_estimate() && m.per_lap() > c.lo && m.per_lap() < c.hi);
                    else
                        CHECK(m.quality() == Q::none && !m.from_start() && m.safety_car_estimate() && m.pit_litres() == static_cast<int>(s.capacity));
                    if (g_print)
                        std::printf("  %s: pit entry at %.0f m on lap %u, %.2f L/lap (%s), %.0f s/lap\n", c.file, s.lap_dist, s.laps, m.per_lap(),
                            m.safety_car_estimate() ? "safety car laps, not trusted" : "green running", m.lap_time());
                }
            }
            CHECK(seen);
        }
    }
}

int main(int argc, char **argv)
{
    g_print = argc > 1 && std::string(argv[1]) == "--print";
    no_numbers_before_driving();
    first_lap_is_not_clean();
    average_follows_the_last_laps();
    pit_lane_yellow_and_refuelling_do_not_count();
    short_local_yellow_counts();
    blue_flag_lap_counts();
    pause_does_not_spoil_the_lap();
    line_crossing_in_two_reads();
    jumps_and_restarts();
    fuel_after_retiring_is_ignored();
    lap_race();
    zones();
    rain_marker_target();
    litres_to_the_rain();
    rain_target_is_rounded_to_the_line();
    estimate_needs_more_for_green();
    always_a_lap_after_the_finish();
    recorded_stop_on_lap_2();
    margin_after_a_lap_is_enough();
    leader_pit_lap_does_not_change_the_length();
    leader_lap_times_that_vary_do_not_jump();
    recorded_silverstone_counts_down_one_by_one();
    timed_race();
    lapped_car_finishes_after_the_leader();
    recorded_lap_race();
    recorded_timed_race();
    safety_margin_on_and_off();
    gt_one_spielberg();
    litres_for_the_stop();
    recorded_rain_race();
    recorded_fuel_fix_race();
    estimate_from_the_start_under_yellow();
    recorded_lap0_stops();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
