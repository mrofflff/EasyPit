// Offline tests for src/repair_control (v1.1.0): which damage the crew leaves on the car, and where that may work.
#include "repair_control.h"

#include <cmath>
#include <cstdio>

using namespace pitmod::repair;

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

    void limits()
    {
        Settings s;
        CHECK(!s.on && s.aero.mode == Mode::automatic && s.aero.limit == 0.50f);        // the defaults
        for (const Part &p : s.suspension)
            CHECK(p.mode == Mode::automatic && p.limit == 0.30f);
        s.on = s.custom = true;
        Decision d = aero(s, 0.28f, true);
        CHECK(d.skip && d.text == "Repair control: aero 0.280 < limit 0.50 -> skipped (#4 no)");
        d = aero(s, 0.67f, true);
        CHECK(!d.skip && d.text == "Repair control: aero 0.670 >= limit 0.50 -> repaired (#4 yes)");
        CHECK(!aero(s, 0.5f, true).skip && aero(s, 0.499f, true).skip);                 // at the limit: repaired
        CHECK(!aero(s, 0.0f, false).skip);                                              // no number: repaired as without the mod
        s.aero.limit = NAN;
        CHECK(!aero(s, 0.1f, true).skip);
        s.aero.limit = 0;
        CHECK(!aero(s, 0.001f, true).skip);                                             // 0 %: everything is repaired
        s.aero.limit = 1;
        CHECK(aero(s, 0.99f, true).skip && !aero(s, 1.0f, true).skip);
        d = suspension(s, 1, 0.105f, true);
        CHECK(d.skip && d.text == "Repair control: suspension FR 0.105 < limit 0.30 -> skipped (#14(1) no)");
        CHECK(!suspension(s, 1, 0.914f, true).skip && !suspension(s, -1, 0.1f, true).skip && !suspension(s, 4, 0.1f, true).skip);
    }

    void every_part_alone()
    {
        Settings s;
        s.on = s.custom = true;
        s.aero.mode = Mode::always;
        s.suspension[0].mode = Mode::never;
        s.suspension[1].limit = 0.8f;
        s.suspension[2].mode = Mode::always;
        CHECK(!aero(s, 0.01f, true).skip && !aero(s, 0, false).skip);
        CHECK(suspension(s, 0, 0.99f, true).skip && suspension(s, 0, 0, false).skip);
        CHECK(suspension(s, 1, 0.7f, true).skip && !suspension(s, 1, 0.8f, true).skip);
        CHECK(!suspension(s, 2, 0.01f, true).skip);
        CHECK(suspension(s, 3, 0.29f, true).skip && !suspension(s, 3, 0.31f, true).skip);
        s.on = false;                                                                    // OFF wins
        for (int i = 0; i < 4; ++i)
            CHECK(suspension(s, i, 0.99f, true).skip);
        CHECK(mode_from(0) == Mode::automatic && mode_from(1) == Mode::always && mode_from(2) == Mode::never && mode_from(7) == Mode::always && mode_from(-1) == Mode::always);
    }

    void guard()
    {
        CHECK(*not_here(true, true, 1) == '\0');
        CHECK(*not_here(false, true, 1) != '\0');       // unknown game version, Safe mode
        CHECK(*not_here(true, false, 1) != '\0');       // no single-player session
        CHECK(*not_here(true, true, 2) != '\0');        // online
        CHECK(*not_here(true, true, 0) != '\0' && *not_here(true, true, 3) != '\0');
    }

    void after_the_stop()
    {
        Stop s;
        CHECK(!s.any());
        s.aero_asked = s.aero_skipped = true;
        s.aero = 0.14f;
        s.wheels_asked = 0x3;
        s.wheels_skipped = 0x2;
        s.suspension[0] = 0.6f;
        s.suspension[1] = 0.1f;
        CHECK(s.any());
        const float good[4] = {0, 0.1f, 0, 0}, bad[4] = {0.6f, 0, 0, 0};
        CHECK(result(s, 0.14f, good) == "Repair control: after the stop: aero 0.140 -> 0.140 (skipped, still damaged), suspension FL 0.600 -> 0.000 (repaired), "
            "suspension FR 0.100 -> 0.100 (skipped, still damaged)");
        const std::string r = result(s, 0, bad);
        CHECK(r.find("aero 0.140 -> 0.000 (skipped, BUT IT WAS REPAIRED)") != std::string::npos && r.find("FL 0.600 -> 0.600 (NOT repaired)") != std::string::npos);
    }

    void the_box()
    {
        Settings s;
        const float none[4] = {}, light[4] = {0, 0.004f, 0, 0}, hard[4] = {0, 0.91f, 0, 0.12f};
        BoxView v = box_view(s, 0, none);                           // the default: OFF, no damage: no blinking
        CHECK(!v.on && !v.damaged && !v.alert);
        CHECK(box_view(s, 0, light).damaged && box_view(s, 0.004f, none).alert);            // any damage, as the crew asks (v1.1.10)
        CHECK(!damaged(0, none) && damaged(0.0001f, none) && damaged(0, light) && damaged(0, hard) && damaged(0.127f, hard));
        for (int i = 0; i < 4; ++i)
        {
            float one[4] = {};
            one[i] = 0.001f;
            CHECK(damaged(0, one));
        }
        CHECK(!damaged(-1.0f, none) && !damaged(std::nanf(""), none));
        v = box_view(s, 0.28f, hard);                               // OFF with any damage blinks; the box never names it
        CHECK(!v.on && v.damaged && v.alert);
        CHECK(box_view(s, 0.01f, none).alert && box_view(s, 0, hard).alert);
        CHECK(!box_view(s, std::nanf(""), none).damaged);
        s.on = true;                                                // ON: steady
        v = box_view(s, 0.80f, hard);
        CHECK(v.on && v.damaged && !v.alert);
        s.custom = true;                                            // ON by the limits: the same
        v = box_view(s, 0.28f, hard);
        CHECK(v.on && !v.alert);
        s.on = false;                                               // OFF wins over the limits
        CHECK(box_view(s, 0.80f, hard).alert);
    }

    void off_and_on()
    {
        Settings s;
        CHECK(!s.on && !s.custom && s.changes_answers());
        Decision d = aero(s, 0.9f, true);
        CHECK(d.skip && d.text == "Repair control: aero 0.900, repairs OFF -> skipped (#4 no)");
        CHECK(aero(s, 0, false).skip && suspension(s, 3, 1.0f, true).skip && !suspension(s, 4, 1.0f, true).skip);
        s.on = true;                                                // ON: the crew is left alone, not even a line
        CHECK(!s.changes_answers() && !aero(s, 0.01f, true).skip && aero(s, 0.01f, true).text.empty() && !suspension(s, 0, 0.01f, true).skip);
        s.custom = true;
        CHECK(s.changes_answers() && aero(s, 0.01f, true).skip && !aero(s, 0.9f, true).skip);
        s.on = false;                                               // OFF with limits: still nothing is repaired
        s.aero.mode = Mode::always;
        CHECK(aero(s, 0.9f, true).skip);
    }

    // A whole stop with the real tyre menu, as monitor.cpp calls it: the box goes with the menu and comes back at the pit entry line.
    void box_with_the_tyre_menu()
    {
        pitmod::TyreMenu menu;
        pitmod::TyreMenu::Inputs in;
        uint64_t ms = 1000;
        const auto box = [&](bool driving_in) {
            menu.update(in, ms += 20);
            return box_open(in, menu.open(), driving_in);
        };
        in.playing = in.guard_active = in.no_request = true;
        CHECK(!box(false));                                         // driving, no request
        in.pit_requested = true, in.no_request = false;
        CHECK(box(false) && menu.open());                           // the request: both
        in.playing = false;                                         // a pause, and back
        CHECK(!box(false));
        in.playing = true;
        CHECK(box(false));
        in.pit_requested = false, in.no_request = true;             // the request is taken back
        CHECK(!box(false) && !menu.open());
        in.pit_requested = true, in.no_request = false;
        CHECK(box(false));
        menu.press(pitmod::DPadDir::right, ms);                     // a tyre is picked: the box goes with the menu's last message
        menu.press(pitmod::DPadDir::right, ms);
        CHECK(!menu.consuming() && box(false));
        ms += pitmod::TyreMenu::kConfirmMessageMs;
        CHECK(!box(false) && !menu.open());
        for (int i = 0; i < 100; ++i)                               // the rest of the lap
            CHECK(!box(false));
        CHECK(box(true) && !menu.open() && box(true));              // the pit entry line: only the box
        in.in_box = true;                                           // the stop begins
        CHECK(!box(false));
        in.in_box = false, in.leaving = true;                       // driving out, the old request is still there
        CHECK(!box(false));
        in.leaving = false, in.pit_requested = false, in.no_request = true;
        CHECK(!box(false));
        in.pit_requested = true, in.no_request = false;             // no tyre picked: both stay until the car stops
        CHECK(box(false) && box(true) && menu.open());
        in.in_box = true;
        CHECK(!box(false) && !menu.open());
    }

    // The way into the pits without a request, or with the tyre menu off.
    void box_in_the_pit_lane()
    {
        pitmod::TyreMenu::Inputs in;
        in.playing = in.guard_active = in.no_request = true;
        CHECK(!box_open(in, false, false) && box_open(in, false, true));
        in.playing = false;                                         // a pause
        CHECK(!box_open(in, false, true));
        in.playing = true, in.guard_active = false;                 // online or a replay
        CHECK(!box_open(in, false, true) && !box_open(in, true, false));
        in.guard_active = true, in.pit_requested = true, in.no_request = false;
        CHECK(!box_open(in, false, false) && box_open(in, false, true));
        // v1.1.20: Dynamic, the tyre menu off: a damaged car gets the box on the way in, an undamaged one does not (27 Dec, Spielberg).
        CHECK(box_shown(false, in, false, false, true, true) && !box_shown(false, in, false, false, true, false));
        in.pit_requested = false;                                   // low on fuel: the game made it its engineer's request
        CHECK(box_shown(false, in, false, false, true, true));
        in = {};                                                    // the shared memory is gone
        CHECK(!box_open(in, true, true));
    }

    // v1.1.18: Dynamic is box_open() on a damaged car, in every combination; Always asks only for driving in single player.
    void box_dynamic_or_always()
    {
        for (int bits = 0; bits < 256; ++bits)
        {
            const auto bit = [&](int i) { return (bits >> i & 1) != 0; };
            pitmod::TyreMenu::Inputs in;
            in.playing = bit(0), in.guard_active = bit(1), in.in_box = bit(2), in.pit_requested = bit(3), in.no_request = !bit(3);
            const bool garage = bit(4), menu = bit(5), road = bit(6), damage = bit(7);
            CHECK(box_shown(false, in, garage, menu, road, damage) == (box_open(in, menu, road) && damage));
            CHECK(box_shown(true, in, garage, menu, road, damage) == (in.playing && in.guard_active && !garage));
        }
    }

    // v1.1.18: "Show for" with Always.
    void box_fades_out()
    {
        BoxFade f;
        const auto near_to = [](float a, float b) { return a > b - 0.01f && a < b + 0.01f; };
        f.update(10000, true, false, false);                        // the session starts: up for 2 s, then away in 0.5 s
        CHECK(f.level(10000, 2000) == 1 && f.level(12000, 2000) == 1);
        CHECK(near_to(f.level(12250, 2000), 0.5f) && f.level(12499, 2000) > 0 && f.level(12500, 2000) == 0 && f.level(99999, 2000) == 0);
        CHECK(f.level(99999, 0) == 1);                              // Always show
        f.update(20000, true, false, false);                        // driving on changes nothing
        CHECK(f.level(20000, 2000) == 0);
        f.wake(20000);                                              // a press: up at once, the whole time again
        CHECK(f.level(20000, 2000) == 1 && f.level(22000, 2000) == 1 && f.level(22500, 2000) == 0);
        f.wake(22400);                                              // and one in the middle of the fade
        CHECK(f.level(22400, 2000) == 1 && f.level(24400, 2000) == 1 && f.level(24900, 2000) == 0);
        f.update(30000, true, false, true);                         // damage: up; the same damage later: not again
        CHECK(f.level(30000, 2000) == 1 && f.level(32500, 2000) == 0);
        f.update(33000, true, false, true);
        CHECK(f.level(33000, 2000) == 0);
        for (unsigned long long t = 40000; t <= 60000; t += 20)     // a stop: as long as Dynamic has it, however short the time is
        {
            f.update(t, true, true, true);
            CHECK(f.level(t, 500) == 1);
        }
        f.update(60020, true, false, true);                         // then it fades
        CHECK(f.level(60020, 500) > 0.9f && f.level(60250, 500) > 0 && f.level(60500, 500) == 0);
        f.update(70000, true, true, true);
        f.wake(70100);                                              // a press just before the end still gets its time
        f.update(70200, true, false, true);
        CHECK(f.level(72100, 2000) == 1 && f.level(72600, 2000) == 0);
        f.update(80000, false, true, true);                         // a pause, and back
        f.update(90000, true, false, true);
        CHECK(f.level(90000, 2000) == 1 && f.level(92500, 2000) == 0);
    }

    void show_for_slider()
    {
        CHECK(show_ms(1) == 500 && show_ms(40) == 20000 && show_ms(41) == 0 && show_ms(0) == 500);
        CHECK(show_text(1) == "0.5 s" && show_text(5) == "2.5 s" && show_text(40) == "20 s" && show_text(41) == "Always show");
        for (int step = 1; step < kShowAlways; ++step)              // saved in seconds and read back
            CHECK(show_step(static_cast<float>(step) * 0.5f) == step);
        CHECK(show_step(0) == kShowAlways && show_step(-1) == kShowAlways && show_step(21) == kShowAlways && show_step(0.01f) == 1);
    }

    void the_button()
    {
        Toggle t;
        CHECK(t.press(1000) && !t.press(1001) && !t.press(1249) && t.press(1250) && t.press(5000));
    }
}

int main()
{
    the_box();
    off_and_on();
    box_with_the_tyre_menu();
    box_in_the_pit_lane();
    box_dynamic_or_always();
    box_fades_out();
    show_for_slider();
    the_button();
    limits();
    every_part_alone();
    guard();
    after_the_stop();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
