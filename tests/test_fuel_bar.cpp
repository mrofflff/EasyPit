// Offline unit tests for src/fuel_bar (Step 8), mostly on the recorded pit stops. --print shows every stop.

#include "fuel_bar.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "recording_csv.h"

using pitmod::FuelBar;
using pitmod::FuelModel;
using Type = FuelBar::Event::Type;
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

    // A 20-lap race on a 5 km track, 3 L and 100 s per lap, three laps driven, then into the box.
    struct Race
    {
        FuelModel m;
        FuelBar b;
        FuelModel::Sample s;
        double dist = 0;
        explicit Race(double laps = 3.0, uint32_t session = 5)
        {
            s.session = session;
            s.race_state = 1;
            s.track_len = 5000;
            s.capacity = 70;
            s.laps_in_event = session == 5 ? 20 : 0;
            s.fuel = 20;
            feed();
            s.race_state = 2;
            for (int i = 0; i < static_cast<int>(laps * 500); ++i)
            {
                dist += 0.002;
                s.fuel -= 0.006f;
                feed();
            }
        }
        FuelBar::Event feed(float rain = 0)
        {
            s.ms += 200;
            s.laps = static_cast<uint32_t>(dist + 1e-7);
            s.lap_dist = static_cast<float>((dist + 1e-7 - s.laps) * 5000);
            m.update(s);
            return b.update(m, s, rain);
        }
        // v0.45: the finish is frozen during a stop, so a new clock or race length needs a new stop.
        void leave()
        {
            s.pit_mode = 0;
            feed();
        }
        const FuelBar::View &box(float fuel, float rain = 0)
        {
            s.pit_mode = 2;
            s.fuel = fuel;
            feed(rain);
            return b.view();
        }
    };

    void shown_only_in_the_box()
    {
        Race r;
        CHECK(!r.b.view().visible);
        r.s.pit_mode = 1;
        r.feed();
        CHECK(!r.b.view().visible);
        r.s.pit_mode = 2;
        CHECK(r.feed().type == Type::stopped && r.b.view().visible);
        CHECK(r.feed().type == Type::none);
        r.s.playing = false;
        r.feed();
        CHECK(!r.b.view().visible);   // paused
        r.s.playing = true;
        r.s.fuel = 60;
        r.feed();
        CHECK(r.b.view().visible && r.b.view().arrived < 12 && r.b.view().fuel == 60);
        r.s.pit_mode = 3;
        CHECK(r.feed().type == Type::left && r.b.view().visible);
        for (int i = 0; i < 14; ++i)
            r.feed();
        CHECK(!r.b.view().visible);
        r.s.pit_mode = 2;
        r.s.race_state = 3;
        r.feed();
        CHECK(!r.b.view().visible);   // race over
    }

    void texts_and_zones()
    {
        Race r;   // 17 laps, 51 L to go, minute 5
        const auto &red = r.box(30);
        CHECK(red.now.zone == Z::red && std::string_view(red.below) == "7.0 laps short of the finish" && red.note[0] == '\0');
        CHECK(std::string_view(red.above) == "10.0 laps");
        CHECK(std::fabs(red.finish_at - 51) < 0.2f && red.rain_at < 0);
        CHECK(std::string_view(r.box(49.5f).note) == "Reaches the finish if you save fuel");
        CHECK(std::string_view(r.box(51.6f).note) == "Just reaches the finish");
        CHECK(std::string_view(r.box(53).note) == "Enough for the finish" && r.b.view().now.zone == Z::green);
        CHECK(std::string_view(r.box(54.2f).note) == "Enough for the finish and a cooldown lap" && r.b.view().fuel < r.b.view().finish_box_to);
        CHECK(std::string_view(r.box(49.5f).below) == "0.5 laps short of the finish");
        CHECK(std::string_view(r.box(52).below) == "Finish + 0.3 laps" && std::string_view(r.box(54.2f).below) == "Finish + 1.0 laps");
        r.s.capacity = 40;   // 54 L to the finish and the cooldown lap: short fuel, one more stop
        CHECK(std::string_view(r.box(40).note) == "Short fuel: 1 more stop, full tank to the finish");
        r.s.capacity = 50;   // 51 L to the end of the last lap: past this tank, so no cooldown box (the short-fuel box instead)
        CHECK(r.box(40).finish_box_to < 0 && r.b.view().short_from > 0);
    }

    // v1.1.21: the flag at the 51 L to the end of the last lap, the 2% margin after it (where the green starts), then the white box, a
    // cooldown lap long. A tyre pick asks for what ends at the end of the box (whole litres: up to a litre more).
    void box_behind_the_finish()
    {
        Race r;   // a lap race: the flag is at the end of the last lap, 51 L away, and the cooldown lap is 3 L more
        const auto &v = r.box(30);
        CHECK(std::fabs(v.finish_box_from - 51 * 1.02f) < 0.3f && std::fabs(v.finish_box_to - (51 * 1.02f + 3)) < 0.3f);
        CHECK(v.flag_at == v.finish_at && v.finish_box_from == v.now.green_above && v.finish_box_from > v.flag_at && v.finish_box_to > v.finish_box_from);
        const float filled = v.fuel + static_cast<float>(r.m.pit_litres());
        CHECK(filled > v.finish_box_from && filled >= v.finish_box_to - 0.01f && filled <= v.finish_box_to + 1.01f);
        r.box(filled);
        CHECK(v.now.zone == Z::green && std::string_view(v.note) == "Enough for the finish and a cooldown lap");

        auto set = r.m.settings();                  // the driver's own choice
        set.cooldown_laps = 2.5f;
        r.m.set_settings(set);
        CHECK(std::fabs(r.box(30).finish_box_to - (51 * 1.02f + 7.5f)) < 0.3f && std::abs(r.m.pit_litres() - 29) <= 1);
        CHECK(std::string_view(r.box(59).note) == "Enough for the finish and 2.5 laps more");
        set.cooldown_laps = 0;                      // no cooldown lap: no box (only the margin is left: 2%)
        r.m.set_settings(set);
        CHECK(std::fabs(r.box(30).finish_box_to - 51 * 1.02f) < 0.3f && v.finish_box_to == v.finish_box_from && v.finish_box_from > v.flag_at && std::string_view(r.box(53).note) == "Enough for the finish");

        set.safety_margin = false;                  // v1.1.16, no margin, switched in the box: the flag exactly at the need, and the litres the same
        r.m.set_settings(set);
        CHECK(std::fabs(r.box(30).flag_at - 51) < 0.3f && v.flag_at == v.finish_at && std::abs(r.m.pit_litres() - 21) <= 1);
        CHECK(v.finish_box_from == v.flag_at && v.finish_box_to == v.flag_at);   // no margin section either
        set.cooldown_laps = 1;
        r.m.set_settings(set);
        CHECK(std::fabs(r.box(30).finish_box_to - 54) < 0.3f && std::abs(r.m.pit_litres() - 24) <= 1);
        {
            Race g(1.2);                            // an estimate without a margin is no promise
            g.m.set_settings(set);
            const auto &w = g.box(75);
            CHECK(w.now.zone == Z::green && w.flag_at == w.finish_at && std::string_view(w.note) == "Probably enough for the finish");
        }

        CHECK(v.finish_box_from == v.flag_at && v.finish_box_to > v.flag_at);    // no margin: the white box right after the flag
        Race e(1.2);                                // an estimate after a full lap: the margin 20% of the need, the cooldown lap after it
        const auto &ev = e.box(30);                 // without it (v1.1.21); the request ends at Back to pits
        CHECK(std::fabs(ev.flag_at - 18.8f * 3) < 0.5f && std::fabs(ev.finish_box_from - 18.8f * 3 * 1.2f) < 0.5f && std::fabs(ev.finish_box_to - (18.8f * 3 * 1.2f + 3)) < 0.5f);
        CHECK(std::fabs(e.m.pit_target() - ev.finish_box_to) < 0.01f);
        Race p(3.0, 1);
        CHECK(p.box(30).finish_box_to < 0);         // practice: no finish
    }

    // v1.1.21, GT-One at Spielberg: the litres were asked for on the lap before, so when the car stopped the need was a few litres less and
    // the fuel went on past the box. The box ends where the crew stops, whatever it was told.
    void box_ends_where_the_crew_stops()
    {
        Race r;                                     // flag 51 L, margin to 52, box to 55
        const auto &v = r.box(30);
        const float from = v.finish_box_from, to = v.finish_box_to;
        r.b.set_crew_litres(29);                    // from 30 L: the crew stops at 59
        r.box(31);
        const float arrived = v.arrived;
        CHECK(v.finish_box_from == from && std::fabs(v.finish_box_to - (arrived + 29)) < 0.001f);
        r.b.set_crew_litres(-1);                    // not known any more (driving off): stays
        r.box(32);
        CHECK(std::fabs(v.finish_box_to - (arrived + 29)) < 0.001f);
        r.b.set_crew_litres(200);                   // never past the tank
        CHECK(r.box(33).finish_box_to == 70);
        r.b.set_crew_litres(51.5f - arrived);       // less than the margin: the margin ends there, no white box
        r.box(33);
        CHECK(std::fabs(v.finish_box_from - 51.5f) < 0.01f && v.finish_box_to == v.finish_box_from && v.flag_at < v.finish_box_from);
        r.b.set_crew_litres(5);                     // not even to the flag: nothing after it
        CHECK(r.box(33).finish_box_to == v.flag_at && v.finish_box_from == v.flag_at);
        auto set = r.m.settings();
        set.cooldown_laps = 0;                      // Checkered flag: all of it is margin
        r.m.set_settings(set);
        r.b.set_crew_litres(54 - arrived);
        r.box(33);
        CHECK(std::fabs(v.finish_box_to - 54) < 0.01f && v.finish_box_from == v.finish_box_to);
        set.cooldown_laps = 1;
        r.m.set_settings(set);
        r.leave();                                  // the next stop starts without it
        r.box(30);
        CHECK(std::fabs(v.finish_box_to - to) < 0.3f);
    }

    // A timed race. The flag is at the fuel to the finish (v1.1.21, before with the margin); its minute is the ruler's minute there; the
    // margin follows it, then the box, a cooldown lap long.
    void box_starts_at_the_flag()
    {
        Race r;
        r.s.laps_in_event = 0;
        r.s.duration = 1200;
        r.s.time_left = 550;                        // 5.5 laps of clock: the leader finishes lap 9 (here 3 + 5.5 -> line 8, + 1): 6 laps, 18 L
        const auto &v = r.box(30);
        CHECK(std::fabs(v.finish_at - 18) < 0.1f && v.flag_at == v.finish_at && std::fabs(v.finish_box_from - 18 * 1.02f) < 0.1f);
        CHECK(std::fabs(v.finish_minutes * v.per_minute - v.flag_at) < 0.01f && v.finish_minutes > 550.0f / 60.0f);
        CHECK(v.finish_box_from == v.now.green_above && std::fabs(v.finish_box_to - (v.finish_box_from + 3.0f)) < 0.05f);
        r.leave();
        r.s.time_left = 450;                        // a lap less to drive: the flag, the green and the box move together
        r.box(30);
        CHECK(std::fabs(v.flag_at - 15) < 0.1f && v.finish_box_from == v.now.green_above && std::fabs(v.finish_box_from - 15 * 1.02f) < 0.1f);
    }

    // v0.41, the clean-install test of 2026-12-19 (Ligier, Spielberg, 10 min + 1 lap): left the box with 34.36 L, 11.13 L/lap measured,
    // 2.9 laps to the finish needing 32.8 L, and the car reached the flag. The flag sat in the red (v0.40); now it is
    // at the need, the green starts at the end of the margin, and that fuel is past both.
    void clean_test_flag_at_the_green()
    {
        Race r(0.0);
        const float per_lap = 11.13f, step = per_lap / 500.0f;
        r.s.capacity = 75;
        r.s.fuel = 60;
        r.s.laps_in_event = 0;
        r.s.duration = 600;
        r.s.add_laps = 1;
        for (int i = 0; i < 1500; ++i)              // three clean laps at 11.13 L a lap
        {
            r.dist += 0.002;
            r.s.fuel -= step;
            r.feed();
        }
        r.s.time_left = 155;                        // minute 7.4: the leader finishes 1.55 laps of clock, then the extra lap
        const auto &v = r.box(17.1f);
        CHECK(v.now.quality == FuelModel::Quality::measured && std::fabs(v.now.per_lap - per_lap) < 0.05f);
        CHECK(v.flag_at == v.finish_at && v.finish_box_from == v.now.green_above);
        CHECK(std::fabs(v.finish_box_from - v.finish_at * 1.02f) < 0.01f && std::fabs(v.finish_box_to - v.finish_box_from - per_lap) < 0.05f);
        CHECK(v.now.zone == Z::red && 17.1f < v.flag_at);
        const float flag_fuel = v.now.needed;
        r.box(34.36f);                              // what it left with: just past the flag
        CHECK(v.now.zone == Z::green && v.fuel > v.flag_at && std::fabs(v.flag_at - flag_fuel) < 0.01f);
        r.box(v.flag_at + 0.1f);                    // in the margin: yellow, it just reaches the finish
        CHECK(v.now.zone == Z::yellow);
        if (g_print)
            std::printf("  clean test: need %.2f L, flag %.2f L (%.1f min), box to %.2f L, left with 34.36 L\n", v.finish_at, v.flag_at, v.finish_minutes, v.finish_box_to);
    }

    // v0.45, the adaptive ruler. (a) The clean-install test's numbers (Ligier, 10 min + 1 lap, 11.13 L/lap, 100 s a lap here): with
    // 155 s on the clock the leader (this car) is 1.55 laps from 0:00, finishes that lap 45 s after it and drives the extra lap: the
    // flag is 155 + 45 + 100 s of driving away. The green starts at the end of the margin, "last 2 laps" from 0:00 to it, and what the stop
    // asks for fills the tank to "Back to pits" (a lap more, on the same scale).
    void adaptive_ruler_timed_race()
    {
        for (int add : {1, 0})
        {
            Race r(0.0);
            const float per_lap = 11.13f, step = per_lap / 500.0f;
            r.s.capacity = 75;
            r.s.fuel = 60;
            r.s.laps_in_event = 0;
            r.s.duration = 600;
            r.s.add_laps = add;
            for (int i = 0; i < 1500; ++i)
            {
                r.dist += 0.002;
                r.s.fuel -= step;
                r.feed();
            }
            r.s.time_left = 155;
            const float arrived = 17.1f;
            const auto &v = r.box(arrived);
            const float t_end = 155.0f + 45.0f + 100.0f * static_cast<float>(add);   // seconds of driving to the real finish
            CHECK(v.now.quality == FuelModel::Quality::measured && std::fabs(v.now.lap_time - 100.0f) < 0.5f);
            CHECK(std::fabs(v.finish_minutes * 60.0f - t_end) < 1.0f);
            CHECK(std::fabs(v.clock_minutes * 60.0f - 155.0f) < 0.01f);
            CHECK(std::fabs((v.finish_minutes - v.clock_minutes) * 60.0f - (45.0f + 100.0f * static_cast<float>(add))) < 1.0f);   // the rest of that lap (+ the extra lap)
            CHECK(std::string_view(v.last_lap) == (add == 1 ? "last 2 laps" : "last lap"));
            CHECK(v.flag_at == v.finish_at && v.finish_box_from == v.now.green_above && std::fabs(v.finish_minutes * v.per_minute - v.flag_at) < 0.001f);
            CHECK(std::fabs(v.per_minute - per_lap / 100.0f * 60.0f) < 0.05f);
            CHECK(std::fabs(v.finish_box_to - (v.finish_at * 1.02f + per_lap)) < 0.05f);   // Back to pits: the finish + 2%, and a lap
            CHECK(std::fabs((v.finish_box_to - v.finish_box_from) / v.per_minute * 60.0f - 100.0f) < 1.0f);   // a lap of driving on the ruler
            const float filled = arrived + static_cast<float>(r.m.pit_litres());
            CHECK(filled >= v.finish_box_to && filled <= v.finish_box_to + 1.0f);   // the request reaches Back to pits
            r.box(filled);
            CHECK(v.now.zone == Z::green && std::string_view(v.note) == "Splash and dash: enough for the finish");   // under 3 laps added
            r.box(v.finish_box_from + 0.01f);        // leave just past the margin: green
            CHECK(v.now.zone == Z::green);
            r.box(v.finish_box_from - 0.05f);
            CHECK(v.now.zone != Z::green);
            if (g_print)
                std::printf("  adaptive (+%d lap): 0:00 at %.2f min, flag %.2f min = %.2f L (green %.2f L), back to pits %.2f L, arrived %.1f L + asked %.0f L\n", add,
                    v.clock_minutes, v.finish_minutes, v.flag_at, v.now.green_above, v.finish_box_to, arrived, filled - arrived);
        }
    }

    // (b) A lap race: no clock; the flag is the driving time to the end of the last lap, then the margin, Back to pits a lap on.
    void adaptive_ruler_lap_race()
    {
        Race r;                                     // 17 laps to go at 100 s and 3 L
        const auto &v = r.box(30);
        CHECK(v.clock_minutes < 0 && v.last_lap[0] == '\0');
        CHECK(std::fabs(v.finish_minutes - 17.0f * 100.0f / 60.0f) < 0.05f && v.flag_at == v.finish_at);
        CHECK(std::fabs(v.finish_box_to - (51.0f * 1.02f + 3)) < 0.1f && std::fabs(r.m.pit_target() - v.finish_box_to) < 0.01f);
        Race mid(3.4);                              // 0.4 into the lap: 16.6 laps
        const auto &w = mid.box(30);
        CHECK(std::fabs(w.finish_minutes - 16.6f * 100.0f / 60.0f) < 0.05f && w.flag_at == w.finish_at);
    }

    // (c) Mid-lap: the flag is the clock's time left and the rest of the lap the leader is in when it shows 0:00, from where the car is.
    void adaptive_ruler_mid_lap()
    {
        for (double f : {0.25, 0.5, 0.75})
        {
            Race r(3.0 + f);
            r.s.laps_in_event = 0;
            r.s.duration = 1200;
            r.s.time_left = 155;                    // 1.55 laps of clock
            const auto &v = r.box(10);
            const double at_zero = f + 1.55;        // where the car is in its lap when the clock shows 0:00
            const float rest = static_cast<float>((1.0 - (at_zero - std::floor(at_zero))) * 100.0);
            CHECK(std::fabs(v.finish_minutes * 60.0f - (155.0f + rest)) < 1.0f);
            CHECK(std::fabs(v.clock_minutes * 60.0f - 155.0f) < 0.01f && std::string_view(v.last_lap) == "last lap");
            CHECK(v.flag_at == v.finish_at && std::fabs(v.finish_minutes * v.per_minute - v.flag_at) < 0.001f);
        }
    }

    // (d) Estimate against measured: the driving time to the flag and the flag itself are the same (v1.1.21), only the margin after it is
    // bigger; Back to pits is still what the stop asks for.
    void adaptive_ruler_estimate()
    {
        Race est(1.2);                              // an estimate after a full lap
        Race e(3.2);                                // measured, at the same place in the lap
        const auto &ve = est.box(30);
        const auto &vm = e.box(30);
        CHECK(ve.now.quality == FuelModel::Quality::estimated && vm.now.quality == FuelModel::Quality::measured);
        CHECK(std::fabs(ve.now.margin - 0.2f) < 0.001f && std::fabs(vm.now.margin - 0.02f) < 0.001f);
        CHECK(std::fabs(ve.finish_minutes - ve.now.target_laps * ve.now.lap_time / 60.0f) < 0.05f);
        CHECK(std::fabs(vm.finish_minutes - vm.now.target_laps * vm.now.lap_time / 60.0f) < 0.05f);
        CHECK(ve.flag_at == ve.finish_at && vm.flag_at == vm.finish_at && ve.finish_box_from == ve.now.green_above && vm.finish_box_from == vm.now.green_above);
        CHECK(std::fabs(ve.per_minute / (ve.now.per_lap / ve.now.lap_time * 60.0f) - 1.0f) < 0.001f);
        CHECK(std::fabs(vm.per_minute / (vm.now.per_lap / vm.now.lap_time * 60.0f) - 1.0f) < 0.001f);
        CHECK(std::fabs(est.m.pit_target() - ve.finish_box_to) < 0.01f && std::fabs(e.m.pit_target() - vm.finish_box_to) < 0.01f);
        CHECK(ve.finish_box_from - ve.flag_at > 5 * (vm.finish_box_from - vm.flag_at));   // more fuel on top with only an estimate
    }

    // A race and no fuel use known yet (a stop on lap 0): blue, "NO FUEL ESTIMATE", the race clock as text. Practice as before.
    void no_estimate_in_a_race()
    {
        Race timed(0.1);
        timed.s.laps_in_event = 0;
        timed.s.duration = 600;
        timed.s.time_left = 470;                    // 7.8 minutes: rounded up
        const auto &v = timed.box(50);
        CHECK(v.no_estimate && v.now.quality == FuelModel::Quality::none && v.now.zone == Z::unknown && v.per_minute == 0);
        CHECK(std::string_view(v.note) == "NO FUEL ESTIMATE" && std::string_view(v.below) == "Race: 8 min left" && v.finish_box_to < 0);
        timed.s.time_left = 40;
        CHECK(std::string_view(timed.box(50).below) == "Race: under 1 min left");
        Race laps(0.1);
        CHECK(laps.box(50).no_estimate && std::string_view(laps.b.view().below) == "Race: 20 laps left");
        CHECK(laps.m.pit_litres() == 70);           // the game is asked for a full tank: the driver stops it with the pit button
        Race practice(0.1, 1);
        const auto &p = practice.box(50);
        CHECK(!p.no_estimate && std::string_view(p.note) == "Fuel use not known yet: drive a lap first" && std::string_view(p.below) == "50 L");
        Race known(0.6);
        CHECK(!known.box(50).no_estimate);
        CHECK(!timed.b.view().safety_car && std::string_view(timed.b.view().above) == "Fuel");   // green, just too little of it
    }

    // Brands Hatch 2026-12-18 03:29: started on 10 L, safety car from the first corner, into the pits on lap 0. v0.33 had no estimate;
    // v0.34 made 1.55 L/lap from the safety car laps (about 3 L real); v0.36 does not trust that: no estimate, a full tank asked for,
    // and the bar says it is the safety car.
    void recorded_lap0_stop_under_safety_car()
    {
        if (recording_missing(TEST_DATA_DIR "/race_brands_hatch_10_min_lap0_stop_safety_car.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_brands_hatch_10_min_lap0_stop_safety_car.csv");
        CHECK(rows.size() > 300);
        FuelModel m;
        FuelBar b;
        bool stopped = false;
        for (const auto &s : rows)
        {
            m.update(s);
            if (b.update(m, s, 0).type == Type::stopped)
            {
                stopped = true;
                const auto &v = b.view();
                CHECK(v.no_estimate && v.safety_car && v.now.quality == FuelModel::Quality::none && !v.now.has_target && v.now.zone == Z::unknown);
                CHECK(!m.from_start() && m.safety_car_estimate() && v.per_minute == 0 && v.finish_box_to < 0);
                CHECK(std::string_view(v.note) == "NO FUEL ESTIMATE" && std::string_view(v.above) == "Safety car laps only: not trusted");
                CHECK(std::string_view(v.below).substr(0, 6) == "Race: ");
                CHECK(m.pit_litres() == static_cast<int>(s.capacity));   // a full tank: the driver stops it with the pit button
                if (g_print)
                    std::printf("  Brands Hatch lap 0: asks %d L | %s | %s | %s\n", m.pit_litres(), v.above, v.below, v.note);
            }
        }
        CHECK(stopped);
    }

    void rain_now()
    {
        Race r;
        r.box(30);
        CHECK(!r.b.view().raining);
        r.b.update(r.m, r.s, 0, false, true);
        CHECK(r.b.view().raining && r.b.view().rain_at < 0);
    }

    // Test E, 2026-12-12: rain from minute 3.4, stop at 3.8. Asked 60 L on an estimate.
    void recorded_test_e()
    {
        if (recording_missing(TEST_DATA_DIR "/race_spielberg_10_min_rain_early.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_spielberg_10_min_rain_early.csv");
        CHECK(rows.size() > 1000);
        FuelModel m;
        FuelBar b;
        bool left = false;
        float at_flag = -1;
        for (const auto &s : rows)
        {
            m.update(s);
            if (b.update(m, s, 0, false, true).type == Type::left)
            {
                const auto &v = b.view();
                left = true;
                // An estimate, so the green starts well over the need; the fuel is past it, in the white box.
                CHECK(v.raining && v.finish_at > 55 && v.finish_at < 60 && v.flag_at == v.finish_at && v.finish_box_from == v.now.green_above);
                CHECK(v.fuel > v.finish_box_from && v.fuel < v.finish_box_to && v.finish_box_to > 74 && v.finish_box_to < 83);
                CHECK(std::string_view(v.note) == "Enough for the finish and a cooldown lap");
                if (g_print)
                    std::printf("  test E: %.1f L, need %.1f, flag %.1f, box to %.1f L\n", v.fuel, v.finish_at, v.flag_at, v.finish_box_to);
            }
            if (s.race_state == 3 && at_flag < 0)
                at_flag = s.fuel;
        }
        CHECK(left && std::fabs(at_flag - 28.2f) < 0.2f);
    }

    // Picked with a measured lap, filled at the stop one lap later: the fill has to end in the box.
    void pick_before_the_stop_ends_in_the_box()
    {
        for (double more : {0.0, 0.3, 0.7, 1.0})
        {
            Race r;
            const int litres = r.m.pit_litres();
            for (int i = 0; i < static_cast<int>(more * 500); ++i)
            {
                r.dist += 0.002;
                r.s.fuel -= 0.006f;
                r.feed();
            }
            const auto &v = r.box(r.s.fuel + static_cast<float>(litres));
            CHECK(v.fuel >= v.finish_at + 2.8f && v.fuel <= v.finish_box_to + 1.1f);   // whole litres: up to one more
        }
    }

    void rain_marker()
    {
        Race r;
        const auto &v = r.box(30, 15);   // rain at minute 15: 10 minutes = 6 laps = 18 L
        CHECK(v.target_is_rain && std::fabs(v.rain_at - 18) < 0.3f && v.finish_at > 50);
        CHECK(v.now.zone == Z::green && std::string_view(v.note) == "Enough for the rain");
        CHECK(std::string_view(r.box(12, 15).below) == "2.1 laps short of the rain" || std::string_view(r.b.view().below) == "2.0 laps short of the rain");
        r.b.update(r.m, r.s, 15, false);   // only a marker: the finish stays the target
        CHECK(!v.target_is_rain && std::fabs(v.rain_at - 18) < 0.3f && v.rain_minute == 15 && v.finish_at > 50 && v.now.zone == Z::red);
        CHECK(!r.box(30, 3).target_is_rain && v.rain_at < 0 && v.rain_minute < 0);     // already past
        CHECK(!r.box(30, 200).target_is_rain);   // after the finish
    }

    void estimate_is_marked()
    {
        Race r(0.6);
        const auto &v = r.box(65);
        CHECK(v.now.quality == FuelModel::Quality::estimated && std::string_view(v.below).substr(0, 15) == "Finish + about ");
        CHECK(v.now.zone == Z::yellow && std::string_view(v.note) == "Probably enough for the finish");
        CHECK(std::string_view(r.box(57).below).substr(0, 6) == "about " && std::string_view(v.note) == "Probably not enough for the finish");
        Race fresh(0.1);
        CHECK(std::string_view(fresh.box(50).note) == "NO FUEL ESTIMATE");
    }

    void practice_has_no_target()
    {
        Race r(3.0, 1);
        const auto &v = r.box(30);
        CHECK(!v.now.has_target && v.finish_at < 0 && v.note[0] == '\0');
        CHECK(std::string_view(v.above) == "10.0 laps" && std::string_view(v.below) == "Fuel for 16 min");
        CHECK(v.finish_minutes < 0 && v.short_from < 0 && !v.long_race);
    }

    // The finish takes more than one tank: the least for this stop is what is left after k full tanks, plus the margin.
    void short_fuel_box()
    {
        Race r;   // 17 laps to go, 3 L a lap: 51 L to the finish, 54 L with the cooldown lap
        r.s.capacity = 40;
        const auto &v = r.box(10);
        CHECK(v.more_stops == 1 && std::fabs(v.short_from - (11.0f * 1.02f + 3)) < 0.1f && std::fabs(v.short_to - v.short_from - 3.0f) < 0.05f);
        CHECK(v.now.zone == Z::red && std::string_view(v.below) == "1.5 laps short of the minimum");
        CHECK(std::fabs(v.now.green_above - v.short_from) < 0.01f && v.now.red_below < v.short_from);
        r.box(13.5f);
        CHECK(r.b.view().now.zone == Z::yellow);
        r.box(20);
        CHECK(r.b.view().now.zone == Z::green && std::string_view(r.b.view().below) == "Next stop + 1.9 laps");

        Race two;   // 54 L in 25 L tanks: two more stops, 4 L now (+2% on the one to the finish)
        two.s.capacity = 25;
        const auto &w = two.box(10);
        CHECK(w.more_stops == 2 && std::fabs(w.short_from - (1.0f * 1.02f + 3)) < 0.1f && w.now.zone == Z::green);
        CHECK(std::string_view(w.note) == "Short fuel: 2 more stops, full tanks to the finish");

        Race far;   // 54 L in 15 L tanks: more than three tanks, fill up
        far.s.capacity = 15;
        const auto &f = far.box(10);
        CHECK(f.long_race && f.short_from < 0 && std::string_view(f.note) == "Finish is far away: fill up" && f.now.zone == Z::red);
        CHECK(std::string_view(f.below) == "1.7 laps to a full tank");
        far.box(15);
        CHECK(std::string_view(far.b.view().below) == "Full tank" && far.b.view().now.zone == Z::green);

        // v1.1.21: the margin only on the fuel to the finish, not on the cooldown lap, and none when it is off. An estimate: 20%.
        for (bool on : {true, false})
        {
            Race e(1.2);   // 18.8 laps: 56.4 L, 59.4 L with the cooldown lap, 19.4 L more than a tank
            e.s.capacity = 40;
            auto set = e.m.settings();
            set.safety_margin = on;
            e.m.set_settings(set);
            const auto &x = e.box(10);
            CHECK(x.more_stops == 1);
            CHECK(std::fabs(x.short_from - (on ? 16.4f * 1.2f + 3 : 19.4f)) < 0.2f && x.short_from == x.now.green_above);
        }

        Race one;   // fits in one tank: no box
        CHECK(one.box(30).short_from < 0 && !one.b.view().long_race && one.b.view().more_stops == 0);
    }

    void splash_and_dash()
    {
        Race r(14.0);   // 6 laps to go, 18 L, 21 L with the cooldown lap; arrives with 15 L: 2 laps short
        const auto &v = r.box(15);
        CHECK(std::string_view(v.note) == "Splash and dash");
        r.box(22);
        CHECK(std::string_view(r.b.view().note) == "Splash and dash: enough for the finish");
        Race far;   // arrives with 30 L, 24 L short
        CHECK(std::string_view(far.box(30).note).find("Splash") == std::string_view::npos);
    }

    // The flag in a timed race moves with the laps the clock leaves (in steps of a lap).
    void flag_moves_with_the_clock()
    {
        Race r;
        const auto &v = r.box(30);
        CHECK(std::fabs(v.per_minute - 1.8f) < 0.02f);              // 3 L in 100 s
        CHECK(std::fabs(v.finish_minutes - 17.0f * 100.0f / 60.0f) < 0.1f);  // lap race: the driving time to the end of the last lap
        CHECK(v.clock_minutes < 0 && v.last_lap[0] == '\0');                // no clock
        Race t;
        t.s.laps_in_event = 0;
        t.s.duration = 1800;
        t.s.time_left = 1200;
        t.box(30);
        const float m0 = t.b.view().finish_minutes;
        t.s.time_left = 1140;                       // during the stop: frozen (v0.45)
        t.box(31);
        CHECK(t.b.view().finish_minutes == m0 && std::fabs(t.b.view().clock_minutes - 19.0f) < 0.01f);
        t.leave();
        t.box(31);
        CHECK(std::fabs(m0 - 13 * 100.0f / 60.0f) < 0.1f && std::fabs(t.b.view().finish_minutes - 12 * 100.0f / 60.0f) < 0.1f);
        CHECK(std::fabs(t.box(31, 12).rain_minutes - (12.0f - 660.0f / 60.0f)) < 0.05f);
    }

    void fuel_stopped_text()
    {
        FuelBar b;
        b.set_hint("Fuel stopped, changing tyres, 8 s left", false);
        CHECK(b.view().fuel_stopped && std::string_view(b.view().stopped_detail) == "Changing tyres  8 s");
        b.set_hint("Fuel stopped, changing tyres", false);
        CHECK(b.view().fuel_stopped && std::string_view(b.view().stopped_detail) == "Changing tyres");
        b.set_hint("Fuel stopped, 5 s left", false);
        CHECK(std::string_view(b.view().stopped_detail) == "Car goes in  5 s");
        b.set_hint("Fuel stopped, the crew finishes", false);
        CHECK(std::string_view(b.view().stopped_detail) == "The crew finishes");
        b.set_hint("Fuel stopped", false);
        CHECK(b.view().fuel_stopped && b.view().stopped_detail[0] == '\0');
        b.set_hint("Pit button: stop the fuel and go", true);
        CHECK(!b.view().fuel_stopped && b.view().stopped_detail[0] == '\0');
        b.set_hint("GO!", false);
        CHECK(!b.view().fuel_stopped);

        // v0.48.0: REPAIRING replaces FUEL STOPPED, never both.
        FuelBar r;
        r.set_hint("Fuel stopped, the crew finishes", false);
        r.set_repair(false, -1, false, false);
        CHECK(r.view().shows_fuel_stopped() && !r.view().repairing && r.view().repair_detail[0] == '\0');
        r.set_repair(true, 4.25f, false, false);
        CHECK(r.view().repairing && !r.view().repair_blink && !r.view().shows_fuel_stopped());
        CHECK(std::string_view(r.view().repair_detail) == "Repairing for 4.2 s" || std::string_view(r.view().repair_detail) == "Repairing for 4.3 s");
        r.set_repair(true, 12.0f, true, true);
        CHECK(r.view().repair_blink && std::string_view(r.view().repair_detail) == "Repair not finished, the crew finishes");
        r.set_repair(true, 15.04f, true, false);       // the message over: the counter is back, the outline still blinks
        CHECK(r.view().repair_blink && std::string_view(r.view().repair_detail) == "Repairing for 15.0 s");
        r.set_repair(true, -1, true, false);           // pressed before the repair phase began: no counter yet
        CHECK(std::string_view(r.view().repair_detail) == "Repair not finished, the crew finishes");
        r.set_hint("GO!", false);                      // the end: the normal ending
        r.set_repair(false, -1, false, false);
        CHECK(!r.view().repairing && !r.view().repair_blink && !r.view().shows_fuel_stopped() && std::string_view(r.view().hint) == "GO!");
        r.set_hint("", false);
        r.set_repair(true, 1.0f, false, false);        // no pit button line at all (pit button off): REPAIRING still shown
        CHECK(r.view().repairing && !r.view().shows_fuel_stopped());
    }

    void pit_timer()
    {
        pitmod::PitTimer t;
        CHECK(t.seconds(0) < 0);
        t.update(1000, true, true, true, false);    // first frame in the box: the crew's facts are from the last stop
        CHECK(t.seconds(1000) < 0);
        t.update(1100, true, true, false, false);
        t.update(1500, true, true, true, false);    // jacks up
        t.update(9000, true, true, true, false);
        CHECK(std::fabs(t.seconds(9000) - 7.5f) < 0.001f);
        t.update(23300, true, true, true, true);    // let go
        t.update(25000, false, true, false, true);
        CHECK(std::fabs(t.seconds(30000) - 21.8f) < 0.001f);
        t.update(90000, true, true, true, false);   // next stop starts again
        CHECK(t.seconds(90000) < 0);
        pitmod::PitTimer n;                         // not listening to the crew: from the box
        n.update(1000, true, false, false, false);
        n.update(4000, false, false, false, false);
        CHECK(std::fabs(n.seconds(9000) - 3.0f) < 0.001f);

        // v0.49.1, Gateway 2026-12-21: the last stop's release is still set when the next stop's first fuel comes. The timer must
        // not stop there; it runs through the repair to the real release.
        pitmod::PitTimer s;
        s.update(1000, true, true, false, true);    // box, the old release still set
        s.update(1100, true, true, true, true);     // first fuel, release still the old one
        CHECK(s.seconds(1100) >= 0);
        s.update(5000, true, true, true, true);
        CHECK(std::fabs(s.seconds(5000) - 3.9f) < 0.001f);   // still running
        s.update(5100, true, true, true, false);    // the crew began this stop: the old release is gone
        s.update(95000, true, true, true, false);   // repairing
        CHECK(std::fabs(s.seconds(95000) - 93.9f) < 0.001f);
        s.update(105000, true, true, true, true);   // the crew lets the car go
        s.update(105100, false, true, false, true);
        CHECK(std::fabs(s.seconds(200000) - 103.9f) < 0.001f);
    }

    // v0.49.4: a timed race: the ruler numbers are the race clock. 0:00 at 20.4 min of the 38.9 on the bar: ticks at clock minutes 0..20
    // from the 0:00 tick to the left; a minute later (in the box) everything sits a minute further left.
    void ruler_clock()
    {
        using pitmod::Ruler;
        Ruler::Input in;
        in.x0 = 0;
        in.x1 = 690;
        in.minutes = 38.9f;
        in.char_w = in.sym_char_w = 8.6f;
        const float ppm = 690 / 38.9f;
        in.clock_at = 20.4f;
        in.clock_x = in.ticks_to = 20.4f * ppm;
        const Ruler r = Ruler::make(in);
        CHECK(r.step == 1 && r.ticks.size() == 21 && r.labels.size() == 5);
        CHECK(r.labels[0].minute == 0 && std::fabs((r.labels[1].x0 + r.labels[1].x1) * 0.5f - 15.4f * ppm) < 0.01f);   // "5" at 5 min left on the clock
        Ruler::Input later = in;
        later.clock_at = 19.4f;
        later.clock_x = later.ticks_to = 19.4f * ppm;
        const Ruler l = Ruler::make(later);
        CHECK(std::fabs((l.labels[1].x0 + l.labels[1].x1) * 0.5f - 14.4f * ppm) < 0.01f);
        // v0.49.5: the live clock "20:24" at the start of the bar hides the "20" right under it, not the "15".
        Ruler::Input live = in;
        live.now_w = 40;
        const Ruler lv = Ruler::make(live);
        CHECK(lv.labels[4].minute == 20 && lv.labels[4].hidden && !lv.labels[3].hidden);
        // The clock past the tank (lots of race left): only the clock minutes that fit, 70 at the empty end would be 70 - 38.9.
        Ruler::Input far = in;
        far.clock_at = 70.0f;
        far.clock_x = far.ticks_to = -1;
        const Ruler fr = Ruler::make(far);
        CHECK(!fr.labels.empty() && fr.labels.back().minute == 70 && fr.labels.front().minute >= 35);
    }
    // The ruler: ticks and numbers, and a number is hidden only where it touches the number of a sign.
    void ruler()
    {
        using pitmod::Ruler;
        Ruler::Input in;
        in.x0 = 0;
        in.x1 = 690;
        in.minutes = 38.9f;   // 70 L at 1.8 L/min
        in.char_w = in.sym_char_w = 8.6f;
        const Ruler r = Ruler::make(in);
        CHECK(r.step == 1 && r.big_step == 5 && r.ticks.size() == 39 && r.labels.size() == 8);
        CHECK(r.ticks[5].big && !r.ticks[4].big && r.labels[1].minute == 5 && std::fabs(r.labels[1].x0 + r.labels[1].x1 - 2 * 5 * 690 / 38.9f) < 0.01f);
        bool none_hidden = true;
        for (const auto &l : r.labels)
            none_hidden = none_hidden && !l.hidden;
        CHECK(none_hidden);

        // Long tank: 120 min on the bar, fewer ticks.
        Ruler::Input lg = in;
        lg.minutes = 120;
        const Ruler l = Ruler::make(lg);
        CHECK(l.step == 5 && l.big_step == 10 && l.labels.size() == 13);

        // The flag at 12 min: its number "12" right of the flag hides the 15 only if they touch.
        const float ppm = 690 / 38.9f;
        Ruler::Input f = in;
        f.flag_x = 12 * ppm;
        f.flag_min = 12;
        const Ruler rf = Ruler::make(f);
        const auto label = [](const Ruler &r, int m) { for (const auto &x : r.labels) if (x.minute == m) return x; return Ruler::Label{0, 0, -1, false}; };
        CHECK(rf.flag.x0 > f.flag_x + 16 && label(rf, 15).hidden == Ruler::touch(label(rf, 15).x0, label(rf, 15).x1, rf.flag.x0, rf.flag.x1));
        CHECK(!label(rf, 10).hidden && !label(rf, 20).hidden);
        // Flag at 13.3: "13" from 13.3*ppm+19 = 255 to 272; "15" at 266 +- 8.6: touches.
        f.flag_x = 13.3f * ppm;
        f.flag_min = 13;
        CHECK(label(Ruler::make(f), 15).hidden);
        // Flag at 9.3: "9" from 184 to 193 touches "10" (169 to 186); at 7.6, "7" ends at 162: a small gap, both shown.
        f.flag_x = 9.3f * ppm;
        f.flag_min = 9;
        CHECK(label(Ruler::make(f), 10).hidden && !label(Ruler::make(f), 15).hidden);
        f.flag_x = 7.6f * ppm;
        f.flag_min = 7;
        CHECK(!label(Ruler::make(f), 10).hidden && !label(Ruler::make(f), 5).hidden);

        // Rain at 7, flag at 12 (normal) and rain at 9, flag at 14 (tight): the rain number goes left if it would touch the flag.
        Ruler::Input t = in;
        t.rain_x = 7 * ppm;
        t.rain_min = 7;
        t.flag_x = 12 * ppm;
        t.flag_min = 12;
        const Ruler normal = Ruler::make(t);
        CHECK(normal.rain.x0 > t.rain_x && !Ruler::touch(normal.rain.x0, normal.rain.x1, normal.flag.x0, normal.flag.x1));
        t.rain_x = 9 * ppm;
        t.rain_min = 9;
        t.flag_x = 9.8f * ppm;
        t.flag_min = 9;
        const Ruler tight = Ruler::make(t);
        CHECK(tight.rain.x1 < t.rain_x && !Ruler::touch(tight.rain.x0, tight.rain.x1, tight.flag.x0, tight.flag.x1));

        // A flag near the right end puts its number on the left of the pole.
        Ruler::Input e = in;
        e.flag_x = 685;
        e.flag_min = 38;
        const Ruler re = Ruler::make(e);
        CHECK(re.flag.x1 <= 685 && re.flag.x0 < re.flag.x1);

        // Finish past the tank: "finish 52 >" at the right end hides the 35.
        Ruler::Input b = in;
        b.finish_beyond = 52.4f;
        const Ruler rb = Ruler::make(b);
        CHECK(std::fabs(rb.beyond.x1 - 690) < 0.01f && std::fabs(rb.beyond.x0 - (690 - 11 * 8.6f)) < 0.01f);
        CHECK(label(rb, 35).hidden && !label(rb, 30).hidden);
        // v0.45: the race clock's 0:00 at 7 min and the flag at 12: minute ticks stop at 0:00, "0:00" centred over it, "last lap"
        // between it and the flag. At 11.8 min the "0:00" ends a gap left of the pole and "last lap" has no room.
        Ruler::Input c = in;
        c.flag_x = 12 * ppm;
        c.flag_min = 12;
        c.clock_x = 7 * ppm;
        c.ticks_to = c.clock_x;
        c.section_w = 56;
        const Ruler rc = Ruler::make(c);
        CHECK(rc.ticks.size() == 8 && rc.ticks.back().x <= c.clock_x + 0.5f && rc.labels.size() == 2);
        CHECK(std::fabs(rc.clock.x0 + rc.clock.x1 - 2 * c.clock_x) < 0.01f && std::fabs(rc.clock.x1 - rc.clock.x0 - 4 * 8.6f) < 0.01f);
        CHECK(rc.section.x0 > rc.clock.x1 && rc.section.x1 < c.flag_x && std::fabs(rc.section.x1 - rc.section.x0 - 56) < 0.01f);
        c.clock_x = 11.8f * ppm;
        c.ticks_to = c.clock_x;
        const Ruler near_flag = Ruler::make(c);
        CHECK(std::fabs(near_flag.clock.x1 - (c.flag_x - 2 * c.gap)) < 0.01f && near_flag.section.x0 < 0);
        c.clock_x = 9.5f * ppm;                     // room only with "0:00" left of its tick
        c.ticks_to = c.clock_x;
        c.section_w = 30;
        const Ruler shifted = Ruler::make(c);
        CHECK(std::fabs(shifted.clock.x1 - c.clock_x) < 0.01f && shifted.section.x0 >= c.clock_x + 2 * c.gap && shifted.section.x1 <= c.flag_x - 2 * c.gap);
        c.section_w = 56;
        c.rain_x = 9 * ppm;                         // the cloud where "last lap" would go: the cloud wins
        c.rain_min = 9;
        c.clock_x = 7 * ppm;
        CHECK(Ruler::make(c).section.x0 < 0);
        CHECK(pitmod::digits(0) == 1 && pitmod::digits(9) == 1 && pitmod::digits(10) == 2 && pitmod::digits(120) == 3);
    }

    void recorded_stops()
    {
        if (recording_missing(TEST_DATA_DIR "/race_hungaroring_25_min.csv"))
            return;
        const auto rows = load_recording(TEST_DATA_DIR "/race_hungaroring_25_min.csv");
        FuelModel m;
        FuelBar b;
        int stops = 0;
        float last = 0;
        bool rising = true;
        for (const auto &s : rows)
        {
            m.update(s);
            const auto e = b.update(m, s, 0);
            const auto &v = b.view();
            if (e.type == Type::stopped)
            {
                ++stops;
                last = s.fuel;
            }
            if (s.pit_mode == 2)
            {
                rising = rising && s.fuel >= last - 0.01f;
                last = s.fuel;
                CHECK(v.visible && v.fuel == s.fuel);
            }
            if (e.type == Type::left)
            {
                CHECK(v.fuel > 139 && v.arrived < 132 && v.now.quality == FuelModel::Quality::estimated);
                if (g_print)
                    std::printf("  stop %2d: %.1f -> %.1f L | %s | %s | %s | %s\n", stops, v.arrived, v.fuel, v.above, v.below, v.note, pitmod::fuel_zone_name(v.now.zone));
            }
        }
        CHECK(stops == 12 && rising);
    }
}

int main(int argc, char **argv)
{
    g_print = argc > 1 && std::string(argv[1]) == "--print";
    shown_only_in_the_box();
    texts_and_zones();
    box_behind_the_finish();
    box_ends_where_the_crew_stops();
    box_starts_at_the_flag();
    clean_test_flag_at_the_green();
    adaptive_ruler_timed_race();
    adaptive_ruler_lap_race();
    adaptive_ruler_mid_lap();
    adaptive_ruler_estimate();
    no_estimate_in_a_race();
    recorded_lap0_stop_under_safety_car();
    rain_now();
    recorded_test_e();
    pick_before_the_stop_ends_in_the_box();
    rain_marker();
    estimate_is_marked();
    practice_has_no_target();
    short_fuel_box();
    splash_and_dash();
    flag_moves_with_the_clock();
    fuel_stopped_text();
    pit_timer();
    ruler();
    ruler_clock();
    recorded_stops();
    CHECK(pitmod::laps_text(0) == "Checkered flag" && pitmod::laps_text(5) == "0.5 laps" && pitmod::laps_text(10) == "1 lap");
    CHECK(pitmod::laps_text(11) == "1.1 laps" && pitmod::laps_text(20) == "2 laps" && pitmod::laps_text(30) == "3 laps");
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
