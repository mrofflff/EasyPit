// EasyPit: when to take a picture during a pit stop (for checking a test afterwards), off by default.
//
// ShotPlan (pure C++, tested offline in tests/test_pit_shots.cpp) looks at the stop every frame and says what is worth a picture.
// shot_camera takes the picture.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pitmod
{
    class ShotPlan
    {
    public:
        static constexpr int kMax = 40;                     // pictures per stop
        static constexpr int kTimedMax = 26;                // of them at most this many only because time went by: the rest is for events
        static constexpr int kEverySecond = 15;             // after so many timed ones: one in three seconds, for long stops
        static constexpr uint64_t kFuelEndMs = 150;         // the crew asked for no more fuel for so long

        struct Facts
        {
            uint64_t now_ms = 0;
            bool on = false;                                // box ticked and the mod may be active
            bool in_box = false;
            bool pressed = false, released = false;         // the pit button
            uint32_t crew_tyres = 0, mod_tyres = 0;         // fitted in this stop
            uint32_t fuel_calls = 0;                        // the crew's count, it goes on after a press
            uint64_t fuel_ms = 0;                           // when the last one was
            float lift = 0;                                 // height of the jack
            bool done = false;                              // the crew or the mod said that the stop is done
        };
        // The name of the picture to take now, "" = none. Several things in one frame make one name.
        std::string update(const Facts &f);

        bool running() const { return m_running; }
        bool just_started() const { return m_count == 1; }
        int count() const { return m_count; }
        double seconds() const { return static_cast<double>(m_now - m_start) / 1000.0; }     // since the car stopped

    private:
        bool m_running = false, m_was_in_box = false;
        uint64_t m_start = 0, m_now = 0, m_last = 0, m_pressed_at = 0, m_left_at = 0;
        int m_count = 0, m_timed = 0, m_after = 0;
        Facts m_prev;
        float m_top = 0;
        bool m_up = false, m_lowering = false, m_fuel_over = false, m_go = false;
    };

    // "20261214_021500_Formula_V8_Gen1_stop1" and "003.21s_pressed.jpg"
    std::string shot_folder(const std::string &time, const std::string &car, int stop);
    std::string shot_file(double seconds, const std::string &what);

    // Making room: only what the mod named itself, the oldest first. The newest folder always stays.
    bool is_shot_folder(const std::string &name);
    bool is_shot_file(const std::string &name);
    struct ShotFolder
    {
        std::string name;
        uint64_t bytes = 0;
    };
    std::vector<std::string> shots_to_delete(std::vector<ShotFolder> folders, size_t keep, uint64_t max_bytes);
}
