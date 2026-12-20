// Offline unit tests for src/dpad_input (Step 3). No framework: each CHECK prints on failure, exit code 1 if any failed.
// Run with: ctest --preset release   (or build\Release\test_dpad_input.exe)

#include "dpad_input.h"

#include <cstdio>

using pitmod::DPadDir;
using pitmod::DPadInput;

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

    constexpr uint32_t U = pitmod::kDPadBitUp, D = pitmod::kDPadBitDown, L = pitmod::kDPadBitLeft, R = pitmod::kDPadBitRight;

    void single_press()
    {
        DPadInput in;
        auto p = in.update(0, 0);
        CHECK(p.count == 0);
        p = in.update(U, 16);
        CHECK(p.count == 1 && p.dir[0] == DPadDir::up);
        p = in.update(0, 100);
        CHECK(p.count == 0);   // release gives no event
        CHECK(in.press_count(DPadDir::up) == 1);
        CHECK(in.press_count(DPadDir::down) == 0);
        CHECK(in.has_last_press() && in.last_press() == DPadDir::up);
        CHECK(in.last_raw() == 0);
    }

    void hold_gives_one_event()
    {
        DPadInput in;
        int events = 0;
        for (uint64_t t = 0; t <= 3000; t += 16)   // held for 3 s at ~60 polls/s
            events += in.update(R, t).count;
        CHECK(events == 1);
        CHECK(in.press_count(DPadDir::right) == 1);
        CHECK(in.last_raw() == R);
    }

    void bounce_inside_window()
    {
        DPadInput in(60);
        CHECK(in.update(L, 1000).count == 1);
        CHECK(in.update(0, 1010).count == 0);   // contact bounce: off ...
        CHECK(in.update(L, 1020).count == 0);   // ... and on again 20 ms after the press: ignored
        CHECK(in.update(0, 1030).count == 0);
        CHECK(in.update(L, 1059).count == 0);   // 59 ms: still inside
        CHECK(in.update(0, 1100).count == 0);
        CHECK(in.press_count(DPadDir::left) == 1);
        CHECK(in.bounces_ignored() == 2);
        // Outside the window counts as a new press.
        CHECK(in.update(L, 1060 + 100).count == 1);
        CHECK(in.press_count(DPadDir::left) == 2);
    }

    void bounce_does_not_block_other_directions()
    {
        DPadInput in(60);
        CHECK(in.update(U, 0).count == 1);
        CHECK(in.update(0, 10).count == 0);
        auto p = in.update(D, 20);   // a different direction inside Up's window is a real press
        CHECK(p.count == 1 && p.dir[0] == DPadDir::down);
    }

    void two_directions_together()
    {
        DPadInput in;
        auto p = in.update(U | R, 0);
        CHECK(p.count == 2);
        CHECK(p.dir[0] == DPadDir::up && p.dir[1] == DPadDir::right);
        // Adding a third while the two are held: only the new bit is a press.
        p = in.update(U | R | D, 16);
        CHECK(p.count == 1 && p.dir[0] == DPadDir::down);
        // Releasing one while others stay held: nothing.
        p = in.update(U | D, 32);
        CHECK(p.count == 0);
        CHECK(in.press_count(DPadDir::up) == 1 && in.press_count(DPadDir::right) == 1 && in.press_count(DPadDir::down) == 1);
        CHECK(in.press_count(DPadDir::left) == 0);
    }

    void all_four_at_once()
    {
        DPadInput in;
        auto p = in.update(U | D | L | R, 0);
        CHECK(p.count == 4);
        CHECK(p.dir[0] == DPadDir::up && p.dir[1] == DPadDir::down && p.dir[2] == DPadDir::left && p.dir[3] == DPadDir::right);
    }

    void release_and_repress()
    {
        DPadInput in(60);
        CHECK(in.update(D, 0).count == 1);
        CHECK(in.update(D, 50).count == 0);
        CHECK(in.update(0, 150).count == 0);
        auto p = in.update(D, 300);
        CHECK(p.count == 1 && p.dir[0] == DPadDir::down);
        CHECK(in.update(0, 400).count == 0);
        CHECK(in.update(D, 500).count == 1);
        CHECK(in.press_count(DPadDir::down) == 3);
        CHECK(in.bounces_ignored() == 0);
    }

    void ignores_other_bits()
    {
        DPadInput in;
        CHECK(in.update(0x10 | 0x2000 | 0x80000000u, 0).count == 0);
        CHECK(in.last_raw() == 0);
        auto p = in.update(0x10 | U, 16);
        CHECK(p.count == 1 && p.dir[0] == DPadDir::up);
    }

    void consuming_flag_does_not_change_detection()
    {
        DPadInput in;
        CHECK(!in.consuming());
        CHECK(in.update(U, 0).count == 1);
        in.set_consuming(true);
        CHECK(in.consuming());
        CHECK(in.update(0, 100).count == 0);
        CHECK(in.update(U, 200).count == 1);
        in.set_consuming(false);
        CHECK(!in.consuming());
        CHECK(in.press_count(DPadDir::up) == 2);
    }

    void debounce_configurable()
    {
        DPadInput in(0);   // no debounce: every rising edge counts
        CHECK(in.update(R, 0).count == 1);
        CHECK(in.update(0, 1).count == 0);
        CHECK(in.update(R, 2).count == 1);
        in.set_debounce_ms(200);
        CHECK(in.debounce_ms() == 200);
        CHECK(in.update(0, 3).count == 0);
        CHECK(in.update(R, 150).count == 0);   // 148 ms after the last press: inside 200
        CHECK(in.update(0, 160).count == 0);
        CHECK(in.update(R, 202).count == 1);
        CHECK(in.update(0, 210).count == 0);
        CHECK(in.update(R, 402).count == 1);   // exactly 200 ms after the last press: counts
    }

    void reset_and_clock_backwards()
    {
        DPadInput in(60);
        CHECK(in.update(L, 1000).count == 1);
        in.reset();
        CHECK(in.last_raw() == 0);
        CHECK(in.update(L, 1020).count == 0);   // still held after reset, inside the window: no double press
        in.reset();
        CHECK(in.update(L, 2000).count == 1);   // held after reset, outside the window: new press
        in.update(0, 2100);
        CHECK(in.update(L, 500).count == 0);    // clock went backwards: treated as inside the window
    }

    void names()
    {
        CHECK(pitmod::dpad_dir_bit(DPadDir::up) == 0x1 && pitmod::dpad_dir_bit(DPadDir::down) == 0x2);
        CHECK(pitmod::dpad_dir_bit(DPadDir::left) == 0x4 && pitmod::dpad_dir_bit(DPadDir::right) == 0x8);
        CHECK(pitmod::dpad_dir_name(DPadDir::left)[0] == 'L');
    }
}

int main()
{
    struct Test { const char *name; void (*fn)(); };
    const Test tests[] = {
        {"single press", single_press},
        {"hold gives one event", hold_gives_one_event},
        {"bounce inside debounce window", bounce_inside_window},
        {"bounce does not block other directions", bounce_does_not_block_other_directions},
        {"two directions together", two_directions_together},
        {"all four at once", all_four_at_once},
        {"release and re-press", release_and_repress},
        {"ignores non-D-pad bits", ignores_other_bits},
        {"consuming flag", consuming_flag_does_not_change_detection},
        {"debounce configurable", debounce_configurable},
        {"reset and clock backwards", reset_and_clock_backwards},
        {"names and bits", names},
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
