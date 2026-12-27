// EasyPit (v1.1.0): repair control. v1.1.1, simple by default: repairs OFF (the default) = the crew repairs no aero and no suspension
// damage; ON = the mod does nothing, the crew repairs as the game wants. "Custom damage limits" (off by default): ON follows a setting per
// part, Auto (repaired from a limit on), always, never. Drawn as a car in the "Damage" tab (damage_draw.h).
//
// How a repair is decided (game code of 1.7.0.25 and the logs of 15 stops with damage, dev notes v1.1.0): before the stop begins the crew asks
//   #4         -> yes if the car's aero damage is above 0        #17        -> that damage (asked only after a yes)
//   #14(wheel) -> yes if that suspension's damage is above 0     #21(wheel) -> that damage (asked only after a yes)
// and only after a yes it asks for the repair (#40 to #42, #34(wheel)). The four questions only read. So for a repair the driver does not
// want, crew_log turns the game's "yes" into the "no" the game itself gives for an undamaged car. Nothing else is ever changed: not
// the engine, the brakes, the tyres, the fuel or the pit setup, and never a "no" into a "yes".
//
// #13 (yes if a body part has come off) is a question of its own and is left alone: the crew may then still repair the body.
//
// This part only decides (pure C++, tests/test_repair_control.cpp); crew_log does it.
#pragma once

#include <string>

#include "tyre_menu.h"

namespace pitmod::repair
{
    enum class Mode : int { automatic = 0, always = 1, never = 2 };     // per part, as in ReShade.ini
    Mode mode_from(int ini);                                            // anything unknown: always (what the game does)

    struct Part
    {
        Mode mode = Mode::automatic;
        float limit = 0.30f;                                            // 0..1, for automatic: damage below it is not repaired, from it on it is
    };
    struct Settings
    {
        bool on = false;                                                // repairs ON / OFF
        bool custom = false;                                            // "Custom damage limits": what ON means
        Part aero{Mode::automatic, 0.50f};
        Part suspension[4] = {};                                        // FL FR RL RR
        bool changes_answers() const { return !on || custom; }          // else the crew is left alone
    };

    // Where it may work: "" = yes, else why not. Only a game build from the table (Full), a single-player session, and the game's own
    // value must say offline.
    const char *not_here(bool full_mode, bool single_player, int game_mode);

    struct Decision
    {
        bool skip = false;
        std::string text;       // for the log
    };
    // The crew's question was answered with yes. damage: what the game says it is; known = false if it did not give a sensible number: then
    // a limit can't be used and the crew repairs, as without the mod.
    Decision aero(const Settings &s, float damage, bool known);
    Decision suspension(const Settings &s, int wheel, float damage, bool known);

    // What was decided in a stop, and after it: did the skipped damage stay, was the rest repaired?
    struct Stop
    {
        bool aero_asked = false, aero_skipped = false, parts_off = false;
        float aero = 0;
        unsigned wheels_asked = 0, wheels_skipped = 0;              // wheels as bits
        float suspension[4] = {};
        bool any() const { return aero_asked || wheels_asked != 0; }
    };
    std::string result(const Stop &s, float aero_now, const float (&suspension_now)[4]);

    // The AUTO DAMAGE box on the screen (damage_draw::box).
    // Any aero or suspension damage, as the crew sees it (#4 and #14 say yes above 0). Not the engine and the brakes: not ours to switch.
    bool damaged(float aero_now, const float (&suspension_now)[4]);
    struct BoxView
    {
        bool on = false, damaged = false;
        bool alert = false;                                         // blinks: repairs are OFF but the car is damaged; never when ON
    };
    BoxView box_view(const Settings &s, float aero_now, const float (&suspension_now)[4]);

    // When the box is on the screen and its button is ours (v1.1.3). With the tyre menu: it comes with it and goes with it, also when a tyre
    // is picked. And on the way into the pits (driving_in: from the turn onto the pit road on, pit_signals::PitRoad, v1.1.6; at the latest
    // from the pit entry line on, mPitMode DRIVING_INTO_PITS), with or without a request,
    // until the car stops in the box (the crew asks about the damage right then) or is out of the pit lane (v1.1.7). Past the own pit box it
    // stays (v1.1.9). Not while paused.
    // With the tyre menu off only the way into the pits is left. Only a damaged() car gets the box then (v1.1.10, monitor.cpp): without damage
    // there is nothing to switch, and the button stays the game's. Damage that comes later opens it at once. Once per fresh shared-memory read, after TyreMenu::update.
    bool box_open(const TyreMenu::Inputs &in, bool menu_open, bool driving_in);

    // v1.1.18, "Repair box: Dynamic / Always". Dynamic: box_open() on a damaged car, as above. Always: the whole time while driving in single
    // player, damaged or not (without damage the box is dimmed); never paused, in the garage, in a replay or online.
    bool box_shown(bool always, const TyreMenu::Inputs &in, bool in_garage, bool menu_open, bool driving_in, bool damaged);

    // v1.1.18, "Show for", only with Always: how long the box stays before it fades out. Its button works all the same (box_shown decides that).
    // The slider has a stop at every 0.5 s: 1 = 0.5 s ... 40 = 20 s, 41 = "Always show". In ReShade.ini seconds, 0 = always show.
    constexpr int kShowAlways = 41;
    constexpr unsigned long long show_ms(int step) { return step >= kShowAlways ? 0 : static_cast<unsigned long long>(step < 1 ? 1 : step) * 500; }
    int show_step(float seconds);                                   // anything that makes no sense: always
    std::string show_text(int step);                                // "0.5 s", "20 s", "Always show"
    class BoxFade
    {
    public:
        static constexpr unsigned long long kFadeMs = 500;
        // Once per fresh shared-memory read. open: Always is chosen and the box may be there (box_shown). held: Dynamic would show it now; it
        // stays until that is over. It also comes up when it opens (session start, after a pause) and when the undamaged car gets damaged.
        void update(unsigned long long now_ms, bool open, bool held, bool damaged);
        void wake(unsigned long long now_ms) { m_woke = now_ms; }   // a press, or the slider was moved: up again for the whole time
        float level(unsigned long long now_ms, unsigned long long show) const;     // 1 = there, 0 = gone; show in ms, 0 = always
    private:
        unsigned long long m_woke = 0, m_held_at = 0;
        bool m_open = false, m_held = false, m_damaged = false;
    };

    // The AUTO DAMAGE button: a press switches once; a bouncing button does not switch it back.
    class Toggle
    {
    public:
        static constexpr unsigned long long kBounceMs = 250;
        bool press(unsigned long long now_ms)                       // true: switch now
        {
            const bool take = m_at == 0 || now_ms >= m_at + kBounceMs;
            if (take)
                m_at = now_ms;
            return take;
        }
    private:
        unsigned long long m_at = 0;
    };
}
