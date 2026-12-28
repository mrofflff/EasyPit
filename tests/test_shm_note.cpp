// Offline tests for src/shm_note.h: when the page says that the game can't be read.

#include "shm_note.h"

#include <cstdio>

using pitmod::ShmNote;
using Look = ShmNote::Look;

namespace
{
    int g_failed = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(std::printf("FAILED line %d: %s\n", __LINE__, #x))))

    // Looks every 100 ms from `from` to `to` (seconds); how long the note showed, in tenths.
    int run(ShmNote &n, Look look, int from, int to)
    {
        int shown = 0;
        for (int t = from * 10; t < to * 10; ++t)
        {
            n.update(look, 1000 + static_cast<uint64_t>(t) * 100);
            shown += n.show();
        }
        return shown;
    }
}

int main()
{
    {
        ShmNote n;                                           // a normal start: the game takes 28 s
        CHECK(!n.show() && run(n, Look::missing, 0, 28) == 0 && run(n, Look::readable, 28, 600) == 0);
    }
    {
        ShmNote n;                                           // Shared Memory is off; then the player turns it on
        CHECK(run(n, Look::missing, 0, 45) == 0 && run(n, Look::missing, 45, 60) == 150 && n.show());
        CHECK(run(n, Look::readable, 60, 61) == 0 && !n.show());
    }
    {
        ShmNote n;                                           // another version: no need to wait for the start
        CHECK(run(n, Look::wrong, 0, 5) == 0 && run(n, Look::wrong, 5, 6) == 10);
    }
    {
        ShmNote n;                                           // turned off while the game runs; one short gap is nothing
        run(n, Look::readable, 0, 10);
        CHECK(run(n, Look::missing, 10, 12) == 0 && run(n, Look::readable, 12, 13) == 0);
        CHECK(run(n, Look::missing, 13, 18) == 0 && run(n, Look::missing, 18, 19) == 10);
    }
    using pitmod::TopNote;
    CHECK(pitmod::top_note(true, true, false) == TopNote::shared_memory && pitmod::top_note(true, false, true) == TopNote::shared_memory);
    CHECK(pitmod::top_note(false, true, false) == TopNote::no_pit_button);
    CHECK(pitmod::top_note(false, true, true) == TopNote::none && pitmod::top_note(false, false, false) == TopNote::none);
    std::printf("shm_note: %d of %d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed == 0 ? 0 : 1;
}
