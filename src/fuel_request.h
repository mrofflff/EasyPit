#pragma once

// v1.1.15: "Stop fuelling automatically" without a tyre pick, also with the tyre menu off. Says once per pit request that the litres
// have to go to the game; the monitor then sends them with the tyre the pit plan already has (game_tyre::tyre_keep).
// Pure logic, no game calls (tests/test_tyre_menu.cpp).

namespace pitmod
{
    class FuelRequest
    {
    public:
        struct Inputs
        {
            bool active = false;       // guarded single-player session, the setting on, and nothing else sends the fuel
            bool ready = false;        // connected to the game's pit menu
            bool playing = false;      // game state: playing (not paused, not restarting)
            bool requested = false;    // pit schedule: the player's request
            bool no_request = false;   // pit schedule: none
            bool in_box = false;       // pit mode: in the box: too late, the crew works from what the game has
            bool leaving = false;      // pit mode: driving out
            int litres = -1;           // -1: not a race, or not known yet
        };

        // True once per pit request.
        bool update(const Inputs &in)
        {
            const bool edge = in.requested && !m_requested;
            m_requested = in.requested;
            if (in.no_request)
                m_done = m_stopped = false;
            else if (in.playing && in.in_box)
                m_done = m_stopped = true;
            else if (m_stopped && edge && !in.leaving)
                m_done = m_stopped = false;             // the next request, and the schedule was never seen as "none" after the stop
            if (!in.active || !in.ready || !in.playing || !in.requested || in.in_box || in.leaving || m_done || in.litres < 0)
                return false;
            m_done = true;
            return true;
        }

        void sent() { m_done = true; }                  // a tyre pick took the fuel with it

    private:
        bool m_requested = false, m_done = false, m_stopped = false;
    };
}
