// Offline tests for src/dpad_hook: a made-up wheel and gamepad, the real DirectInput of this PC (a keyboard, and a wheel if one is
// connected), and the import in the installed game file. Nothing is written to any device.

#include "dpad_hook.h"

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <unknwn.h>
#include <dinput.h>
#include <xinput.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "build_guard.h"
#include "dpad_filter.h"

namespace hook = pitmod::dpad_hook;
using pitmod::kPovCentred;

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

    constexpr GUID kPov = {0xA36D02F2, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};

    // Looks like an IDirectInputDevice8W as far as the hook goes.
    struct Fake
    {
        void **vtable;
        uint8_t state[512];
        DIDEVICEOBJECTDATA events[4];
        DWORD event_count;
        HRESULT result;
    };
    HRESULT STDMETHODCALLTYPE fake_state(Fake *f, DWORD size, void *out)
    {
        if (SUCCEEDED(f->result))
            std::memcpy(out, f->state, size);
        return f->result;
    }
    HRESULT STDMETHODCALLTYPE fake_data(Fake *f, DWORD size, DIDEVICEOBJECTDATA *out, DWORD *count, DWORD)
    {
        if (out != nullptr)
            std::memcpy(out, f->events, static_cast<size_t>(size) * f->event_count);
        *count = f->event_count;
        return f->result;
    }
    HRESULT STDMETHODCALLTYPE fake_format(Fake *f, const DIDATAFORMAT *) { return f->result; }
    HRESULT STDMETHODCALLTYPE foreign_state(Fake *f, DWORD size, void *out);
    DWORD g_vidpid = 0;              // PID << 16 | VID, as DirectInput gives it; 0 = refuses
    int g_asked = 0;
    HRESULT STDMETHODCALLTYPE fake_property(Fake *, const GUID &, DIPROPHEADER *p)
    {
        ++g_asked;
        hook::stats();               // would hang if our lock was held here
        if (g_vidpid == 0)
            return DIERR_UNSUPPORTED;
        reinterpret_cast<DIPROPDWORD *>(p)->dwData = g_vidpid;
        return S_OK;
    }

    DWORD g_type = DI8DEVTYPE_DRIVING;
    HRESULT STDMETHODCALLTYPE fake_capabilities(Fake *, DIDEVCAPS *c)
    {
        hook::stats();               // the same
        c->dwDevType = g_type;
        return S_OK;
    }

    void *g_vtable[32] = {};
    Fake wheel() { Fake f{}; f.vtable = g_vtable; f.result = S_OK; return f; }

    HRESULT read(Fake &f, DWORD size, void *out) { return reinterpret_cast<HRESULT(STDMETHODCALLTYPE *)(Fake *, DWORD, void *)>(f.vtable[9])(&f, size, out); }
    HRESULT events(Fake &f, DIDEVICEOBJECTDATA *out, DWORD *n) { return reinterpret_cast<HRESULT(STDMETHODCALLTYPE *)(Fake *, DWORD, DIDEVICEOBJECTDATA *, DWORD *, DWORD)>(f.vtable[10])(&f, sizeof(DIDEVICEOBJECTDATA), out, n, 0); }
    HRESULT set_format(Fake &f, const DIDATAFORMAT *d) { return reinterpret_cast<HRESULT(STDMETHODCALLTYPE *)(Fake *, const DIDATAFORMAT *)>(f.vtable[11])(&f, d); }

    DIJOYSTATE2 js(DWORD pov)
    {
        DIJOYSTATE2 s;
        std::memset(&s, 0x5A, sizeof(s));       // axes and buttons: anything, must not change
        s.rgdwPOV[0] = pov;
        s.rgdwPOV[1] = s.rgdwPOV[2] = s.rgdwPOV[3] = kPovCentred;
        return s;
    }
    DWORD poll(Fake &f, DWORD pov)
    {
        const DIJOYSTATE2 in = js(pov);
        std::memcpy(f.state, &in, sizeof(in));
        DIJOYSTATE2 out;
        CHECK(read(f, sizeof(out), &out) == S_OK);
        const DWORD seen = out.rgdwPOV[0];
        out.rgdwPOV[0] = pov;
        CHECK(std::memcmp(&in, &out, sizeof(in)) == 0);      // nothing but the hat
        return seen;
    }

    uint64_t now() { return GetTickCount64(); }

    void fake_wheel()
    {
        Fake f = wheel();
        const auto before = hook::stats();
        hook::set_filtering(false, now());
        CHECK(poll(f, 0) == 0 && hook::raw_mask(now()) == pitmod::kDPadBitUp);
        hook::set_filtering(true, now());
        CHECK(poll(f, 0) == kPovCentred && poll(f, kPovCentred) == kPovCentred && hook::raw_mask(now()) == 0);
        CHECK(poll(f, 9000) == kPovCentred && hook::raw_mask(now()) == pitmod::kDPadBitRight);
        hook::set_filtering(false, now());
        CHECK(poll(f, 9000) == kPovCentred);                // held from the menu
        CHECK(poll(f, kPovCentred) == kPovCentred && poll(f, 9000) == 9000);
        CHECK(hook::stats().presses_hidden == before.presses_hidden + 1 && hook::stats().hats == before.hats + 1);

        // Our own look at the same wheel (input_probe) sees everything and does not count for the menu.
        hook::set_filtering(true, now());
        poll(f, kPovCentred);
        {
            const hook::OwnRead own;
            CHECK(poll(f, 9000) == 9000 && hook::raw_mask(now()) == 0);
        }
        CHECK(poll(f, 9000) == kPovCentred && hook::raw_mask(now()) == pitmod::kDPadBitRight);
        poll(f, kPovCentred);

        // The overlay stopped telling us: the D-pad works again by itself.
        hook::set_filtering(true, now() - hook::kStaleMs - 50);
        CHECK(poll(f, kPovCentred) == kPovCentred && poll(f, 18000) == 18000);

        // Wheel gone: nothing is held any more.
        f.result = DIERR_INPUTLOST;
        DIJOYSTATE2 out;
        CHECK(read(f, sizeof(out), &out) == DIERR_INPUTLOST && hook::raw_mask(now()) == 0);
        f.result = S_OK;
        poll(f, 9000);
        CHECK(hook::raw_mask(now()) != 0 && hook::raw_mask(now() + hook::kStaleMs + 1) == 0);   // not read any more
        poll(f, kPovCentred);
    }

    // v1.1.24: the keys that move our menu, in the game's own reads (AMS2 takes events, and the state only now and then).
    void picked_keys()
    {
        const auto event = [](Fake &f, DWORD key, bool down) {
            f.events[0] = {key, down ? 0x80u : 0u, 1, 1, 0};
            f.event_count = 1;
            DIDEVICEOBJECTDATA e[4];
            DWORD n = 4;
            CHECK(events(f, e, &n) == S_OK && n == 1 && e[0].dwOfs == key);
            return e[0].dwData == 0x80;
        };
        hook::Masks m;
        m.keys[30] = m.keys_damage[31] = true;                               // A, and S for Repairs
        hook::set_masks(m);
        g_type = DI8DEVTYPE_KEYBOARD;
        Fake f = wheel();
        hook::set_filtering(false, now(), false, false);
        CHECK(event(f, 30, true) && hook::stats().keyboard);                 // our menu is closed: the game's
        event(f, 30, false);
        hook::set_filtering(false, now(), true, false);
        CHECK(!event(f, 30, true) && event(f, 31, true) && event(f, 32, true));   // no other key
        uint8_t out[256];
        f.state[30] = f.state[31] = f.state[32] = 0x80;
        CHECK(read(f, 256, out) == S_OK && out[30] == 0 && out[31] == 0x80 && out[32] == 0x80 && out[0] == 0);
        hook::set_filtering(false, now(), false, false);
        CHECK(!event(f, 30, true));                                          // held from the menu
        event(f, 30, false);
        event(f, 31, false);
        CHECK(event(f, 30, true));
        event(f, 30, false);
        hook::set_filtering(false, now(), false, true);                      // the repair box shows
        CHECK(event(f, 30, true) && !event(f, 31, true));
        event(f, 30, false);
        event(f, 31, false);
        hook::set_filtering(false, now() - hook::kStaleMs - 50, true, true);
        CHECK(event(f, 30, true) && event(f, 31, true));                     // we stopped calling
        event(f, 30, false);
        event(f, 31, false);
        // Something else that sends the same numbers is left alone.
        g_type = DI8DEVTYPE_DRIVING;
        Fake other = wheel();
        hook::set_filtering(false, now(), true, true);
        CHECK(event(other, 30, true) && event(other, 31, true));
        // Only the directions that are ours.
        m = {};
        m.other_hats = pitmod::kDPadBitUp;
        hook::set_masks(m);
        Fake w = wheel();
        hook::set_filtering(true, now());
        CHECK(poll(w, 0) == kPovCentred && poll(w, kPovCentred) == kPovCentred && poll(w, 9000) == 9000);
        poll(w, kPovCentred);
        hook::set_masks({});
        hook::set_filtering(false, now());
    }

    void fake_keyboard()
    {
        Fake f = wheel();
        hook::set_filtering(true, now());
        for (int i = 0; i < 256; ++i)
            f.state[i] = static_cast<uint8_t>(i * 7);
        uint8_t out[256];
        CHECK(read(f, 256, out) == S_OK && std::memcmp(out, f.state, 256) == 0);
        f.events[0].dwOfs = 32;                              // the D key, the same number as the first hat of a wheel
        f.events[0].dwData = 0x80;
        f.event_count = 1;
        DIDEVICEOBJECTDATA e[4];
        DWORD n = 4;
        CHECK(events(f, e, &n) == S_OK && n == 1 && e[0].dwData == 0x80);
        CHECK(hook::raw_mask(now()) == 0);
    }

    // A format of its own, with the hat somewhere else; and buffered events.
    void own_format()
    {
        Fake f = wheel();
        DIOBJECTDATAFORMAT o[3] = {{nullptr, 0, DIDFT_BUTTON | DIDFT_ANYINSTANCE, 0}, {&kPov, 12, DIDFT_POV | DIDFT_ANYINSTANCE, 0}, {nullptr, 4, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0}};
        DIDATAFORMAT d = {sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_ABSAXIS, 16, 3, o};
        CHECK(set_format(f, &d) == S_OK);
        hook::set_filtering(true, now());
        DWORD in[4] = {1, 2, 3, 27000}, out[4];
        std::memcpy(f.state, in, sizeof(in));
        CHECK(read(f, 16, out) == S_OK && out[0] == 1 && out[1] == 2 && out[2] == 3 && out[3] == kPovCentred);
        in[3] = kPovCentred;
        std::memcpy(f.state, in, sizeof(in));
        read(f, 16, out);

        f.events[0] = {4, 9000, 1, 1, 0};                    // an axis with a hat-like value
        f.events[1] = {12, 9000, 2, 2, 0};
        f.events[2] = {0, 0x80, 3, 3, 0};
        f.events[3] = {12, kPovCentred, 4, 4, 0};
        f.event_count = 4;
        DIDEVICEOBJECTDATA e[4];
        DWORD n = 4;
        CHECK(events(f, e, &n) == S_OK && n == 4);
        CHECK(e[0].dwData == 9000 && e[1].dwData == kPovCentred && e[2].dwData == 0x80 && e[3].dwData == kPovCentred && e[1].dwSequence == 2);
        hook::set_filtering(false, now());
        n = 4;
        CHECK(events(f, e, &n) == S_OK && e[1].dwData == 9000);
        n = 4;
        CHECK(events(f, nullptr, &n) == S_OK && n == 4);     // only asks how many

        f.result = DIERR_INVALIDPARAM;
        CHECK(set_format(f, &d) == DIERR_INVALIDPARAM);
    }

    // The buttons of the wheel that move our menu: 5, 7, 8 and 6 of the MOZA.
    const std::vector<hook::WheelMask> kMoza = {{0x346E0005, {5, 7, 8, 6}}};
    DIJOYSTATE2 press(Fake &f, std::initializer_list<int> down, DWORD size = sizeof(DIJOYSTATE2))
    {
        DIJOYSTATE2 s;
        std::memset(&s, 0x11, sizeof(s));                    // axes: anything
        for (DWORD &p : s.rgdwPOV)
            p = kPovCentred;
        std::memset(s.rgbButtons, 0, sizeof(s.rgbButtons));
        for (const int b : down)
            s.rgbButtons[b - 1] = 0x80;
        std::memcpy(f.state, &s, sizeof(s));
        DIJOYSTATE2 out = s;
        CHECK(read(f, size, &out) == S_OK);
        for (int i = 0; i < 128; ++i)                        // nothing but 5 to 8 may ever change
            if (i < 4 || i > 7)
                CHECK(out.rgbButtons[i] == s.rgbButtons[i]);
        CHECK(std::memcmp(&out, &s, 48) == 0 && std::memcmp(out.rgbButtons + 128, s.rgbButtons + 128, sizeof(s) - 176) == 0);
        return out;
    }
    bool sees(const DIJOYSTATE2 &s, int b) { return s.rgbButtons[b - 1] != 0; }

    void wheel_buttons()
    {
        g_vidpid = 0x0005346E;
        Fake f = wheel();
        hook::set_buttons({});
        hook::set_filtering(true, now(), true);
        CHECK(sees(press(f, {5}), 5) && g_asked == 0);       // no wheel with a layout: nobody is asked
        press(f, {});
        hook::set_buttons(kMoza);

        // Our menu is closed: the game sees everything.
        hook::set_filtering(false, now(), false);
        const DIJOYSTATE2 all = press(f, {1, 4, 5, 6, 7, 8, 14, 36, 128});
        CHECK(sees(all, 5) && sees(all, 6) && sees(all, 7) && sees(all, 8) && g_asked == 1 && hook::stats().wheels == 1);

        // Open: 5 to 8 are gone, also one that was held already. 36 and all others stay (checked in press).
        const uint32_t before = hook::stats().presses_hidden;
        hook::set_filtering(false, now(), true);             // also without the D-pad option
        const DIJOYSTATE2 hidden = press(f, {1, 4, 5, 6, 7, 8, 14, 36, 128});
        CHECK(!sees(hidden, 5) && !sees(hidden, 6) && !sees(hidden, 7) && !sees(hidden, 8) && sees(hidden, 36) && sees(hidden, 14));
        press(f, {});
        CHECK(!sees(press(f, {8}), 8) && hook::stats().presses_hidden == before + 1 && hook::raw_mask(now()) == 0);

        // Closed by that press: hidden until it is let go, so the camera does not change. The next press counts.
        hook::set_filtering(false, now(), false);
        CHECK(!sees(press(f, {8}), 8) && sees(press(f, {8, 5}), 5));
        press(f, {});
        CHECK(sees(press(f, {8}), 8) && g_asked == 1);

        // We stopped calling: everything is back by itself.
        press(f, {});
        hook::set_filtering(false, now() - hook::kStaleMs - 50, true);
        CHECK(sees(press(f, {7}), 7));
        press(f, {});

        // Our own reads.
        hook::set_filtering(false, now(), true);
        {
            const hook::OwnRead own;
            CHECK(sees(press(f, {5}), 5));
        }

        // Buffered events of the same wheel.
        f.events[0] = {48 + 7, 0x80, 1, 1, 0};
        f.events[1] = {48 + 32, 0x80, 2, 2, 0};
        f.events[2] = {48 + 7, 0, 3, 3, 0};
        f.events[3] = {48 + 3, 0x80, 4, 4, 0};
        f.event_count = 4;
        DIDEVICEOBJECTDATA e[4];
        DWORD n = 4;
        CHECK(events(f, e, &n) == S_OK && n == 4 && e[0].dwData == 0 && e[1].dwData == 0x80 && e[2].dwData == 0 && e[3].dwData == 0x80);
        hook::set_filtering(false, now(), false);
        n = 4;
        CHECK(events(f, e, &n) == S_OK && e[0].dwData == 0x80);

        // v1.1.1: the Auto damage button (4) has a switch of its own.
        press(f, {});
        hook::set_buttons({{0x346E0005, {5, 7, 8, 6, 4}, 1u << 4}});
        const auto sees_4_and_5 = [&](bool menu, bool damage) {
            DIJOYSTATE2 two, got;
            std::memset(&two, 0, sizeof(two));
            std::memset(two.rgdwPOV, 0xFF, sizeof(two.rgdwPOV));
            std::memcpy(f.state, &two, sizeof(two));
            CHECK(read(f, sizeof(got), &got) == S_OK);       // let go first
            hook::set_filtering(false, now(), menu, damage);
            two.rgbButtons[3] = two.rgbButtons[4] = 0x80;
            std::memcpy(f.state, &two, sizeof(two));
            CHECK(read(f, sizeof(got), &got) == S_OK);
            return (sees(got, 4) ? 1 : 0) + (sees(got, 5) ? 2 : 0);
        };
        CHECK(sees_4_and_5(false, false) == 3);              // driving: both are the game's
        CHECK(sees_4_and_5(true, false) == 1 && sees_4_and_5(false, true) == 2 && sees_4_and_5(true, true) == 0);
        hook::set_filtering(false, now(), false, false);     // the box is gone while 4 is held: hidden until it is let go
        {
            DIJOYSTATE2 got;
            CHECK(read(f, sizeof(got), &got) == S_OK && !sees(got, 4));
        }
        CHECK(sees_4_and_5(false, false) == 3);

        // Two buttons for one direction.
        hook::set_buttons({{0x346E0005, {5, 7, 8, 6, 20, 0, 0, 21}}});
        hook::set_filtering(false, now(), true);
        for (const int b : {5, 20, 21})
        {
            DIJOYSTATE2 two;
            std::memset(&two, 0, sizeof(two));
            std::memset(two.rgdwPOV, 0xFF, sizeof(two.rgdwPOV));
            two.rgbButtons[b - 1] = two.rgbButtons[21] = 0x80;
            std::memcpy(f.state, &two, sizeof(two));
            DIJOYSTATE2 got;
            CHECK(read(f, sizeof(got), &got) == S_OK && got.rgbButtons[b - 1] == 0 && got.rgbButtons[21] == 0x80);
        }
        hook::set_buttons(kMoza);

        // Other devices with the same buttons: another wheel, and one that does not say what it is. And a keyboard, never asked.
        hook::set_filtering(false, now(), true);
        constexpr DWORD kIds[3] = {0x0005346F, 0xC24F046D, 0};
        Fake others[3] = {wheel(), wheel(), wheel()};
        for (int i = 0; i < 3; ++i)
        {
            Fake &other = others[i];
            g_vidpid = kIds[i];
            const int asked = g_asked;
            CHECK(sees(press(other, {5}), 5) && sees(press(other, {8}), 8) && g_asked == asked + 1);
            CHECK(hook::stats().wheels == 1);
        }
        g_vidpid = 0x0005346E;
        Fake keys = wheel();
        std::memset(keys.state, 0x80, 256);
        uint8_t out[256];
        const int asked = g_asked;
        CHECK(read(keys, 256, out) == S_OK && std::memcmp(out, keys.state, 256) == 0 && g_asked == asked);

        // The short joystick format has 32 buttons and 80 bytes; a layout beyond that must not write behind it.
        Fake shorter = wheel();
        CHECK(!sees(press(shorter, {5}, sizeof(DIJOYSTATE)), 5));
        hook::set_buttons({{0x346E0005, {5, 36, 128, 6}}});
        Fake third = wheel();
        DIJOYSTATE2 s;
        std::memset(&s, 0x80, sizeof(s));
        std::memcpy(third.state, &s, sizeof(s));
        DIJOYSTATE2 o;
        std::memset(&o, 0x77, sizeof(o));
        CHECK(read(third, sizeof(DIJOYSTATE), &o) == S_OK && o.rgbButtons[4] == 0 && o.rgbButtons[31] == 0x80 && o.rgbButtons[32] == 0x77 && o.rgbButtons[127] == 0x77);
        hook::set_buttons({});
        hook::set_filtering(false, now());
    }

    void *g_below = nullptr;
    HRESULT STDMETHODCALLTYPE foreign_state(Fake *f, DWORD size, void *out) { return reinterpret_cast<HRESULT(STDMETHODCALLTYPE *)(Fake *, DWORD, void *)>(g_below)(f, size, out); }

    DWORD WINAPI fake_xinput(DWORD user, XINPUT_STATE *s)
    {
        if (user != 1)
            return ERROR_DEVICE_NOT_CONNECTED;
        s->dwPacketNumber = 7;
        s->Gamepad.wButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_DPAD_LEFT;
        s->Gamepad.sThumbLX = 123;
        return ERROR_SUCCESS;
    }

    // As much of an exe as the import search looks at.
    struct Image
    {
        std::vector<uint8_t> bytes = std::vector<uint8_t>(0x1000);
        void **slot = nullptr;
        Image()
        {
            auto *b = bytes.data();
            reinterpret_cast<IMAGE_DOS_HEADER *>(b)->e_lfanew = 0x80;
            auto *nt = reinterpret_cast<IMAGE_NT_HEADERS64 *>(b + 0x80);
            nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = 0x400;
            auto *d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(b + 0x400);
            d[0].Name = 0x500; d[0].OriginalFirstThunk = 0x600; d[0].FirstThunk = 0x640;
            d[1].Name = 0x520; d[1].OriginalFirstThunk = 0x680; d[1].FirstThunk = 0x6C0;
            std::strcpy(reinterpret_cast<char *>(b + 0x500), "KERNEL32.dll");
            std::strcpy(reinterpret_cast<char *>(b + 0x520), "XINPUT9_1_0.dll");
            reinterpret_cast<uint64_t *>(b + 0x600)[0] = 0x700;
            std::strcpy(reinterpret_cast<char *>(b + 0x702), "Sleep");
            reinterpret_cast<uint64_t *>(b + 0x680)[0] = 0x720;
            reinterpret_cast<uint64_t *>(b + 0x680)[1] = 0x740;
            std::strcpy(reinterpret_cast<char *>(b + 0x722), "XInputSetState");
            std::strcpy(reinterpret_cast<char *>(b + 0x742), "XInputGetState");
            slot = reinterpret_cast<void **>(b + 0x6C8);
            *slot = reinterpret_cast<void *>(&fake_xinput);
        }
        DWORD call(DWORD user, XINPUT_STATE *s) { return reinterpret_cast<DWORD(WINAPI *)(DWORD, XINPUT_STATE *)>(*slot)(user, s); }
    };

    void gamepad(Image &image)
    {
        CHECK(hook::patch_xinput(image.bytes.data()) && *image.slot != reinterpret_cast<void *>(&fake_xinput));
        XINPUT_STATE s = {};
        hook::set_filtering(false, now());
        CHECK(image.call(1, &s) == ERROR_SUCCESS && (s.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) != 0);
        hook::set_filtering(true, now());
        CHECK(image.call(1, &s) == ERROR_SUCCESS && s.Gamepad.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START) && s.Gamepad.sThumbLX == 123 && s.dwPacketNumber == 7);
        CHECK(hook::raw_mask(now()) == pitmod::kDPadBitLeft);
        CHECK(image.call(0, &s) == ERROR_DEVICE_NOT_CONNECTED && image.call(9, &s) == ERROR_DEVICE_NOT_CONNECTED);
        hook::set_filtering(false, now());
    }

    // The DirectInput of this PC: do all devices share one function table, and how long does hooking take?
    void real()
    {
        const HMODULE m = LoadLibraryW(L"dinput8.dll");
        const char *why = "";
        LARGE_INTEGER f, a, b;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        const bool ok = hook::install(&why);
        QueryPerformanceCounter(&b);
        CHECK(ok && hook::installed());
        std::printf("  DirectInput: %d function table(s), first install %.1f ms, \"%s\"\n", hook::stats().tables, 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(f.QuadPart), why);

        using CreateFn = HRESULT(WINAPI *)(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
        const GUID iid = {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
        const GUID ids[2] = {{0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}}, {0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}}};
        IDirectInput8W *in = nullptr;
        CHECK(SUCCEEDED(reinterpret_cast<CreateFn>(reinterpret_cast<void *>(GetProcAddress(m, "DirectInput8Create")))(GetModuleHandleW(nullptr), 0x0800, iid, reinterpret_cast<void **>(&in), nullptr)));
        if (in == nullptr)
            return;
        std::vector<GUID> all = {ids[0], ids[1]};
        in->EnumDevices(DI8DEVCLASS_GAMECTRL, [](const DIDEVICEINSTANCEW *d, void *out) -> BOOL { std::printf("  connected: %ls\n", d->tszProductName); static_cast<std::vector<GUID> *>(out)->push_back(d->guidInstance); return DIENUM_CONTINUE; }, &all, DIEDFL_ATTACHEDONLY);
        void **first = nullptr;
        for (const GUID &g : all)
        {
            IDirectInputDevice8W *d = nullptr;
            if (FAILED(in->CreateDevice(g, &d, nullptr)))
                continue;
            void **table = *reinterpret_cast<void ***>(d);
            if (first == nullptr)
                first = table;
            std::printf("  device table %p%s\n", static_cast<void *>(table), table == first ? "" : "  (another one)");
            uint8_t keys[256];
            CHECK(FAILED(d->GetDeviceState(256, keys)));     // no format yet: the real answer comes through
            DIPROPDWORD p = {};
            p.diph = {sizeof(p), sizeof(p.diph), 0, DIPH_DEVICE};
            if (SUCCEEDED(d->GetProperty(DIPROP_VIDPID, &p.diph)))
                std::printf("  VID:PID %04X:%04X\n", LOWORD(p.dwData), HIWORD(p.dwData));
            d->Release();
        }
        hook::uninstall();
        IDirectInputDevice8W *d = nullptr;
        in->CreateDevice(ids[0], &d, nullptr);
        HMODULE owner = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>((*reinterpret_cast<void ***>(d))[9]), &owner);
        CHECK(owner == m && !hook::installed());             // put back
        d->Release();
        CHECK(hook::install(&why));                          // and again, for the tests with the made-up devices
        in->Release();
    }
}

// The installed game file, mapped but not started: is the import where we look for it? Only our copy in memory is changed.
namespace
{
    void game_file()
    {
        const HMODULE exe = LoadLibraryExW(L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Automobilista 2\\AMS2AVX.exe", nullptr, DONT_RESOLVE_DLL_REFERENCES);
        if (exe == nullptr)
        {
            std::printf("  game file not found, skipped\n");
            return;
        }
        // The XInputGetState import of the installed build (dev notes, v0.17.0; 1.7.0.24: read from its import table, 2026-12-19).
        pitmod::build_guard::Identity id;
        pitmod::build_guard::read_identity(L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Automobilista 2\\AMS2AVX.exe", &id);
        const size_t at = std::strcmp(id.version, "1.6.9.96") == 0 ? 0x1E1B018 : (std::strcmp(id.version, "1.7.0.24") == 0 || std::strcmp(id.version, "1.7.0.25") == 0) ? 0x1E2A018 :
            (std::strcmp(id.version, "1.7.1.0") == 0 || std::strcmp(id.version, "1.7.1.1") == 0) ? 0x1E2C018 : 0;
        CHECK(at != 0);
        if (at == 0)
        {
            FreeLibrary(exe);
            return;
        }
        void **slot = reinterpret_cast<void **>(reinterpret_cast<uint8_t *>(exe) + at);
        void *before = *slot;
        CHECK(hook::patch_xinput(exe) && *slot != before);
        const char *why = "";
        hook::install(&why);
        hook::uninstall();
        CHECK(*slot == before);
        std::printf("  installed game file: XInputGetState import found\n");
        FreeLibrary(exe);
    }
}

int main()
{
    pitmod::build_guard::force_mode_for_test(pitmod::build_guard::Mode::full);   // the hooks only go in on a known game version
    g_vtable[3] = reinterpret_cast<void *>(&fake_capabilities);
    g_vtable[5] = reinterpret_cast<void *>(&fake_property);
    g_vtable[9] = reinterpret_cast<void *>(&fake_state);
    g_vtable[10] = reinterpret_cast<void *>(&fake_data);
    g_vtable[11] = reinterpret_cast<void *>(&fake_format);
    Image image;

    CHECK(hook::raw_mask(now()) == 0);
    real();
    Fake f = wheel();
    CHECK(hook::patch_device(&f) && hook::stats().tables >= 2 && g_vtable[9] != reinterpret_cast<void *>(&fake_state));
    fake_wheel();
    fake_keyboard();
    picked_keys();
    own_format();
    wheel_buttons();
    gamepad(image);

    hook::uninstall();
    CHECK(g_vtable[9] == reinterpret_cast<void *>(&fake_state) && g_vtable[10] == reinterpret_cast<void *>(&fake_data) && g_vtable[11] == reinterpret_cast<void *>(&fake_format));
    CHECK(*image.slot == reinterpret_cast<void *>(&fake_xinput) && hook::raw_mask(now()) == 0);
    CHECK(poll(f, 9000) == 9000);

    // On an unknown game version (build guard Safe mode) nothing is hooked.
    const char *why = "";
    pitmod::build_guard::force_mode_for_test(pitmod::build_guard::Mode::safe);
    CHECK(!hook::install(&why) && !hook::installed() && g_vtable[9] == reinterpret_cast<void *>(&fake_state));
    pitmod::build_guard::force_mode_for_test(pitmod::build_guard::Mode::full);

    // Somebody hooks on top of us: we stay, only pass on, and a new install must not make a circle.
    CHECK(hook::install(&why));
    g_below = g_vtable[9];
    g_vtable[9] = reinterpret_cast<void *>(&foreign_state);
    hook::set_filtering(true, now());
    CHECK(poll(f, 9000) == kPovCentred);
    hook::uninstall();
    CHECK(g_vtable[9] == reinterpret_cast<void *>(&foreign_state) && poll(f, 9000) == 9000);
    CHECK(hook::install(&why));
    hook::set_filtering(true, now());
    CHECK(poll(f, 9000) == kPovCentred);
    hook::uninstall();
    CHECK(poll(f, 9000) == 9000);

    game_file();
    std::printf("dpad_hook: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
