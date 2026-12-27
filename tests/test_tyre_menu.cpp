// Offline unit tests for src/tyre_menu (Step 4). No framework: each CHECK prints on failure, exit code 1 if any failed.
// Run with: ctest --preset release   (or build\Release\test_tyre_menu.exe)

#include "after_stop.h"
#include "fuel_request.h"
#include "tyre_menu.h"

#include <cstdio>
#include <string>
#include <string_view>

using pitmod::Compound;
using pitmod::DPadDir;
using pitmod::MenuOption;
using pitmod::MenuState;
using pitmod::TyreMenu;
using Type = pitmod::TyreMenu::Event::Type;

namespace
{
    int g_failed = 0;
    int g_checks = 0;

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

    constexpr DPadDir Up = DPadDir::up, Down = DPadDir::down, Left = DPadDir::left, Right = DPadDir::right;

    TyreMenu::Inputs playing(bool requested) { return {requested, true, true}; }
    TyreMenu::Inputs paused(bool requested) { return {requested, false, true}; }

    bool has(const TyreMenu::Events &ev, Type t)
    {
        for (const auto &e : ev)
            if (e.type == t)
                return true;
        return false;
    }

    // A menu that is open on the main view at t = 1000 ms.
    TyreMenu opened(uint64_t t = 1000)
    {
        TyreMenu m;
        m.update(playing(false), t - 100);
        const auto ev = m.update(playing(true), t);
        CHECK(ev.size() == 1 && ev[0].type == Type::opened);
        CHECK(m.state() == MenuState::main && m.consuming());
        return m;
    }

    // Press and return the single event it produced (or type closed if none, which no test expects).
    TyreMenu::Event press1(TyreMenu &m, DPadDir d, uint64_t t)
    {
        TyreMenu::Events ev;
        CHECK(m.press(d, t, &ev));
        CHECK(ev.size() == 1);
        return ev.empty() ? TyreMenu::Event{Type::closed} : ev[0];
    }

    void opens_on_pit_request()
    {
        TyreMenu m;
        CHECK(!m.open());
        CHECK(m.update(playing(false), 0).empty());
        auto ev = m.update(playing(true), 16);
        CHECK(ev.size() == 1 && ev[0].type == Type::opened);
        CHECK(m.state() == MenuState::main && m.highlighted() == MenuOption::none && m.consuming());
        CHECK(m.update(playing(true), 32).empty());   // stays open, no second "opened"
    }

    void confirm_compound(DPadDir d, Compound expect, MenuOption opt)
    {
        TyreMenu m = opened();
        auto e = press1(m, d, 1100);
        CHECK(e.type == Type::highlight && e.option == opt);
        CHECK(m.highlighted() == opt && m.state() == MenuState::main);
        e = press1(m, d, 1300);
        CHECK(e.type == Type::confirm && e.compound == expect);
        CHECK(m.state() == MenuState::confirmed && !m.consuming() && m.open());
        CHECK(m.has_confirmed() && m.confirmed() == expect && m.confirmed_at_ms() == 1300);
        // Message for 2 s, then closed.
        CHECK(m.tick(1300 + TyreMenu::kConfirmMessageMs - 1).empty());
        CHECK(m.state() == MenuState::confirmed);
        auto ev = m.tick(1300 + TyreMenu::kConfirmMessageMs);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed);
        CHECK(m.state() == MenuState::closed && !m.open());
    }

    void confirm_medium() { confirm_compound(Up, Compound::medium, MenuOption::medium); }
    void confirm_hard() { confirm_compound(Left, Compound::hard, MenuOption::hard); }
    void confirm_soft() { confirm_compound(Right, Compound::soft, MenuOption::soft); }

    void highlight_moves()
    {
        TyreMenu m = opened();
        CHECK(press1(m, Up, 1100).option == MenuOption::medium);
        auto e = press1(m, Left, 1200);   // different direction moves the highlight, no confirm
        CHECK(e.type == Type::highlight && e.option == MenuOption::hard);
        e = press1(m, Right, 1300);
        CHECK(e.type == Type::highlight && e.option == MenuOption::soft);
        e = press1(m, Down, 1400);
        CHECK(e.type == Type::highlight && e.option == MenuOption::wet_entry);
        CHECK(m.state() == MenuState::main);
        e = press1(m, Up, 1500);
        CHECK(e.type == Type::highlight && e.option == MenuOption::medium);
        CHECK(!m.has_confirmed());
        e = press1(m, Up, 1600);   // same as the current highlight: confirms
        CHECK(e.type == Type::confirm && e.compound == Compound::medium);
    }

    void wet_sub(DPadDir d, Compound expect, MenuOption opt)
    {
        TyreMenu m = opened();
        auto e = press1(m, Down, 1100);
        CHECK(e.type == Type::highlight && e.option == MenuOption::wet_entry);
        e = press1(m, Down, 1200);
        CHECK(e.type == Type::wet_sub_open);
        CHECK(m.state() == MenuState::wet_sub && m.highlighted() == MenuOption::none && m.consuming());
        CHECK(m.option_at(Left) == MenuOption::inter && m.option_at(Right) == MenuOption::wet);
        CHECK(m.option_at(Down) == MenuOption::back && m.option_at(Up) == MenuOption::none);
        e = press1(m, d, 1300);
        CHECK(e.type == Type::highlight && e.option == opt);
        e = press1(m, d, 1400);
        CHECK(e.type == Type::confirm && e.compound == expect);
        CHECK(m.state() == MenuState::confirmed && m.confirmed() == expect);
    }

    void wet_sub_inter() { wet_sub(Left, Compound::inter, MenuOption::inter); }
    void wet_sub_wet() { wet_sub(Right, Compound::wet, MenuOption::wet); }

    void wet_sub_highlight_moves_and_up_ignored()
    {
        TyreMenu m = opened();
        press1(m, Down, 1100);
        press1(m, Down, 1200);
        CHECK(press1(m, Left, 1300).option == MenuOption::inter);
        auto e = press1(m, Right, 1400);
        CHECK(e.type == Type::highlight && e.option == MenuOption::wet);
        e = press1(m, Up, 1500);   // nothing above in the sub-menu: ignored, highlight kept
        CHECK(e.type == Type::ignored && e.dir == Up);
        CHECK(m.highlighted() == MenuOption::wet && m.state() == MenuState::wet_sub);
        e = press1(m, Right, 1600);
        CHECK(e.type == Type::confirm && e.compound == Compound::wet);
    }

    void wet_sub_back()
    {
        TyreMenu m = opened();
        press1(m, Down, 1100);
        press1(m, Down, 1200);
        press1(m, Left, 1300);   // Intermediate highlighted
        auto e = press1(m, Down, 1400);
        CHECK(e.type == Type::wet_sub_back);
        CHECK(m.state() == MenuState::main && m.highlighted() == MenuOption::none && m.consuming());
        // Back in main: Down highlights the wet entry again, Down again re-opens the sub-menu.
        CHECK(press1(m, Down, 1500).type == Type::highlight);
        CHECK(press1(m, Down, 1600).type == Type::wet_sub_open);
        // And from main after back, a slick can still be confirmed.
        press1(m, Down, 1700);
        CHECK(press1(m, Up, 1800).type == Type::highlight);
        CHECK(press1(m, Up, 1900).type == Type::confirm);
        CHECK(m.confirmed() == Compound::medium);
    }

    void cancel_by_pit_request_clear()
    {
        TyreMenu m = opened();
        press1(m, Up, 1100);
        auto ev = m.update(playing(false), 1200);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed);
        CHECK(m.state() == MenuState::closed && !m.consuming() && !m.armed());
        CHECK(!m.press(Up, 1300));   // closed: press not taken
        CHECK(!m.has_confirmed());
        // Also from the wet sub-menu.
        TyreMenu w = opened();
        press1(w, Down, 1100);
        press1(w, Down, 1200);
        ev = w.update(playing(false), 1300);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed && w.state() == MenuState::closed);
        // A new request opens it again.
        ev = w.update(playing(true), 1400);
        CHECK(ev.size() == 1 && ev[0].type == Type::opened && w.state() == MenuState::main);
    }

    void pause_closes_and_resume_reopens()
    {
        TyreMenu m = opened();
        press1(m, Left, 1100);
        auto ev = m.update(paused(true), 1200);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed);
        CHECK(m.state() == MenuState::closed && !m.consuming());
        CHECK(!m.press(Left, 1250));   // presses while paused are not taken
        CHECK(!m.has_confirmed());
        // Back to driving with the request still pending: open again, fresh.
        ev = m.update(playing(true), 1300);
        CHECK(ev.size() == 1 && ev[0].type == Type::opened);
        CHECK(m.state() == MenuState::main && m.highlighted() == MenuOption::none);
        // Request cleared during the pause: no reopen.
        m.update(paused(true), 1400);
        m.update(paused(false), 1500);
        CHECK(m.update(playing(false), 1600).empty());
        CHECK(m.state() == MenuState::closed);
    }

    void guard_passive_closes()
    {
        TyreMenu m = opened();
        auto ev = m.update(TyreMenu::Inputs{true, true, false}, 1200);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed);
        CHECK(!m.press(Up, 1300));
        // Never opens while the guard is passive.
        TyreMenu n;
        n.update(TyreMenu::Inputs{false, true, false}, 0);
        CHECK(n.update(TyreMenu::Inputs{true, true, false}, 16).empty());
        CHECK(!n.open());
    }

    void pause_during_confirm_message()
    {
        TyreMenu m = opened();
        press1(m, Right, 1100);
        press1(m, Right, 1200);
        auto ev = m.update(paused(true), 1300);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed);
        // Confirmed: no reopen on resume, even though the request is still pending.
        CHECK(m.update(playing(true), 1400).empty());
        CHECK(!m.open());
    }

    void no_reopen_after_confirm()
    {
        TyreMenu m = opened();
        press1(m, Up, 1100);
        press1(m, Up, 1200);
        m.tick(1200 + TyreMenu::kConfirmMessageMs);
        CHECK(m.state() == MenuState::closed);
        for (uint64_t t = 3300; t < 10000; t += 16)   // request still pending: stays closed
            CHECK(m.update(playing(true), t).empty());
        CHECK(!m.press(Up, 10000));
        // The request cleared (e.g. the stop was done or cancelled) and made again: opens.
        CHECK(m.update(playing(false), 10016).empty());
        auto ev = m.update(playing(true), 10032);
        CHECK(ev.size() == 1 && ev[0].type == Type::opened && m.state() == MenuState::main);
    }

    void confirm_message_survives_request_clear()
    {
        TyreMenu m = opened();
        press1(m, Up, 1100);
        press1(m, Up, 1200);
        CHECK(m.update(playing(false), 1300).empty());   // message keeps showing
        CHECK(m.state() == MenuState::confirmed);
        // update() also ends the message once the time is up.
        auto ev = m.update(playing(false), 1200 + TyreMenu::kConfirmMessageMs);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed);
    }

    constexpr uint32_t bits(std::initializer_list<Compound> l)
    {
        uint32_t m = 0;
        for (const Compound c : l)
            m |= compound_bit(c);
        return m;
    }

    void shows(const TyreMenu &m, MenuOption up, MenuOption left, MenuOption right, MenuOption down)
    {
        CHECK(m.option_at(Up) == up && m.option_at(Left) == left && m.option_at(Right) == right && m.option_at(Down) == down);
    }

    void layout_by_the_cars_tyres()
    {
        using O = MenuOption;
        using C = Compound;
        struct Car { uint32_t mask; O up, left, right, down; };
        const Car cars[] = {
            {bits({C::hard, C::medium, C::soft, C::wet}), O::medium, O::hard, O::soft, O::wet},                      // 911 RSR
            {bits({C::soft, C::wet}), O::none, O::wet, O::soft, O::none},                                            // 992 GT3 R
            {pitmod::kAllCompounds, O::medium, O::hard, O::soft, O::wet_entry},
            {bits({C::hard, C::medium, C::soft, C::inter}), O::medium, O::hard, O::soft, O::inter},
            {bits({C::medium, C::soft, C::inter, C::wet}), O::medium, O::none, O::soft, O::wet_entry},
            {bits({C::hard, C::wet}), O::none, O::wet, O::hard, O::none},
            {bits({C::inter, C::wet}), O::none, O::wet, O::inter, O::none},
            {bits({C::hard, C::soft}), O::none, O::hard, O::soft, O::none},                                          // two dry ones
            {bits({C::hard, C::medium}), O::none, O::hard, O::medium, O::none},
            {bits({C::medium}), O::medium, O::none, O::none, O::none},
        };
        for (const Car &c : cars)
        {
            TyreMenu m = opened();
            m.set_available(c.mask, true);
            shows(m, O::medium, O::hard, O::soft, O::wet_entry);      // option off: as always, greyed out
            m.set_compound_layout(true);
            shows(m, c.up, c.left, c.right, c.down);
            m.set_available(pitmod::kAllCompounds, false);                    // list not known: as always
            shows(m, O::medium, O::hard, O::soft, O::wet_entry);
            m.set_available(0, true);
            shows(m, O::medium, O::hard, O::soft, O::wet_entry);
        }

        // Every possible list: each of the car's tyres can be picked, with the same direction twice, and no other one.
        for (uint32_t mask = 1; mask <= pitmod::kAllCompounds; ++mask)
        {
            uint32_t picked = 0;
            for (DPadDir first : {Up, Down, Left, Right})
                for (DPadDir second : {Up, Down, Left, Right})
                {
                    TyreMenu m = opened();
                    m.set_available(mask, true);
                    m.set_compound_layout(true);
                    m.press(first, 1100);
                    m.press(first, 1200);
                    if (m.state() == MenuState::wet_sub)
                    {
                        CHECK(first == Down);
                        m.press(second, 1300);
                        m.press(second, 1400);
                    }
                    if (m.has_confirmed())
                        picked |= compound_bit(m.confirmed());
                }
            CHECK(picked == mask);
        }
    }

    void layout_confirm()
    {
        TyreMenu m = opened();
        m.set_available(bits({Compound::soft, Compound::wet}), true);
        m.set_compound_layout(true);
        CHECK(press1(m, Down, 1050).type == Type::ignored && press1(m, Up, 1060).type == Type::ignored);
        CHECK(press1(m, Left, 1100).option == MenuOption::wet);
        CHECK(press1(m, Right, 1200).option == MenuOption::soft);     // moves, does not confirm
        CHECK(press1(m, Left, 1300).type == Type::highlight);
        const auto e = press1(m, Left, 1400);
        CHECK(e.type == Type::confirm && e.compound == Compound::wet);

        // The list comes in after the first press: the same direction now means another tyre and only highlights it.
        TyreMenu late = opened();
        late.set_compound_layout(true);
        CHECK(press1(late, Left, 1100).option == MenuOption::hard);
        late.set_available(bits({Compound::soft, Compound::wet}), true);
        const auto h = press1(late, Left, 1200);
        CHECK(h.type == Type::highlight && h.option == MenuOption::wet && !late.has_confirmed());
    }

    // What "each pit request starts with no tyre change" goes by.
    void new_request_once_per_request()
    {
        TyreMenu m;
        const auto step = [&m](bool requested, bool play, bool none, uint64_t t) {
            const auto ev = m.update({requested, play, true, none}, t);
            return ev.empty() || ev[0].type != Type::opened ? 0 : ev[0].new_request ? 2 : 1;
        };
        CHECK(step(false, true, true, 0) == 0);
        CHECK(step(true, true, false, 100) == 2);
        CHECK(step(true, false, false, 200) == 0 && step(true, true, false, 300) == 1);   // pause
        press1(m, Up, 400);
        press1(m, Up, 500);                               // Medium
        m.tick(3000);
        CHECK(step(false, true, false, 3100) == 0);       // the engineer took the request over
        CHECK(step(true, true, false, 3200) == 1);        // back to the driver: the Medium must stay
        CHECK(step(false, true, true, 3300) == 0);        // stop done or cancelled
        CHECK(step(true, true, false, 3400) == 2);
    }

    // 2026-12-13, 03:48: the menu stayed open after the stop and a pick landed on the next one.
    void closes_when_the_stop_is_done()
    {
        const auto at = [](bool requested, bool box, bool leaving, bool none = false, bool play = true) {
            TyreMenu::Inputs in{requested, play, true, none};
            in.in_box = box;
            in.leaving = leaving;
            return in;
        };
        TyreMenu m = opened();
        press1(m, Up, 1100);
        auto ev = m.update(at(true, true, false), 2000);                           // 2026-12-15: stopped in the box, nothing picked
        CHECK(ev.size() == 1 && ev[0].type == Type::closed && std::string_view(ev[0].reason) == "the car stopped in the box");
        CHECK(!m.open() && !m.armed() && !m.press(Up, 2100) && !m.has_confirmed());
        CHECK(m.update(at(true, true, false), 2500).empty() && !m.open());         // stays closed in the box
        CHECK(m.update(at(true, false, true), 3000).empty() && !m.open());         // and when the car leaves
        CHECK(m.update(at(true, false, true), 3200).empty());                      // the old request is still there
        CHECK(m.update(at(false, false, true), 3300).empty());                     // to the engineer and back
        CHECK(m.update(at(true, false, true), 3400).empty() && !m.open());
        CHECK(m.update(at(true, false, true, false, false), 3500).empty());        // a pause does not bring it back
        CHECK(m.update(at(true, false, true), 3600).empty() && !m.open());
        CHECK(m.update(at(true, false, false), 3700).empty() && !m.open());        // out of the pits
        CHECK(m.update(at(false, false, false), 3800).empty());                    // 04:04:59: straight to a drive-through
        ev = m.update(at(true, false, false), 3900);                               // asked again: a new request
        CHECK(ev.size() == 1 && ev[0].type == Type::opened && ev[0].new_request);

        TyreMenu c = opened();                                                     // cancelled while leaving, then a new one
        c.update(at(true, true, false), 2000);
        c.update(at(true, false, true), 3000);
        c.update(at(false, false, true, true), 3100);
        CHECK(has(c.update(at(true, false, true), 3200), Type::opened) && c.consuming());

        TyreMenu t = opened();                                                     // only driven through: the request stands
        CHECK(t.update(at(true, false, true), 2000).empty() && t.consuming());

        TyreMenu p = opened();                                                     // paused in the box and on again: stays closed
        CHECK(has(p.update(at(true, true, false), 2000), Type::closed));
        CHECK(p.update(at(true, true, false, false, false), 2100).empty());
        CHECK(p.update(at(true, true, false), 2200).empty() && !p.open());
        p.update(at(true, true, false, false, false), 2300);                       // paused, on again just outside
        CHECK(p.update(at(true, false, true), 2400).empty() && !p.open());

        TyreMenu q = opened();                                                     // paused in the pit lane, on again in the box
        q.update(at(true, false, false, false, false), 2000);
        CHECK(q.update(at(true, true, false), 2100).empty() && !q.open());

        TyreMenu x = opened();                                                     // the pit request cancelled in the pit lane
        CHECK(has(x.update(at(false, false, false), 2000), Type::closed) && !x.open());

        TyreMenu r = opened();                                                     // restarted in the box
        r.update(at(true, true, false), 2000);
        r.update(at(false, false, false, true, false), 2100);
        CHECK(has(r.update(at(true, false, false), 2200), Type::opened));

        TyreMenu s = opened();                                                     // the message of a pick finishes by itself
        press1(s, Up, 1100);
        press1(s, Up, 1150);
        CHECK(s.update(at(true, true, false), 1200).empty() && s.state() == MenuState::confirmed);   // picked just before the box
        CHECK(s.update(at(true, false, true), 1300).empty() && s.state() == MenuState::confirmed);
        CHECK(has(s.tick(1200 + TyreMenu::kConfirmMessageMs), Type::closed));
        CHECK(s.update(at(true, false, true), 4000).empty() && !s.open());
    }

    void presses_during_confirm_message_ignored()
    {
        TyreMenu m = opened();
        press1(m, Left, 1100);
        press1(m, Left, 1200);
        TyreMenu::Events ev;
        CHECK(!m.press(Up, 1300, &ev));
        CHECK(ev.empty() && m.confirmed() == Compound::hard && m.state() == MenuState::confirmed);
    }

    void greyed_option_ignored()
    {
        TyreMenu m = opened();
        m.set_available(pitmod::kAllCompounds & ~pitmod::compound_bit(Compound::soft));
        CHECK(!m.available(Compound::soft) && !m.option_available(MenuOption::soft));
        press1(m, Up, 1100);   // Medium highlighted
        auto e = press1(m, Right, 1200);
        CHECK(e.type == Type::ignored && e.option == MenuOption::soft);
        CHECK(m.highlighted() == MenuOption::medium);   // highlight unchanged
        e = press1(m, Right, 1300);   // pressing it twice never confirms
        CHECK(e.type == Type::ignored && !m.has_confirmed());
        // Wet entry is greyed when both wet compounds are missing.
        m.set_available(pitmod::compound_bit(Compound::medium));
        CHECK(!m.option_available(MenuOption::wet_entry));
        CHECK(press1(m, Down, 1400).type == Type::ignored);
        CHECK(press1(m, Down, 1500).type == Type::ignored);
        CHECK(m.state() == MenuState::main);
        // Only Wet missing: the entry and Intermediate work, Wet is ignored.
        m.set_available(pitmod::kAllCompounds & ~pitmod::compound_bit(Compound::wet));
        CHECK(m.option_available(MenuOption::wet_entry));
        press1(m, Down, 1600);
        CHECK(press1(m, Down, 1700).type == Type::wet_sub_open);
        CHECK(press1(m, Right, 1800).type == Type::ignored);
        CHECK(m.highlighted() == MenuOption::none);
        CHECK(press1(m, Left, 1900).type == Type::highlight);
        CHECK(press1(m, Left, 2000).type == Type::confirm && m.confirmed() == Compound::inter);
    }

    void presses_ignored_while_closed()
    {
        TyreMenu m;
        m.update(playing(false), 0);
        TyreMenu::Events ev;
        for (DPadDir d : {Up, Down, Left, Right})
            CHECK(!m.press(d, 100, &ev));
        CHECK(ev.empty() && !m.open() && !m.has_confirmed());
        // Nor while the game is paused with a pending request (menu never opened).
        m.update(paused(true), 200);
        CHECK(!m.open() && !m.press(Up, 300, &ev) && ev.empty());
        // Presses made while closed leave no state behind: the menu opens with nothing highlighted.
        auto opened_ev = m.update(playing(true), 400);
        CHECK(opened_ev.size() == 1 && m.highlighted() == MenuOption::none);
        CHECK(has(opened_ev, Type::opened));
    }

    void request_while_paused_opens_on_resume()
    {
        TyreMenu m;
        m.update(paused(false), 0);
        CHECK(m.update(paused(true), 16).empty());
        auto ev = m.update(playing(true), 32);
        CHECK(ev.size() == 1 && ev[0].type == Type::opened);
    }

    void names()
    {
        CHECK(std::string_view(pitmod::compound_name(Compound::inter)) == "Intermediate");
        CHECK(std::string_view(pitmod::menu_option_name(MenuOption::wet_entry)) == "Wet entry");
        CHECK(std::string_view(pitmod::menu_state_name(MenuState::wet_sub)) == "wet sub-menu");
        CHECK(TyreMenu::main_option(Up) == MenuOption::medium && TyreMenu::main_option(Left) == MenuOption::hard);
        CHECK(TyreMenu::main_option(Right) == MenuOption::soft && TyreMenu::main_option(Down) == MenuOption::wet_entry);
    }

    TyreMenu at_fuel(int finish, int rain, int capacity = 93)
    {
        TyreMenu m = opened();
        TyreMenu::FuelOptions f;
        f.ask = true;
        f.finish = finish;
        f.rain = rain;
        f.capacity = capacity;
        m.set_fuel_options(f);
        press1(m, Up, 1100);
        TyreMenu::Events ev;
        CHECK(m.press(Up, 1200, &ev));
        CHECK(ev.size() == 2 && ev[0].type == Type::confirm && ev[0].compound == Compound::medium && ev[1].type == Type::fuel_open);   // the tyre goes out at once
        CHECK(m.state() == MenuState::fuel && m.consuming() && m.highlighted() == MenuOption::none && !m.fuel_picked());
        return m;
    }

    void fuel_after_tyre()
    {
        for (const bool rain : {false, true})
        {
            TyreMenu m = at_fuel(57, 31);
            const DPadDir d = rain ? Left : Up;
            CHECK(press1(m, d, 1400).type == Type::highlight);
            const auto e = press1(m, d, 1600);
            CHECK(e.type == Type::fuel && e.litres == (rain ? 31 : 57) && e.fuel == (rain ? pitmod::FuelChoice::rain : pitmod::FuelChoice::finish));
            CHECK(m.state() == MenuState::confirmed && m.fuel_picked() && !m.consuming() && m.fuel_choice() == e.fuel && m.confirmed() == Compound::medium);
            CHECK(!m.press(d, 1700));
            CHECK(m.tick(3599).empty() && m.tick(3600).size() == 1 && !m.open());
            CHECK(m.update(playing(true), 4000).empty());      // stays closed until the next request
            m.update(playing(false), 5000);
            m.update(playing(true), 6000);
            CHECK(m.state() == MenuState::main && !m.fuel_picked() && m.fuel_choice() == pitmod::FuelChoice::finish);
        }
    }

    void fuel_own_amount()
    {
        TyreMenu m = at_fuel(57, -1);
        auto e = press1(m, Left, 1300);                        // no rain: not possible
        CHECK(e.type == Type::ignored && m.state() == MenuState::fuel);
        CHECK(press1(m, Down, 1350).type == Type::ignored);
        press1(m, Right, 1400);
        e = press1(m, Right, 1500);
        CHECK(e.type == Type::fuel_amount && e.litres == 57 && m.state() == MenuState::fuel_amount);
        CHECK(press1(m, Down, 1600).litres == 55 && press1(m, Down, 1700).litres == 50 && press1(m, Up, 1800).litres == 55);
        CHECK(press1(m, Left, 1900).type == Type::fuel_back && m.state() == MenuState::fuel);
        press1(m, Right, 2000);
        CHECK(press1(m, Right, 2100).litres == 57);
        CHECK(press1(m, Up, 2200).litres == 60);
        e = press1(m, Right, 2300);
        CHECK(e.type == Type::fuel && e.fuel == pitmod::FuelChoice::own && e.litres == 60 && m.fuel_litres() == 60);

        TyreMenu n = at_fuel(-1, -1);                          // practice: only the own amount, from 20 L
        CHECK(press1(n, Up, 1300).type == Type::ignored);
        press1(n, Right, 1400);
        CHECK(press1(n, Right, 1500).litres == 20);
        for (int i = 0; i < 4; ++i)
            press1(n, Down, 1600);
        CHECK(n.own_litres() == 0 && press1(n, Down, 1700).type == Type::ignored && n.own_litres() == 0);
        for (int i = 0; i < 18; ++i)
            press1(n, Up, 1800);
        CHECK(n.own_litres() == 90 && press1(n, Up, 1900).litres == 93 && press1(n, Up, 2000).type == Type::ignored);   // a full tank
        CHECK(press1(n, Down, 2100).litres == 90);
    }

    void fuel_ignored_or_interrupted()
    {
        TyreMenu m = at_fuel(57, 31);
        CHECK(m.tick(1200 + TyreMenu::kFuelMs - 1).empty());
        press1(m, Left, 9000);                                 // a press starts the time again
        CHECK(m.tick(9000 + TyreMenu::kFuelMs - 1).empty());
        const auto ev = m.tick(9000 + TyreMenu::kFuelMs);
        CHECK(ev.size() == 1 && ev[0].type == Type::closed && !m.open() && !m.fuel_picked());
        CHECK(m.update(playing(true), 30000).empty());

        TyreMenu c = at_fuel(57, 31);                          // request cleared, or driven into the box
        CHECK(has(c.update(playing(false), 1300), Type::closed) && !c.open());
        TyreMenu p = at_fuel(57, 31);                          // pause: closes and stays closed
        CHECK(has(p.update(paused(true), 1300), Type::closed) && p.update(playing(true), 1400).empty() && !p.open());

        TyreMenu w = at_fuel(-1, -1);                          // own amount on the screen, then nothing: it is set (test of 2026-12-13)
        press1(w, Right, 1300);
        press1(w, Right, 1400);
        for (int i = 0; i < 10; ++i)
            press1(w, Up, 1500 + static_cast<uint64_t>(i));
        CHECK(w.tick(1509 + TyreMenu::kFuelMs - 1).empty() && w.own_litres() == 70);
        const auto set = w.tick(1509 + TyreMenu::kFuelMs);
        CHECK(set.size() == 1 && set[0].type == Type::fuel && set[0].fuel == pitmod::FuelChoice::own && set[0].litres == 70 && w.fuel_litres() == 70);
        CHECK(has(w.tick(1509 + TyreMenu::kFuelMs + TyreMenu::kConfirmMessageMs), Type::closed) && !w.open());

        TyreMenu off = opened();                               // not asked for: as before
        TyreMenu::FuelOptions f;
        f.finish = 57;
        f.capacity = 93;
        off.set_fuel_options(f);
        press1(off, Up, 1100);
        CHECK(press1(off, Up, 1200).type == Type::confirm && off.state() == MenuState::confirmed);
    }

    // Extreme: only when the car has it, on Up in the wet sub-menu. Not offered while the car's list is not known.
    void extreme_in_the_wet_sub_menu()
    {
        TyreMenu m = opened();
        CHECK(!m.available(Compound::extreme));                 // list not known: the usual five
        press1(m, Down, 1100);
        press1(m, Down, 1200);
        CHECK(m.state() == MenuState::wet_sub && m.option_at(Up) == MenuOption::none);
        TyreMenu x = opened();
        x.set_available(pitmod::kAllCompounds, true);
        press1(x, Down, 1100);
        press1(x, Down, 1200);
        CHECK(x.option_at(Up) == MenuOption::extreme && x.option_at(Left) == MenuOption::inter && x.option_at(Right) == MenuOption::wet);
        CHECK(press1(x, Up, 1300).option == MenuOption::extreme);
        const auto e = press1(x, Up, 1400);
        CHECK(e.type == Type::confirm && e.compound == Compound::extreme && x.confirmed() == Compound::extreme);
        CHECK(std::string(pitmod::compound_name(Compound::extreme)) == "Extreme" && std::string(pitmod::menu_option_name(MenuOption::extreme)) == "Extreme");
        // By the car's tyres: Wet and Extreme only is two compounds (Right = Wet); with a dry one, the two wet ones share the sub-menu.
        CHECK(TyreMenu::car_option(bits({Compound::wet, Compound::extreme}), Right) == MenuOption::wet);
        CHECK(TyreMenu::car_option(bits({Compound::wet, Compound::extreme}), Left) == MenuOption::extreme);
        CHECK(TyreMenu::car_option(bits({Compound::soft, Compound::wet, Compound::extreme}), Down) == MenuOption::wet_entry);
        CHECK(TyreMenu::car_option(bits({Compound::soft, Compound::medium, Compound::extreme}), Down) == MenuOption::extreme);
        TyreMenu none = opened();
        none.set_available(bits({Compound::soft, Compound::medium}), true);
        CHECK(!none.option_available(MenuOption::wet_entry));
        none.set_available(bits({Compound::soft, Compound::extreme}), true);
        CHECK(none.option_available(MenuOption::wet_entry));
    }
}

    // v0.38.0: the driver's own layout wins over the normal one and over the layout by the car's tyres.
    void own_layout()
    {
        const MenuOption at[4] = {MenuOption::soft, MenuOption::none, MenuOption::wet_entry, MenuOption::hard};   // up, down, left, right
        TyreMenu m = opened();
        m.set_available(pitmod::kAllCompounds & ~pitmod::compound_bit(Compound::extreme), true);
        m.set_compound_layout(true);
        m.set_custom_layout(true, at);
        CHECK(m.custom_layout());
        CHECK(m.option_at(Up) == MenuOption::soft && m.option_at(Down) == MenuOption::none);
        CHECK(m.option_at(Left) == MenuOption::wet_entry && m.option_at(Right) == MenuOption::hard);
        // Nothing on Down: ignored. Left, Left opens the wet sub-menu, which is the usual one.
        TyreMenu::Events ev;
        CHECK(m.press(Down, 1100, &ev) && has(ev, Type::ignored));
        CHECK(press1(m, Left, 1200).type == Type::highlight);
        CHECK(press1(m, Left, 1300).type == Type::wet_sub_open);
        CHECK(m.option_at(Left) == MenuOption::inter && m.option_at(Down) == MenuOption::back);
        CHECK(press1(m, Down, 1400).type == Type::wet_sub_back);
        // Up, Up: Soft.
        CHECK(press1(m, Up, 1500).type == Type::highlight);
        const auto e = press1(m, Up, 1600);
        CHECK(e.type == Type::confirm && e.compound == Compound::soft);

        // A tyre the car has not got: dimmed and ignored.
        TyreMenu g = opened();
        const MenuOption ex[4] = {MenuOption::extreme, MenuOption::medium, MenuOption::hard, MenuOption::soft};
        g.set_custom_layout(true, ex);
        g.set_available(pitmod::kUsualCompounds, true);
        CHECK(g.option_at(Up) == MenuOption::extreme && !g.option_available(MenuOption::extreme));
        ev.clear();
        CHECK(g.press(Up, 1100, &ev) && has(ev, Type::ignored) && g.highlighted() == MenuOption::none);

        // Off again: the normal menu. Options that can't be in the main view become nothing.
        g.set_custom_layout(false, ex);
        CHECK(g.option_at(Up) == MenuOption::medium);
        const MenuOption bad[4] = {MenuOption::back, MenuOption::fuel_own, MenuOption::hard, MenuOption::more};
        g.set_custom_layout(true, bad);
        CHECK(g.option_at(Up) == MenuOption::none && g.option_at(Down) == MenuOption::none && g.option_at(Right) == MenuOption::none);
        CHECK(g.option_at(Left) == MenuOption::hard);

        // The ReShade.ini words go both ways.
        for (const MenuOption c : TyreMenu::kCustomChoices)
        {
            MenuOption back = MenuOption::back;
            CHECK(TyreMenu::custom_from_key(TyreMenu::custom_key(c), &back) && back == c);
        }
        MenuOption out = MenuOption::hard;
        CHECK(!TyreMenu::custom_from_key("Ultra", &out) && !TyreMenu::custom_from_key(nullptr, &out) && out == MenuOption::hard);
        CHECK(std::string_view(TyreMenu::custom_label(MenuOption::wet_entry)) == "Wet tyres (sub-menu)");
    }

    // v0.39.0: the presets, editing a layout, and its ReShade.ini text.
    void layout_presets()
    {
        using pitmod::LayoutPreset;
        using pitmod::TyreLayout;
        const TyreLayout cross = TyreLayout::make(LayoutPreset::cross);
        CHECK(cross.count == 4 && cross.preset == LayoutPreset::cross && cross.any_dir());
        CHECK(cross.box[cross.box_at_dir(Up)].option == MenuOption::medium && cross.box[cross.box_at_dir(Down)].option == MenuOption::wet_entry);
        CHECK(cross.box[cross.box_at_dir(Left)].option == MenuOption::hard && cross.box[cross.box_at_dir(Right)].option == MenuOption::soft);
        // The row: a box for each tyre the car has, and it follows the car.
        const TyreLayout row = TyreLayout::make(LayoutPreset::row);
        CHECK(row.count == 5 && !row.any_dir() && row.box[0].option == MenuOption::soft && row.box[4].option == MenuOption::wet && row.box[4].x == 4);
        const uint32_t two = pitmod::compound_bit(Compound::soft) | pitmod::compound_bit(Compound::wet);
        CHECK(row.for_car(two).count == 2 && row.for_car(two).box[1].option == MenuOption::wet);
        CHECK(row.for_car(pitmod::kAllCompounds).count == 6 && row.for_car(0).count == 5);
        CHECK(cross.for_car(two) == cross);
        const TyreLayout c = TyreLayout::make(LayoutPreset::two_two);
        CHECK(c.count == 4 && c.box[c.box_at_dir(Up)].option == MenuOption::medium && c.box[c.box_at_dir(Up)].x == 0 && c.box[c.box_at_dir(Up)].y == 0);
        const TyreLayout d = TyreLayout::make(LayoutPreset::six);
        CHECK(d.count == 6 && !d.any_dir() && d.find(MenuOption::extreme) == 5 && d.find(MenuOption::none) == -1);
        CHECK(TyreLayout::make(LayoutPreset::custom).preset == LayoutPreset::cross);

        // A tyre or a direction is never in two boxes: they swap.
        TyreLayout l = cross;
        l.set_option(0, MenuOption::soft);
        CHECK(l.box[0].option == MenuOption::soft && l.box[1].option == MenuOption::medium && l.preset == LayoutPreset::cross);
        l.set_option(0, MenuOption::none);
        l.set_option(1, MenuOption::none);
        CHECK(l.box[0].option == MenuOption::none && l.box[1].option == MenuOption::none);
        l.set_option(2, MenuOption::back);                   // not a choice: nothing
        CHECK(l.box[2].option == MenuOption::wet_entry);
        l.set_dir(0, 1);                                    // Up box gets Down, the Down box gets Up
        CHECK(l.box[0].dir == 1 && l.box[2].dir == 0);
        l.set_dir(0, -1);
        CHECK(l.box[0].dir == -1 && l.box_at_dir(Down) == -1);
        TyreLayout r = row;
        r.set_option(0, MenuOption::extreme);
        CHECK(r.preset == LayoutPreset::custom);              // a row with a tyre of the driver's own no longer follows the car

        // Moving: snapped, on the area, not on another box; then custom.
        TyreLayout m = cross;
        CHECK(!m.move(0, 2.1f, 1.1f));                        // onto the Right box
        CHECK(m.preset == LayoutPreset::cross);
        CHECK(m.move(0, 3.13f, 0.4f) && m.box[0].x == 3.25f && m.box[0].y == 0.5f && m.preset == LayoutPreset::custom);
        CHECK(m.move(0, 99.0f, -4.0f) && m.box[0].x == TyreLayout::kMaxX && m.box[0].y == 0.0f);
        CHECK(!m.move(0, TyreLayout::kMaxX, 0.0f) && !m.move(9, 1, 1));
        float x0, y0, x1, y1;
        m.bounds(&x0, &y0, &x1, &y1);
        CHECK(x0 == 0 && y0 == 1 - 1 && x1 == TyreLayout::kMaxX + 1 && y1 == 3);

        // The text goes both ways; bad text changes nothing.
        TyreLayout t;
        CHECK(t.set_text(m.text()) && t.count == m.count);
        for (int i = 0; i < m.count; ++i)
            CHECK(t.box[i] == m.box[i]);
        CHECK(cross.text() == "Medium 1 0 Up; Soft 2 1 Right; WetMenu 1 2 Down; Hard 0 1 Left");
        const TyreLayout before = t;
        CHECK(!t.set_text("") && !t.set_text("Ultra 1 1 Up") && !t.set_text("Soft 1 1 Sideways") && !t.set_text("Soft 9 1 -") && !t.set_text("Soft 1 1 - x"));
        CHECK(!t.set_text("Soft 0 0 -; Hard 1 0 -; Wet 2 0 -; Medium 3 0 -; Intermediate 4 0 -; Extreme 5 0 -; None 0 1 -"));
        CHECK(t == before);
        CHECK(t.set_text("Soft 0 0 Up; Soft 1 0 Up") && t.count == 2 && t.box[1].option == MenuOption::none && t.box[1].dir == -1);

        pitmod::LayoutPreset p = LayoutPreset::cross;
        for (int i = 0; i < pitmod::kLayoutPresets; ++i)
            CHECK(pitmod::layout_preset_from_key(pitmod::layout_preset_key(static_cast<LayoutPreset>(i)), &p) && p == static_cast<LayoutPreset>(i));
        CHECK(!pitmod::layout_preset_from_key("Diamond", &p) && !pitmod::layout_preset_from_key(nullptr, &p));
    }

    // v0.39.0: box buttons, Move right / Move left, Confirm, and double press on or off.
    void box_buttons_and_knob()
    {
        using pitmod::LayoutPreset;
        using pitmod::TyreLayout;
        using Input = TyreMenu::Event::Input;
        TyreMenu m = opened();
        m.set_layout(true, TyreLayout::make(LayoutPreset::six));
        m.set_available(pitmod::kUsualCompounds, true);       // no Extreme: box 6 is dimmed
        TyreMenu::Events ev;
        // Box 2 (Medium): first press lights it, the same again picks it.
        CHECK(m.press_box(1, 1100, &ev) && ev.back().type == Type::highlight && ev.back().box == 1 && ev.back().input == Input::box);
        CHECK(m.highlighted() == MenuOption::medium);
        ev.clear();
        CHECK(m.press_box(1, 1200, &ev) && ev.back().type == Type::confirm && ev.back().compound == Compound::medium && ev.back().box == 1);

        TyreMenu n = opened();
        n.set_layout(true, TyreLayout::make(LayoutPreset::six));
        n.set_available(pitmod::kUsualCompounds, true);
        ev.clear();
        CHECK(n.press_box(5, 1100, &ev) && ev.back().type == Type::ignored && n.highlighted() == MenuOption::none);   // Extreme: not on this car
        ev.clear();
        CHECK(n.press_box(7, 1100, &ev) && ev.back().type == Type::ignored);   // no such box
        // A knob: Move right from nothing lights the first, Move left goes round backwards, past the dimmed Extreme.
        CHECK(n.step(1, 1200) && n.highlighted() == MenuOption::soft);
        CHECK(n.step(-1, 1300) && n.highlighted() == MenuOption::wet);
        CHECK(n.step(1, 1400) && n.highlighted() == MenuOption::soft);
        CHECK(n.step(1, 1500) && n.highlighted() == MenuOption::medium);
        ev.clear();
        CHECK(n.confirm(1600, &ev) && ev.back().type == Type::confirm && ev.back().compound == Compound::medium && ev.back().input == Input::confirm);
        // A box button after Move right on the same box also picks it (it is lit already).
        TyreMenu k = opened();
        k.set_layout(true, TyreLayout::make(LayoutPreset::six));
        k.step(1, 1100);
        ev.clear();
        CHECK(k.press_box(0, 1200, &ev) && ev.back().type == Type::confirm && ev.back().compound == Compound::soft);
        // Confirm with nothing lit: ignored.
        TyreMenu z = opened();
        ev.clear();
        CHECK(z.confirm(1100, &ev) && ev.back().type == Type::ignored && z.state() == MenuState::main);
        // No box with a direction: Left / Right move, Up picks, Down does nothing.
        TyreMenu r = opened();
        r.set_layout(true, TyreLayout::make(LayoutPreset::row));
        CHECK(r.press(Right, 1100) && r.highlighted() == MenuOption::soft);
        CHECK(r.press(Right, 1200) && r.highlighted() == MenuOption::medium);
        CHECK(r.press(Left, 1300) && r.highlighted() == MenuOption::soft);
        ev.clear();
        CHECK(r.press(Down, 1400, &ev) && ev.back().type == Type::ignored);
        ev.clear();
        CHECK(r.press(Up, 1500, &ev) && ev.back().type == Type::confirm && ev.back().compound == Compound::soft);
        // The 2 + 2 answers to the D-pad like the cross.
        TyreMenu c = opened();
        c.set_layout(true, TyreLayout::make(LayoutPreset::two_two));
        CHECK(c.option_at(Up) == MenuOption::medium && c.option_at(Right) == MenuOption::soft && c.option_at(Down) == MenuOption::wet_entry);
        // Box buttons do nothing in the wet sub-menu or with the own layout off; Move right and Confirm work there.
        c.press(Down, 1100);
        c.press(Down, 1200);
        CHECK(c.state() == MenuState::wet_sub);
        ev.clear();
        CHECK(c.press_box(0, 1300, &ev) && ev.back().type == Type::ignored && c.state() == MenuState::wet_sub);
        CHECK(c.step(1, 1400) && c.highlighted() == MenuOption::wet);          // round: Up (no Extreme), Right Wet, Down Back, Left Inter
        CHECK(c.step(1, 1500) && c.highlighted() == MenuOption::back);
        ev.clear();
        CHECK(c.confirm(1600, &ev) && ev.back().type == Type::wet_sub_back && c.state() == MenuState::main);
        TyreMenu off = opened();
        ev.clear();
        CHECK(off.press_box(0, 1100, &ev) && ev.back().type == Type::ignored);
        // The usual cross: Move right goes Up, Right, Down, Left.
        CHECK(off.step(1, 1200) && off.highlighted() == MenuOption::medium);
        CHECK(off.step(1, 1300) && off.highlighted() == MenuOption::soft);
        CHECK(off.step(1, 1400) && off.highlighted() == MenuOption::wet_entry);
        CHECK(off.step(1, 1500) && off.highlighted() == MenuOption::hard);
        // Closed: nothing taken.
        TyreMenu shut;
        CHECK(!shut.press_box(0, 1) && !shut.step(1, 1) && !shut.confirm(1));
    }

    // v0.39.0: "Double press to confirm" off: one press picks, in the default cross too.
    void one_press()
    {
        TyreMenu m = opened();
        CHECK(m.double_press());
        m.set_double_press(false);
        TyreMenu::Events ev;
        CHECK(m.press(Left, 1100, &ev) && ev.back().type == Type::confirm && ev.back().compound == Compound::hard);
        TyreMenu w = opened();
        w.set_double_press(false);
        CHECK(press1(w, Down, 1100).type == Type::wet_sub_open);
        ev.clear();
        CHECK(w.press(Right, 1200, &ev) && ev.back().type == Type::confirm && ev.back().compound == Compound::wet);
        // Move right still only lights; Confirm picks.
        TyreMenu k = opened();
        k.set_double_press(false);
        ev.clear();
        CHECK(k.step(1, 1100, &ev) && ev.back().type == Type::highlight && k.state() == MenuState::main);
        ev.clear();
        CHECK(k.confirm(1200, &ev) && ev.back().type == Type::confirm && ev.back().compound == Compound::medium);
        // The fuel question after the tyre: one press too.
        TyreMenu f = opened();
        f.set_double_press(false);
        TyreMenu::FuelOptions o;
        o.ask = true;
        o.finish = 30;
        o.capacity = 100;
        f.set_fuel_options(o);
        f.press(Up, 1100);
        CHECK(f.state() == MenuState::fuel);
        ev.clear();
        CHECK(f.press(Up, 1200, &ev) && ev.back().type == Type::fuel && ev.back().litres == 30);
    }

    // v1.1.15: the fuel once per pit request, without a tyre pick.
    void fuel_request()
    {
        using R = pitmod::FuelRequest;
        R::Inputs none;
        none.active = none.ready = none.playing = none.no_request = true;
        none.litres = 40;
        R::Inputs asked = none;
        asked.no_request = false;
        asked.requested = true;
        R::Inputs box = asked, out = asked;
        box.in_box = true;
        out.leaving = true;
        auto with = [](R::Inputs i, bool R::Inputs::*what, bool value) { i.*what = value; return i; };
        {
            R r;
            CHECK(!r.update(none) && r.update(asked) && !r.update(asked));           // once
            CHECK(!r.update(none) && r.update(asked));                               // asked again
            CHECK(!r.update(box) && !r.update(out) && !r.update(asked));             // the stop, and its request still there on the track
            CHECK(!r.update(none) && r.update(asked));                               // the next stop
        }
        {
            R r;                                                                     // 27 Dec, Spielberg: low on fuel, the game makes it its engineer's request: once
            const R::Inputs engineer = with(asked, &R::Inputs::requested, false);
            CHECK(!r.update(none) && r.update(asked) && !r.update(engineer) && !r.update(asked) && !r.update(engineer));
            CHECK(!r.update(with(engineer, &R::Inputs::in_box, true)) && !r.update(with(engineer, &R::Inputs::leaving, true)) && !r.update(engineer));
            CHECK(!r.update(none) && r.update(asked));
        }
        {
            R r;                                                                     // waits for the connection, the game and the litres
            CHECK(!r.update(with(asked, &R::Inputs::ready, false)) && !r.update(with(asked, &R::Inputs::playing, false)));
            R::Inputs unknown = asked;
            unknown.litres = -1;
            CHECK(!r.update(unknown) && r.update(asked));
        }
        {
            R r;                                                                     // too late in the box
            CHECK(!r.update(with(asked, &R::Inputs::ready, false)) && !r.update(box) && !r.update(out) && !r.update(asked));
        }
        {
            R r;                                                                     // a tyre pick took the fuel with it
            CHECK(!r.update(with(asked, &R::Inputs::ready, false)));
            r.sent();
            CHECK(!r.update(asked) && !r.update(none) && r.update(asked));
        }
        {
            R r;                                                                     // off: nothing; switched on during the request: now
            CHECK(!r.update(with(asked, &R::Inputs::active, false)) && r.update(asked));
        }
        {
            R r;                                                                     // after the stop another schedule, then a new request
            R::Inputs other = with(asked, &R::Inputs::requested, false);
            CHECK(r.update(asked) && !r.update(box) && !r.update(out) && !r.update(other) && r.update(asked));
        }
    }

    // v0.49.1: "no tyre change" once after every stop, only back on the track with no pit request and the game playing.
    void after_stop()
    {
        using pitmod::AfterStop;
        auto at = [](bool in_box, bool on_track, bool no_request, bool playing = true, bool active = true) {
            AfterStop::Inputs i;
            i.active = active;
            i.in_box = in_box;
            i.on_track = on_track;
            i.no_request = no_request;
            i.playing = playing;
            return i;
        };
        {
            AfterStop a;
            CHECK(!a.update(at(false, true, true)));        // driving, never stopped: nothing
            CHECK(!a.update(at(false, false, false)));      // in the pit lane with a request
            CHECK(!a.update(at(true, false, false)));       // in the box
            CHECK(!a.update(at(true, false, false)));
            CHECK(!a.update(at(false, false, false)));      // driving out, the old request still there
            CHECK(a.due());
            CHECK(!a.update(at(false, true, false)));       // on the track, request not cleared yet
            CHECK(!a.update(at(false, true, true, false))); // paused
            CHECK(a.update(at(false, true, true)));         // now, once
            CHECK(!a.update(at(false, true, true)));
            CHECK(!a.due());
        }
        {
            AfterStop a;                                    // a drive-in without a request (the crash stop) counts too
            CHECK(!a.update(at(false, false, true)));
            CHECK(!a.update(at(true, false, true)));
            CHECK(!a.update(at(false, false, true)));
            CHECK(a.update(at(false, true, true)));
        }
        {
            AfterStop a;                                    // session over in the box: forgotten
            CHECK(!a.update(at(true, false, true)));
            CHECK(!a.update(at(false, true, true, true, false)));
            CHECK(!a.due());
            CHECK(!a.update(at(false, true, true)));
        }
    }

int main()
{
    after_stop();
    fuel_request();
    fuel_after_tyre();
    fuel_own_amount();
    fuel_ignored_or_interrupted();
    struct Test { const char *name; void (*fn)(); };
    const Test tests[] = {
        {"opens on pit request", opens_on_pit_request},
        {"confirm Medium (Up, Up)", confirm_medium},
        {"confirm Hard (Left, Left)", confirm_hard},
        {"confirm Soft (Right, Right)", confirm_soft},
        {"highlight moves", highlight_moves},
        {"wet sub-menu: Intermediate", wet_sub_inter},
        {"wet sub-menu: Wet", wet_sub_wet},
        {"wet sub-menu: highlight moves, Up ignored", wet_sub_highlight_moves_and_up_ignored},
        {"wet sub-menu: back", wet_sub_back},
        {"cancel by pit request clear", cancel_by_pit_request_clear},
        {"pause closes, resume reopens", pause_closes_and_resume_reopens},
        {"guard passive closes", guard_passive_closes},
        {"pause during confirm message", pause_during_confirm_message},
        {"no reopen after confirm", no_reopen_after_confirm},
        {"confirm message survives request clear", confirm_message_survives_request_clear},
        {"layout by the car's tyres", layout_by_the_cars_tyres},
        {"layout: confirm", layout_confirm},
        {"new request once per request", new_request_once_per_request},
        {"closes when the stop is done", closes_when_the_stop_is_done},
        {"presses during confirm message ignored", presses_during_confirm_message_ignored},
        {"greyed option ignored", greyed_option_ignored},
        {"presses ignored while closed", presses_ignored_while_closed},
        {"request while paused opens on resume", request_while_paused_opens_on_resume},
        {"names", names},
        {"Extreme in the wet sub-menu", extreme_in_the_wet_sub_menu},
        {"own layout", own_layout},
        {"layout presets", layout_presets},
        {"box buttons and knob", box_buttons_and_knob},
        {"one press", one_press},
    };
    for (const Test &t : tests)
    {
        const int before = g_failed;
        t.fn();
        std::printf("%s %s\n", g_failed == before ? "PASS" : "FAIL", t.name);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
