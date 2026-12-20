// EasyPit: decides whether the mod may be active (single-player session on track) or must stay passive.
//
// Rule (Step 2, see the dev notes): active only while ALL of these hold
//   - shared memory is readable and reports version 14
//   - the game is in a session on track: INGAME_PLAYING, INGAME_PAUSED, INGAME_RESTARTING or
//     INGAME_INMENU_TIME_TICKING (seen in single player in the garage menu, test 2026-12-11)
//   - no multiplayer evidence has been seen since the last return to the menus
// Multiplayer evidence (latched until the game is back in FRONT_END):
//   - any participant has a nationality set (SharedMemory.h: "SP AND UNSET = 0")
//   - mSessionIsPrivate is true (only exists for online sessions)
// Pure logic, no Windows calls, so it can be tested offline against recordings.
#pragma once

#include "ams2_shm.h"

namespace pitmod
{
    class SessionGuard
    {
    public:
        // shm_ok: the reader returned a consistent snapshot with the right version.
        // Returns true when the result (active flag or reason) changed this call.
        bool update(bool shm_ok, const ams2::SharedMemory &sm);

        bool active() const { return m_active; }
        const char *reason() const { return m_reason; }
        bool multiplayer_latched() const { return m_mp_latched; }
        const char *multiplayer_evidence() const { return m_mp_evidence; }

    private:
        bool m_active = false;
        const char *m_reason = "starting";
        bool m_mp_latched = false;
        const char *m_mp_evidence = "";
    };
}
