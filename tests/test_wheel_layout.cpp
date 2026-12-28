// Offline tests for src/wheel_layout and src/pad_map: which buttons do what, picking them, and the names of gamepads and keys.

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

    constexpr uint32_t kMoza = 0x346E0005, kG29 = 0x046DC24F, kBox = 0x12345678;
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
        CHECK(device_id(0x346E, 5) == kMoza);
        CHECK(d.text(0) == "346E:0005/5 -" && d.text(kPitAction) == "346E:0005/36 -" && Binds{}.text(2) == "- -");
        Binds b;
        for (int a = 0; a < kActions; ++a)
            CHECK(b.set_text(a, d.text(a)));
        CHECK(b == d && b.set_text(0, "- 1234:5678/128") && b.text(0) == "- 1234:5678/128" && b.on(kBox)[0][1] == 128 && b.on(kMoza)[0][0] == 0);
        CHECK(b.set_text(0, "346e:0005/5") && b.text(0) == "346E:0005/5 -" && b.set_text(0, "- -") && b.text(0) == "- -");
        const Binds before = b;
        for (const char *bad : {"", "5", "346E:0005", "346E:0005/", "346E:0005/0", "346E:0005/129", "346E:0005/-1", "346E:0005/5x", "x -", "- - - -", "0000:0001/5", "346E:0005/H5Up", "346E:0005/H1", "PAD/", "PAD/Q", "KEY/27", "KEY/1", "KEY/300", "KEY/"})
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
        const auto devices = [&] { return std::vector<BindPicker::Device>{{kMoza, &moza}, {kBox, &box}, {kPadDevice, &pad}}; };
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

        // Two at once: still waiting. Then a good one.
        p.start(1, 0, t);
        step();
        CHECK(!press(moza, {21, 22}) && p.state() == S::waiting && !p.message().empty());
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
        CHECK(press(moza, {5}) && b.text(kPitAction) == "346E:0005/5 -" && b.text(0) == "1234:5678/3 -");             // its second one moves up
        CHECK(p.note() == "Button 5 was on Up, now moved to Pit button.");
        press(moza, {});
        p.start(1, 1, t);
        step();
        CHECK(press(box, {9, 3}) && b.text(0) == "- -" && b.text(1) == "346E:0005/7 1234:5678/3");
        CHECK(p.note() == "Button 3 was on Up, now moved to Down (second). Up has no button now.");
        press(box, {9});
        // A key that can't be used while it waits, then a good button: it takes that one.
        b = before;
        p.start(2, 0, t);
        step();
        CHECK(!p.press_key(0x24, "not that one", &b) && p.state() == S::waiting && b == before && p.message() == "not that one");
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

    // What presses do with this set, on one device: the directions, then "P" for the pit button.
    std::string does(const Binds &binds, uint32_t device, int code)
    {
        InputTrack t;
        WheelButtons w;
        t.update({}, 1);
        w.update(t, binds.on(device));
        InputState s;
        if (code >= kHatCode)
            s.hats[static_cast<size_t>(code - kHatCode) / 4] = 1u << (code - kHatCode) % 4;
        else
            s.buttons[static_cast<size_t>(code - 1)] = true;
        t.update(s, 10);
        const auto o = w.update(t, binds.on(device));
        std::string out;
        for (int d = 0; d < 4; ++d)
            if ((o.menu >> d & 1) != 0)
                out += "UDLR"[d];
        for (size_t a = 0; a < kActions; ++a)
            if (o.count[a] != 0)
                out += "+" + std::string(kActionNames[a]);
        return out + (o.pit ? "P" : "");
    }

    // v1.1.24: the D-pad for the four directions, and nothing else.
    void starting()
    {
        const Binds d = Binds::starting();
        CHECK(d.text(0) == "PAD/Up -" && d.text(1) == "PAD/Down -" && d.text(2) == "PAD/Left -" && d.text(3) == "PAD/Right -" && !d.has_pit());
        for (int a = 4; a < kActions; ++a)
            CHECK(d.text(a) == "- -");
        for (const uint32_t device : {kPadDevice, kMoza, kG29, kBox})
            for (int code = 1; code <= kMaxCodes; ++code)                    // B, and every other button: no pit press, no menu
                CHECK(does(d, device, code) == (code >= kHatCode && code < kHatCode + 4 ? std::string(1, "UDLR"[code - kHatCode]) : ""));
        for (int vk = 1; vk <= kMaxKeys; ++vk)
            CHECK(does(d, kKeyDevice, vk).empty());
    }

    // Any button of anything, several devices at once; the starting one is gone when it is replaced, and stays when one is added.
    void any_device()
    {
        InputTrack pad, wheel;
        pad.update({}, 1);
        wheel.update({}, 1);
        const std::vector<BindPicker::Device> all = {{kPadDevice, &pad}, {kG29, &wheel}};
        Binds b = Binds::starting();
        BindPicker p;
        uint64_t now = 100;
        const auto pick = [&](int action, int slot, InputTrack &on, const InputState &s) {
            p.start(action, slot, now);
            p.update(now, all, &b);
            on.update(s, now += 10);
            const bool got = p.update(now, all, &b);
            on.update({}, now += 10);
            p.update(now, all, &b);
            return got && !p.blocks();
        };
        InputState hat_down;
        hat_down.hats[0] = kDPadBitDown;
        CHECK(pick(kPitAction, 0, pad, held({kPadY})) && b.text(kPitAction) == "PAD/Y -" && does(b, kPadDevice, kPadY) == "P" && does(b, kPadDevice, kPadB).empty());
        CHECK(pick(0, 0, pad, held({kPadRT})) && b.text(0) == "PAD/RT -" && does(b, kPadDevice, kHatCode).empty() && does(b, kG29, kHatCode).empty() && does(b, kPadDevice, kPadRT) == "U");
        CHECK(pick(2, 1, wheel, held({9})) && b.text(2) == "PAD/Left 046D:C24F/9" && does(b, kG29, 9) == "L" && does(b, kG29, kHatCode + 2) == "L" && does(b, kPadDevice, kHatCode + 2) == "L");
        // A wheel's own hat for something else: there it is only that, a gamepad's D-pad still moves the menu.
        CHECK(pick(kPitAction, 1, wheel, hat_down) && b.text(kPitAction) == "PAD/Y 046D:C24F/H1Down" && does(b, kG29, kHatCode + 1) == "P" && does(b, kPadDevice, kHatCode + 1) == "D");
        // The D-pad to another box: Right loses it.
        InputState right;
        right.hats[0] = kDPadBitRight;
        CHECK(pick(kDamageAction, 0, pad, right) && b.text(3) == "- -" && p.note() == "D-pad Right was on Right, now moved to Repairs. Right has no button now.");
        CHECK(does(b, kPadDevice, kHatCode + 3) == "+Repairs");
        // Keys.
        p.start(kConfirmAction, 0, now);
        CHECK(p.press_key(0x74, nullptr, &b) && !p.blocks() && b.text(kConfirmAction) == "KEY/116 -" && does(b, kKeyDevice, 0x74) == "+Confirm" && does(b, kKeyDevice, 0x75).empty());
        CHECK(!p.press_key(0x75, nullptr, &b));                              // nothing waits any more
        Binds back;
        for (int a = 0; a < kActions; ++a)
            CHECK(back.set_text(a, b.text(a)));
        CHECK(back == b);
    }

    // The custom release button on a pedal; the other axis of the wheel is never taken.
    void pedal()
    {
        constexpr int kThrottle = kAxisCode + 4;
        Binds b = Binds::starting();
        BindPicker p;
        InputTrack wheel;
        wheel.update({}, 1);
        const std::vector<BindPicker::Device> all = {{kMoza, &wheel, 1u << 4}};
        p.start(kPitAction, 1, 10);
        CHECK(!p.update(10, all, &b));
        wheel.update(held({kAxisCode, kAxisCode + 1}), 20);
        CHECK(!p.update(20, all, &b) && p.state() == BindPicker::State::waiting && p.message().empty());
        wheel.update(held({kAxisCode, kAxisCode + 1, kThrottle}), 30);
        CHECK(p.update(30, all, &b) && b.text(kPitAction) == "346E:0005/A3+ -" && b.old_text(kPitAction) == "- -" && button_label(b.slot[kPitAction][0]) == "Pedal Z");
        CHECK(does(b, kMoza, kThrottle) == "P" && does(b, kMoza, kThrottle + 1).empty());
        WheelButtons w;
        w.update(wheel, b.on(kMoza));
        wheel.update(held({}), 31);
        wheel.update(held({kThrottle}), 32);
        const WheelButtons::Out o = w.update(wheel, b.on(kMoza));
        CHECK(o.pit && o.pit_code == kThrottle);
        Binds back;
        CHECK(back.set_text(kPitAction, b.text(kPitAction)) && back.slot[kPitAction] == b.slot[kPitAction] && back.set_text(kPitAction, "346E:0005/A8-") && back.text(kPitAction) == "346E:0005/A8- -");
        for (const char *bad : {"346E:0005/A9+", "346E:0005/A0+", "346E:0005/A3", "346E:0005/A3x"})
            CHECK(!back.set_text(kPitAction, bad));
        CHECK(!back.set_text(0, "346E:0005/A3+") && !back.set_text(kDamageAction, "- 346E:0005/A3+"));   // only for the pit button
        BindPicker other;                                    // and not picked for another box
        other.start(kDamageAction, 0, 100);
        CHECK(!other.update(100, all, &b));
        wheel.update(held({kAxisCode}), 110);
        wheel.update(held({kAxisCode, kThrottle}), 120);
        CHECK(!other.update(120, all, &b) && other.state() == BindPicker::State::waiting && b.text(kDamageAction) == "- -");
    }

    // A pit press on a device without a name is still a press.
    void nameless_device()
    {
        Binds b;
        b.slot[kPitAction][0] = {kBox, 7};
        CHECK(does(b, kBox, 7) == "P");
        CHECK(!pressed_on("").empty() && pressed_on("") == "wheel" && pressed_on("R3 Racing Wheel") == "R3 Racing Wheel");
    }

    // Settings of v1.1 and older.
    void from_old()
    {
        using There = std::array<bool, kActions>;
        There all{}, none{};
        all.fill(true);
        Binds old;
        CHECK(old.set_text(0, "346E:0005/5 -") && old.set_text(1, "346E:0005/7 1234:5678/3") && old.set_text(kPitAction, "346E:0005/12 -") && old.set_text(kDamageAction, "346E:0005/4 -"));
        const Binds b = Binds::merged({}, none, old, all);
        CHECK(b.text(0) == "346E:0005/5 PAD/Up" && b.text(1) == "346E:0005/7 1234:5678/3 PAD/Down" && b.text(2) == "PAD/Left -" && b.text(kPitAction) == "346E:0005/12 -" && b.text(kDamageAction) == "346E:0005/4 -");
        CHECK(does(b, kMoza, 12) == "P" && does(b, kMoza, 5) == "U" && does(b, kMoza, kHatCode) == "U" && does(b, kPadDevice, kHatCode + 1) == "D" && does(b, kPadDevice, kPadB).empty());
        for (int a = 0; a < kActions; ++a)
            CHECK(b.old_text(a) == old.text(a));                             // an older version gets its own back
        // An old set without a pit button gets none.
        Binds no_pit = old;
        no_pit.slot[kPitAction] = {};
        CHECK(!Binds::merged({}, none, no_pit, all).has_pit());
        // Saved by this version: the D-pad that was taken away stays away, and an empty set stays empty.
        Binds mine = b;
        mine.slot[0][1] = {};
        Binds written;
        for (int a = 0; a < kActions; ++a)
            CHECK(written.set_text(a, mine.old_text(a)));
        CHECK(Binds::merged(mine, all, written, all) == mine && Binds::merged({}, all, {}, all) == Binds{});
        // Then v1.1 changed Up and the pit button: only those count from there.
        CHECK(written.set_text(0, "346E:0005/9 -") && written.set_text(kPitAction, "346E:0005/10 -"));
        const Binds again = Binds::merged(mine, all, written, all);
        CHECK(again.text(0) == "346E:0005/9 PAD/Up" && again.text(kPitAction) == "346E:0005/10 -" && again.text(1) == mine.text(1));
        Binds keys = mine;
        CHECK(keys.set_text(2, "KEY/65 PAD/X") && keys.old_text(2) == "- -");
        // v1.1 could bind an XInput gamepad of another maker by its DirectInput numbers.
        Binds other;
        const uint32_t f310 = 0x046DC21D;
        CHECK(other.set_text(kPitAction, "046D:C21D/3 046D:C21D/12") && !other.adopt(f310, PadKind::other) && other.adopt(f310, PadKind::xinput) && other.text(kPitAction) == "PAD/X -");
        CHECK(!other.adopt(f310, PadKind::xinput) && other.set_text(0, "054C:0CE6/2") && other.adopt(0x054C0CE6, PadKind::playstation) && other.text(0) == "PAD/A -");
    }

    void not_connected()
    {
        const std::vector<uint32_t> none, wheel{kMoza};
        for (const int code : {5, kHatCode, kAxisCode + 4})  // a button, a hat and a pedal
            CHECK(bind_gone({kMoza, code}, true, none) && bind_gone({kMoza, code}, true, {kBox}) && !bind_gone({kMoza, code}, false, wheel));
        CHECK(bind_gone({kPadDevice, kPadB}, false, wheel) && !bind_gone({kPadDevice, kPadB}, true, none));
        CHECK(!bind_gone({kPadDevice, kHatCode}, false, none) && !bind_gone({kKeyDevice, 116}, false, none) && !bind_gone({kKeyDevice, 130}, false, none) && !bind_gone({}, false, none));
    }

    // v1.1.26: a second button without a first one moves up; saved settings lose nothing, whichever version wrote them.
    struct Ini
    {
        std::array<std::string, kActions> now, old;          // Buttons_, Bind_; "" = not there
        Binds load() const
        {
            Binds a, b;
            std::array<bool, kActions> is_a{}, is_b{};
            for (int i = 0; i < kActions; ++i)
            {
                const auto k = static_cast<size_t>(i);
                is_a[k] = !now[k].empty() && a.set_text(i, now[k]);
                is_b[k] = !old[k].empty() && b.set_text(i, old[k]);
            }
            return Binds::merged(a, is_a, b, is_b);
        }
        void save(const Binds &b)
        {
            for (int i = 0; i < kActions; ++i)
            {
                now[static_cast<size_t>(i)] = b.text(i);
                old[static_cast<size_t>(i)] = b.old_text(i);
            }
        }
    };
    bool no_holes(const Binds &b)
    {
        for (const auto &p : b.slot)
            if ((p[0].button == 0 && (p[1].button != 0 || p[2].button != 0)) || (p[1].button == 0 && p[2].button != 0))
                return false;
        return true;
    }
    void second_buttons()
    {
        const Bind pedal{kMoza, kAxisCode + 4};
        for (const bool from_v11 : {true, false})
        {
            Ini ini;
            ini.now.fill(from_v11 ? "" : "- -");
            ini.old.fill("- -");
            const auto set = [&](int a, const char *text) {
                ini.old[static_cast<size_t>(a)] = text;
                if (!from_v11)
                    ini.now[static_cast<size_t>(a)] = text;
            };
            set(0, "346E:0005/5 1234:5678/3");               // both
            set(1, "- 1234:5678/4");                         // only the second one
            set(2, "346E:0005/8 -");
            set(kDamageAction, "- 346E:0005/4");
            set(kBoxAction, "- 346E:0005/21");
            for (const char *pit : {"346E:0005/12 346E:0005/2", "- 346E:0005/2"})
            {
                set(kPitAction, pit);
                const Binds b = ini.load();
                CHECK(no_holes(b) && does(b, kMoza, 5) == "U" && does(b, kBox, 3) == "U" && does(b, kBox, 4) == "D" && does(b, kMoza, 8) == "L");
                CHECK(b.on(kMoza)[kDamageAction][0] == 4 && b.on(kMoza)[kBoxAction][0] == 21 && does(b, kMoza, 2) == "P" && does(b, kMoza, 12) == (pit[0] == '-' ? "" : "P"));
                CHECK(b.slot[kPitAction][pit[0] == '-' ? 0 : 1] == (Bind{kMoza, 2}));
                if (from_v11)                                // the D-pad stays beside them, in the third place if both others are taken
                    CHECK(b.text(0) == "346E:0005/5 1234:5678/3 PAD/Up" && does(b, kPadDevice, kHatCode + 1) == "D" && does(b, kPadDevice, kHatCode) == "U");
                Ini again;                                   // saved and loaded, twice
                again.save(b);
                CHECK(again.load() == b);
                again.save(again.load());
                CHECK(again.load() == b);
            }
        }
        // v1.1.25 with gamepad buttons, a key and a pedal; its Bind_ lines only have what v1.1 can read.
        Ini ini;
        Binds v25;
        v25.slot[0] = {Bind{}, Bind{kKeyDevice, 38}, Bind{kPadDevice, kHatCode}};
        v25.slot[3] = {Bind{kPadDevice, kPadA}, Bind{kMoza, 6}};
        v25.slot[kPitAction] = {Bind{}, pedal};
        ini.save(v25);
        Binds b = ini.load();
        CHECK(no_holes(b) && b.text(0) == "KEY/38 PAD/Up" && b.text(3) == "PAD/A 346E:0005/6" && b.slot[kPitAction][0] == pedal && does(b, kMoza, pedal.button) == "P");
        ini.save(b);
        CHECK(ini.load() == b);
        // The x: the next one moves up and keeps working.
        b.slot[kPitAction] = {Bind{kMoza, 12}, pedal};
        b.clear(kPitAction, 0);
        CHECK(b.slot[kPitAction][0] == pedal && b.slot[kPitAction][1].button == 0 && does(b, kMoza, pedal.button) == "P" && does(b, kMoza, 12).empty());
        b.slot[1] = {Bind{kMoza, 7}, Bind{kBox, 3}, Bind{kPadDevice, kHatCode + 1}};
        b.clear(1, 1);
        CHECK(b.text(1) == "346E:0005/7 PAD/Down");
        b.clear(1, 0);
        b.clear(1, 0);
        CHECK(b.text(1) == "- -");
    }

    void pads()
    {
        CHECK(pad_kind(0x045E, 0x028E, "\\\\?\\hid#vid_045e&pid_028e&ig_00#8") == PadKind::xinput && pad_kind(0x28DE, 0x11FF, "") == PadKind::xinput);
        CHECK(pad_kind(0x054C, 0x0CE6, "") == PadKind::playstation && pad_kind(0x346E, 5, "\\\\?\\hid#vid_346e") == PadKind::other);
        CHECK(pad_name(kPadA, PadNames::playstation) == "Cross" && pad_name(kPadB, PadNames::playstation) == "Circle" && pad_name(kPadX, PadNames::playstation) == "Square");
        CHECK(pad_name(kPadY, PadNames::playstation) == "Triangle" && pad_name(kPadLB, PadNames::playstation) == "L1" && pad_name(kPadRT, PadNames::playstation) == "R2");
        CHECK(pad_name(kPadB, PadNames::xbox) == "B" && pad_name(kPadB, PadNames::both) == "B / Circle" && pad_name(kHatCode, PadNames::both) == "D-pad Up");
        CHECK(key_name(0x74) == "Key F5" && key_name('A') == "Key A" && key_name(0xBA, 0xC6) == "Key \xC3\x86" && key_name(0x20) == "Key Space" && key_name(0x61) == "Key Num 1");
        CHECK(!key_usable(0x1B) && !key_usable(1) && !key_usable(2) && !key_usable(0x5B) && key_usable(0x74) && key_usable(0x20));
        for (int c = 1; c <= kPadButtons; ++c)
        {
            CHECK(pad_code_of_token(pad_token(c)) == c);
            CHECK(pad_from_playstation(held({playstation_button(c)})) == held({c}));
        }
        CHECK(pad_token(kPadButtons + 1) == nullptr && playstation_button(kPadA) == 2 && playstation_button(kPadB) == 3);
        CHECK(pad_from_xinput(0x2000, 0, 0, {}) == held({kPadB}) && pad_from_xinput(1, 0, 0, {}).down(kHatCode) && xinput_bit(kPadB) == 0x2000 && xinput_bit(kHatCode + 3) == 8 && xinput_bit(kPadLT) == 0);
        const InputState down = pad_from_xinput(0, 64, 63, {});              // a trigger that rests on the edge is one press
        CHECK(down == held({kPadLT}) && pad_from_xinput(0, 41, 0, down) == down && pad_from_xinput(0, 39, 0, down) == InputState{});
        // The same controller twice (XInput and DirectInput, or Steam's and the real one) is one press.
        InputTrack t;
        WheelButtons w;
        Binds b;
        b.slot[kConfirmAction][0] = {kPadDevice, kPadA};
        const DeviceButtons on = b.on(kPadDevice);
        const InputState xinput = pad_from_xinput(0x1000, 0, 0, {}), direct = pad_from_playstation(held({2}));
        uint32_t presses = 0;
        uint64_t now = 0;
        for (const InputState &s : {InputState{}, xinput, both_of(xinput, direct), both_of({}, direct), InputState{}})
        {
            t.update(s, ++now);
            presses += w.update(t, on).count[kConfirmAction];
        }
        CHECK(presses == 1);
        FreshHold f;                                                         // held when it was plugged in
        CHECK(f.update(held({1, 2})) == InputState{} && f.update(held({1, 3})) == held({3}) && f.update({}) == InputState{} && f.update(held({1})) == held({1}));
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
        CHECK(r.slot[0][0] == got.slot[0][0] && r.slot[3][0] == got.slot[3][0] && r.slot[pitmod::kPitAction][0] == got.slot[pitmod::kPitAction][1]);
        CHECK(r.slot[pitmod::kConfirmAction][0].button == 0 && r.slot[pitmod::kBoxAction][0].button == 0 && r.slot[pitmod::kMoveRightAction][0].button == 0);
        CHECK(r.text(0) == "346E:0005/5 PAD/Up" && r.text(2) == "PAD/Left 346E:0005/8" && does(r, kPadDevice, kPadB).empty());
        // Nothing remembered: the cross goes back to the D-pad, the pit button stays.
        pitmod::Binds with_pit = es;
        with_pit.slot[pitmod::kDamageAction][0] = {moza, 15};
        with_pit.slot[pitmod::kConfirmAction][0] = {moza, 14};
        const pitmod::Binds kept = with_pit.reset(pitmod::Binds{});
        CHECK(kept.text(0) == "PAD/Up -" && kept.text(3) == "PAD/Right -" && kept.slot[pitmod::kConfirmAction][0].button == 0);
        CHECK(kept.slot[pitmod::kPitAction] == es.slot[pitmod::kPitAction]);
        // v1.1.0: Auto damage keeps its button in a reset, unless the menu gets that one back.
        CHECK(kept.slot[pitmod::kDamageAction][0] == (pitmod::Bind{moza, 15}));
        now.slot[pitmod::kDamageAction][0] = got.slot[pitmod::kPitAction][1];
        CHECK(now.reset(got).slot[pitmod::kDamageAction][0].button == 0 && now.reset(got).has_pit());
        // Nothing remembered and no pit button: the D-pad, never a pit button.
        CHECK(pitmod::Binds{}.reset(pitmod::Binds{}) == pitmod::Binds::starting() && pitmod::Binds::starting().reset(pitmod::Binds{}) == pitmod::Binds::starting());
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
    starting();
    any_device();
    nameless_device();
    pedal();
    second_buttons();
    not_connected();
    from_old();
    pads();
    std::printf("wheel_layout: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
