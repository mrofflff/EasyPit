// Offline tests for src/dpad_filter: hat values, and what the game may see of the D-pad while our menu is open.

#include "dpad_filter.h"

#include <cstdio>
#include <initializer_list>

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

    constexpr uint32_t U = kDPadBitUp, D = kDPadBitDown, L = kDPadBitLeft, R = kDPadBitRight;

    void angles()
    {
        CHECK(pov_to_bits(0) == U && pov_to_bits(4500) == (U | R) && pov_to_bits(9000) == R && pov_to_bits(13500) == (D | R));
        CHECK(pov_to_bits(18000) == D && pov_to_bits(22500) == (D | L) && pov_to_bits(27000) == L && pov_to_bits(31500) == (U | L));
        CHECK(pov_to_bits(35999) == U && pov_to_bits(33750) == U && pov_to_bits(33749) == (U | L) && pov_to_bits(2249) == U && pov_to_bits(2250) == (U | R));
        CHECK(pov_to_bits(kPovCentred) == 0 && pov_to_bits(0xFFFF) == 0 && pov_to_bits(36000) == 0 && pov_to_bits(0x12345678) == 0);
        CHECK(pov_valid(kPovCentred) && pov_valid(0xFFFF) && pov_valid(0) && pov_valid(35999) && !pov_valid(36000) && !pov_valid(0x80808080));
        for (uint32_t pov = 0; pov < 36000; pov += 4500)
            CHECK(bits_to_pov(pov_to_bits(pov)) == pov);
        CHECK(bits_to_pov(0) == kPovCentred && bits_to_pov(U | D) == kPovCentred && bits_to_pov(U | D | L) == 27000);
    }

    void off()
    {
        HoldFilter f;
        for (uint32_t pov : {0u, 1234u, 9000u, 35999u, kPovCentred, 0xFFFFu, 77777u})
            CHECK(f.apply_pov(pov, false) == pov);      // exactly as it came
        CHECK(f.presses_hidden() == 0 && f.hidden() == 0);
    }

    // Up, Up confirms a tyre; the menu closes while Up is still down.
    void held_at_close()
    {
        HoldFilter f;
        CHECK(f.apply(U, true) == 0 && f.raw() == U);
        CHECK(f.apply(0, true) == 0);
        CHECK(f.apply(U, true) == 0 && f.presses_hidden() == 2);
        CHECK(f.apply(U, false) == 0);
        CHECK(f.apply(U, false) == 0);
        CHECK(f.apply(U | R, false) == R);              // a new direction is a new press
        CHECK(f.apply(0, false) == 0 && f.hidden() == 0);
        CHECK(f.apply(U, false) == U);                  // let go and pressed again: the game's
        CHECK(f.presses_hidden() == 2);
    }

    // A direction the game already saw: it looks let go while the menu is open, and does not come back by itself.
    void held_at_open()
    {
        HoldFilter f;
        CHECK(f.apply(L, false) == L);
        CHECK(f.apply(L, true) == 0);
        CHECK(f.apply(L, false) == 0);
        CHECK(f.apply(0, false) == 0);
        CHECK(f.apply(L, false) == L);
        CHECK(f.presses_hidden() == 0);                 // pressed before the menu
    }

    void hat()
    {
        HoldFilter f;
        CHECK(f.apply_pov(9000, true) == kPovCentred && f.raw() == R);
        CHECK(f.apply_pov(9000, false) == kPovCentred);
        CHECK(f.apply_pov(13500, false) == 18000);      // Right still hidden, Down is new
        CHECK(f.apply_pov(kPovCentred, false) == kPovCentred);
        CHECK(f.apply_pov(9010, false) == 9010);
        CHECK(f.apply_pov(0x80808080, true) == 0x80808080 && f.raw() == R);   // not a hat value
        f.reset();
        CHECK(f.raw() == 0 && f.hidden() == 0);
        CHECK(f.apply_pov(4500, true) == kPovCentred && f.presses_hidden() == 3);   // a diagonal is two
    }

    // Never a direction the game did not have to see, for every order of three states and the menu being open or not.
    void all()
    {
        for (uint32_t a = 0; a < 16; ++a)
            for (uint32_t b = 0; b < 16; ++b)
                for (uint32_t c = 0; c < 16; ++c)
                    for (int menu = 0; menu < 8; ++menu)
                    {
                        HoldFilter f;
                        const uint32_t raw[3] = {a, b, c};
                        uint32_t blocked = 0;
                        for (int i = 0; i < 3; ++i)
                        {
                            const bool on = (menu >> i & 1) != 0;
                            const uint32_t seen = f.apply(raw[i], on);
                            blocked = on ? raw[i] : blocked & raw[i];
                            CHECK(seen == (raw[i] & ~blocked) && f.raw() == raw[i]);
                        }
                    }
    }
}

// v0.39.0: wheel buttons, one bit each, all 32 of them; apply() still only takes the four directions.
void wheel_bits()
{
    HoldFilter f;
    const uint32_t box6 = 1u << 31, next = 1u << 9;
    CHECK(f.apply_bits(box6 | next, true) == 0 && f.presses_hidden() == 2);
    CHECK(f.apply_bits(box6, false) == 0);              // still held from the menu: still hidden
    CHECK(f.apply_bits(box6 | next, false) == next);    // pressed again after the menu: the game's
    CHECK(f.apply_bits(0, false) == 0 && f.hidden() == 0);
    HoldFilter g;
    CHECK(g.apply(box6 | U, false) == U);

    // v1.1.1: two groups. One ends while its button is held, the other goes on.
    HoldFilter h;
    CHECK(h.apply_some(box6 | next, box6 | next) == 0);
    CHECK(h.apply_some(box6 | next, box6) == 0);        // next: held from before, still hidden
    CHECK(h.apply_some(box6, box6) == 0 && h.apply_some(box6 | next, box6) == next);
    CHECK(h.presses_hidden() == 2);
}

namespace
{
    // Keys, and hats of which only some directions are ours (v1.1.24).
    void keys_and_parts()
    {
        pitmod::KeyFilter k;
        CHECK(k.apply(30, true, false) && !k.apply(31, true, true) && !k.apply(31, true, true) && k.presses_hidden() == 1);
        CHECK(!k.apply(31, true, false) && k.hidden()[31]);                  // our menu closed: hidden until it is let go
        CHECK(!k.apply(31, false, false) && !k.hidden().any() && k.apply(31, true, false));
        pitmod::HoldFilter h;
        CHECK(h.apply_pov_some(0, pitmod::kDPadBitDown) == 0 && h.apply_pov_some(18000, pitmod::kDPadBitDown) == pitmod::kPovCentred);
        CHECK(h.apply_pov_some(pitmod::kPovCentred, pitmod::kDPadBitDown) == pitmod::kPovCentred && h.apply_pov_some(9000, pitmod::kDPadBitDown) == 9000);
    }
}

int main()
{
    keys_and_parts();
    wheel_bits();
    angles();
    off();
    held_at_close();
    held_at_open();
    hat();
    all();
    std::printf("dpad_filter: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
