// EasyPit: fuel model (Step 7). Measures fuel use per lap and works out how far the tank goes and how much is
// needed to reach a target (end of the race, or a race time such as the rain marker).
//
// Pure C++ with no game, Windows or ImGui dependency. Fed with one Sample per shared-memory read; tested offline with
// made-up races and with recorded races (tests/test_fuel_model.cpp, tests/data/*.csv, not public).
//
// Fuel per lap:
//   - measured: average of the last kLapWindow clean laps. A clean lap starts and ends at the line, is driven while
//     racing, and has no pit lane, refuelling, red flag, full course
//     yellow or jump in it, and at most kMaxYellowSeconds of local yellow flags. The first lap of a race does not count.
//   - estimated, until there is a clean lap: fuel used per metre on track x track length, from kMinEstimateLaps of a lap.
//     It can be far too low after slow driving, so green then needs more fuel (estimate_margin,
//     and less of it once a full lap has been driven: estimate_margin_lap).
//   - estimated from the start (v0.34), when neither of those exists yet: all the fuel burned on track since the race start over all
//     the distance driven, yellow flags and safety car included, from kMinStartEstimateLaps of a lap and kMinStartEstimateFuel litres.
//     Brands Hatch 2026-12-18: a stop on lap 0 under the safety car had only 0.19 laps of green running, so it had no estimate at all.
//   - v0.36: the estimate from the start is only trusted when at least kMinGreenShare of its distance was green. Behind the safety car
//     the car burns about half (Brands Hatch: 1.55 L/lap against about 3 L racing), so a stop on that would come out far too short.
//     Mostly yellow: no estimate (quality none, a full tank asked for, the driver stops the fuel), and safety_car_estimate() says why.
// The fuel comes from the tank itself, so the game's fuel multiplier is included automatically.
//
// Race length:
//   - lap race: mLapsInEvent is the total, mSessionAdditionalLaps already included (recorded race: 8+1, reported 9, and
//     the leader finished after 9). A lapped car finishes when it crosses the line after the leader has finished.
//   - timed race: when the clock reaches zero the leader finishes that lap, plus mSessionAdditionalLaps.
// Units: mSessionDuration and mEventTimeRemaining are both seconds in the recordings, whatever SharedMemory.h says.
#pragma once

#include <cstdint>
#include <deque>

namespace pitmod
{
    class FuelModel
    {
    public:
        static constexpr size_t kLapWindow = 5;
        static constexpr float kMinEstimateLaps = 0.25f;
        static constexpr float kMinStartEstimateLaps = 0.3f;    // the estimate from the start, yellow included: at least this much of a lap ...
        static constexpr float kMinStartEstimateFuel = 0.3f;    // ... and this many litres burned
        static constexpr float kMinGreenShare = 0.5f;           // v0.36: ... and at least this part of that distance green, or it is not trusted
        static constexpr float kMaxYellowSeconds = 5.0f;   // a short flag hardly changes the fuel used in the lap
        float leader_pace() const;        // the leader's pace: the fastest of its last kLapWindow laps; < 0 = none yet

        struct Sample
        {
            uint64_t ms = 0;              // any steady clock
            bool playing = true;          // the game is running (not paused)
            uint32_t session = 0, race_state = 0, pit_mode = 0, flag = 0;   // ams2 enums
            int yellow_state = 0;         // full course yellow state, > 0 = active
            uint32_t laps = 0;            // completed by the player
            float lap_dist = 0, track_len = 0;
            float fuel = 0, capacity = 0; // litres
            float time_left = -1;         // seconds, < 0 = no clock or run out
            float duration = 0;           // seconds, <= 0 = lap race or no limit
            int add_laps = 0;
            uint32_t laps_in_event = 0;   // 0 = timed
            uint32_t leader_laps = 0;
            float leader_dist = 0, leader_last_lap = -1;
        };

        enum class Quality : uint8_t { none, estimated, measured };
        enum class Zone : uint8_t { unknown, red, yellow, green };

        struct Settings
        {
            float yellow_below = 0.05f;   // yellow from 5% under the fuel needed (chosen default) ...
            float margin = 0.02f;         // ... up to 2% over it; green above
            float estimate_margin = 0.5f; // the same while the use per lap is only an estimate ...
            float estimate_margin_lap = 0.2f;   // ... and once that comes from a full lap or more
            float cooldown_laps = 1.0f;   // laps of fuel to have left at the finish
            bool safety_margin = true;    // v1.1.16: off: none of the three margins above, exactly the need (the bar, the zones, the litres)
        };

        // What a given amount of fuel means right now.
        struct Outlook
        {
            Quality quality = Quality::none;
            float per_lap = 0, lap_time = 0;
            float laps = 0;               // laps the fuel lasts
            float race_minutes = -1;      // race time the fuel lasts to, < 0 = unknown
            bool has_target = false;
            float target_laps = 0;        // laps still to drive to the target
            float needed = 0;             // litres for that
            float red_below = 0, green_above = 0;   // zone borders in litres, when there is a target
            float margin = 0;             // v0.45: green_above = needed x (1 + margin)
            Zone zone = Zone::unknown;
        };

        // v0.45: what the pit stop asks for. true: up to "Back to pits" on the fuel bar, the need x (1 + margin) + cooldown_laps (v1.1.21:
        // the margin is only on the fuel to the finish; the extra laps are for driving back, they get none on top), so
        // leaving with it reaches the end of the white box. false: as before v0.45, the need + cooldown_laps, or the margin if that is more.
        static constexpr bool kAskToBackToPits = true;
        // Litres in the tank at "Back to pits" for this outlook: the finish with its margin, and cooldown_laps more. -1 = no target.
        float back_to_pits(const Outlook &o) const;

        void update(const Sample &s);
        void reset();

        // fuel < 0: what is in the tank now. target_race_minutes < 0: end of the race.
        Outlook outlook(float fuel = -1, float target_race_minutes = -1) const;

        // Whole litres to ask for at a pit stop so the car reaches the end of the race with its margin, and cooldown_laps more (kAskToBackToPits: "Back to pits" on the fuel bar).
        // The full capacity when that is not enough or the need is not known yet (the game stops at a full tank). -1 outside a race: leave the game's amount alone.
        int pit_litres() const;
        // The same to reach the end of the lap the rain starts in, with the margin, never more than pit_litres(). -1: not a race, or not known.
        int pit_litres_rain(float race_minute) const;
        float pit_target() const;         // litres in the tank after that stop, may be more than fits; -1 = not known

        void set_settings(const Settings &s) { m_settings = s; }
        const Settings &settings() const { return m_settings; }
        Quality quality() const;
        float per_lap() const;
        float lap_time() const;
        size_t clean_laps() const { return m_laps.size(); }
        bool from_start() const;          // the estimate is the one from the start, yellow flags included (and mostly green)
        bool safety_car_estimate() const; // v0.36: there would be one from the start, but it comes mostly from safety car / yellow running: not used
        float last_clean_lap_fuel() const { return m_laps.empty() ? 0.0f : m_laps.back().fuel; }
        float laps_to_go() const;         // to the end of the race, < 0 = unknown or no end
        float race_seconds() const;       // since the start, < 0 = unknown

    private:
        struct Lap
        {
            float fuel, seconds;
        };

        bool m_have = false;
        Sample m_prev;
        std::deque<Lap> m_laps;

        // The lap being driven.
        bool m_lap_clean = false;
        float m_lap_fuel_start = 0, m_lap_seconds = 0, m_lap_yellow_seconds = 0;

        // Everything driven on track, for the estimate.
        float m_est_fuel = 0, m_est_dist = 0, m_est_seconds = 0;
        // The same with the yellow flags and the safety car in it, for the estimate from the start.
        float m_any_fuel = 0, m_any_dist = 0, m_any_seconds = 0;
        bool steady_estimate() const;
        bool start_estimate() const;      // enough distance and fuel since the start for one, trusted or not
        float est_fuel() const { return steady_estimate() ? m_est_fuel : m_any_fuel; }
        float est_dist() const { return steady_estimate() ? m_est_dist : m_any_dist; }
        float est_seconds() const { return steady_estimate() ? m_est_seconds : m_any_seconds; }

        float m_race_seconds = 0;
        bool m_saw_start = false, m_expired = false;
        float m_leader_best = -1;         // best lap seen, to recognise a lap with a pit stop in it
        std::deque<float> m_leader_laps;  // the leader's last kLapWindow lap times: one lap alone jumps by a second or two
        uint32_t m_leader_finish = 0;     // leader's lap count at the flag, known once the clock has run out
        Settings m_settings;
    };

    const char *fuel_zone_name(FuelModel::Zone z);
    const char *fuel_quality_name(FuelModel::Quality q);
}
