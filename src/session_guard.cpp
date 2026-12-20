#include "session_guard.h"

bool pitmod::SessionGuard::update(bool shm_ok, const ams2::SharedMemory &sm)
{
    bool active = false;
    const char *reason = nullptr;

    if (!shm_ok)
    {
        reason = "no shared memory";
    }
    else
    {
        const unsigned int gs = sm.mGameState;
        if (gs == ams2::GAME_EXITED || gs == ams2::GAME_FRONT_END || gs == ams2::GAME_FRONT_END_REPLAY)
        {
            m_mp_latched = false; // new session starts from the menus
            m_mp_evidence = "";
        }

        if (!m_mp_latched)
        {
            if (sm.mSessionIsPrivate)
                m_mp_evidence = "private online session";
            else
            {
                const int n = sm.mNumParticipants;
                for (int i = 0; i < n && i < ams2::STORED_PARTICIPANTS_MAX; ++i)
                {
                    if (sm.mParticipantInfo[i].mIsActive && sm.mNationalities[i] != 0)
                    {
                        m_mp_evidence = "participant nationality set";
                        break;
                    }
                }
            }
            m_mp_latched = m_mp_evidence[0] != '\0';
        }

        if (gs == ams2::GAME_EXITED || gs == ams2::GAME_FRONT_END || gs == ams2::GAME_FRONT_END_REPLAY)
            reason = "in menus";
        else if (gs == ams2::GAME_INGAME_REPLAY)
            reason = "replay";
        else if (m_mp_latched)
            reason = "multiplayer";
        else if (gs != ams2::GAME_INGAME_PLAYING && gs != ams2::GAME_INGAME_PAUSED && gs != ams2::GAME_INGAME_RESTARTING &&
                 gs != ams2::GAME_INGAME_INMENU_TIME_TICKING)
            reason = "unknown game state";
        else if (sm.mViewedParticipantIndex < 0 || sm.mViewedParticipantIndex >= ams2::STORED_PARTICIPANTS_MAX)
            reason = "no viewed participant";
        else
        {
            active = true;
            reason = "single player";
        }
    }

    const bool changed = active != m_active || reason != m_reason;
    m_active = active;
    m_reason = reason;
    return changed;
}
