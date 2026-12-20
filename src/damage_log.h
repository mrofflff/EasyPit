// EasyPit (v0.47.0, test D0b): a read-only damage log around pit stops. Writes nothing to the game.
//
// The shared memory has the car's damage (mCrashState, mAeroDamage, mEngineDamage, mSuspensionDamage[4], mBrakeDamage[4]). While a
// pit stop is asked for or under way (mPitSchedule not NONE, or mPitMode DRIVING_INTO_PITS / IN_PIT / DRIVING_OUT_OF_PITS), DamageLog
// writes a "Damage:" line every time one of them changes (at 3 decimals), and one snapshot at the pit request, at the pit-lane entry,
// when the car stops in the box and when it leaves. The seconds are counted from the car stopping in the box, the same moment and the
// same clock (GetTickCount64) as the "Crew: N s" lines, so the two can be lined up.
//
// crew_log also writes the damage next to every repair-related crew request (repair_request()), and marks a repair request whose
// numbers change while the rest stays the same as "Repair progress?" (a value that counts during the repair, like #30 for the jack).
//
// Pure C++, tested offline in tests/test_damage_log.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pitmod::damage
{
    struct Values
    {
        unsigned crash = 0;
        float aero = 0, engine = 0;
        float suspension[4] = {}, brake[4] = {};   // FL FR RL RR
    };
    bool same(const Values &a, const Values &b);    // at 3 decimals
    std::string text(const Values &v);              // "crash 0, aero 0.141, engine 0.000, suspension 0.024 0 0 0, brake 0 0 0 0"
    std::string changes(const Values &from, const Values &to);   // only what changed: "aero 0.141 -> 0.000, suspension FL 0.024 -> 0.000"

    // #4 to #18, #21, #34, #35, #37, and every request that has no name yet (crew_stop.h names the others).
    bool repair_request(int request);

    // The game's own numbers (SharedMemory.h).
    constexpr unsigned kPitNone = 0, kDrivingIn = 1, kInPit = 2, kDrivingOut = 3;
    constexpr unsigned kScheduleNone = 0;

    class DamageLog
    {
    public:
        static constexpr size_t kMaxLines = 400;    // per pit stop, in case a value never settles

        // Every fresh shared-memory read. Returns the lines to write.
        std::vector<std::string> update(uint64_t now_ms, unsigned pit_mode, unsigned pit_schedule, const Values &v);
        void reset();                               // session over / box unticked
        bool watching() const { return m_watching; }

    private:
        std::string when(uint64_t now_ms) const;
        void line(std::vector<std::string> *out, std::string s);
        bool m_watching = false, m_known = false, m_stopped = false;
        unsigned m_mode = kPitNone, m_schedule = kScheduleNone;
        uint64_t m_box_at = 0;
        Values m_last;
        size_t m_lines = 0;
    };
}
