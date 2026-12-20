// EasyPit: what the mod has to know to fit the rear tyres itself after a press of the pit button (crew_stop).
//
// For every new tyre the crew asks #25(wheel, share): the share of the tyre's full pressure it should get. The game answers with the
// correction (min(share, 1) * full - now, code 0x9DCB30). It comes from the car's pit setup (+0x30), and the
// mod reads it there at each stop (crew_stop, Car::setup). This list is only the fallback, if what the crew gives the front tyres is not
// what the setup says: each time the crew fits rear tyres itself, the share is kept for that car, compound and front share,
// until another car is driven. Nothing is written to disk (since v0.18.9).
// Pure C++, tested in tests/test_rear_tyres.cpp.
#pragma once

#include <string>
#include <vector>

namespace pitmod
{
    struct RearShare
    {
        int compound = 0;               // the crew's number, answer to #2
        float front = 0, rear = 0;
    };

    class RearTyres
    {
    public:
        static constexpr float kSame = 0.0006f;     // the known ones come from the log, with three decimals
        static bool valid(const RearShare &s);
        static const RearShare *find(const std::vector<RearShare> &list, int compound, float front);

        RearTyres();                                // starts with the cars seen in the log up to 2026-12-13
        std::vector<RearShare> of(const std::string &car) const;
        bool learn(const std::string &car, const RearShare &s);     // false: known already, or not valid

    private:
        struct Entry
        {
            std::string car;
            RearShare share;
        };
        std::vector<Entry> m_list;
    };
}
