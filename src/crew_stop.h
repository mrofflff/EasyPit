// EasyPit: the pit button ends a stop early (Step 10). This part only decides, crew_log talks to the game.
//
// What the crew asks the game for (test H, dev notes):
//   #24 starts the questions before a stop
//   #3 -> which tyres it changes (bit 0 front, bit 1 rear)     #28 stop begins      #29 stop done, the car may go
//         not asked at all when no tyre is changed (seen 4 times, 20 stops with tyres all had it)
//   #4 to #15 -> which damage it repairs                       #30(x) car on the jacks, 0 = down
//         #6 to #12 are left out when the pit setup repairs no body damage (2026-12-13, 17:50)
//   #36(litres) fuel for this step                             #32/#33(wheel, ...) and #31(wheel, ...) new tyre is on
// After a press:
//   - every further #36 is passed on with 0 litres: nothing more goes in, nothing that is in the tank is taken out;
//   - the crew finishes the rear tyres only when its own fuel count is done (test I), also with 0 litres. So once the front tyres are
//     on and the time the rear ones normally take has passed, the mod asks the game for the rear tyres with the crew's own requests
//     (crew_log), never earlier than a normal stop has them. Only if the game's tyre times of this car are known, the front tyres
//     came when they should, and the rear pressure is known (rear_tyres.h); otherwise the crew goes on alone. When the crew gets to those tyres later, that is kept from the game: the car is driving then;
//   - some cars are fuelled first and only then jacked up for their tyres (911 GT1, McLaren F1 GTR: pit request +0x18 = 4). There the crew
//     would count its fuel to the end before it starts. So from the press on the mod runs that tyre work itself, with the times of a stop
//     without fuel: jack up, front tyres, rear tyres. What the crew then does later is kept from the game. The crew says nothing for 9 s
//     in between, so crew_log calls tick() from the game's pit menu update;
//   - other cars go up at once and get all four tyres together (Mercedes C9): at 18.94 s with a count of 5 s and with one of 8.5 s, so the
//     tyres don't wait for a short count. If the crew is still counting fuel after that time and no tyre is on, the mod fits all four;
//   - once every tyre of this stop is on and every repair is done, the car goes down (#30 to 0, with the crew's own timing) and the
//     game's own "stop done" (#29) is asked for. If the crew does a job we do not know well enough, the mod never does that and the
//     crew ends the stop by itself.
//   - the crew does not know about it and goes on: until the next #28 its fuel and jack requests stay 0. Its own #29 does nothing then.
// Without a press every request is passed on as it came. Pure C++, tested offline (tests/test_crew_stop.cpp).
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "rear_tyres.h"

namespace pitmod
{
    // Where the pit button may work. "" = yes, else why not. Never online: the game's own value must say offline, besides the guard.
    // Races have their own switch.
    constexpr int kOffline = 1, kOnline = 2;                                // the game's own numbers (crew_log::game_mode)
    constexpr unsigned kPractice = 1, kRace = 5;                            // mSessionState
    constexpr const char *button_not_here(unsigned session, bool races, bool guard_active, int game_mode)
    {
        return !guard_active                ? "not a single-player session"
             : game_mode == kOnline         ? "online"
             : game_mode != kOffline        ? "the game does not say that this is offline"
             : session == kPractice         ? ""
             : session != kRace             ? "only in practice and races"
             : !races                       ? "switched off for races"
                                            : "";
    }

    class CrewStop
    {
    public:
        static constexpr uint64_t kFlowMs = 700;            // no fuel for this long: the refuelling is over
        static constexpr uint64_t kEarliestMs = 1000;       // the same button asked for the stop, so not right at the start

        // The game has two tyre times per car (pit request +0x0C and +0x10). Measured: the rear tyres come 0.03 s later than the second
        // one after the front tyres (6.50: BMW M8 GTE, Ferrari 296, Porsche 963; 8.90: Porsche 911 GT1), the front ones 1.1 to 2.0 s
        // later than the first one after the stop begins, in races up to 0.8 s more.
        static constexpr uint64_t kFrontFromMs = 900, kFrontToMs = 2800, kRearExtraMs = 100;
        // Cars that are fuelled first: the jack starts 0.59 s after the fuel, and the front tyres are on 10.13 to 10.21 s after that with a
        // first time of 8.20 (911 GT1, McLaren F1 GTR; a 911 GT1 stop without fuel: 10.16 s). The mod is always a little slower.
        static constexpr uint64_t kJackAfterMs = 600, kOwnFrontMs = 2050;
        // Both had a jack of 1.3 s. A slower one takes longer before the crew can start, so then the mod waits longer too.
        uint64_t own_front_ms() const { return kOwnFrontMs + (m_car.jack > 1.3f ? static_cast<uint64_t>((m_car.jack - 1.3f) * 1000.0f) : 0); }
        // All four at once: 2.34 s after the second tyre time (C9, 4 stops). Only later than that, and only if the crew is still at its fuel.
        static constexpr uint64_t kTogetherMs = 2550;
        // Open wheel cars: 1.26 s in the Formula V8 (2026-12-14, 01:47), 0.9 in the IndyCar.
        static constexpr uint64_t kOpenTogetherMs = 1400;
        // From the last tyre to "stop done" the crew waits a moment and lets the car down. The way down takes as long as the way up did at
        // the start of the same stop (the same number of steps, all 9 stops the crew ended without us), so it is known in every car. If the
        // way up was not seen (cars that fuel first): by pit request +0x18, which goes with it in eight of nine cars measured. (Not in the
        // Formula V8: 2.50 but 1.0 s. It goes up at the start, so there it is seen.)
        // The wait is not in the data that was found: the average of the car's own crew, or the middle of all cars (dev notes, v0.18.8).
        // Open wheel cars (+0x18 = 2.50): 0.6 s in both that were measured, in the Formula V8 also without tyres (dev notes, v0.18.10); 0.78 s
        // in the Formula V8 Gen1 on 1.7.0.24 (v0.35.0).
        // Better, and in every car: the crew data has the jack's speed and height (v0.18.11, checked in two cars against the log).
        // 0.015 m more: the car is lifted from where it stands. Only if the numbers make sense, otherwise the guess from +0x18.
        static float jack_s(float v18, float speed, float height)
        {
            return speed >= 0.03f && speed <= 2.0f && height >= 0.05f && height <= 0.3f ? (height + 0.015f) / speed : jack_s(v18);
        }
        static float jack_s(float v18) { return v18 > 3.5f ? 1.3f : v18 > 2.75f ? 0.8f : v18 > 0 ? 0.3f : 0.2f; }
        static bool open_wheel(float v18) { return v18 > 2.4f && v18 < 2.6f; }
        // The wait from the last tyre to "car down", by the kind of crew: the tyre times (pit request +0x0C, +0x10), +0x18 and "all four at
        // once" all come from the car's own crew file, not from its name, which a game update may change (1.7.0 renames Formula Classic
        // Gen3 to Gen4, Gen4 to Gen5). A kind that was measured in more than one car gets the longest wait seen in it. A crew that was
        // never measured gets kUnknownWaitS, the longest wait of any crew: the press then only saves the fuel, never the crew's own time.
        static float wait_s(float front_s, float rear_s, float v18, bool all = false);
        static const char *crew_kind(float front_s, float rear_s, float v18, bool all = false);   // for the log; "unknown" = not measured
        static constexpr float kUnknownWaitS = 2.6f;
        static float fuel_wait_s(float v18) { return open_wheel(v18) ? kOpenWaitS : kFuelWaitS; }
        // Cars whose data says "all four at once" (crew notes), besides the two above. Measured 2026-12-14:
        //   CART (+0x18 = 3.00): tyres 0.58 s after the second tyre time, then a wait of 0.9 and 1.1 s.
        //   Formula Ultimate (1.50): a wait of 0.25 s. When the tyres come was covered by the fuel; the other cars need the jack and 0.3 to
        //   0.35 s, so 0.5 s here. The mod takes 0.8.
        //   Formula Classic (4.00, 3.50): a wait of 1.15 to 1.28 s (its crew after the mod had let the car go 1 s too early).
        static constexpr uint64_t kCartTogetherMs = 750, kUltimateTogetherMs = 800;
        static constexpr uint64_t kClassic4TogetherMs = 1700;     // McLaren MP4/6: 1.53 s, jack 1.1 s (2026-12-14, 03:34)
        // Seen in the computer's cars (other_crews.h, 2026-12-14, 04:00): Porsche RSR 74 and Corvette C3 (2.00) 0.39 and 0.33 s, Formula Retro
        // (8.00) 3.02 s with a jack of 1.65 s. Their tyre times are those of the driver's crew (Formula V10 1.26, CART 0.58, the same).
        static constexpr uint64_t kOldRacerTogetherMs = 600, kRetroTogetherMs = 2850;
        // The computer's crews let the car down at once, the driver's crew waits: Classic Gen4 2.4 and 2.6 s in two races. Not seen in the
        // Retro, the RSR and the C3: there the longest wait known, so never sooner than it should be.
        static constexpr float kCartWaitS = 1.1f, kClassicWaitS = 1.3f, kLongWaitS = 2.4f;
        static constexpr float kLongestTyreS = 40.0f;
        static bool is(float v, float kind) { return v > kind - 0.1f && v < kind + 0.1f; }
        // Open wheel: 0.6 s in the IndyCar and the Formula V8 (B) (v0.18.10); the Formula V8 Gen1 (M) 0.78 and 0.73 s (1.7.0.24, 2026-12-19,
        // gap to "stop done" 1.75 and 1.72 s): the longest seen, rounded up.
        static constexpr float kWaitS = 0.3f, kFuelWaitS = 0.1f, kOpenWaitS = 0.8f;
        static constexpr uint64_t kFuelOffMs = 750;         // not on the jack: from the last fuel to "stop done" (McLaren F1 GTR)
        static constexpr float kRaisePerSecond = 0.13f, kRaised = 0.15f;
        struct Car
        {
            float front_s = 0, rear_s = 0;          // 0 = not known
            std::vector<RearShare> rear;            // learned from the crew, if the setup does not help
            // The shares in the car's pit setup (+0x30, FL FR RL RR), where the crew's script takes them from (code 0x49B015).
            // Only used if the front ones are what the crew then really gives the front tyres. Left and right can differ: every wheel gets
            // its own (Formula Ultimate on an oval, 0.962 left and 0.920 right, 2026-12-14, 04:13).
            float setup[4] = {};
            // All four tyres at once, not front and then rear. Pit request +0x18 = 4.00 and +0x1C = 0 (911 GT1 and McLaren F1 GTR have that too,
            // but are fuelled first; the BMW and the Ferrari have 3.00, the IndyCar 2.50 and 3.50).
            bool together = false;
            // Open wheel cars too. Not the IndyCar: its crew makes mistakes of up to +0x1C seconds, and the mod can't tell.
            // all = the crew data says so itself (+0x08 = 1): then also the kinds of car that were seen since. Others stay with their crew.
            static bool all_at_once(float v18, float v1c, bool all = false)
            {
                return (is(v18, 4.0f) || open_wheel(v18) || (all && (is(v18, 3.5f) || is(v18, 3.0f) || is(v18, 1.5f) || is(v18, 2.0f) || is(v18, 8.0f)))) && v1c == 0;
            }
            uint64_t together_ms = kTogetherMs;     // after the second tyre time
            static uint64_t together_after(float v18, bool all = false, float jack_up = 1.3f)
            {
                return open_wheel(v18) ? kOpenTogetherMs : all && is(v18, 3.0f) ? kCartTogetherMs : all && is(v18, 1.5f) ? kUltimateTogetherMs : all && is(v18, 2.0f) ? kOldRacerTogetherMs
                     : (all && is(v18, 3.5f) ? kClassic4TogetherMs : all && is(v18, 8.0f) ? kRetroTogetherMs : kTogetherMs) + (jack_up > 1.3f ? static_cast<uint64_t>((jack_up - 1.3f) * 1000.0f) : 0);
            }
            float jack = 1.3f, wait = kWaitS, fuel_wait = kFuelWaitS;       // seconds, see above
        };

        struct Request
        {
            uint64_t ms = 0;
            int number = -1;
            int wheel = -1;         // first value, if it is a whole number
            float value = 0;        // first value, if it is not
            bool yes = false;       // answer, for after()
            int answer = 0;
            float share = 0;        // second value of #25
        };
        struct Extra                // what the mod asks for by itself, right after a fuel request
        {
            bool lift = false, done = false;
            float lift_to = 0;
            bool front_tyres = false;   // fit them now, then tell front_fitted()
            float front_share = 0, front_right = 0;     // left and right: not the same in a setup for an oval
            bool rear_tyres = false;    // fit them now, then tell rear_fitted()
            int rear_compound = 0;      // only if the game says the same one
            float rear_share = 0, rear_right = 0;
            bool learned = false;       // the crew fitted rear tyres: this is how
            RearShare share;
        };

        // The value to pass on for #30 and #36; the same as r.value unless the driver pressed the button.
        float before(const Request &r);
        Extra after(const Request &r);
        bool keep_back(const Request &r) const;             // not to be passed on at all
        // What the game's own pit request says before the stop begins: true = it is known and has no tyre change. Without #3 the car is
        // only let go early if this agrees and every other question was heard; else the crew ends the stop.
        void request_without_tyres(bool yes) { m_request_none = yes; }
        void rear_fitted(bool ok);                          // not ok: the crew has to do it
        void front_fitted(bool ok, int compound);
        // Has to be called while the crew is silent, only while the game runs: the clock goes on, also when the crew does the tyre work.
        // Without it the crew's silence between a short fuelling and the tyres looked like a pause of the game (dev notes, v0.18.10).
        bool working() const { return m_running && m_pressed && !m_released && (ours() || holds() || m_crew_ends); }
        bool ours() const { return m_work_from != 0 || m_front_ours || m_rear_ours; }
        // v0.35.0: after a press, a crew that fits every tyre itself lets the car down at once, without the wait it has in a stop it
        // ends alone (Formula V8, 2026-12-19: 0.78 and 0.73 s from the last tyre to the first step down alone, 0.02 s after a press;
        // the car went 0.77 s sooner than the crew alone would have let it). With this on, the mod keeps the car up for the crew kind's
        // wait (wait_s), lets it down at the speed it went up and asks for "stop done" itself; the crew's own #29 is kept from the game
        // until then. Never sooner than the crew alone. Off: the crew ends such a stop by itself, as before v0.35.0.
        void wait_for_go(bool on) { m_wait_go = on; }
        bool holds() const { return m_held && !m_released && !never(); }
        // v0.37.0 (fuel_count.h): crew_log ended the crew's own fuel count after the press. The crew then unplugs the hose and goes on
        // with the stop as it does alone; once every job is done and the crew alone would let the car go (go_at), the mod waits up to
        // kCrewEndMs for the crew to let the car down and ask for "stop done" itself, and passes that on. A "stop done" of the crew that
        // comes sooner than that is kept back and the mod ends the stop at the usual time (never faster than the crew alone). If the crew
        // still asks for fuel kFlowMs after the count was ended, it did not take it (count_failed): the stop ends as before v0.37.0. The
        // same if the crew says nothing by the end of kCrewEndMs. A stop the mod holds for the crew's go (holds()) ends as in v0.35.0.
        static constexpr uint64_t kCrewEndMs = 4000;
        void count_ended() { if (m_running && m_pressed && !m_released) { m_crew_ends = true; m_ended_at = m_clock; } }
        bool crew_ends() const { return m_crew_ends; }      // the count was ended and the crew took it, as far as is known yet
        bool count_failed() const { return m_count_failed; }
        bool crew_ended() const { return m_crew_ended; }    // the crew asked for "stop done" itself after a press, and it was passed on
        bool crew_late() const { return m_late_from != 0; } // the crew did not end the stop in time: the mod did
        bool finishing() const { return m_crew_ends && !m_crew_done_kept && !m_held && !m_released && !never(); }
        Extra tick(uint64_t now_ms);

        void set_car(const Car &c) { m_car = c; }

#if PITMOD_DEV
        // Crews tab (dev build only): in a stop the crew ended by itself, without a press, how long it waited between its last tyre and
        // the first step down of the jacks. That is the number kKinds keeps per kind of crew. Only stops with tyres and no other work.
        struct Measured
        {
            float wait_s = 0;       // last tyre -> first step down
            float gap_s = 0;        // last tyre -> "stop done" (#29), the wait plus the way down
            int tyres = 0;          // as bits: 1 front, 2 rear
        };
        bool take_measured(Measured *m)     // once per stop
        {
            if (!m_has_measured)
                return false;
            m_has_measured = false;
            *m = m_measured;
            return true;
        }
#endif

        // "" = used, else why not.
        const char *press(uint64_t now_ms);

        bool running() const { return m_running; }
        bool pressed() const { return m_pressed; }
        bool released() const { return m_released; }
        bool flowing(uint64_t now_ms) const { return m_running && m_fuel_at != 0 && now_ms < m_fuel_at + kFlowMs; }
        bool can_press(uint64_t now_ms) const;
        bool tyres_done() const { return m_tyres >= 0 && (needed() & ~m_on) == 0; }
        bool waits_for_rear() const { return m_tyres == 3 && m_front_at != 0 && (m_on & 0xC) != 0xC; }
        const char *holding() const;                        // after a press: what the car waits for, "" = nothing
        const char *rear_problem() const;                   // front tyres on: why the mod can't fit the rear ones, "" = it can
        bool never() const;                                 // a job that can't be followed or done: the crew ends the stop
        float left_s() const;                               // after a press: seconds until the car may go, -1 = not known
        float clock() const { return static_cast<float>(m_clock) / 1000.0f; }   // seconds the crew has worked
        float added() const { return m_added; }             // litres passed on in this stop
        float kept_out() const { return m_kept_out; }       // litres the crew asked for after the press

        // v0.48.0: REPAIRING on the fuel bar. A repair stop: the crew said yes to #4 (body/aero, only in stops with damage) or to another
        // job the mod can't follow (#5, #7, #9 to #13), or to #14 (suspension, per wheel). #6, #8 and #15 are yes in nearly every stop
        // and don't count. The repair phase begins once the fuel and the tyres are done (after a press the fuel counts as done): from
        // then on the stop only waits for the repair, which the crew does without a word (v0.47.0, Formula V8 Gen1 of 20 Dec 00:57:45).
        // It ends with the stop: the crew's own "stop done" or the mod's go. A press of the pit button never changes the stop because of
        // this; it only makes the box blink. A press the mod refuses (no fuel going in) on a repair stop counts too, if no fuel comes.
        static constexpr uint64_t kNoFuelMs = 3000;         // no tyres and no fuel this long after the stop began: no fuel comes
        static constexpr uint64_t kRepairMessageMs = 3000;  // "Repair not finished, the crew finishes" this long after a press
        bool repair_stop() const;
        // Every tick (crew_log::repair_tick): notes when the repair phase begins. While the game is not playing the counter stands still,
        // and the phase only begins after kFlowMs of play (a pause stops the fuel requests too).
        void repair_tick(uint64_t now_ms, bool playing);
        bool repairing() const { return m_repair_from != 0 && m_running && !m_released; }
        float repair_s(uint64_t now_ms) const;              // seconds in the repair phase, -1 = not in it
        bool repair_pressed() const;                        // the pit button was pressed in this repair stop: the box blinks
        bool repair_box() const { return repairing() || repair_pressed(); }   // REPAIRING is shown (instead of FUEL STOPPED)
        bool repair_message(uint64_t now_ms) const;         // the line says "Repair not finished, the crew finishes" (else the counter)

    private:
        const char *press_now(uint64_t now_ms);
        bool fuel_done(uint64_t now_ms) const;               // the fuel of this stop is in, or none comes
        uint64_t m_repair_from = 0, m_repair_last = 0, m_playing_since = 0, m_press_ms = 0, m_refused_ms = 0;   // real ms (now_ms)
        int needed() const { return (m_tyres & 1 ? 0x3 : 0) | (m_tyres & 2 ? 0xC : 0); }
        bool repairs_done() const { return m_other == 0 && (m_repairs & ~m_repaired) == 0; }
        void answer(const Request &r);
        bool rear_due() const;
        void run_clock(uint64_t now_ms, uint64_t longest);
        void all_done();                                    // notes when the last job was done
        float down_s() const;                               // how long the car takes to come down
        uint64_t go_at(uint64_t ready) const;               // clock when the car may go if its last job was done at ready
        bool can_fit_all() const;                           // press: no tyre is on yet, and everything needed for them is known
        Extra work(uint64_t now_ms);                        // after a press: what is due now
        float rear_share(bool right = false) const;                           // for the rear tyres of this stop, 0 = not known

        bool m_running = false, m_pressed = false, m_released = false;
        int m_tyres = -1, m_compound = 0, m_on = 0;         // wheels as bits
        uint32_t m_repairs = 0, m_repaired = 0, m_other = 0;
        float m_lift = 0, m_top = 0, m_crew_lift = 0;       // m_crew_lift: the crew's own last request
        float m_added = 0, m_kept_out = 0;
        uint64_t m_began_at = 0, m_fuel_at = 0;
        uint64_t m_clock = 0, m_last_at = 0, m_front_at = 0, m_pressed_at = 0, m_fitted_at = 0, m_ready_at = 0, m_up_from = 0, m_up_to = 0;   // the clock stands still while the game is paused
        bool m_rear_ours = false, m_rear_failed = false, m_front_ours = false, m_jacked = false;
        uint64_t m_work_from = 0, m_raised_at = 0;          // our own tyre work: clock when the jack starts, 0 = the crew does it
        uint64_t m_all_at = 0;                              // clock when the mod fits all four if the crew has not, 0 = never
        int m_next_tyres = -1;                              // the answers come just before #28
        bool m_no_tyres = false;                            // taken from the missing #3, not from an answer
        bool m_next_asked = false;                          // #3 was asked
        uint32_t m_next_heard = 0;                          // the questions heard since #24, as bits
        bool m_request_none = false;
        bool m_wait_go = false, m_held = false;             // see wait_for_go(); m_wait_go stays from stop to stop
        bool m_crew_ends = false, m_count_failed = false, m_crew_done_kept = false, m_crew_ended = false;   // see count_ended()
        uint64_t m_ended_at = 0, m_late_from = 0;
        bool too_soon() const;                              // after a press, every job done: the crew alone would not let the car go yet
        Car m_car;
        int m_front_kind = 0, m_rear_kind = 0;              // compounds, from #2
        float m_front_share = 0, m_rear_share = 0, m_front_right = 0;       // the first two: left
        uint32_t m_next_repairs = 0, m_next_repaired = 0, m_next_other = 0;
#if PITMOD_DEV
        uint64_t m_down_from = 0;                           // clock at the crew's first step down after its last tyre
        bool m_has_measured = false;
        Measured m_measured;
#endif
    };
}
