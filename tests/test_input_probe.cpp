// Offline tests for src/input_state (what changed on a wheel, and the texts) and a read-only look at the devices of this PC.

#include "input_probe.h"

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <unknwn.h>
#include <dinput.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <initializer_list>

#include "dpad_filter.h"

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

    using Texts = std::vector<std::string>;

    InputState with(std::initializer_list<int> buttons, uint32_t hat1 = 0)
    {
        InputState s;
        for (int b : buttons)
            s.buttons[static_cast<size_t>(b - 1)] = true;
        s.hats[0] = hat1;
        return s;
    }

    void raw()
    {
        uint8_t b[kMaxButtons] = {};
        const uint32_t pov[kMaxHats] = {4500, kPovCentred, 18000, 0xFFFF};
        b[0] = 0x80;
        b[33] = 0xFF;
        b[34] = 0x7F;
        b[127] = 0x80;
        InputState s = InputState::from_raw(b, pov, 128, 4);
        CHECK(s.buttons.count() == 3 && s.buttons[0] && s.buttons[33] && s.buttons[127]);
        CHECK(s.hats[0] == (kDPadBitUp | kDPadBitRight) && s.hats[1] == 0 && s.hats[2] == kDPadBitDown && s.hats[3] == 0);
        s = InputState::from_raw(b, pov, 25, 1);                 // a G29: nothing beyond its own buttons and hat
        CHECK(s.buttons.count() == 1 && s.hats[2] == 0);
        CHECK(InputState::from_raw(b, pov, 500, 9).buttons.count() == 3 && !InputState::from_raw(b, pov, 0, 0).any());
    }

    void texts()
    {
        CHECK(hat_text(0) == "centred" && hat_text(kDPadBitUp) == "Up" && hat_text(kDPadBitDown | kDPadBitRight) == "Down+Right");
        CHECK(held_text({}) == "nothing" && held_text(with({34})) == "button 34" && held_text(with({128, 5})) == "button 5, 128");
        CHECK(held_text(with({}, kDPadBitLeft)) == "hat 1 Left" && held_text(with({1, 2}, kDPadBitUp)) == "button 1, 2, hat 1 Up");
    }

    void changes()
    {
        CHECK(input_changes({}, {}).empty() && input_changes(with({5}), with({5})).empty());
        CHECK(input_changes({}, with({34})) == Texts{"Button 34 down"} && input_changes(with({34}), {}) == Texts{"Button 34 up"});
        CHECK((input_changes(with({5}, kDPadBitUp), with({7})) == Texts{"Button 5 up", "Button 7 down", "Hat 1 centred"}));
        InputState second;
        second.hats[1] = kDPadBitUp;
        CHECK(input_changes({}, second) == Texts{"Hat 2 Up"});
    }

    void track()
    {
        InputTrack t;
        CHECK(t.update(with({3}), 1000).empty());                // held from the start: no press
        CHECK(t.update(with({3, 34}), 1010) == Texts{"Button 34 down"} && t.update(with({3, 34}), 1020).empty());
        CHECK(!t.let_go(1020).any());
        CHECK(t.update(with({3}, kDPadBitUp), 2000).size() == 2 && t.let_go(2000) == with({34}) && t.let_go(2500) == with({34}) && !t.let_go(2501).any());
        t.update(with({3}, kDPadBitUp | kDPadBitLeft), 2600);
        t.update(with({3}, kDPadBitLeft), 2610);
        CHECK(t.let_go(2700) == with({}, kDPadBitUp));
        t.reset();
        CHECK(!t.state().any() && !t.let_go(2700).any() && t.update(with({9}), 2710).empty());
        CHECK(t.presses(9) == 0);                                // held from the start
        t.update({}, 2720);
        t.update(with({9, 128}), 2730);
        t.update(with({128}), 2740);
        t.update(with({9, 128}), 2750);
        CHECK(t.presses(9) == 2 && t.presses(128) == 1 && t.presses(1) == 0);
    }

    // A pedal is a button, whichever end it rests at; steering is not.
    struct Pedals
    {
        AxisButtons a;
        std::array<int32_t, kMaxAxes> v{};
        uint32_t axes = AxisButtons::kAll;
        uint64_t now = 1000;
        InputState s;
        InputTrack t;
        void look()
        {
            now += 4;
            s = {};
            a.update(v, axes, now, &s);
            t.update(s, now);
        }
        void run(int ms) { for (int i = 0; i < ms; i += 4) look(); }
        void move(size_t axis, int to) { while (v[axis] != to) { v[axis] += std::clamp(to - v[axis], -2000, 2000); look(); } }
        uint32_t way(int axis) const { return a.pickable() >> (axis * 2) & 3; }
    };
    constexpr int up_of(int axis) { return kAxisCode + axis * 2; }
    constexpr int down_of(int axis) { return kAxisCode + axis * 2 + 1; }

    void pedals()
    {
        Pedals p;
        p.v = {33000, 300, 65535, 0, 0, 0, 0, 0};            // the wheel, a pedal, one the other way round
        p.look();
        CHECK(p.way(0) == 0 && p.way(1) == 1 && p.way(2) == 2 && p.t.state() == InputState{});
        for (int i = 0; i < 200; ++i)                        // noise
        {
            p.v[1] = 300 + i * 37 % 900;
            p.v[0] = 33000 + i * 53 % 1200;
            p.look();
        }
        CHECK(p.t.presses(up_of(1)) == 0 && p.t.presses(up_of(0)) == 0);
        p.move(1, 30000);                                    // less than half: nothing
        CHECK(!p.s.down(up_of(1)));
        p.move(1, 65535);
        p.move(2, 0);
        p.run(5000);
        CHECK(p.s.down(up_of(1)) && p.s.down(down_of(2)) && p.t.presses(up_of(1)) == 1 && p.t.presses(down_of(2)) == 1 && p.way(1) == 1 && p.way(2) == 2);
        for (int i = 0; i < 20; ++i)                         // on the edge it does not flicker
        {
            p.move(1, 30000);
            p.move(1, 36000);
        }
        CHECK(p.t.presses(up_of(1)) == 1);
        p.move(1, 0);
        CHECK(!p.s.down(up_of(1)));
        p.move(0, 65535);                                    // full lock
        CHECK(p.way(0) == 0);
        CHECK(held_text(p.s) == "nothing" && input_changes({}, p.s).empty());    // never in the log
    }

    // Held when the reading starts or the car stops: only after it was let go.
    void pedal_held()
    {
        Pedals p;
        p.v[1] = 60000;
        p.run(100);
        CHECK(!p.s.down(up_of(1)));
        p.move(1, 0);
        p.move(1, 60000);
        CHECK(p.s.down(up_of(1)) && p.t.presses(up_of(1)) == 1);
        const uint64_t stopped = p.now;
        const auto counts = [&] { return pedal_counts(stopped, p.a.let_go_at()[2]); };
        p.run(500);
        CHECK(!counts());
        p.move(1, 25000);                                    // lifted, not let go, and down again
        p.move(1, 60000);
        CHECK(!counts());
        p.move(1, 0);
        p.move(1, 60000);
        CHECK(counts() && !pedal_counts(0, p.now));
        // The device is gone and comes back with the foot on it: no press.
        const uint32_t before = p.t.presses(up_of(1));
        p.a.reset();
        p.t.reset();
        p.run(100);
        CHECK(before == 2 && p.t.presses(up_of(1)) == 0 && !p.s.down(up_of(1)) && p.a.let_go_at()[2] == 0);
        // Only what is asked for is looked at.
        p.move(1, 0);
        p.axes = 1u << 1;
        p.move(1, 60000);
        p.move(3, 60000);
        CHECK(p.s.down(up_of(1)) && !p.s.down(up_of(3)) && p.way(3) == 0);
        p.axes = 0;
        p.look();
        CHECK(!p.s.any() && p.a.pickable() == 0);
    }

    // DirectInput says 0 or the middle until an axis first moves.
    void pedal_first_value()
    {
        const struct { int says, real; int way; } cases[] = {{0, 65400, 2}, {32767, 400, 1}, {32767, 65300, 2}, {32767, 9000, 1}, {65535, 200, 1}};
        for (const auto &c : cases)
        {
            Pedals p;
            p.v[1] = c.says;
            p.run(400);
            p.v[1] = c.real;                                 // the foot begins to move
            p.look();
            const int code = c.way == 1 ? up_of(1) : down_of(1);
            CHECK(p.way(1) == static_cast<uint32_t>(c.way) && p.t.presses(up_of(1)) == 0 && p.t.presses(down_of(1)) == 0);
            p.move(1, c.way == 1 ? 65535 : 0);
            CHECK(p.s.down(code) && p.t.presses(code) == 1);
            p.move(1, c.way == 1 ? 0 : 65535);
            CHECK(!p.s.down(code) && p.t.presses(code) == 1);
        }
        Pedals fast;                                         // a real stamp on it is a press, not a wrong first value
        fast.run(100);
        for (const int v : {20000, 45000, 65535})
        {
            fast.v[1] = v;
            fast.look();
        }
        CHECK(fast.way(1) == 1 && fast.t.presses(up_of(1)) == 1);
    }

    namespace ip = input_probe;

    bool wait_for_list(uint64_t ms)
    {
        const uint64_t end = GetTickCount64() + ms;
        while (GetTickCount64() < end)
        {
            ip::want(GetTickCount64(), false);
            const ip::View &v = ip::view();
            bool all = v.looked;
            for (const ip::Pad &p : v.pads)
                all = all && p.ok;
            if (all)
                return true;
            Sleep(5);
        }
        return false;
    }

    // The numbers of our keys in the game's reads; a key is never read before it is picked, while ReShade's menu is open, or for another window.
    void keys()
    {
        using V = std::vector<int>;
        CHECK(ip::game_key_numbers(VK_F5) == V{DIK_F5} && ip::game_key_numbers('A').size() == 1 && ip::game_key_numbers(VK_SPACE) == V{DIK_SPACE});
        CHECK(ip::game_key_numbers(VK_UP) == V{DIK_UP} && ip::game_key_numbers(VK_NUMPAD8) == V{DIK_NUMPAD8} && ip::game_key_numbers(VK_HOME) == V{DIK_HOME} && ip::game_key_numbers(VK_DELETE) == V{DIK_DELETE});
        CHECK((ip::game_key_numbers(VK_RETURN) == V{DIK_RETURN, DIK_NUMPADENTER}) && ip::game_key_numbers(VK_RCONTROL) == V{DIK_RCONTROL} && ip::game_key_numbers(VK_LCONTROL) == V{DIK_LCONTROL});
        CHECK(ip::key_letter('A') == 'A');
        ip::set_keys({}, true);
        CHECK(wait_for_list(5000) && !ip::view().keys.state().any());
        ip::set_keys({VK_F5}, false);
        Sleep(50);
        ip::want(GetTickCount64(), false);
        CHECK(!ip::view().keys.state().any());
        ip::set_keys({}, false);
        CHECK(ip::stop(5000));
    }

    // Whatever is connected now; nothing is also fine.
    void real()
    {
        CHECK(ip::stop(0) && ip::stop(1000) && !ip::view().looked);      // never started
        CHECK(wait_for_list(5000) && !ip::failed());
        for (const ip::Pad &p : ip::view().pads)
            std::printf("  connected: %s (%04X:%04X), %d buttons, %d hats\n", p.name.c_str(), p.vid, p.pid, p.buttons, p.hats);
        ip::set_pedals({}, true);                            // which axes could be picked as a pedal now; none is pressed
        Sleep(100);
        ip::want(GetTickCount64(), false);
        CHECK(wait_for_list(5000));
        for (const ip::Pad &p : ip::view().pads)
            std::printf("  axes at one end: %s: 0x%04X\n", p.name.c_str(), p.pedals);
        ip::set_pedals({}, false);
        const size_t n = ip::view().pads.size();
        std::printf("  held: %s\n", ip::held_line(GetTickCount64()).c_str());
        ip::rescan();
        Sleep(200);
        CHECK(wait_for_list(5000) && ip::view().pads.size() == n);
        CHECK(ip::stop(5000) && ip::view().pads.empty() && !ip::view().looked && ip::held_line(0) == "no devices");
        CHECK(wait_for_list(5000) && ip::view().pads.size() == n);       // and again after multiplayer
        CHECK(ip::stop(5000));
    }

    std::vector<HANDLE> message_threads()                                // all with a message queue, except this one
    {
        std::vector<HANDLE> out;
        const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 e = {};
        e.dwSize = sizeof(e);
        for (BOOL ok = Thread32First(all, &e); ok; ok = Thread32Next(all, &e))
        {
            GUITHREADINFO g = {};
            g.cbSize = sizeof(g);
            if (e.th32OwnerProcessID == GetCurrentProcessId() && e.th32ThreadID != GetCurrentThreadId() && GetGUIThreadInfo(e.th32ThreadID, &g))
                if (const HANDLE h = OpenThread(THREAD_SUSPEND_RESUME, FALSE, e.th32ThreadID); h != nullptr)
                    out.push_back(h);
        }
        CloseHandle(all);
        return out;
    }

    // The freeze of v0.19.0: DirectInput's own mouse thread stands still (in the game it waited for ReShade's lock, which the drawing
    // thread held). Our thread then has to wait, but nothing that the drawing thread calls may.
    void frozen_mouse_thread()
    {
        IDirectInput8W *in = nullptr;
        IDirectInputDevice8W *mouse = nullptr;
        CHECK(SUCCEEDED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void **>(&in), nullptr)));
        CHECK(SUCCEEDED(in->CreateDevice(GUID_SysMouse, &mouse, nullptr)) && SUCCEEDED(mouse->SetDataFormat(&c_dfDIMouse2)));
        CHECK(SUCCEEDED(mouse->SetCooperativeLevel(nullptr, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND)) && SUCCEEDED(mouse->Acquire()));
        Sleep(200);
        const std::vector<HANDLE> threads = message_threads();
        CHECK(!threads.empty());
        for (HANDLE h : threads)
            SuspendThread(h);
        uint64_t longest = 0;
        bool stuck = false, quiet = false;
        for (const uint64_t end = GetTickCount64() + ip::kStuckMs + 1000; GetTickCount64() < end; Sleep(5))
        {
            const uint64_t start = GetTickCount64();
            ip::want(start, false);
            ip::view();
            ip::held_line(start);
            stuck = ip::stuck(start) != nullptr || stuck;
            quiet = ip::try_quiet().owns_lock();
            longest = std::max(longest, GetTickCount64() - start);
        }
        const bool stopped = ip::stop(0);
        const size_t n = ip::view().pads.size();
        for (HANDLE h : threads)
        {
            ResumeThread(h);
            CloseHandle(h);
        }
        std::printf("  with DirectInput's mouse thread stopped: %s, the longest frame took %llu ms\n", stuck ? "our thread waits" : "our thread does not wait", static_cast<unsigned long long>(longest));
        CHECK(longest < 100);
        CHECK(n == 0 || (stuck && !stopped && !quiet));                            // with a wheel connected this is the real case
        CHECK(ip::stop(5000) && ip::stuck(GetTickCount64() + 99999) == nullptr);
        CHECK(wait_for_list(5000) && ip::stop(5000) && ip::try_quiet().owns_lock());   // and it works again
        mouse->Unacquire();
        mouse->Release();
        in->Release();
    }
}

int main()
{
    raw();
    texts();
    changes();
    track();
    pedals();
    pedal_held();
    pedal_first_value();
    real();
    keys();
    frozen_mouse_thread();
    std::printf("input_probe: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
