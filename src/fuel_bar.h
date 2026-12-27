// EasyPit: what the in-box fuel bar shows (Step 8). Numbers and texts only; fuel_bar_draw.cpp draws them.
//
// Shown while the car stands in its box during a running session (mPitMode IN_PIT), and kLingerMs longer so the final
// numbers can be read while driving off. The rain marker is shown while rain lies ahead within the race. The target is the
// end of the race, or the rain if the driver chose that.
// Pure C++, tested offline against the recorded pit stops (tests/test_fuel_bar.cpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "fuel_model.h"

namespace pitmod
{
    class FuelBar
    {
    public:
        static constexpr uint64_t kLingerMs = 2500;

        struct View
        {
            bool visible = false;
            float capacity = 0, arrived = 0, fuel = 0;   // litres; arrived = in the tank when the car stopped
            FuelModel::Outlook now;                      // for the fuel in the tank, against the target
            bool target_is_rain = false;
            float finish_at = -1, rain_at = -1;          // marker positions in litres, < 0 = no marker
            float flag_at = -1;                          // the flag, in litres: v1.1.21: exactly the fuel to the finish, without the margin
                                                         // (v0.41 to v1.1.20: with it); < 0 = no flag
            // v1.1.21: from the flag to finish_box_from is the safety margin (its own section, none when they are equal), then the white
            // box. finish_box_to is where the fuel stops by itself: what the crew was told, once that is known (set_crew_litres).
            float finish_box_from = -1;                  // the white box, from the end of the margin (where the green starts) ...
            float finish_box_to = -1;                    // ... cooldown_laps more ("Back to pits"); < 0 = no box
            bool raining = false;                        // rain now, so there is no marker for it any more
            float rain_minute = -1;                      // race minute that goes with rain_at
            char above[64] = "";                         // "8.1 laps": how far the fuel in the tank goes
            char below[64] = "";                         // "1.4 laps short of the finish", "Finish + 0.3 laps"; no target: "Fuel for 16 min"
            char hint[64] = "";                          // what the pit button does now (Step 10), set by monitor.cpp
            bool hint_ready = false;                     // it works now: drawn as a red button
            bool fuel_stopped = false;                   // the hint says the pit button stopped the fuel: drawn as a blinking box
            char stopped_detail[48] = "";                // what comes after that, "Changing tyres  8 s"
            char note[96] = "";                          // what it means for the target
            bool no_estimate = false;                    // v0.34: a race and no fuel use known yet: "NO FUEL ESTIMATE" blinks instead of the note
            bool safety_car = false;                     // v0.36: ... because the only estimate comes from safety car laps and is not trusted

            // v0.29: the ruler and the markers in minutes of driving from the pit exit.
            // v0.45: the ruler is your own driving time to the real finish. v1.1.21: one ruler minute is per_minute litres = the fuel for a
            // minute (before, stretched by the margin), so the flag (the end of the last lap, finish_minutes) lands on the fuel to it.
            float per_minute = 0;                        // litres per ruler minute, 0 = not known (no ruler)
            float finish_minutes = -1;                   // minutes of driving to the real finish (flag_at on the ruler), < 0 = no flag
            float rain_minutes = -1;                     // minutes from now to the rain, < 0 = no cloud
            float clock_minutes = -1;                    // v0.45: minutes of driving until the race clock shows 0:00, < 0 = none (a lap race,
                                                         // or the clock has run out); from there to the flag is the last lap
            char last_lap[24] = "";                      // "last lap", "last 2 laps" (with extra laps after the clock): the part from 0:00 to the flag
            // Short fuel: the finish takes more than this tank. The least fuel for this stop so that no extra stop is needed, its margin
            // included: a dotted line with "Min" (v1.1.21; before, a dotted box up to short_to, a lap more, which is not drawn any more).
            float short_from = -1, short_to = -1;        // litres, < 0 = no line
            int more_stops = 0;                          // stops after this one, with a full tank each
            bool long_race = false;                      // the finish is more than kReachTanks tanks away: fill up
            float stop_s = -1;                           // pit stop time, from the jacks to the release; < 0 = not shown
            // v0.48.0: the crew repairs and the stop waits only for that: a yellow box "REPAIRING" in place of "FUEL STOPPED" (never both),
            // with "Repairing for 4.2 s" under it. After a press of the pit button the outline blinks and the line says for a moment
            // "Repair not finished, the crew finishes". The press changes nothing in the stop. At the end of the view, so an
            // EasyPitVR.dll of v0.47 still reads the rest right (it just shows no REPAIRING).
            bool repairing = false;
            bool repair_blink = false;
            char repair_detail[48] = "";
            bool shows_fuel_stopped() const { return fuel_stopped && !repairing && hint[0] != '\0'; }   // REPAIRING replaces it
        };

        static constexpr float kReachTanks = 3.0f;       // the short-fuel line only when the finish is at most this many tanks away
        static constexpr float kSplashLaps = 3.0f;       // the last stop needs at most this many laps of fuel: "Splash and dash"

        struct Event
        {
            enum class Type : uint8_t { none, stopped, left } type = Type::none;
        };

        // Once per fresh shared-memory read, after model.update(s). rain_minute <= 0: no rain marker.
        Event update(const FuelModel &model, const FuelModel::Sample &s, float rain_minute, bool aim_for_rain = true, bool raining = false);
        void set_hint(const char *text, bool ready);
        // v0.48.0, after set_hint: box = REPAIRING is shown, seconds < 0 = the repair phase has not begun (no counter), pressed = blink,
        // message = "Repair not finished, the crew finishes" instead of the counter.
        void set_repair(bool box, float seconds, bool pressed, bool message);
        // v1.1.21, before update: the litres the crew puts in at this stop, if the mod asked for them; < 0 = not known (kept until the
        // next stop). They were worked out at the pit request, so by the time the car stops the need can be a few litres less: the white
        // box then ends where the fuel really stops, not where a new request would.
        void set_crew_litres(float litres) { m_crew_litres = litres >= 0.0f ? litres : m_crew_litres; }
        void set_stop_time(float seconds) { m_view.stop_s = seconds; }
        void hide() { *this = FuelBar{}; }
        const View &view() const { return m_view; }

    private:
        void fill(const FuelModel &model, const FuelModel::Sample &s, float rain_minute, bool aim_for_rain);
        bool fill_short(const FuelModel &model);   // the finish takes more than one tank: true if it set the texts

        View m_view;
        bool m_in_box = false;
        // v0.45: the finish as it was when the car stopped, so the flag, the green and the white box stay put during the stop (the
        // leader crossing the line would move them a whole lap). Only the fuel in the tank moves; the clock's 0:00 moves smoothly.
        bool m_frozen = false;
        bool m_frozen_margin = true;                     // the safety margin setting when it was frozen
        FuelModel::Outlook m_finish;
        float m_crew_litres = -1;
        uint64_t m_left_at = 0;
    };

    // The pit stop time, as the game's own small timer counts it: from the car going up on the jacks (or the first fuel, if that comes
    // first) to the release. Without the crew (not listening) it counts from the car stopping in the box.
    class PitTimer
    {
    public:
        // Every tick. work: the crew lifted the car or put fuel in during this stop. released: the mod let the car go.
        void update(uint64_t ms, bool in_box, bool crew_known, bool work, bool released);
        float seconds(uint64_t ms) const;   // < 0 = not started (or no stop yet)

    private:
        bool m_in = false, m_started = false, m_done = false, m_first = false, m_fresh = false;
        uint64_t m_from = 0, m_to = 0;
    };

    // The ruler over the bar: ticks every minute of driving from the pit exit, numbers every few minutes. Pure, so it is tested; the
    // font is monospaced (ProggyClean), so a number is digits x char_w wide.
    struct Ruler
    {
        struct Input
        {
            float x0 = 0, x1 = 0;              // the bar, in pixels
            float minutes = 0;                 // minutes of driving at x1 (the whole tank)
            float char_w = 7;                  // one digit of the ruler numbers
            float sym_char_w = 7;              // one digit of the numbers next to the flag and the cloud
            float flag_x = -1, rain_x = -1;    // < 0 = not on the bar
            int flag_min = 0, rain_min = 0;
            float flag_w = 16, rain_w = 14;    // how far the sign reaches right of its line, and left of it for the cloud
            float gap = 3;                     // between a sign and its number
            float finish_beyond = -1;          // minutes to the flag when it lies past the tank: "finish NN >" at x1
            float beyond_w = 0;                // width of that text, 0 = from sym_char_w
            float clock_x = -1;                // v0.45: the race clock's 0:00, < 0 = none; "0:00" over it
            float clock_w = 0;                 // width of "0:00", 0 = from sym_char_w
            float section_w = 0;               // width of "last lap", between "0:00" and the flag, 0 = none
            float ticks_to = -1;               // v0.45: minute ticks only up to here (the clock, or the flag), < 0 = the whole bar
            float now_w = 0;                   // v0.49.5: width of the live race clock ("24:37") at x0 in clock mode; numbers under it hide
            float clock_at = -1;               // v0.50: a timed race: the minute on the ruler where the race clock shows 0:00 (may lie past
                                               // the tank); the numbers are then the race clock there, counting down to 0 at 0:00. < 0 = minutes from now
            float min_tick_px = 6, label_gap = 8;
        };
        struct Tick
        {
            float x;
            bool big;
        };
        struct Label
        {
            float x0, x1;                      // left and right edge of the text
            int minute;
            bool hidden;
        };
        struct Box
        {
            float x0 = -1, x1 = -1;            // the number next to a sign, or "finish NN >"; x0 < 0 = none
        };
        std::vector<Tick> ticks;
        std::vector<Label> labels;
        Box flag, rain, beyond;
        Box clock, section;                    // v0.45: "0:00" and "last lap" (x0 < 0: does not fit, not drawn)
        int step = 1, big_step = 5;            // minutes between ticks and between big ticks (with a number)

        static Ruler make(const Input &in);
        static bool touch(float a0, float a1, float b0, float b1, float gap = 1.0f) { return b0 >= 0 && a0 < b1 + gap && b0 < a1 + gap; }
    };

    int digits(int n);
    std::string laps_text(int tenths);         // 10: "1 lap", 15: "1.5 laps", 0: "Checkered flag"
}
