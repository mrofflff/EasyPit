// EasyPit: what the pit crews of the computer's cars do in a stop, one line per stop. Off by default, only listens.
//
// Why: the crew data of a car (crew notes) does not say whether its crew waits for the fuel before it fits the tyres, nor how long it
// waits before the car comes down. In a race with many classes the computer's cars show it. Pure C++, tested in tests/test_crew_log.cpp.
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace pitmod
{
    class OtherCrews
    {
    public:
        struct Stop
        {
            int crew = 0;                       // the crew's number, the same as in its car
            std::string text;
        };
        static constexpr size_t kMaxStops = 400;    // per session
        static bool wanted(int request) { return request == 24 || request == 3 || request == 0 || request == 28 || (request >= 29 && request <= 31) || request == 36; }
        // answer: of #3 (which tyres) and #0 (litres); value: what goes in with #30 and #36.
        void add(int crew, uint64_t ms, int request, int wheel, float value, float answer);
        std::vector<Stop> take();
        void reset();

    private:
        struct Work
        {
            bool begun = false;
            uint64_t began = 0, up_from = 0, up_to = 0, down_from = 0, fuel_from = 0, fuel_to = 0, tyre[4] = {};
            float lift = 0, litres = 0, filled = 0;
            int tyres = -1;
        };
        void finish(int crew, const Work &w, uint64_t done);
        std::mutex m_mutex;
        std::map<int, Work> m_work;
        std::vector<Stop> m_stops;
        size_t m_count = 0;
    };
}
