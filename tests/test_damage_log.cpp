// Offline tests for src/damage_log (v0.47.0, test D0b): when the damage is written around a pit stop, and which crew requests count as
// repair-related.

#include "damage_log.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace pitmod::damage;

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

    bool has(const std::vector<std::string> &lines, const char *part)
    {
        for (const std::string &l : lines)
            if (l.find(part) != std::string::npos)
                return true;
        return false;
    }

    void formats()
    {
        Values v;
        v.aero = 0.1414f;
        v.suspension[0] = 0.024f;
        CHECK(text(v) == "crash 0, aero 0.141, engine 0.000, suspension 0.024 0.000 0.000 0.000, brake 0.000 0.000 0.000 0.000");
        Values w = v;
        w.aero = 0.1412f;                       // the same at 3 decimals
        CHECK(same(v, w));
        w.aero = 0;
        w.suspension[0] = 0;
        w.crash = 2;
        CHECK(!same(v, w));
        CHECK(changes(v, w) == "crash 0 -> 2, aero 0.141 -> 0.000, suspension FL 0.024 -> 0.000");
    }

    void repair_requests()
    {
        for (int r = 4; r <= 18; ++r)
            CHECK(repair_request(r));
        CHECK(repair_request(21) && repair_request(34) && repair_request(35) && repair_request(37));
        CHECK(repair_request(40) && repair_request(19) && repair_request(47));     // no name yet
        for (int r : {0, 2, 3, 24, 25, 28, 29, 30, 31, 32, 33, 36})
            CHECK(!repair_request(r));
        CHECK(!repair_request(-1));
    }

    void a_stop()
    {
        DamageLog d;
        Values v;
        v.aero = 0.141f;
        CHECK(d.update(1000, kPitNone, kScheduleNone, v).empty());                 // first read: nothing to say on track
        v.aero = 0.2f;
        CHECK(d.update(1100, kPitNone, kScheduleNone, v).empty());                 // on track: not watched
        auto l = d.update(2000, kPitNone, 1, v);
        CHECK(l.size() == 1 && has(l, "at the pit request: crash 0, aero 0.200"));
        l = d.update(3000, kDrivingIn, 1, v);
        CHECK(l.size() == 1 && has(l, "not in the box  at the pit-lane entry"));
        l = d.update(4000, kInPit, 1, v);
        CHECK(l.size() == 1 && has(l, "Damage:   0.00 s  the car stopped in the box"));
        CHECK(d.update(4100, kInPit, 1, v).empty());                               // no change, no line
        v.aero = 0.15f;
        l = d.update(8520, kInPit, 1, v);
        CHECK(l.size() == 1 && has(l, "Damage:   4.52 s  CHANGE aero 0.200 -> 0.150 | crash 0, aero 0.150"));
        v.aero = 0;
        v.suspension[2] = 0;
        l = d.update(17300, kDrivingOut, kScheduleNone, v);
        CHECK(l.size() == 2 && has(l, " 13.30 s  CHANGE aero 0.150 -> 0.000") && has(l, " 13.30 s  the car left the box: crash 0, aero 0.000"));
        v.brake[1] = 0.01f;
        l = d.update(18000, kDrivingOut, kScheduleNone, v);
        CHECK(l.size() == 1 && has(l, "14.00 s (out of the box)  CHANGE brake FR 0.000 -> 0.010"));
        l = d.update(25000, kPitNone, kScheduleNone, v);
        CHECK(l.size() == 1 && has(l, "pit stop over"));
        v.engine = 0.5f;
        CHECK(d.update(26000, kPitNone, kScheduleNone, v).empty());                // on track again
        // The next request starts from the values on track, and from "not in the box".
        l = d.update(30000, kPitNone, 1, v);
        CHECK(l.size() == 1 && has(l, "not in the box  at the pit request: crash 0, aero 0.000, engine 0.500"));
        // Cancelled.
        l = d.update(31000, kPitNone, kScheduleNone, v);
        CHECK(l.size() == 1 && has(l, "pit stop over"));
    }

    void already_in_a_stop_and_limits()
    {
        DamageLog d;
        Values v;
        auto l = d.update(1000, kInPit, 1, v);
        CHECK(l.size() == 1 && has(l, "already in a pit stop"));
        // A value that never settles: at most kMaxLines per stop.
        size_t n = 1;
        for (int i = 1; i < 1000; ++i)
        {
            v.aero = static_cast<float>(i) / 1000.0f;
            n += d.update(1000 + static_cast<uint64_t>(i), kInPit, 1, v).size();
        }
        CHECK(n == DamageLog::kMaxLines);
        d.reset();
        CHECK(!d.watching());
        CHECK(d.update(5000, kPitNone, kScheduleNone, v).empty());
    }
}

int main()
{
    formats();
    repair_requests();
    a_stop();
    already_in_a_stop_and_limits();
    std::printf("damage_log: %d of %d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed == 0 ? 0 : 1;
}
