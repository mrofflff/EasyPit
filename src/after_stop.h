#pragma once

// v0.49.1: after every stop the mod undoes its own tyre change. The game keeps the last tyre choice in its pit plan, so a later stop
// without a pit request (a drive-in after a crash) fitted those tyres again (Gateway 2026-12-21: Soft from stop 1 went on again in
// the repair stop). Once the car has left the box and is back on the track with no pit request, update() says so once; the monitor
// then puts back the tyre the pit plan had before the mod's first change (unless the player changed it since).
// Pure logic, no game calls.

namespace pitmod
{
    class AfterStop
    {
    public:
        struct Inputs
        {
            bool active = false;       // guarded single-player session with the setting on
            bool in_box = false;       // pit mode: in the box (a stop is going on)
            bool on_track = false;     // pit mode: none (out of the pit lane)
            bool no_request = false;   // pit schedule: none
            bool playing = false;      // game state: playing (not paused, not restarting)
        };

        // True once per stop: now is the time to undo the mod' tyre change.
        bool update(const Inputs &in)
        {
            if (!in.active)
            {
                m_was_in_box = m_due = false;
                return false;
            }
            if (in.in_box)
            {
                m_was_in_box = true;
                m_due = false;
                return false;
            }
            if (m_was_in_box)
            {
                m_was_in_box = false;
                m_due = true;
            }
            if (m_due && in.on_track && in.no_request && in.playing)
            {
                m_due = false;
                return true;
            }
            return false;
        }

        bool due() const { return m_due; }

    private:
        bool m_was_in_box = false;
        bool m_due = false;
    };
}
