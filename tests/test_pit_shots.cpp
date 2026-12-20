// Which moments of a pit stop get a picture.
#include <cstdio>
#include <string>
#include <vector>

#include "pit_shots.h"

using pitmod::ShotPlan;

namespace
{
    int g_checks = 0, g_failed = 0;
#define CHECK(...) do { ++g_checks; if (!(__VA_ARGS__)) { ++g_failed; std::printf("  FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

    struct Shot
    {
        double t;
        std::string what;
    };
    bool has(const std::vector<Shot> &v, const char *what, double from, double to)
    {
        for (const Shot &s : v)
            if (("+" + s.what + "+").find("+" + std::string(what) + "+") != std::string::npos && s.t >= from && s.t <= to)
                return true;
        return false;
    }

    // Formula V8 with 90 L, pressed at 2.3 s (v0.18.12), or without a press.
    ShotPlan::Facts formula(double t, bool press)
    {
        ShotPlan::Facts f;
        f.on = true;
        const double end = press ? 6.5 : 10.7;
        f.in_box = t >= 0 && t < end;
        if (t < 0)      // what is left of the stop before
        {
            f.pressed = f.released = f.done = true;
            f.crew_tyres = 4;
            f.fuel_calls = 300;
            return f;
        }
        const double fuel = t < 8.59 ? t : 8.59;
        f.pressed = (press && t >= 2.3) || t < 0.05;        // the first frames: of the stop before (seen in the game, 2026-12-14)
        f.released = f.done = t >= end - 0.02 || t < 0.05;
        f.lift = static_cast<float>(t < 0.14 ? 0.0 : t < 1.14 ? (t - 0.14) * 0.17 : t < end - 1 ? 0.17 : t < end ? 0.17 * (end - t) : 0.0);
        (press ? f.mod_tyres : f.crew_tyres) = t >= (press ? 4.8 : 8.61) ? 4u : 0u;
        f.fuel_calls = t < 1.14 ? 0u : static_cast<uint32_t>(fuel * 40);
        f.fuel_ms = static_cast<uint64_t>(100000 + 1000 * fuel);
        return f;
    }

    void stops()
    {
        ShotPlan plan;
        for (int round = 0; round < 3; ++round)
        {
            const bool press = round != 1;
            std::vector<Shot> v;
            double last = -1;
            for (int i = -20; i < 1200; ++i)
            {
                const double t = i / 72.0;
                ShotPlan::Facts f = formula(t, press);
                f.now_ms = static_cast<uint64_t>(100000 + 1000 * t);
                const std::string s = plan.update(f);
                if (s.empty())
                    continue;
                CHECK(t - last < 1.1);
                last = t;
                v.push_back({plan.seconds(), s});
            }
            CHECK(!plan.running() && v.front().what == "stopped" && v.back().what == "left_2s" && static_cast<int>(v.size()) == plan.count());
            CHECK(has(v, "jack_up", 0.1, 0.2) && has(v, "crew_tyres", 8.6, 8.65) != press && has(v, "mod_tyres", 4.79, 4.83) == press);
            CHECK(has(v, "pressed", 2.29, 2.33) == press && has(v, "after_press", 2.79, 2.85) == press && !has(v, "pressed", 0, 2.2));
            CHECK(has(v, "crew_fuel_end", 8.7, 8.8) != press && has(v, "jack_down", press ? 5.5 : 9.7, press ? 5.6 : 9.8));
            CHECK(has(v, "go", press ? 6.47 : 10.67, press ? 6.5 : 10.7) && has(v, "left", press ? 6.49 : 10.69, press ? 6.53 : 10.73));
            CHECK(has(v, "wait", 1, 5) && v.size() >= 12 && v.size() <= 22);
        }
    }

    void long_stop()
    {
        ShotPlan plan;
        std::vector<Shot> v;
        for (int i = 0; i < 72 * 200; ++i)
        {
            ShotPlan::Facts f;
            f.now_ms = 5000 + static_cast<uint64_t>(i) * 14;
            f.on = true;
            f.in_box = i < 72 * 180;
            f.crew_tyres = i > 72 * 170 ? 4u : 0u;
            const std::string s = plan.update(f);
            if (!s.empty())
                v.push_back({plan.seconds(), s});
        }
        CHECK(static_cast<int>(v.size()) <= ShotPlan::kMax && has(v, "crew_tyres", 100, 200) && has(v, "left_2s", 100, 200) && has(v, "wait", 30, 60));
    }

    void off()
    {
        ShotPlan plan;
        ShotPlan::Facts f;
        int n = 0;
        for (int i = 0; i < 1000; ++i)
        {
            f.now_ms = 1000 + static_cast<uint64_t>(i) * 20;
            f.in_box = i > 10 && i < 900;
            f.on = i > 500;                     // ticked in the middle of a stop: from the next stop on
            n += !plan.update(f).empty();
        }
        CHECK(n == 0);
        f.in_box = true;
        CHECK(plan.update(f) == "stopped" && plan.just_started());
        f.on = false;
        CHECK(plan.update(f).empty() && !plan.running());
    }

    void room()
    {
        using pitmod::is_shot_file, pitmod::is_shot_folder, pitmod::shots_to_delete;
        CHECK(is_shot_folder(pitmod::shot_folder("20261214_021500", "BMW M8 GTE", 12)) && is_shot_folder(pitmod::shot_folder("20261214_021500", "", 1)));
        for (const char *other : {"", "My pictures", "20261214", "20261214_021500_BMW", "20261214_021500_BMW_stop", "20261214_021500_BMW_stop1 copy", "x20261214_021500_BMW_stop1", ".."})
            CHECK(!is_shot_folder(other));
        CHECK(is_shot_file(pitmod::shot_file(3.2, "pressed")) && is_shot_file(pitmod::shot_file(123.45, "a+b")));
        for (const char *other : {"", "note.txt", "003.21s_pressed.png", "best.jpg", "003.21s_.jpg"})
            CHECK(!is_shot_file(other));
        std::vector<pitmod::ShotFolder> v{{"My pictures", 999}};
        for (int i = 10; i < 35; ++i)
            v.push_back({"202612" + std::to_string(i) + "_020000_BMW_stop1", 10});
        auto gone = shots_to_delete(v, 20, 1000);
        CHECK(gone.size() == 5 && gone.front() == "20261214_020000_BMW_stop1" && gone.back() == "20261210_020000_BMW_stop1");
        gone = shots_to_delete(v, 20, 65);
        CHECK(gone.size() == 19 && gone.front() == "20261228_020000_BMW_stop1");
        CHECK(shots_to_delete(v, 20, 5).size() == 24 && shots_to_delete(v, 0, 0).size() == 24);      // the newest stays
        CHECK(shots_to_delete({}, 20, 5).empty() && shots_to_delete({{"My pictures", 999}, {"Other", 999}}, 0, 0).empty());
    }

    void names()
    {
        CHECK(pitmod::shot_folder("20261214_021500", "Formula V8 Gen1 Model1 (B)", 2) == "20261214_021500_Formula_V8_Gen1_Model1_B_stop2");
        CHECK(pitmod::shot_folder("x", "..\\..:", 1) == "x_car_stop1");
        CHECK(pitmod::shot_file(3.214, "pressed+wait") == "003.21s_pressed+wait.jpg" && pitmod::shot_file(0, "stopped") == "000.00s_stopped.jpg");
    }
}

int main()
{
    room();
    stops();
    long_stop();
    off();
    names();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
