// Offline tests for src/wheel_layout: which buttons do what, picking them, and whose press a pit button press is.

#include "wheel_layout.h"

#include <cstdio>
#include <initializer_list>
#include <string>
#include <string_view>

#include "dpad_input.h"

using namespace pitmod;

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

    constexpr uint32_t kMoza = 0x346E0005, kG29 = 0x046DC24F, kBox = 0x12345678, kSony = 0x054C0CE6;
    const DeviceButtons kEs = Binds::es_layout().on(kMoza);

    InputState held(std::initializer_list<int> buttons)
    {
        InputState s;
        for (int b : buttons)
            s.buttons[static_cast<size_t>(b - 1)] = true;
        return s;
    }

    void binds()
    {
        const Binds d = Binds::es_layout();
        CHECK((kEs == DeviceButtons{{{5, 0}, {7, 0}, {8, 0}, {6, 0}, {36, 0}}}) && d.uses(kMoza) && !d.uses(kG29) && d.on(kG29) == DeviceButtons{});
        CHECK(is_known_wheel(kMoza) && !is_known_wheel(kG29) && is_controller(kSony) && !is_controller(kMoza) && device_id(0x346E, 5) == kMoza);
        CHECK(d.text(0) == "346E:0005/5 -" && d.text(kPitAction) == "346E:0005/36 -" && Binds{}.text(2) == "- -");
        Binds b;
        for (int a = 0; a < kActions; ++a)
            CHECK(b.set_text(a, d.text(a)));
        CHECK(b == d && b.set_text(0, "- 1234:5678/128") && b.text(0) == "- 1234:5678/128" && b.on(kBox)[0][1] == 128 && b.on(kMoza)[0][0] == 0);
        CHECK(b.set_text(0, "346e:0005/5") && b.text(0) == "346E:0005/5 -" && b.set_text(0, "- -") && b.text(0) == "- -");
        const Binds before = b;
        for (const char *bad : {"", "5", "346E:0005", "346E:0005/", "346E:0005/0", "346E:0005/129", "346E:0005/-1", "346E:0005/5x", "x -", "- - -", "054C:0CE6/1"})
            CHECK(!b.set_text(0, bad) && b == before);
        CHECK(b.set_text(kPitAction, "346E:0005/4 -") && b.set_text(0, "346E:0005/1 046D:C24F/4"));      // any button
        b = d;
        CHECK(b.set_text(1, "346E:0005/5 346E:0005/7"));
        b.drop_doubles();
        CHECK(b.text(0) == "346E:0005/5 -" && b.text(1) == "- 346E:0005/7" && b.text(2) == d.text(2));
    }

    void picking()
    {
        using S = BindPicker::State;
        InputTrack moza, box, pad;
        Binds b = Binds::es_layout();
        BindPicker p;
        uint64_t t = 1000;
        const auto devices = [&] { return std::vector<BindPicker::Device>{{kMoza, &moza}, {kBox, &box}, {kSony, &pad}}; };
        const auto step = [&] { t += 10; return p.update(t, devices(), &b); };
        const auto press = [&](InputTrack &on, std::initializer_list<int> buttons) { on.update(held(buttons), t); return step(); };
        for (InputTrack *x : {&moza, &box, &pad})
            x->update({}, t);
        press(box, {9});                                     // a switch that is always on
        CHECK(!press(moza, {12}) && p.state() == S::idle && !p.blocks() && b == Binds::es_layout());
        moza.update({}, t);

        // A button box for Up, second place. Nothing but a new press counts.
        p.start(0, 1, t);
        CHECK(p.is(0, 1) && !p.is(0, 0) && p.blocks() && p.seconds_left(t) == 5);
        CHECK(!step() && !step() && p.state() == S::waiting);
        CHECK((press(box, {9, 3}) && p.action() == 0 && p.found() == Bind{kBox, 3} && p.state() == S::idle && b.text(0) == "346E:0005/5 1234:5678/3" && p.blocks()));
        CHECK(!step() && p.blocks() && !press(box, {9}) && !p.blocks());     // until it is let go
        // Over before we look again.
        p.start(1, 0, t);
        step();
        moza.update(held({20}), t);
        moza.update({}, t);
        CHECK(step() && b.text(1) == "346E:0005/20 -");
        step();
        CHECK(!p.blocks());

        // Two at once, and a controller: still waiting. Then a good one.
        p.start(1, 0, t);
        step();
        CHECK(!press(moza, {21, 22}) && p.state() == S::waiting && !p.message().empty());
        press(moza, {});
        CHECK(!press(pad, {1}) && p.state() == S::waiting && b.text(1) == "346E:0005/20 -");
        press(moza, {});
        CHECK(press(moza, {7}) && b.text(1) == "346E:0005/7 -" && p.message().empty());
        press(moza, {});
        // The same again changes nothing.
        p.start(1, 0, t);
        step();
        CHECK(!press(moza, {7}) && p.state() == S::idle && b.text(1) == "346E:0005/7 -");
        press(moza, {});

        // v0.28.2: a button that is on another box moves here at once, with a note and no question.
        const Binds before = b;
        p.start(2, 0, t);
        step();
        CHECK(press(moza, {6}) && p.state() == S::idle && p.message().empty() && b.text(2) == "346E:0005/6 -" && b.text(3) == "- -");
        CHECK(p.note() == "Button 6 was on Right, now moved to Left. Right has no button now.");
        press(moza, {});
        // Already on this box, in this place or the other one: nothing changes.
        Binds now = b;
        p.start(2, 1, t);
        step();
        CHECK(!press(moza, {6}) && p.state() == S::idle && b == now && p.note() == "Left already uses Button 6.");
        press(moza, {});
        p.start(2, 0, t);
        step();
        CHECK(!press(moza, {6}) && b == now && p.note() == "Left already uses Button 6.");
        press(moza, {});
        // The box it leaves still has its second button: no "has no button now".
        p.start(kPitAction, 0, t);
        step();
        CHECK(press(moza, {5}) && b.text(kPitAction) == "346E:0005/5 -" && b.text(0) == "- 1234:5678/3");
        CHECK(p.note() == "Button 5 was on Up, now moved to Pit button.");
        press(moza, {});
        p.start(1, 1, t);
        step();
        CHECK(press(box, {9, 3}) && b.text(0) == "- -" && b.text(1) == "346E:0005/7 1234:5678/3");
        CHECK(p.note() == "Button 3 was on Up (second), now moved to Down (second). Up has no button now.");
        press(box, {9});
        // A refused press while it waits, then a good one: it takes that one.
        b = before;
        p.start(2, 0, t);
        step();
        CHECK(!press(pad, {2}) && p.state() == S::waiting && b == before);
        press(pad, {});
        CHECK(press(moza, {23}) && p.state() == S::idle && p.note().empty() && b.text(2) == "346E:0005/23 -");
        press(moza, {});
        // A new start, or cancel, forgets the note.
        p.start(2, 0, t);
        CHECK(p.note().empty());
        p.cancel();
        CHECK(b.set_text(2, "346E:0005/6 -") && b.set_text(3, "346E:0005/8 -"));

        // Nobody presses: after 5 seconds it is over.
        p.start(3, 1, t);
        step();
        t += BindPicker::kWaitMs;
        CHECK(!step() && p.state() == S::idle && !p.blocks() && !p.message().empty() && p.seconds_left(t) == 0);
        CHECK(!press(box, {9, 4}) && b.text(3) == "346E:0005/8 -");

        // A device that comes in the middle, with presses from before.
        InputTrack late;
        late.update({}, t);
        late.update(held({11}), t);
        p.start(3, 1, t);
        step();
        auto all = devices();
        all.push_back({kG29, &late});
        CHECK(!p.update(t, all, &b));
        late.update({}, t);
        late.update(held({12}), t);
        CHECK(p.update(t, all, &b) && b.text(3) == "346E:0005/8 046D:C24F/12" && p.blocks());
        CHECK(!p.update(t, devices(), &b) && !p.blocks());   // unplugged while held
    }

    void buttons()
    {
        InputTrack t;
        WheelButtons w;
        t.update(held({5, 36}), 1000);
        auto o = w.update(t, kEs);
        CHECK(o.menu == kDPadBitUp && !o.pit);               // held from before
        t.update({}, 1010);
        CHECK(w.update(t, kEs).menu == 0);
        const struct { int button; uint32_t bit; } dirs[4] = {{5, kDPadBitUp}, {7, kDPadBitDown}, {8, kDPadBitLeft}, {6, kDPadBitRight}};
        for (const auto &d : dirs)
        {
            t.update(held({d.button}), 1100);
            o = w.update(t, kEs);
            CHECK(o.menu == d.bit && !o.pit && w.update(t, kEs).menu == d.bit);
            t.update({}, 1110);
            CHECK(w.update(t, kEs).menu == 0);
        }
        // Over before the next frame.
        t.update(held({36, 7}), 1200);
        t.update({}, 1204);
        o = w.update(t, kEs);
        CHECK(o.pit && o.menu == kDPadBitDown);
        o = w.update(t, kEs);
        CHECK(!o.pit && o.menu == 0);
        // One press as long as it is held.
        t.update(held({36}), 1300);
        CHECK(w.update(t, kEs).pit && !w.update(t, kEs).pit);
        // All other buttons do nothing, above all the right stick and the paddles.
        t.update({}, 1400);
        w.update(t, kEs);
        for (int b = 1; b <= kMaxButtons; ++b)
            if (b != 5 && b != 6 && b != 7 && b != 8 && b != 36)
            {
                t.update(held({b}), 1500);
                o = w.update(t, kEs);
                CHECK(o.menu == 0 && !o.pit);
            }
        // The wheel was gone, and comes back with the button down.
        t.reset();
        t.update(held({36}), 2000);
        CHECK(!w.update(t, kEs).pit);
        t.update({}, 2010);
        t.update(held({36}), 2020);
        CHECK(w.update(t, kEs).pit);
        // Another layout: presses from before do not count for it.
        t.update(held({34}), 2100);
        CHECK((!w.update(t, DeviceButtons{{{5, 0}, {7, 0}, {8, 0}, {6, 0}, {34, 0}}}).pit));
        CHECK(w.update(t, DeviceButtons{}).menu == 0);
        // Two places for one action.
        const DeviceButtons two = {{{5, 50}, {0, 0}, {0, 0}, {0, 0}, {36, 51}}};
        t.update({}, 2200);
        w.update(t, two);
        t.update(held({50, 51}), 2210);
        o = w.update(t, two);
        CHECK(o.menu == kDPadBitUp && o.pit);
    }

    // v0.39.0: Confirm, Move right, Move left and the box buttons count every press, also several between two looks (a knob).
    void knob_and_boxes()
    {
        CHECK(std::string_view(kActionNames[kConfirmAction]) == "Confirm" && std::string_view(kActionNames[kBoxAction + 5]) == "Box 6");
        DeviceButtons b{};
        b[kConfirmAction][0] = 20;
        b[kDamageAction][0] = 41;
        b[kMoveRightAction][0] = 21;
        b[kMoveLeftAction][0] = 22;
        b[kBoxAction + 1][1] = 40;
        InputTrack t;
        WheelButtons w;
        t.update(held({20}), 1000);
        auto o = w.update(t, b);
        CHECK(o.count[kConfirmAction] == 0 && o.menu == 0);  // held from before
        t.update({}, 1010);
        w.update(t, b);
        for (uint64_t now = 1100; now < 1160; now += 20)     // three clicks of the knob before the next look
        {
            t.update(held({21}), now);
            t.update({}, now + 5);
        }
        t.update(held({40, 22, 41}), 1200);
        o = w.update(t, b);
        CHECK(o.count[kMoveRightAction] == 3 && o.count[kMoveLeftAction] == 1 && o.count[kBoxAction + 1] == 1 && o.count[kConfirmAction] == 0 && o.count[kDamageAction] == 1);
        CHECK(o.menu == 0 && !o.pit);
        o = w.update(t, b);
        CHECK(o.count[kMoveRightAction] == 0 && o.count[kMoveLeftAction] == 0 && o.count[kBoxAction + 1] == 0);   // held: one press
        // A button on a box moves over from Confirm, with the usual note.
        Binds binds;
        binds.slot[kConfirmAction][0] = {kMoza, 9};
        BindPicker p;
        InputTrack moza;
        moza.update({}, 1);
        p.start(kBoxAction, 0, 2000);
        const std::vector<BindPicker::Device> devices = {{kMoza, &moza}};
        CHECK(!p.update(2000, devices, &binds));
        moza.update(held({9}), 2010);
        CHECK(p.update(2010, devices, &binds) && binds.slot[kBoxAction][0] == (Bind{kMoza, 9}) && binds.slot[kConfirmAction][0].button == 0);
        CHECK(p.note() == "Button 9 was on Confirm, now moved to Box 1. Confirm has no button now.");
        // v0.40.0: nothing is bound by default, on any wheel: no one gets another driver's buttons.
        const Binds d = Binds::defaults();
        CHECK(d == Binds{} && !d.uses(kMoza) && !d.uses(kG29));
        for (int a = 0; a < kActions; ++a)
            CHECK(d.text(a) == "- -");
        const Binds es = Binds::es_layout();
        for (int a = kWizardActions; a < kActions; ++a)
            CHECK(es.text(a) == "- -");
    }

    // The menu's own press detection behind it: a press of the cross is one press.
    void one_press()
    {
        InputTrack t;
        WheelButtons w;
        DPadInput d;
        t.update({}, 1);
        int presses = 0;
        for (uint64_t now = 1000; now < 1400; now += 16)
        {
            t.update(now >= 1100 && now < 1250 ? held({8}) : held({}), now);
            const auto p = d.update(w.update(t, kEs).menu, now);
            presses += p.count;
            CHECK(p.count == 0 || p.dir[0] == DPadDir::left);
        }
        CHECK(presses == 1);
    }

    void pit()
    {
        using R = PitPress::Result;
        using W = PitPress::Wheel;
        const W none, idle{true, true, false, false}, paddle{true, true, false, true}, own{true, true, true, false}, lost{true, false, false, false};
        {
            PitPress p;                                      // only a gamepad: at once, as always
            CHECK(p.update(1000, false, none) == R::none && p.update(1010, true, none) == R::gamepad && p.update(1020, true, none) == R::none);
            CHECK(p.update(1030, false, none) == R::none && p.update(1040, true, none) == R::gamepad);
        }
        {
            PitPress p;                                      // the gamepad, with the wheel connected: a moment later
            CHECK(p.update(1000, true, idle) == R::none && p.update(1030, false, idle) == R::none && p.update(1060, false, idle) == R::gamepad && p.update(1070, false, idle) == R::none);
        }
        {
            PitPress p;                                      // the shift paddle, seen before, with or after the game's bit
            CHECK(p.update(1000, true, paddle) == R::not_the_gamepad && p.update(1100, true, paddle) == R::none && p.update(1200, false, idle) == R::none);
            CHECK(p.update(2000, true, idle) == R::none && p.update(2016, true, paddle) == R::not_the_gamepad);
            for (uint64_t t = 2030; t < 2300; t += 10)
                CHECK(p.update(t, t < 2100, idle) == R::none);
        }
        {
            PitPress p;                                      // button 36 of the wheel, the game has no bit for it
            CHECK(p.update(1000, false, own) == R::wheel && p.update(1010, false, idle) == R::none);
            // A pit button below 33 also comes from the game: still one press.
            CHECK(p.update(2000, true, own) == R::wheel && p.update(2010, true, idle) == R::none && p.update(2100, true, idle) == R::none);
        }
        {
            PitPress p;                                      // the wheel does not answer: better no press than a paddle
            CHECK(p.update(1000, true, lost) == R::none && p.update(1060, true, lost) == R::wheel_unknown && p.update(1070, true, lost) == R::none);
        }
    }
}

namespace
{
    void labels()
    {
        const uint32_t moza = pitmod::device_id(0x346E, 0x0005), box = pitmod::device_id(0x1234, 0x5678);
        CHECK(pitmod::button_label({moza, 0}).empty());
        CHECK(pitmod::button_label({moza, 5}) == "Cross Up (5)" && pitmod::button_label({moza, 8}) == "Cross Left (8)");
        CHECK(pitmod::button_label({moza, 6}) == "Cross Right (6)" && pitmod::button_label({moza, 7}) == "Cross Down (7)");
        CHECK(pitmod::button_label({moza, 36}) == "Btn 36" && pitmod::button_label({box, 5}) == "Btn 5");
        const pitmod::Binds d = pitmod::Binds::es_layout();   // Up, Down, Left, Right on the cross
        CHECK(pitmod::button_label(d.slot[0][0]) == "Cross Up (5)" && pitmod::button_label(d.slot[1][0]) == "Cross Down (7)");
        CHECK(pitmod::button_label(d.slot[2][0]) == "Cross Left (8)" && pitmod::button_label(d.slot[3][0]) == "Cross Right (6)");
    }
}

namespace
{
    // v0.46.2: "Reset buttons" brings back the last set that had a pit button.
    void reset_buttons()
    {
        const uint32_t moza = pitmod::device_id(0x346E, 0x0005);
        // A log line of v0.40.0: the last set with a pit button before "Clear all buttons".
        const std::string line = "2026-12-19 14:54:52.596  Wheel: buttons changed to: Up 346E:0005/5 -, Down 346E:0005/7 -, Left - 346E:0005/8, "
                                 "Right 346E:0005/6 -, Pit button - 346E:0005/36 (ReShade.ini Bind_)";
        pitmod::Binds got;
        CHECK(pitmod::Binds::from_summary(line, &got));
        CHECK(got.slot[0][0] == (pitmod::Bind{moza, 5}) && got.slot[1][0] == (pitmod::Bind{moza, 7}) && got.slot[2][1] == (pitmod::Bind{moza, 8}));
        CHECK(got.slot[3][0] == (pitmod::Bind{moza, 6}) && got.slot[pitmod::kPitAction][1] == (pitmod::Bind{moza, 36}) && got.has_pit());
        // A line with the newer actions after the pit button: only the cross and the pit button are read.
        pitmod::Binds next;
        CHECK(pitmod::Binds::from_summary("Wheel: buttons changed to: Up 346E:0005/5 -, Down 346E:0005/7 -, Left 346E:0005/8 -, Right - -, "
                                          "Pit button 346E:0005/36 -, Next - 346E:0005/6 (ReShade.ini Bind_)", &next));
        CHECK(next.slot[3][0].button == 0 && next.slot[3][1].button == 0 && next.slot[pitmod::kPitAction][0].button == 36);
        // A cleared set is no set to bring back; neither is another line.
        pitmod::Binds none = got;
        CHECK(!pitmod::Binds::from_summary("Wheel: buttons reset to: Up - -, Down - -, Left - -, Right - -, Pit button - - (ReShade.ini Bind_)", &none));
        CHECK(!pitmod::Binds::from_summary("Wheel: waiting for a button for Up", &none) && none == got);
        // summary() and from_summary() go round.
        const pitmod::Binds es = pitmod::Binds::es_layout();
        pitmod::Binds back;
        CHECK(es.summary() == "Up 346E:0005/5 -, Down 346E:0005/7 -, Left 346E:0005/8 -, Right 346E:0005/6 -, Pit button 346E:0005/36 -");
        CHECK(pitmod::Binds::from_summary(es.summary(), &back) && back == es);

        // Reset with a remembered set: its cross and pit button; Confirm, Move and the boxes cleared.
        pitmod::Binds now;
        now.slot[pitmod::kConfirmAction][0] = {moza, 14};
        now.slot[pitmod::kBoxAction][0] = {moza, 20};
        now.slot[pitmod::kMoveRightAction][0] = {moza, 6};
        const pitmod::Binds r = now.reset(got);
        CHECK(r.slot[0] == got.slot[0] && r.slot[3] == got.slot[3] && r.slot[pitmod::kPitAction] == got.slot[pitmod::kPitAction]);
        CHECK(r.slot[pitmod::kConfirmAction][0].button == 0 && r.slot[pitmod::kBoxAction][0].button == 0 && r.slot[pitmod::kMoveRightAction][0].button == 0);
        // Nothing remembered: the cross goes back to the D-pad, the pit button stays.
        pitmod::Binds with_pit = es;
        with_pit.slot[pitmod::kDamageAction][0] = {moza, 15};
        with_pit.slot[pitmod::kConfirmAction][0] = {moza, 14};
        const pitmod::Binds kept = with_pit.reset(pitmod::Binds{});
        CHECK(kept.slot[0][0].button == 0 && kept.slot[3][0].button == 0 && kept.slot[pitmod::kConfirmAction][0].button == 0);
        CHECK(kept.slot[pitmod::kPitAction] == es.slot[pitmod::kPitAction]);
        // v1.1.0: Auto damage keeps its button in a reset, unless the menu gets that one back.
        CHECK(kept.slot[pitmod::kDamageAction][0] == (pitmod::Bind{moza, 15}));
        now.slot[pitmod::kDamageAction][0] = got.slot[pitmod::kPitAction][1];
        CHECK(now.reset(got).slot[pitmod::kDamageAction][0].button == 0 && now.reset(got).has_pit());
        // Nothing remembered and no pit button: all empty (the tab then says "Set your pit button").
        CHECK(pitmod::Binds{}.reset(pitmod::Binds{}) == pitmod::Binds{} && !pitmod::Binds{}.reset(pitmod::Binds{}).has_pit());
    }
}

int main()
{
    labels();
    reset_buttons();
    binds();
    picking();
    buttons();
    knob_and_boxes();
    one_press();
    pit();
    std::printf("wheel_layout: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
