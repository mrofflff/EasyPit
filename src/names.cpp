#include "names.h"

#include "ams2_shm.h"

namespace
{
    template <size_t N>
    const char *pick(const char *const (&table)[N], unsigned int v)
    {
        return v < N ? table[v] : "?";
    }
}

// Order follows the enums in SharedMemory.h (v14). The static_asserts catch a reordered header.
const char *pitmod::names::game_state(unsigned int v)
{
    static const char *const t[] = { "EXITED", "FRONT_END", "INGAME_PLAYING", "INGAME_PAUSED",
        "INGAME_INMENU_TIME_TICKING", "INGAME_RESTARTING", "INGAME_REPLAY", "FRONT_END_REPLAY" };
    static_assert(ams2::GAME_INGAME_PAUSED == 3 && ams2::GAME_FRONT_END_REPLAY == 7);
    return pick(t, v);
}

const char *pitmod::names::session_state(unsigned int v)
{
    static const char *const t[] = { "INVALID", "PRACTICE", "TEST", "QUALIFY", "FORMATION_LAP", "RACE", "TIME_ATTACK" };
    static_assert(ams2::SESSION_RACE == 5 && ams2::SESSION_TIME_ATTACK == 6);
    return pick(t, v);
}

const char *pitmod::names::race_state(unsigned int v)
{
    static const char *const t[] = { "INVALID", "NOT_STARTED", "RACING", "FINISHED", "DISQUALIFIED", "RETIRED", "DNF" };
    static_assert(ams2::RACESTATE_RACING == 2 && ams2::RACESTATE_DNF == 6);
    return pick(t, v);
}

const char *pitmod::names::pit_mode(unsigned int v)
{
    static const char *const t[] = { "NONE", "DRIVING_INTO_PITS", "IN_PIT", "DRIVING_OUT_OF_PITS", "IN_GARAGE",
        "DRIVING_OUT_OF_GARAGE" };
    static_assert(ams2::PIT_MODE_IN_PIT == 2 && ams2::PIT_MODE_DRIVING_OUT_OF_GARAGE == 5);
    return pick(t, v);
}

const char *pitmod::names::pit_schedule(unsigned int v)
{
    static const char *const t[] = { "NONE", "PLAYER_REQUESTED", "ENGINEER_REQUESTED", "DAMAGE_REQUESTED", "MANDATORY",
        "DRIVE_THROUGH", "STOP_GO", "PITSPOT_OCCUPIED" };
    static_assert(ams2::PIT_SCHEDULE_PLAYER_REQUESTED == 1 && ams2::PIT_SCHEDULE_PITSPOT_OCCUPIED == 7);
    return pick(t, v);
}
