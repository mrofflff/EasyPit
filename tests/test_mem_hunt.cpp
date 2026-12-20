// Offline test for the Step 5 hunt scan core (src/mem_hunt.cpp built with PITMOD_HUNT_TEST: no ReShade/ImGui).
// Plants a "tyre choice" value in this process and plays the guided steps against it, with decoys that a real
// game has too: a value that keeps changing, a menu-cursor value that changes along with the tyre and also while
// only the cursor moves, and a value that toggles but never comes back to the first state's value.

#include "mem_hunt.h"

#include <windows.h>

#include <cstdio>
#include <string>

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

    // The planted values sit in their own block, as game data would.
    struct Game
    {
        volatile uint32_t tyre;      // the value we hunt
        volatile uint32_t ticker;    // changes all the time
        volatile uint32_t cursor;    // pit-menu cursor: moves with tyre changes and during step 3
        volatile uint32_t drifter;   // changes with the tyre, but to new values each time
        volatile uint8_t tyre_byte[4];   // a byte-sized copy of the tyre value (seen as an aligned 4-byte slot)
        volatile uint32_t *widget;       // a menu item that points at the tyre value
        uint8_t marker[8];               // for the find command
    };

    Game *g = nullptr;

    void set_tyre(uint32_t v)
    {
        g->tyre = v;
        g->tyre_byte[0] = static_cast<uint8_t>(v);
        g->cursor = g->cursor + 1;
        g->drifter = g->drifter + 100;
    }
    void tick() { g->ticker = g->ticker + 1; }

    uint64_t addr(volatile void *p) { return reinterpret_cast<uint64_t>(const_cast<void *>(p)); }

    bool next(bool skip = false)
    {
        tick();
        return pitmod::hunt::test::run_next(skip);
    }

    void full_run(bool third)
    {
        pitmod::hunt::test::reset();
        g->tyre = 0;   // first compound = index 0
        g->tyre_byte[0] = 0;
        CHECK(next());   // 0: snapshot
        CHECK(pitmod::hunt::test::count() > 1000);
        set_tyre(1);
        CHECK(next());   // 2: changed (candidates move into memory)
        CHECK(pitmod::hunt::test::contains(addr(&g->tyre)));
        CHECK(pitmod::hunt::test::contains(addr(&g->cursor)));
        CHECK(pitmod::hunt::test::contains(addr(&g->ticker)));
        CHECK(next());   // 3: wait, nothing changes but the ticker
        CHECK(!pitmod::hunt::test::contains(addr(&g->ticker)));
        CHECK(pitmod::hunt::test::contains(addr(&g->tyre)));
        g->cursor = g->cursor + 5;   // 4: cursor moves, tyre stays
        CHECK(next());
        CHECK(!pitmod::hunt::test::contains(addr(&g->cursor)));
        CHECK(!pitmod::hunt::test::contains(addr(&g->ticker)));
        set_tyre(0);
        CHECK(next());   // 4: back to first
        CHECK(!pitmod::hunt::test::contains(addr(&g->drifter)));
        set_tyre(1);
        CHECK(next());   // 5: second again
        if (third)
        {
            set_tyre(2);
            CHECK(next());   // 6: third
        }
        else
        {
            CHECK(next(true));   // 6: skipped
        }
        set_tyre(0);
        CHECK(next());   // 7: first again -> done
        CHECK(pitmod::hunt::test::step() == 8);
        CHECK(pitmod::hunt::test::contains(addr(&g->tyre)));
        CHECK(pitmod::hunt::test::contains(addr(&g->tyre_byte[0])));
        CHECK(!pitmod::hunt::test::contains(addr(&g->ticker)));
        CHECK(!pitmod::hunt::test::contains(addr(&g->cursor)));
        CHECK(!pitmod::hunt::test::contains(addr(&g->drifter)));
        CHECK(pitmod::hunt::test::linked(addr(&g->widget), addr(&g->tyre)));
        std::printf("  %llu candidates left\n", static_cast<unsigned long long>(pitmod::hunt::test::count()));
        CHECK(pitmod::hunt::test::count() < 50);
        CHECK(!pitmod::hunt::test::run_next(false));   // finished
    }

    void inspect_commands()
    {
        char cmd[128];
        // The marker is built at run time, with a hole for the wildcard.
        for (int i = 0; i < 8; ++i)
            g->marker[i] = static_cast<uint8_t>(0xC1 + i * 7);
        std::snprintf(cmd, sizeof(cmd), "find C1 C8 ?? D6 DD E4 EB F2");
        CHECK(pitmod::hunt::test::inspect(cmd) >= 1);
        CHECK(pitmod::hunt::test::inspect("find C1 ZZ 00 00") == ~0ull);   // bad pattern
        std::snprintf(cmd, sizeof(cmd), "ptr %llX", static_cast<unsigned long long>(addr(&g->tyre)));
        const uint64_t hits = pitmod::hunt::test::inspect(cmd);
        CHECK(hits >= 1 && hits != ~0ull);
        std::snprintf(cmd, sizeof(cmd), "peek %llX 64", static_cast<unsigned long long>(addr(&g->tyre)));
        CHECK(pitmod::hunt::test::inspect(cmd) == 0);
        CHECK(pitmod::hunt::test::inspect("peek 10 64") == 0);   // unreadable address: reported, no crash
    }

    void skip_only_where_allowed()
    {
        pitmod::hunt::test::reset();
        CHECK(!pitmod::hunt::test::run_next(true));   // step 0 can't be skipped
        CHECK(pitmod::hunt::test::step() == 0);
    }
}

int main()
{
    g = static_cast<Game *>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    g->widget = &g->tyre;
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = std::wstring(tmp) + L"EasyPit_hunt_test";
    pitmod::hunt::init(dir);

    std::printf("run with a third compound\n");
    full_run(true);
    std::printf("run with the third step skipped\n");
    full_run(false);
    skip_only_where_allowed();
    inspect_commands();

    pitmod::hunt::shutdown();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
