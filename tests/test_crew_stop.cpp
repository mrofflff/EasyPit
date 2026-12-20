// Offline tests for src/crew_stop (Step 10): what is passed on to the game after a press of the pit button, and when the car may go.

#include "crew_stop.h"
#include "fuel_count.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

using pitmod::CrewStop;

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

    // The crew as it was heard in tests H and I: 40 steps a second, front wheels at 8.0 s, rear wheels at 14.55 s but not before its fuel
    // count is done, 2.8 L/s from 0.95 s. Then the jacks go down. The crew never hears of the press.
    // U5 (v0.30.0): the wait after the last tyre is kept per kind of crew, with the longest seen in it: the BMW's crew kind waits as long
    // as the Ferrari 296 (1.0 s, the BMW itself 0.32), the McLaren's GT1 kind as long as the 911 GT1 (0.6 s, the McLaren 0.12).
    const double kBmwLater = CrewStop::wait_s(6.2f, 6.5f, 3) - 0.32, kMcLarenLater = CrewStop::wait_s(8.2f, 8.9f, 4) - 0.12;

    CrewStop::Car bmw()
    {
        CrewStop::Car c{6.2f, 6.5f, {{4, 0.745f, 0.795f}}};
        c.wait = CrewStop::wait_s(6.2f, 6.5f, 3);
        c.jack = CrewStop::jack_s(3);
        return c;
    }
    CrewStop::Car mclaren()
    {
        CrewStop::Car c{8.2f, 8.9f, {}, {0.725f, 0.725f, 0.725f, 0.725f}};
        c.wait = CrewStop::wait_s(8.2f, 8.9f, 4);
        c.jack = CrewStop::jack_s(4);
        return c;
    }

    struct Crew
    {
        CrewStop s;
        uint64_t t0 = 50000, ms = 50000;
        int tyres = 3;
        float litres = 80;
        int other_damage = 0;       // question number that is answered with yes
        bool request_none = true, hear_start = true, says_zero = false;
        bool small_damage = false;  // #8 yes too, as in test J stop 3
        bool brakes = false;        // wheel 2: #14 yes, done (#34) at 18 s
        double repair_until = -1;   // v0.48.0: the crew repairs without a word until then (v0.47.0, Formula V8 Gen1): no ending before it

        float tank = 10, lift = 0;  // what the game has
        float asked = 0, lower = 0.15f;
        int wheels = 0, dones = 0;
        double gone_at = -1, crew_end = -1, front = 8.0, gap = 6.53;
        float front_share = 0.745f, rear_share = 0.795f, front_right = 0;     // front_right: 0 = as the left one
        int compound = 4, learned = 0;
        CrewStop::Car car = bmw();
        double rear_at = -1;        // when the game got the rear tyres
        float given_right = 0, given = 0, expect_share = 0;   // the share the mod used for them, and should use if not the crew's
        int rear_jobs = 0, kept = 0, ours = 0;
        bool can_fit = true;
        bool fitted[4] = {}, brakes_done = false, mod_fitted = false;

        double now() const { return static_cast<double>(ms - t0) / 1000.0; }
        void ask(int number, int wheel = -1, float value = 0, int answer = 0)
        {
            CrewStop::Request r;
            r.ms = ms;
            r.number = number;
            r.wheel = wheel;
            r.value = value;
            r.yes = answer != 0 && number != 3;
            r.answer = answer;
            r.share = number == 25 ? (wheel == 1 && front_right > 0 ? front_right : wheel < 2 ? front_share : rear_share) : 0;
            const float v = s.before(r);
            if (s.keep_back(r))
            {
                CHECK(gone_at >= 0 || ours > 0);
                CHECK(wheel >= 2 && (number == 31 || number == 32));
                ++kept;
                return;
            }
            if (number == 31 && wheel >= 2)
            {
                ++rear_jobs;
                rear_at = now();
            }
            if (number == 36)
                tank += v;
            if (number == 30)
                lift = v;
            if (number == 29)
                done();
            const auto e = s.after(r);
            if (e.learned)
            {
                ++learned;
                CHECK(wheel == 3 && e.share.compound == compound && e.share.front == front_share && e.share.rear == rear_share);
            }
            if (e.rear_tyres)
            {
                given = e.rear_share;
                given_right = e.rear_right;
                CHECK(e.rear_compound == compound && e.rear_share == (expect_share > 0 ? expect_share : rear_share));
                CHECK(!e.lift && !e.done && now() >= front + gap && gone_at < 0 && s.pressed() && !fitted[2] && fitted[0]);
                s.rear_fitted(can_fit);
                ++ours;
                if (can_fit)
                {
                    mod_fitted = true;
                    ++rear_jobs, ++rear_jobs;
                    rear_at = now();
                }
            }
            if (e.lift)
            {
                CHECK(e.lift_to <= lift && e.lift_to >= lift - 0.0101f);      // smoothly, and only down
                lift = e.lift_to;
            }
            if (e.done)
            {
                CHECK(lift == 0);
                ++dones;
                done();
            }
        }
        void done()
        {
            if (gone_at >= 0)
                return;             // the game ignores a second one
            gone_at = now();
            for (int w = 0; w < 4; ++w)
                CHECK(fitted[w] || (w >= 2 && mod_fitted) || (w < 2 ? (tyres & 1) == 0 : (tyres & 2) == 0));
            CHECK(!brakes || brakes_done);
        }
        void begin()
        {
            s.request_without_tyres(request_none);
            s.set_car(car);
            if (hear_start)
                ask(24);
            if (tyres != 0 || says_zero)
                ask(3, -1, 0, tyres);       // test of 2026-12-13, 03:59: not asked when no tyre is changed
            ask(0);
            for (int q = 4; q <= 13; ++q)
                ask(q, -1, 0, q == other_damage || q == 6 || (q == 8 && small_damage));
            ask(37);
            for (int w = 0; w < 4; ++w)
            {
                ask(14, w, 0, brakes && w == 2);
                ask(15, w, 0, 1);
                ask(35, w);
            }
            ask(28);
        }
        void step()
        {
            ms += 25;
            const double t = now();
            if (crew_end >= 0)
                return;
            if (t > 0.14 && t < 0.9)
                ask(30, -1, std::min(0.15f, lift + 0.005f));
            if (t >= 0.95 && asked < litres)
            {
                ask(36, -1, 0.07f);
                asked += 0.07f;
            }
            const auto fit = [&](int w) {
                if (fitted[w])
                    return;
                fitted[w] = true;
                ask(2, w, 0, compound);
                ask(32, w);
                ask(25, w);
                ask(31, w);
            };
            if (t >= front && (tyres & 1))
                fit(0), fit(1);
            if (t >= front + gap && (tyres & 2) && asked >= litres)
                fit(2), fit(3);
            if (brakes && t >= 18 && !brakes_done)
            {
                brakes_done = true;
                ask(34, 2);
            }
            const bool ready = asked >= litres && (!(tyres & 1) || fitted[0]) && (!(tyres & 2) || fitted[2]) && (!brakes || brakes_done) && t >= repair_until;
            if (ready && lower > 0)
                ask(30, -1, lower = std::max(0.0f, lower - 0.005f));
            else if (ready)
            {
                ask(29);
                crew_end = t;
            }
        }
        // The next stop with the same crew; nobody tells the mod what happened in between.
        void again()
        {
            t0 = ms;
            asked = 0;
            lower = 0.15f;
            crew_end = gone_at = rear_at = -1;
            dones = ours = kept = rear_jobs = 0;
            std::memset(fitted, 0, sizeof(fitted));
            mod_fitted = brakes_done = false;
            begin();
        }
        void until(double t)
        {
            while (now() < t)
                step();
        }
    };

    void nothing_changes_without_a_press()
    {
        Crew c;
        c.begin();
        c.until(40);
        CHECK(std::fabs(c.tank - 90) < 0.1f && c.gone_at > 29 && c.gone_at == c.crew_end && c.dones == 0 && c.lift == 0);
        CHECK(c.ours == 0 && c.kept == 0 && c.rear_jobs == 2 && c.rear_at > 28);
        CHECK(!c.s.running() && !c.s.pressed() && std::fabs(c.s.added() - 80) < 0.1f);

        Crew q;                                         // whatever the number and value: passed on as it came
        for (int n = -1; n < 60; ++n)
            for (float v : {-1.0f, 0.0f, 0.07f, 50.0f})
            {
                CrewStop::Request r;
                r.number = n;
                r.value = v;
                r.ms = 100;
                CHECK(q.s.before(r) == v);
                const auto e = q.s.after(r);
                CHECK(!e.lift && !e.done);
            }
    }

    void press_at_any_moment()
    {
        for (double at = 2.5; at < 28; at += 0.5)
            for (int tyres = 0; tyres <= 3; ++tyres)
            {
                Crew c;
                c.tyres = tyres;
                c.begin();
                c.until(at);
                const float tank = c.tank;
                CHECK(c.s.can_press(c.ms) && *c.s.press(c.ms) == '\0' && *c.s.press(c.ms) != '\0' && !c.s.can_press(c.ms));
                c.until(45);
                CHECK(c.tank == tank);                  // not a drop more or less
                if (tyres == 2)                         // never measured: the crew does it all
                {
                    CHECK(c.ours == 0 && c.dones <= 1 && c.rear_jobs == 2 && c.gone_at > 28 && c.lift == 0);
                    continue;
                }
                const double tyres_at = tyres & 2 ? 14.55 : tyres & 1 ? 8.0 : 0;
                CHECK(c.dones == 1 && c.gone_at < std::max(at, tyres_at) + 1.4 + kBmwLater);
                if (tyres != 0)                         // the longest of the crew's own four: 1.19 s after the last tyre
                    CHECK(c.gone_at >= tyres_at + 1.0 && (at > tyres_at || c.gone_at < tyres_at + 1.3 + kBmwLater));
                CHECK(c.gone_at >= at + 0.8);           // and the way down is never left out
                if (tyres == 3)                         // once by the mod; the crew's own four requests never reach the game
                    CHECK(c.ours == 1 && c.rear_jobs == 2 && c.kept == 4 && c.rear_at >= 14.55 && c.rear_at <= std::max(at, 14.55) + 0.2);
                else
                    CHECK(c.ours == 0 && c.kept == 0);
                CHECK(c.lift == 0 && c.crew_end > c.gone_at);   // the crew's own end comes later and changes nothing
                CHECK(c.s.released() && std::fabs(c.s.kept_out() + c.s.added() - 80) < 0.1f);

                c.t0 = c.ms;                            // next stop: as usual
                c.asked = 0;
                c.lower = 0.15f;
                c.crew_end = c.gone_at = -1;
                c.dones = 0;
                std::memset(c.fitted, 0, sizeof(c.fitted));
                c.mod_fitted = false;
                c.ours = c.kept = c.rear_jobs = 0;
                c.begin();
                CHECK(c.s.running() && !c.s.pressed());
                const float before = c.tank;
                c.until(40);
                CHECK(std::fabs(c.tank - before - 80) < 0.1f && c.dones == 0 && c.gone_at > 29);
                CHECK(c.ours == 0 && c.kept == 0 && c.rear_jobs == (tyres == 3 ? 2 : 0));
            }
    }

    void seconds_left()
    {
        Crew c;                                         // fuel and tyres together: known once the crew has done the front tyres
        c.begin();
        CHECK(c.s.left_s() == -1);
        c.until(3);
        CHECK(c.s.left_s() == -1 && *c.s.press(c.ms) == '\0' && c.s.left_s() == -1);
        bool seen = false;
        std::vector<std::pair<double, float>> shown;
        while (c.gone_at < 0)
        {
            c.step();
            if (c.gone_at < 0 && c.s.left_s() >= 0)
                shown.push_back({c.now(), c.s.left_s()});
            else
                CHECK(c.gone_at >= 0 || !c.fitted[0]);
        }
        for (const auto &[t, left] : shown)
            {
                seen = true;
                CHECK(std::fabs(t + left - c.gone_at) < 0.5);
            }
        CHECK(seen && c.s.left_s() == -1);

        Crew b;                                         // a repair: nobody knows how long
        b.brakes = true;
        b.begin();
        b.until(3);
        CHECK(*b.s.press(b.ms) == '\0');
        b.until(12);
        CHECK(b.s.left_s() == -1);

        Crew f;                                         // fuel only: just the way down
        f.tyres = 0;
        f.begin();
        f.until(3);
        CHECK(*f.s.press(f.ms) == '\0' && f.s.left_s() >= 0 && f.s.left_s() <= 1);
    }

    void rear_tyres_never_early()
    {
        for (double front : {5.0, 7.0, 7.3, 8.0, 8.8, 9.5, 13.0})   // another crew speed: only near the one the game has for the car
        {
            Crew c;
            c.front = front;
            c.begin();
            c.until(4);
            CHECK(*c.s.press(c.ms) == '\0' && !c.s.never());
            c.until(14);
            const bool known = front >= 7.2 && front < 9.0;
            CHECK(c.s.never() == !known);
            c.until(45);
            if (known)
                CHECK(c.ours == 1 && c.rear_at >= front + 6.55 && c.rear_at < front + 6.75 && c.dones == 1);
            else
                CHECK(c.ours == 0 && c.rear_jobs == 2 && c.kept == 0 && c.rear_at > 28);
        }
        for (double at : {3.0, 10.0})                   // a pause of a minute is not tyre time
        {
            Crew c;
            c.begin();
            c.until(2.5);
            CHECK(*c.s.press(c.ms) == '\0');
            c.until(at);
            c.ms += 60000;                              // the crew's clock stands still, the PC's does not
            c.t0 += 60000;
            c.until(45);
            CHECK(c.ours == 1 && c.rear_at >= 14.45 && c.dones == 1);
        }
        Crew f;                                         // the game's answer was odd: the crew does it
        f.can_fit = false;
        f.begin();
        f.until(5);
        CHECK(*f.s.press(f.ms) == '\0');
        f.until(45);
        CHECK(f.ours == 1 && f.kept == 0 && f.rear_jobs == 2 && f.rear_at > 28 && f.gone_at >= f.rear_at && f.s.never() == false);
    }

    // 2026-12-13, 17:32: Porsche 963, pressed at 2.3 s, but the car waited until the crew had counted to 73 L.
    void other_cars()
    {
        const auto car = [](double front, double gap, float a, float b, float f, float r, int compound) {
            Crew c;
            c.front = front;
            c.gap = gap;
            c.litres = 73;
            c.front_share = f;
            c.rear_share = r;
            c.compound = compound;
            c.car = {a, b, {{4, 0.745f, 0.795f}, {compound, f, r}}};
            return c;
        };
        Crew p = car(7.3, 6.53, 6.2f, 6.5f, 0.732f, 0.766f, 4);
        p.begin();
        p.until(2.4);
        CHECK(*p.s.press(p.ms) == '\0');
        p.until(45);
        CHECK(p.ours == 1 && p.dones == 1 && p.rear_at > 13.83 && p.rear_at < 14.0 && p.gone_at < 16 && p.rear_jobs == 2 && p.kept == 4);
        CHECK(p.learned == 1);                          // the crew's own, later

        Crew g = car(10.2, 8.93, 8.2f, 8.9f, 0.691f, 0.673f, 16);   // slower rear tyres
        g.begin();
        g.until(3);
        CHECK(*g.s.press(g.ms) == '\0');
        g.until(45);
        CHECK(g.ours == 1 && g.rear_at >= 19.13 && g.rear_at < 19.3 && g.dones == 1);

        // 2026-12-13, 17:47: first stop with Wet. Nothing learned, but the pit setup has the pressures; they go before what was learned.
        for (int k = 0; k < 8; ++k)
        {
            Crew c = car(7.3, 6.53, 6.2f, 6.5f, 0.732f, 0.766f, 16);
            c.car.rear.clear();
            if (k == 1 || k == 7)
                c.car.rear = {{16, 0.732f, 0.5f}};
            if (k == 7)
                c.expect_share = 0.5f;
            const float setups[8][4] = {{0.732f, 0.732f, 0.766f, 0.766f}, {0.732f, 0.732f, 0.766f, 0.766f}, {0, 0, 0, 0}, {0.745f, 0.745f, 0.795f, 0.795f},
                {0.732f, 0.732f, 0.766f, 0.790f}, {0.732f, 0.750f, 0.766f, 0.766f}, {0.732f, 0.732f, 1.4f, 1.4f}, {0.745f, 0.745f, 0.795f, 0.795f}};
            std::copy(setups[k], setups[k] + 4, c.car.setup);
            c.begin();
            c.until(2.6);
            CHECK(*c.s.press(c.ms) == '\0');
            c.until(45);
            const bool ours = k < 2 || k == 4 || k == 7;    // 4: left and right not the same
            CHECK(c.ours == (ours ? 1 : 0) && c.rear_jobs == 2 && (ours ? c.dones == 1 && c.gone_at < 16 : c.gone_at > 26));
            if (ours)
                CHECK(c.given == (k == 7 ? 0.5f : 0.766f));
        }

        for (bool setup : {true, false})                // left and right not the same, the crew does the front: only with the setup
        {
            Crew c = car(7.3, 6.53, 6.2f, 6.5f, 0.732f, 0.766f, 16);
            c.front_right = 0.700f;
            if (setup)
            {
                const float s[4] = {0.732f, 0.700f, 0.766f, 0.740f};
                std::copy(s, s + 4, c.car.setup);
            }
            c.begin();
            c.until(2.6);
            CHECK(*c.s.press(c.ms) == '\0');
            c.until(45);
            CHECK(c.ours == (setup ? 1 : 0) && c.rear_jobs == 2);
            if (setup)
                CHECK(c.given == 0.766f && c.given_right == 0.740f && c.gone_at < 16);
        }

        for (int unknown = 0; unknown < 5; ++unknown)   // something not known: the crew does it, and shows how
        {
            Crew c = car(7.3, 6.53, 6.2f, 6.5f, 0.732f, 0.766f, 4);
            if (unknown == 0)
                c.car.rear.clear();
            if (unknown == 1)
                c.car.rear = {{1, 0.732f, 0.630f}};
            if (unknown == 2)
                c.car.rear = {{4, 0.700f, 0.766f}};
            if (unknown == 3)
                c.car.front_s = 0;
            if (unknown == 4)
                c.car.rear_s = -1;
            c.begin();
            c.until(3);
            CHECK(*c.s.press(c.ms) == '\0' && !c.s.waits_for_rear());
            c.until(10);
            CHECK(c.s.never() && c.s.waits_for_rear() && *c.s.rear_problem() != '\0');
            c.until(45);
            CHECK(c.ours == 0 && c.kept == 0 && c.rear_jobs == 2 && c.learned == 1 && c.gone_at > 26);
            if (unknown < 3)                            // the next stop: learned
            {
                c.car.rear.push_back({4, 0.732f, 0.766f});
                c.again();
                c.until(3);
                CHECK(*c.s.press(c.ms) == '\0');
                c.until(45);
                CHECK(c.ours == 1 && c.dones == 1 && c.gone_at < 16);
            }
        }
    }

    // 2026-12-13, 18:13: McLaren F1 GTR. Fuel from 0.86 s, then the jack (0.59 s later), front tyres 10.18 s after that, rear tyres 8.92 s
    // later. Between jack and tyres the crew is silent; there only tick() comes, if the game allows it.
    struct FuelFirst
    {
        CrewStop s;
        CrewStop::Car car = mclaren();
        uint64_t t0 = 90000, ms = 90000, called = 0;
        float litres = 16.9f, asked = 0, tank = 0, lift = 0, down = 0.168f;
        bool ticks = true, can_fit = true;
        int front_damage = 0;                           // #14 for wheel 0, done at 20 s
        double fuel_end = -1, front_at = -1, rear_at = -1, gone_at = -1, crew_end = -1, jack_max = 0;
        int own_front = 0, own_rear = 0, crew_front = 0, crew_rear = 0, kept = 0;
        bool front_done = false, rear_done = false, damage_done = false;

        double now() const { return static_cast<double>(ms - t0) / 1000.0; }
        void carry_out(const CrewStop::Extra &e)
        {
            CHECK(gone_at < 0 || (!e.front_tyres && !e.rear_tyres && !e.lift && !e.done));
            if (e.front_tyres)
            {
                CHECK(!e.lift && !e.done && !e.rear_tyres && e.front_share == 0.725f && front_at < 0 && lift > 0.14f);
                s.front_fitted(can_fit, can_fit ? 16 : 0);
                if (can_fit)
                    front_at = now(), ++own_front;
            }
            if (e.rear_tyres)
            {
                CHECK(!e.lift && !e.done && e.rear_compound == 16 && e.rear_share == 0.725f && rear_at < 0 && front_at > 0 && lift > 0.14f);
                s.rear_fitted(true);
                rear_at = now(), ++own_rear;
            }
            if (e.lift)
            {
                CHECK(std::fabs(e.lift_to - lift) < 0.018f && e.lift_to >= 0 && e.lift_to <= 0.151f);
                lift = e.lift_to;
            }
            if (e.done)
            {
                CHECK(lift == 0 && gone_at < 0);
                gone_at = now();
            }
        }
        void ask(int number, int wheel = -1, float value = 0, int answer = 0)
        {
            CrewStop::Request r;
            r.ms = called = ms;
            r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
            r.yes = answer != 0 && number != 3;
            r.share = number == 25 ? 0.725f : 0;
            const float v = s.before(r);
            if (s.keep_back(r))
            {
                ++kept;
                CHECK(number == 31 || number == 32);
                return;
            }
            if (number == 31)
                wheel < 2 ? (++crew_front, front_at = now()) : (++crew_rear, rear_at = now());
            if (number == 36)
                tank += v;
            if (number == 30)
                lift = v;
            if (number == 29 && gone_at < 0)
            {
                CHECK(lift < 0.01f);
                gone_at = now();
            }
            carry_out(s.after(r));
        }
        void begin()
        {
            s.set_car(car);
            for (int q : {24, 3, 0, 4, 13, 5, 6, 7, 8, 9, 10, 11, 12})
                ask(q, -1, 0, q == 3 ? 3 : q == 6);
            ask(37);
            ask(14, 0, 0, front_damage);
            ask(28);
        }
        void again()
        {
            t0 = ms;
            asked = tank = 0;
            down = 0.168f;
            fuel_end = front_at = rear_at = gone_at = crew_end = -1;
            own_front = own_rear = crew_front = crew_rear = kept = 0;
            front_done = rear_done = damage_done = false;
            begin();
        }
        void until(double t)
        {
            while (now() < t)
                step();
        }
        void fit(int first)
        {
            for (int w : {first, first + 1})
                ask(2, w, 0, 16), ask(32, w), ask(25, w), ask(31, w);
        }
        void step()
        {
            ms += 25;
            const double t = now();
            if (crew_end < 0 && t >= 0.86)
            {
                if (asked < litres)
                {
                    ask(36, -1, 0.07f);
                    asked += 0.07f;
                    fuel_end = t;
                }
                else
                {
                    const double jack = fuel_end + 0.59, f = jack + 10.18, r = f + 8.92;
                    if (t >= jack && t < jack + 1.3)
                        ask(30, -1, static_cast<float>(0.13 * (t - jack)));
                    if (t >= f && !front_done)
                        front_done = true, fit(0);
                    if (t >= r && !rear_done)
                        rear_done = true, fit(2);
                    if (front_damage != 0 && t >= 20 && !damage_done)
                        damage_done = true, ask(34, 0);
                    if (t >= r + 0.1)
                    {
                        if (down > 0)
                            ask(30, -1, down = std::max(0.0f, down - 0.00325f));
                        else
                            ask(29), crew_end = t;
                    }
                }
            }
            if (ticks && ms >= called + 100)
                carry_out(s.tick(ms));
        }
    };

    void fuelled_first()
    {
        for (float litres : {8.0f, 16.9f, 30.0f, 73.0f})
            for (bool ticks : {true, false})
                for (double at = 1.0; at < 0.8 + litres / 2.8; at += 0.45)
                {
                    FuelFirst c;
                    c.litres = litres;
                    c.ticks = ticks;
                    c.begin();
                    c.until(at);
                    CHECK(*c.s.press(c.ms) == '\0' && c.s.working());
                    const float tank = c.tank;
                    CHECK(c.s.left_s() > 21.1f + kMcLarenLater && c.s.left_s() < 21.9f + kMcLarenLater);
                    std::vector<std::pair<double, float>> shown;
                    while (c.now() < litres / 2.8 + 30)
                    {
                        c.step();
                        if (c.gone_at < 0 && c.s.left_s() >= 0)
                            shown.push_back({c.now(), c.s.left_s()});
                    }
                    if (ticks && c.own_rear == 1)           // the countdown is right, all the way; with the crew kind's longer wait (U5)
                        for (const auto &[t, left] : shown)     // this crew may end the stop first
                            CHECK(t + left > c.gone_at - 0.4 && t + left < c.gone_at + 0.4 + kMcLarenLater);
                    CHECK(c.s.left_s() == -1);
                    CHECK(c.tank == tank && c.lift == 0 && c.own_front + c.own_rear >= 0);
                    // Never earlier than a stop without fuel would have them, counted from the press; every tyre exactly once.
                    CHECK(c.front_at >= at + 0.6 + 10.2 - 0.03 || c.front_at >= c.fuel_end + 0.59 + 10.17);
                    CHECK(c.rear_at >= c.front_at + 8.9 && c.gone_at >= c.rear_at + (c.own_rear ? 1.4 : 0) && c.gone_at <= c.crew_end);
                    CHECK(2 * c.own_front + c.crew_front == 2 && 2 * c.own_rear + c.crew_rear == 2);
                    CHECK(c.kept == 4 * c.own_front + 4 * c.own_rear);
                    if (ticks && c.fuel_end > at + 0.3)
                        CHECK(c.own_front == 1 && c.own_rear == 1 && c.front_at < at + 11 && c.rear_at < at + 20.1 && c.gone_at < at + 21.7 + kMcLarenLater);
                    if (!ticks && litres > 70 && at < 4)        // the crew counts long enough to do it all in between
                        CHECK(c.own_front == 1 && c.own_rear == 1 && c.gone_at < at + 21.8 + kMcLarenLater);
                    CHECK(!c.s.working());

                    c.again();                                  // the next stop: as usual
                    c.until(litres / 2.8 + 30);
                    CHECK(std::fabs(c.tank - litres) < 0.1f && c.own_front + c.own_rear + c.kept == 0 && c.gone_at == c.crew_end);
                }

        for (int k = 0; k < 6; ++k)                             // something not known or not right: the crew does it all, as before
        {
            FuelFirst c;
            if (k == 0) c.car.setup[0] = 1.4f;
            if (k == 1) c.car.setup[3] = 1.4f;
            if (k == 2) c.car.front_s = 0;
            if (k == 3) c.car.rear_s = 100;
            if (k == 4) std::memset(c.car.setup, 0, sizeof(c.car.setup));
            if (k == 5) c.can_fit = false;
            c.begin();
            c.until(2.1);
            CHECK(*c.s.press(c.ms) == '\0' && c.s.working() == (k == 5));
            c.until(45);
            CHECK(c.own_front == 0 && c.crew_front == 2 && c.rear_at >= c.front_at + 8.9 && c.gone_at > c.rear_at && c.lift == 0);
        }

        FuelFirst p;                                            // paused for a minute while the crew is silent
        p.begin();
        p.until(2.1);
        CHECK(*p.s.press(p.ms) == '\0');
        p.until(10);
        p.ms += 60000, p.t0 += 60000, p.called += 60000;
        p.until(45);
        CHECK(p.own_front == 1 && p.front_at >= 12.8 && p.front_at < 13.1 && p.own_rear == 1);

        FuelFirst d;                                            // a repair the crew does at 20 s: the car waits for it
        d.front_damage = 1;
        d.litres = 8;
        d.begin();
        d.until(2);
        CHECK(*d.s.press(d.ms) == '\0');
        d.until(45);
        CHECK(d.gone_at > 20);

        FuelFirst n;                                            // no press: tick does nothing
        n.begin();
        n.until(45);
        CHECK(std::fabs(n.tank - 16.9f) < 0.1f && n.own_front + n.own_rear + n.kept == 0 && n.gone_at == n.crew_end && n.gone_at > 27);
    }

    // 2026-12-13, 18:07 to 22:33: Mercedes C9. Jack at once, fuel from 1.44 s, all four tyres at 18.94 s, down, done at 20.5 s. Not known:
    // whether the tyres wait if the count is longer than that (wait).
    void all_four_together()
    {
        for (bool known : {true, false})
            for (bool wait : {false, true})
                for (float litres : {14.0f, 23.7f, 45.0f, 70.0f, 100.0f})
                    for (double at : {1.5, 3.0, 6.0, 15.0, 20.0, 24.0})
                        for (bool can_fit : {true, false})
                        {
                            CrewStop s;
                            CrewStop::Car car{14.4f, 16.6f, {}, {0.732f, 0.732f, 0.766f, 0.766f}};
                            car.together = known;
                            car.wait = CrewStop::wait_s(14.4f, 16.6f, 4);
                            s.set_car(car);
                            uint64_t ms = 50000;
                            const uint64_t t0 = ms;
                            double gone = -1, tyres = -1, pressed = -1;
                            float tank = 0, asked = 0, lift = 0, at_press = 0, left = -1;
                            int own = 0, crew = 0, kept = 0;
                            bool crew_tyres = false, crew_done = false;
                            const auto now = [&] { return static_cast<double>(ms - t0) / 1000.0; };
                            const auto ask = [&](int number, int wheel = -1, float value = 0, int answer = 0) {
                                CrewStop::Request r;
                                r.ms = ms, r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
                                r.yes = answer != 0 && number != 3;
                                r.share = number != 25 ? 0.0f : wheel < 2 ? 0.732f : 0.766f;
                                const float v = s.before(r);
                                if (s.keep_back(r))
                                {
                                    ++kept;
                                    return;
                                }
                                if (number == 31)
                                    ++crew, tyres = now();
                                if (number == 36)
                                    tank += v;
                                if (number == 30)
                                    lift = v;
                                if (number == 29 && gone < 0)
                                    gone = now();
                                const auto e = s.after(r);
                                CHECK(gone < 0 || (!e.front_tyres && !e.rear_tyres && !e.lift && !e.done));
                                if (e.front_tyres)
                                {
                                    CHECK(number == 36 && now() >= 19.0 && wait && known && crew == 0 && e.front_share == 0.732f);
                                    s.front_fitted(can_fit, can_fit ? 16 : 0);
                                    if (can_fit)
                                        own += 2, tyres = now();
                                }
                                if (e.rear_tyres)
                                {
                                    CHECK(own == 2 && e.rear_share == 0.766f && e.rear_compound == 16 && now() < tyres + 0.1);
                                    s.rear_fitted(true);
                                    own += 2;
                                }
                                if (e.lift)
                                {
                                    CHECK(e.lift_to <= lift && e.lift_to > lift - 0.0101f);
                                    lift = e.lift_to;
                                }
                                if (e.done)
                                {
                                    CHECK(lift == 0);
                                    gone = now();
                                }
                            };
                            for (int q : {24, 3, 0, 4, 13, 5, 6})
                                ask(q, -1, 0, q == 3 ? 3 : q == 6);
                            ask(37);
                            ask(28);
                            double counted = 0, fitted = -1;
                            float down = 0.165f;
                            while (!crew_done && now() < 80)
                            {
                                ms += 25;
                                const double t = now();
                                if (pressed < 0 && t >= at && *s.press(ms) == '\0')
                                    pressed = t, at_press = tank, left = s.left_s();
                                if (t < 1.42)
                                    ask(30, -1, static_cast<float>(std::min(0.165, 0.13 * t)));
                                else if (asked < litres)
                                    ask(36, -1, 0.07f), asked += 0.07f, counted = t;
                                if (!crew_tyres && t >= 18.94 && (!wait || asked >= litres))
                                {
                                    crew_tyres = true;
                                    fitted = t;
                                    for (int w = 0; w < 4; ++w)
                                        ask(2, w, 0, 16), ask(32, w), ask(25, w), ask(31, w);
                                }
                                if (crew_tyres && asked >= litres && t > fitted + 0.15)
                                {
                                    if (down > 0)
                                        ask(30, -1, down = std::max(0.0f, down - 0.00325f));
                                    else
                                        {
                                        ask(29);
                                        crew_done = true;
                                    }
                                }
                            }
                            CHECK(crew_done && gone > 0 && lift == 0 && own + crew == 4 && kept == 2 * own && tyres >= 18.9);
                            if (pressed < 0)
                            {
                                CHECK(own == 0 && std::fabs(tank - litres) < 0.1f);
                                continue;
                            }
                            CHECK(tank == at_press && gone >= pressed);
                            CHECK((left >= 0) == (known && (pressed < 18.9 || fitted > pressed)) || pressed > fitted);
                            if (known && can_fit && pressed < 19)
                                CHECK(gone < 21 && std::fabs(pressed + left - gone) < 0.7);      // never again until the count is done
                            if (!wait)
                                CHECK(own == 0);
                            if (wait && known && can_fit && counted > 19.3 && pressed < 19)
                                CHECK(own == 4 && gone > 20.48);        // the crew's own quickest: 20.47
                            if (!can_fit || !known)
                                CHECK(own == 0);
                        }
    }

    // dev notes, v0.18.8: from the last tyre to "stop done" when the crew ended the stop itself, and how long the car took to go up.
    void leaves_like_the_crew()
    {
        // Car, its crew's tyre times and +0x18 (from the crew file, U5: the name is not used), how long the car took to go up, the gap seen.
        const struct { const char *car; float front, rear, v18, up, gap; } seen[] = {
            {"BMW M8 GTE", 6.2f, 6.5f, 3, 0.8f, 1.09f}, {"BMW M8 GTE", 6.2f, 6.5f, 3, 0.8f, 1.19f}, {"Ferrari 296 GT3 CF", 6.2f, 6.5f, 3, 0.8f, 1.81f},
            {"Porsche 911 GT1-98", 8.2f, 8.9f, 4, 1.25f, 2.03f}, {"Porsche 911 GT1-98", 8.2f, 8.9f, 4, 1.25f, 1.70f}, {"Chip Ganassi Racing", 3.65f, 3.85f, 2.5f, 0.3f, 0.92f},
            {"Porsche 963", 6.2f, 6.5f, 0, 0.2f, 0.46f}, {"Porsche 963 - Low Downforce", 6.2f, 6.5f, 0, 0.2f, 0.31f},
            {"Sauber Mercedes C9 - Low Downforce", 14.4f, 16.6f, 4, 1.3f, 1.62f}, {"McLaren F1 GTR - Low Downforce", 8.2f, 8.9f, 4, 1.325f, 1.42f},
            {"Mercedes-Benz CLK LM - Low Downforce", 8.2f, 8.9f, 4, 1.3f, 1.40f}, {"Formula V8 Gen1 Model1 (B) - Low Downforce", 3.2f, 3.3f, 2.5f, 1.0f, 1.58f},
            {"Formula V8 Gen1 Model1 (M) - Low Downforce, 1.7.0.24", 3.2f, 3.3f, 2.5f, 1.0f, 1.75f}, {"Formula V8 Gen1 Model1 (M) - Low Downforce, 1.7.0.24", 3.2f, 3.3f, 2.5f, 1.0f, 1.72f}};
        for (const auto &s : seen)
        {
            CHECK(s.up == 1.0f || std::fabs(CrewStop::jack_s(s.v18) - s.up) < 0.06f);       // the Formula V8: only seen, not in the data
            // Per kind of crew the longest wait seen: never sooner than the crew (0.2 s of measuring), at most 0.75 s later.
            const float mod = CrewStop::wait_s(s.front, s.rear, s.v18) + s.up;
            CHECK(mod > s.gap - 0.2f && mod < s.gap + 0.75f);
            CHECK(std::strcmp(CrewStop::crew_kind(s.front, s.rear, s.v18), "unknown") != 0);
            for (bool listed : {true, false})           // a car that was never measured: the way up of this very stop is enough
            {
                CrewStop st;
                CrewStop::Car car = bmw();
                car.jack = 9;                           // must not be used
                car.wait = listed ? CrewStop::wait_s(s.front, s.rear, s.v18) : CrewStop::wait_s(0, 0, 0);
                st.set_car(car);
                CrewStop::Request r;
                r.ms = 70000;
                float lift = 0;
                double last = -1, gone = -1;
                const auto ask = [&](int number, int wheel = -1, float value = 0, int answer = 0) {
                    r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
                    r.share = number == 25 ? 0.745f : 0.0f;
                    const float v = st.before(r);
                    if (number == 30)
                        lift = v;
                    const auto e = st.after(r);
                    if (e.lift)
                    {
                        CHECK(e.lift_to <= lift && e.lift_to >= lift - 0.022f);
                        lift = e.lift_to;
                    }
                    if (e.done && gone < 0)
                    {
                        CHECK(lift == 0);
                        gone = static_cast<double>(r.ms - 70000) / 1000;
                    }
                };
                for (int q : {24, 3, 0, 4, 13, 5})
                    ask(q, -1, 0, q == 3 ? 1 : 0);      // front tyres only
                ask(28);
                const int steps = static_cast<int>(s.up / 0.025f + 0.5f);
                for (int i = 0; i < 400; ++i)
                {
                    r.ms += 25;
                    if (i < steps)
                        ask(30, -1, 0.16f * static_cast<float>(i) / static_cast<float>(steps - 1));
                    else
                        ask(36, -1, 0.07f);
                    if (i == 100)
                        CHECK(*st.press(r.ms) == '\0');
                    if (i == 200)
                        for (int w : {0, 1})
                            ask(2, w, 0, 4), ask(32, w), ask(25, w), ask(31, w), last = static_cast<double>(r.ms - 70000) / 1000;
                }
                // As long as the crew kind's wait says (never sooner than the crew), or the longest wait for a crew nobody measured.
                const double expected = s.up + (listed ? CrewStop::wait_s(s.front, s.rear, s.v18) : CrewStop::kUnknownWaitS);
                CHECK(last > 0 && gone > last && std::fabs(gone - last - expected) < 0.2 && gone - last > (listed ? s.gap : s.up + 0.3) - 0.2);
            }
        }
        using Car = CrewStop::Car;                      // only the Mercedes C9 kind gets all four at once
        CHECK(Car::all_at_once(4, 0) && Car::all_at_once(2.5f, 0) && !Car::all_at_once(3, 0) && !Car::all_at_once(0, 0) && !Car::all_at_once(2.5f, 3.5f));

        FuelFirst f;                                    // never on the jack, no tyres: the time the crew needs to take the fuel off
        f.s.set_car(f.car);
        for (int q : {24, 3, 0, 4, 13, 5})
            f.ask(q);
        f.ask(28);
        while (f.now() < 3)
            f.ms += 25, f.ask(36, -1, 0.07f);
        CHECK(*f.s.press(f.ms) == '\0');
        while (f.now() < 5)
            f.ms += 25, f.ask(36, -1, 0.07f);
        CHECK(f.gone_at >= 3.75 && f.gone_at < 3.85);
    }

    // Test J: after a stop the mod had ended, the next press did not know which tyres were changed.
    // 2026-12-14, 01:38 and 01:47: the fuel is in before the tyres come, and the crew is silent in between. The clock has to go on.
    // 2026-12-14, 02:02: Formula V8, 90 L. The crew had its tyres done at 4.67 s, but kept them back until its fuel count was over (8.6 s).
    // The same for the CART (2026-12-14, 03:06), the Formula Ultimate (03:01) and the Formula Classic Gen4: 90 L held the tyres back.
    void formula_with_a_lot_of_fuel()
    {
        using Car = CrewStop::Car;
        CHECK(Car::all_at_once(3, 0, true) && Car::all_at_once(1.5f, 0, true) && Car::all_at_once(3.5f, 0, true) && Car::all_at_once(4, 0, true));
        CHECK(!Car::all_at_once(3, 3.5f, true) && Car::all_at_once(8, 0, true) && Car::all_at_once(2, 0, true) && !Car::all_at_once(5, 0, true) && !Car::all_at_once(8, 0) && !Car::all_at_once(1.5f, 0) && !Car::all_at_once(3.5f, 0));
        CHECK(Car::together_after(4, true, 1.27f) == CrewStop::kTogetherMs && Car::together_after(3.5f, true, 1.1f) == 1700 && Car::together_after(3.5f, true, 2.4f) > 2750);
        CHECK(CrewStop::wait_s(14.4f, 16.6f, 4, true) == 0.26f && CrewStop::wait_s(5.8f, 6.0f, 4, true) == 1.3f && CrewStop::wait_s(6.2f, 6.5f, 3) == 1.0f);
        // U5: a crew nobody measured (GT4, Copa Truck, ...) saves nothing on the crew's own time; the name of the car plays no part.
        CHECK(CrewStop::wait_s(11.8f, 12.0f, 3) == CrewStop::kUnknownWaitS && CrewStop::wait_s(0, 0, 0) == CrewStop::kUnknownWaitS);
        CHECK(std::strcmp(CrewStop::crew_kind(11.8f, 12.0f, 3), "unknown") == 0 && std::strcmp(CrewStop::crew_kind(5.4f, 5.6f, 4, true), "Formula Classic") == 0);
        static_assert(CrewStop::kUnknownWaitS >= CrewStop::kLongWaitS && CrewStop::kUnknownWaitS >= 2.6f);   // the longest wait seen: Classic Gen4 2.6 s
        // v18, tyre times, jack up, when the crew has the tyres on (from #28), its wait after that, litres per second
        struct New { float v18, front, rear, up; double tyres, wait; float rate; float litres = 90; };
        const std::vector<New> kinds = {
            {3.0f, 4.25f, 4.75f, 0.264f, 5.33, 1.10, 7.8f}, {1.5f, 1.75f, 1.85f, 0.2f, 2.36, 0.25, 12.1f}, {3.5f, 3.4f, 3.6f, 1.1f, 5.13, 2.4, 8.0f},
            {2.0f, 12.3f, 12.3f, 0.174f, 12.69, 2.4, 2.9f}, {2.0f, 25.0f, 25.0f, 0.174f, 25.33, 2.4, 2.9f}, {8.0f, 35.0f, 35.0f, 1.65f, 38.02, 2.4, 2.8f, 150}};
        for (const New &k : kinds)
            for (double at : {1.2, 1.7, 2.5, 4.0, 7.0})
                for (int way = 0; way < 4; ++way)               // 90 L, or none left to count when the tyres come; then both with a setup for an oval
                {
                    const bool gone_fuel = (way & 1) != 0, oval = way >= 2;
                    const float share[4] = {oval ? 0.962f : 0.9f, oval ? 0.92f : 0.9f, oval ? 0.962f : 0.908f, oval ? 0.921f : 0.908f};
                    CrewStop s;
                    Car car{k.front, k.rear, {}, {share[0], share[1], share[2], share[3]}};
                    car.together = Car::all_at_once(k.v18, 0, true);
                    car.together_ms = Car::together_after(k.v18, true, k.up);
                    car.jack = k.up;
                    car.wait = CrewStop::wait_s(k.front, k.rear, k.v18, true);
                    car.fuel_wait = CrewStop::fuel_wait_s(k.v18);
                    s.set_car(car);
                    CrewStop::Request r;
                    r.ms = 9000;
                    double t = 0, tyres = -1, gone = -1, pressed = -1;
                    int own = 0;
                    float lift = 0;
                    const double fuel_end = gone_fuel ? k.tyres - 0.3 : k.litres / k.rate;
                    const auto take = [&](const CrewStop::Extra &e) {
                        if (e.front_tyres)
                        {
                            CHECK(e.front_share == share[0] && e.front_right == share[1]);
                            s.front_fitted(true, 1), own += 2, tyres = t;
                        }
                        if (e.rear_tyres)
                        {
                            CHECK(e.rear_share == share[2] && e.rear_right == share[3]);
                            s.rear_fitted(true), own += 2;
                        }
                        if (e.lift)
                            lift = e.lift_to;
                        if (e.done && gone < 0)
                        {
                            gone = t;
                            CHECK(lift == 0);
                        }
                    };
                    const auto ask = [&](int number, int wheel = -1, float value = 0, int answer = 0) {
                        r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
                        r.share = number == 25 ? share[wheel] : 0.0f;
                        const float v = s.before(r);
                        if (s.keep_back(r))
                            return;
                        if (number == 30)
                            lift = v;
                        if (number == 31)
                            tyres = t;
                        if (number == 29 && gone < 0)
                            gone = t;
                        take(s.after(r));
                    };
                    for (int q : {24, 3, 0, 4, 13, 5})
                        ask(q, -1, 0, q == 3 ? 3 : 0);
                    r.ms += 25;
                    const uint64_t begin = r.ms;
                    ask(28);
                    const double crew_tyres = std::max(k.tyres, fuel_end);
                    bool fitted = false, ended = false;
                    for (int i = 1; i < 3000 && !ended; ++i)
                    {
                        t = i * 0.025;
                        r.ms = begin + static_cast<uint64_t>(i) * 25;
                        if (t > 0.05 && t <= 0.05 + k.up)
                            ask(30, -1, static_cast<float>(0.165 * (t - 0.05) / k.up));
                        if (t > 0.3 && t < fuel_end)
                            ask(36, -1, k.rate * 0.025f);
                        if (pressed < 0 && t >= at && s.can_press(r.ms) && *s.press(r.ms) == '\0')
                            pressed = t;
                        if (!fitted && t >= crew_tyres)
                        {
                            fitted = true;
                            for (int w = 0; w < 4; ++w)
                                ask(2, w, 0, 1), ask(32, w), ask(25, w), ask(31, w);
                        }
                        if (t >= crew_tyres + k.wait && t < crew_tyres + k.wait + k.up)
                            ask(30, -1, static_cast<float>(0.165 * (1 - (t - crew_tyres - k.wait) / k.up)));
                        else if (t >= crew_tyres + k.wait + k.up)
                            ask(30, -1, 0), ask(29), ended = true;
                        take(s.tick(r.ms));
                    }
                    CHECK(tyres >= k.tyres - 0.001 && gone >= k.tyres + k.wait + k.up - 0.05);      // never faster than the crew without fuel
                    if (pressed >= 0 && !gone_fuel)
                        CHECK(own == 4 && gone < std::max(k.rear + static_cast<double>(car.together_ms) / 1000, pressed) + k.wait + k.up + 0.4);
                }

        for (float litres : {20.0f, 30.4f, 45.0f, 90.0f, 110.0f})
            for (double at : {1.6, 2.25, 4.0, 5.5, 7.0})
                for (bool known : {true, false})
                {
                    CrewStop s;
                    CrewStop::Car car{3.2f, 3.3f, {}, {0.725f, 0.725f, 0.725f, 0.725f}};
                    car.together = known && CrewStop::Car::all_at_once(2.5f, 0);
                    car.together_ms = CrewStop::Car::together_after(2.5f);
                    car.wait = CrewStop::wait_s(3.2f, 3.3f, 2.5f);
                    car.fuel_wait = CrewStop::fuel_wait_s(2.5f);
                    s.set_car(car);
                    CrewStop::Request r;
                    r.ms = 40000;
                    double t = 0, gone = -1, tyres = -1, pressed = -1, crew_end = -1;
                    float asked = 0, lift = 0, down = 0.17f;
                    int own = 0, crew = 0;
                    bool fitted = false;
                    uint64_t heard = r.ms;
                    const auto take = [&](const CrewStop::Extra &e) {
                        CHECK(gone < 0 || (!e.front_tyres && !e.rear_tyres && !e.lift && !e.done));
                        if (e.front_tyres)
                            s.front_fitted(true, 4), own += 2, tyres = t;
                        if (e.rear_tyres)
                        {
                            CHECK(own == 2 && t < tyres + 0.1 && e.rear_share == 0.725f && e.rear_compound == 4);
                            s.rear_fitted(true), own += 2;
                        }
                        if (e.lift)
                        {
                            // Smoothly; a bigger step only after the 0.1 s before tick() takes over from a crew that went silent
                            // (v0.35.0: the open wheel wait of 0.8 s puts the way down across the end of 90 L).
                            CHECK(e.lift_to <= lift && e.lift_to >= lift - 0.022f);
                            lift = e.lift_to;
                        }
                        if (e.done)
                        {
                            CHECK(lift == 0);
                            gone = t;
                        }
                    };
                    const auto ask = [&](int number, int wheel = -1, float value = 0, int answer = 0) {
                        r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
                        r.share = number == 25 ? 0.725f : 0.0f;
                        heard = r.ms;
                        const float v = s.before(r);
                        if (s.keep_back(r))
                            return;
                        if (number == 30)
                            lift = v;
                        if (number == 31)
                            ++crew, tyres = t;
                        if (number == 29 && gone < 0)
                            gone = t;
                        take(s.after(r));
                    };
                    for (int q : {24, 3, 0, 4, 13, 5})
                        ask(q, -1, 0, q == 3 ? 3 : 0);
                    r.ms += 100;
                    ask(28);
                    double lower_at = -1;
                    for (int i = 5; i < 800 && crew_end < 0; ++i)
                    {
                        t = i * 0.025;
                        r.ms = 40000 + static_cast<uint64_t>(i) * 25;
                        if (pressed < 0 && t >= at && s.can_press(r.ms) && *s.press(r.ms) == '\0')
                        {
                            pressed = t;
                            CHECK((s.left_s() > 0) == (known || fitted));
                        }
                        if (t < 1.14)
                            ask(30, -1, static_cast<float>(0.17 * (t - 0.1)));
                        else if (asked < litres)
                            ask(36, -1, 0.3f), asked += 0.3f;
                        if (!fitted && t >= 4.67 && asked >= litres)
                        {
                            fitted = true;
                            lower_at = t + 0.6;
                            for (int w = 0; w < 4; ++w)
                                ask(2, w, 0, 4), ask(32, w), ask(25, w), ask(31, w);
                        }
                        if (fitted && t >= lower_at)
                        {
                            if (down > 0)
                                ask(30, -1, down = std::max(0.0f, down - 0.00425f));
                            else
                                ask(29), crew_end = t;
                        }
                        if (r.ms >= heard + 100)
                            take(s.tick(r.ms));
                        if (pressed >= 0 && gone < 0 && s.left_s() >= 0)
                            CHECK(s.left_s() < 5.3f && (tyres < 0 || s.left_s() == 0 || t + s.left_s() < std::max(tyres, pressed) + 2.0));   // counts down, never stands still
                    }
                    CHECK(gone > 0 && lift == 0 && own + crew == 4 && tyres >= 4.67 && gone >= tyres + 1.5);
                    if (pressed < 0)
                        CHECK(own == 0);
                    else if (known && litres > 46)
                        CHECK(own == 4 && tyres < std::max(4.9, pressed + 0.1) && gone < std::max(4.9, pressed + 0.1) + 2.0);
                    else if (!known || litres < 40)
                        CHECK(own == 0 && std::fabs(gone - crew_end) < 0.1);
                }
    }

    void crew_data()
    {
        // Jack speed and height of the cars whose file is not packed, and the time up in the log.
        CHECK(std::fabs(CrewStop::jack_s(3, 0.2f, 0.15f) - 0.8f) < 0.05f);          // Ferrari 296 GT3 CF
        CHECK(std::fabs(CrewStop::jack_s(2.5f, 0.625f, 0.15f) - 0.3f) < 0.05f);     // IndyCar
        CHECK(std::fabs(CrewStop::jack_s(4, 0.13f, 0.15f) - 1.3f) < 0.05f);         // GT1 mod cars, like the ones of the game
        CHECK(CrewStop::jack_s(3.5f, 0.0675f, 0.15f) > 2.4f);                       // Formula C
        const float nan = std::nanf("");
        for (float bad : {0.0f, -1.0f, 50.0f, nan})
            CHECK(CrewStop::jack_s(3, bad, 0.15f) == 0.8f && CrewStop::jack_s(3, 0.2f, bad) == 0.8f);

        for (float jack : {1.27f, 1.3f, 2.45f})         // fuel first, with a slow jack: the tyres come later by as much
        {
            CrewStop s;
            CrewStop::Car car = mclaren();
            car.jack = jack;
            s.set_car(car);
            CrewStop::Request r;
            r.ms = 5000;
            const auto ask = [&](int number, float value = 0, int answer = 0) { r.number = number, r.value = value, r.answer = answer; s.before(r); return s.after(r); };
            for (int q : {24, 3, 0, 4, 13, 5})
                ask(q, 0, q == 3 ? 3 : 0);
            ask(28);
            double fitted = -1;
            for (int i = 1; i < 1000 && fitted < 0; ++i)
            {
                r.ms = 5000 + static_cast<uint64_t>(i) * 25;
                if (i == 80)
                    CHECK(*s.press(r.ms) == '\0');
                if (ask(36, 0.07f).front_tyres)
                    fitted = i * 0.025;
            }
            CHECK(std::fabs(fitted - (2.0 + 0.6 + 8.2 + 2.05 + std::max(0.0f, jack - 1.3f))) < 0.06);
        }
    }

    void short_fuel()
    {
        for (bool formula : {false, true})
            for (bool ticks : {true, false})
            {
                CrewStop s;
                CrewStop::Car car = bmw();
                for (float &f : car.setup)
                    f = 0.725f;
                if (formula)
                {
                    car.front_s = 3.2f, car.rear_s = 3.3f;
                    car.wait = CrewStop::wait_s(3.2f, 3.3f, 2.5f);
                    car.fuel_wait = CrewStop::fuel_wait_s(2.5f);
                }
                s.set_car(car);
                CrewStop::Request r;
                r.ms = 90000;
                double gone = -1;
                uint64_t heard = r.ms;
                const auto ask = [&](int number, int wheel = -1, float value = 0, int answer = 0) {
                    r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
                    r.share = number == 25 ? 0.725f : 0.0f;
                    heard = r.ms;
                    s.before(r);
                    const auto e = s.after(r);
                    CHECK(!e.front_tyres && !e.rear_tyres);         // the crew is in time with all of them
                    if ((e.done || number == 29) && gone < 0)
                        gone = static_cast<double>(r.ms - 90000) / 1000;
                };
                const auto fit = [&](int w) { ask(2, w, 0, 4), ask(32, w), ask(25, w), ask(31, w); };
                for (int q : {24, 3, 0, 4, 13, 5})
                    ask(q, -1, 0, q == 3 ? 3 : 0);
                ask(28);
                const double up = formula ? 1.0 : 0.8, fuel_from = formula ? 1.16 : 0.95, fuel_to = formula ? 3.67 : 6.53;
                const double front = formula ? 4.67 : 8.03, rear = formula ? 4.67 : 14.55, down = formula ? 5.25 : 14.7, end = formula ? 6.25 : 15.5;
                for (int i = 1; i < 800 && gone < 0; ++i)
                {
                    r.ms = 90000 + static_cast<uint64_t>(i) * 25;
                    const double t = i * 0.025, before = t - 0.025;
                    const auto now = [&](double at) { return before < at && t >= at; };
                    if (t > 0.1 && t <= 0.1 + up)
                        ask(30, -1, static_cast<float>(0.15 * (t - 0.1) / up));
                    if (t >= fuel_from && t <= fuel_to)
                        ask(36, -1, 0.07f);
                    if (now(formula ? 2.25 : 3.35))
                        CHECK(*s.press(r.ms) == '\0');
                    if (now(front))
                    {
                        fit(0), fit(1);
                        CHECK((*s.rear_problem() == '\0') == ticks);
                        CHECK((s.left_s() > 7) == (ticks && !formula));
                    }
                    if (now(rear))
                        fit(2), fit(3);
                    if (t >= down && t < end)
                        ask(30, -1, static_cast<float>(0.15 * (end - t) / (end - down)));
                    if (now(end))
                        ask(29);
                    if (ticks && r.ms >= heard + 100)
                    {
                        const auto e = s.tick(r.ms);
                        CHECK(!e.front_tyres && !e.rear_tyres && !e.lift && !e.done);
                    }
                    CHECK(!ticks || std::fabs(s.clock() - t) < 0.1);
                }
                CHECK(gone > end - 0.1 && gone <= end + 0.03);      // like the crew
            }

        CrewStop p;                                     // the game was paused: the clock stands still, whoever speaks first
        CrewStop::Request r;
        r.ms = 1000, r.number = 28;
        p.after(r);
        p.tick(1100);
        p.tick(61100);
        CHECK(std::fabs(p.clock() - 0.125f) < 0.001f);
    }

    void every_stop_of_a_session()
    {
        for (bool small : {false, true})
            for (double first : {2.5, 8.0, 18.0})
                for (double cut : {45.0, 17.0})         // 17: the car comes back before the crew's own end, the script starts again
                {
                    Crew c;
                    c.small_damage = small;
                    c.begin();
                    for (int stop = 0; stop < 5; ++stop)
                    {
                        const double at = stop % 2 == 0 ? first : 19.5;
                        const bool press = stop != 3;   // one without a press in between
                        c.until(at);
                        const float tank = c.tank;
                        if (press)
                            CHECK(*c.s.press(c.ms) == '\0' && !c.s.never());
                        c.until(press ? std::max(cut, at + 1.6 + kBmwLater) : 45);
                        if (press)
                            CHECK(c.dones == 1 && c.ours == 1 && c.tank == tank && c.gone_at < std::max(at, 14.55) + 1.4 + kBmwLater);
                        else
                            CHECK(c.dones == 0 && c.ours == 0 && c.kept == 0 && c.tank > tank + 20);
                        c.again();
                        CHECK(c.s.running() && !c.s.pressed() && !c.s.released() && !c.s.never() && !c.s.tyres_done());
                    }
                }
    }

    void where_the_button_works()
    {
        const auto ok = [](unsigned session, bool races, bool guard, int mode) { return *pitmod::button_not_here(session, races, guard, mode) == '\0'; };
        CHECK(ok(1, false, true, 1) && ok(1, true, true, 1) && ok(5, true, true, 1));
        for (unsigned session = 0; session < 10; ++session)
            for (bool races : {false, true})
                for (bool guard : {false, true})
                    for (int mode = -1; mode < 5; ++mode)
                        CHECK(ok(session, races, guard, mode) == (guard && mode == 1 && (session == 1 || (session == 5 && races))));
    }

    // 2026-12-13, 03:59: the crew changed no tyre and did not say so; the car waited 10 s for nothing.
    void no_tyres_needs_both_signs()
    {
        for (bool request_none : {false, true})
            for (bool hear_start : {false, true})
            {
                Crew c;
                c.tyres = 0;
                c.request_none = request_none;
                c.hear_start = hear_start;
                c.small_damage = true;
                c.begin();
                c.until(5.6);
                CHECK(*c.s.press(c.ms) == '\0');
                const bool ok = request_none && hear_start;
                CHECK(c.s.never() == !ok && (*c.s.holding() == '\0') == ok);
                c.until(45);
                CHECK(ok ? c.dones == 1 && c.gone_at < 7 : c.dones == 0 && c.gone_at == c.crew_end);
            }
        Crew z;                                         // an answer "none" needs no other sign
        z.tyres = 0;
        z.says_zero = true;
        z.request_none = false;
        z.begin();
        z.until(5);
        CHECK(*z.s.press(z.ms) == '\0' && *z.s.holding() == '\0');

        Crew t;                                         // with tyres the request makes no difference
        t.request_none = true;
        t.begin();
        t.until(5);
        CHECK(*t.s.press(t.ms) == '\0' && std::strcmp(t.s.holding(), "tyres") == 0);

        Crew w;                                         // it fits a tyre after all: left to the crew
        w.tyres = 0;
        w.begin();
        w.until(4);
        w.ask(32, 0);
        CHECK(*w.s.press(w.ms) == '\0' && w.s.never());
        w.until(45);
        CHECK(w.dones == 0 && w.gone_at == w.crew_end);

        for (int missing = 0; missing <= 13; ++missing) // any other question not heard
        {
            if (missing >= 1 && missing <= 3)
                continue;
            CrewStop s;
            s.request_without_tyres(true);
            CrewStop::Request r;
            r.ms = 1000;
            for (int q : {24, 0, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 28})
                if (q != missing)
                    r.number = q, s.after(r);
            CHECK(s.running() && s.never() == (missing < 6 || missing > 12));
        }

        for (bool request_none : {false, true})         // 2026-12-13, 17:50: pit setup without body repairs, #6 to #12 are not asked
        {
            CrewStop s;
            s.request_without_tyres(request_none);
            CrewStop::Request r;
            r.ms = 1000;
            for (int q : {24, 0, 26, 47, 4, 13, 5, 23, 14, 15, 28})
                r.number = q, s.after(r);
            CHECK(s.running() && s.never() == !request_none);
            r.number = 36, r.value = 0.06f;
            for (; r.ms < 3500; r.ms += 25)
                s.before(r), s.after(r);
            CHECK(*s.press(r.ms) == '\0' && (*s.holding() == '\0') == request_none);
            bool done = false;
            for (int i = 0; i < 40; ++i)
            {
                r.ms += 25;
                CHECK(s.before(r) == 0.0f);
                done = s.after(r).done || done;
            }
            CHECK(done == request_none && s.released() == request_none);
        }

        Crew m;                                         // stops with and without tyres after each other
        for (int stop = 0; stop < 8; ++stop)
        {
            m.tyres = stop % 2 == 0 ? 3 : 0;
            m.request_none = m.tyres == 0;
            stop == 0 ? m.begin() : m.again();
            m.until(5);
            CHECK(*m.s.press(m.ms) == '\0' && !m.s.never());
            m.until(stop % 4 < 2 ? 45 : 17);
            CHECK(m.dones == 1 && (m.tyres == 0 ? m.gone_at < 6.1 : m.gone_at > 14.5));
        }
    }

    void refused()
    {
        Crew c;
        CHECK(*c.s.press(c.ms) != '\0');
        c.begin();
        CHECK(*c.s.press(c.ms) != '\0');
        c.until(0.95);
        CHECK(*c.s.press(c.ms) != '\0' && !c.s.can_press(c.ms));
        c.until(1.05);
        CHECK(c.s.can_press(c.ms) && *c.s.press(c.ms) == '\0');
        Crew d;                                         // the fuel is in, the tyres are not
        d.litres = 10;
        d.begin();
        d.until(10);
        CHECK(*d.s.press(d.ms) != '\0' && !d.s.can_press(d.ms));
        d.until(40);
        CHECK(d.dones == 0 && d.gone_at == d.crew_end);
    }

    void repairs_come_first()
    {
        Crew b;
        b.brakes = true;
        b.begin();
        b.until(5);
        CHECK(*b.s.press(b.ms) == '\0');
        b.until(16);
        CHECK(std::strcmp(b.s.holding(), "repairs") == 0 && b.gone_at < 0);
        b.until(45);
        CHECK(b.dones == 1 && b.gone_at >= 18.8 && b.gone_at < 19.3);

        for (int q : {4, 5, 7, 9, 10, 11, 12, 13})   // jobs never seen in a stop: the fuel stops, the crew ends it
        {
            Crew c;
            c.other_damage = q;
            c.begin();
            c.until(5);
            const float tank = c.tank;
            CHECK(*c.s.press(c.ms) == '\0' && c.s.never());
            c.until(45);
            CHECK(c.dones == 0 && c.tank == tank && c.gone_at == c.crew_end && c.lift == 0);
        }
    }

    void unclear_stops_are_left_to_the_crew()
    {
        for (int answer : {-1, 4, 99})
        {
            Crew c;
            c.begin();
            c.ms += 1000;
            c.ask(3, -1, 0, answer);
            c.ask(28);
            c.until(5);
            CHECK(*c.s.press(c.ms) == '\0' && *c.s.holding() != '\0');
            c.until(45);
            CHECK(c.dones == 0 && c.gone_at == c.crew_end);
        }
        CrewStop s;                                     // the questions were never heard
        CrewStop::Request r;
        r.number = 28;
        r.ms = 1000;
        s.after(r);
        r.number = 36;
        r.value = 0.07f;
        r.ms = 4000;
        s.before(r);
        s.after(r);
        CHECK(*s.press(4000) == '\0');
        for (r.ms = 4025; r.ms < 60000; r.ms += 25)
        {
            CHECK(s.before(r) == 0);
            CHECK(!s.after(r).done);
        }
    }
}

#if PITMOD_DEV
    // Crews tab (v0.32.0): the crew's own wait is measured only in a stop it ends by itself.
    void crew_wait_is_measured()
    {
        Crew c;                                         // this crew lets the car down in the step after its last tyre
        c.begin();
        c.until(45);
        CrewStop::Measured m;
        CHECK(c.crew_end > 0 && c.s.take_measured(&m) && m.wait_s < 0.03f && std::fabs(m.gap_s - 0.75f) < 0.06f && m.tyres == 3);
        CHECK(!c.s.take_measured(&m));                  // once per stop
        c.again();
        c.until(45);
        CHECK(c.s.take_measured(&m));                   // and again at the next stop

        Crew p;                                         // with a press: the mod ends it, nothing to measure
        p.begin();
        p.until(10);
        CHECK(*p.s.press(p.ms) == '\0');
        p.until(45);
        CHECK(!p.s.take_measured(&m));

        Crew n;                                         // no tyres: nothing to measure
        n.tyres = 0;
        n.begin();
        n.until(45);
        CHECK(!n.s.take_measured(&m));
    }
#endif

    // v0.35.0, Formula V8 Gen1 at Gateway (1.7.0.24, 2026-12-19). The crew: up in 1.0 s (half way at 0.53 s), then the same height 40 times a second, all four
    // tyres at 4.47 s. Alone it waits 0.78 s and lets the car down in 0.97 s ("stop done" at 6.22 s). After a press it let the car down at
    // once ("stop done" at 5.45 s). With wait_for_go the car must not go before the crew alone would let it, and only a little later.
    void open_wheel_crew_waits_for_its_go()
    {
        CHECK(std::fabs(CrewStop::wait_s(3.2f, 3.3f, 2.5f, true) - 0.78f) < 0.05f);     // the longest seen, not 0.6 any more
        for (bool wait_go : {true, false})
            for (bool press : {true, false})
            {
                CrewStop s;
                CrewStop::Car car{3.2f, 3.3f, {}, {0.77f, 0.77f, 0.726f, 0.726f}};
                car.wait = CrewStop::wait_s(3.2f, 3.3f, 2.5f, true);
                car.fuel_wait = CrewStop::fuel_wait_s(2.5f);
                car.jack = CrewStop::jack_s(2.5f);              // 0.3 s: wrong for this car, the way up of the stop is used
                car.together = true;
                car.together_ms = CrewStop::Car::together_after(2.5f, true);
                s.set_car(car);
                s.wait_for_go(wait_go);
                uint64_t ms = 50000;
                const uint64_t t0 = ms;
                const auto now = [&] { return static_cast<double>(ms - t0) / 1000.0; };
                float lift = 0, top = 0;
                double gone = -1, first_down = -1, pressed = -1;
                int kept_done = 0, mod_dones = 0;
                const auto ask = [&](int number, int wheel = -1, float value = 0, int answer = 0) {
                    CrewStop::Request r;
                    r.ms = ms, r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
                    r.yes = answer != 0 && number != 3;
                    r.share = number != 25 ? 0.0f : wheel < 2 ? 0.77f : 0.726f;
                    const float v = s.before(r);
                    if (s.keep_back(r))
                    {
                        CHECK(number == 29);
                        ++kept_done;
                        return;
                    }
                    if (number == 30)
                    {
                        if (v < lift - 0.0001f && first_down < 0)
                            first_down = now();
                        CHECK(v <= std::max(lift, top) + 0.0001f || now() < 1);
                        lift = v;
                    }
                    if (number == 29 && gone < 0)
                        gone = now();
                    const auto e = s.after(r);
                    if (e.lift)
                    {
                        CHECK(e.lift_to <= lift);
                        if (e.lift_to < lift - 0.0001f && first_down < 0)
                            first_down = now();
                        lift = e.lift_to;
                    }
                    if (e.done)
                    {
                        CHECK(lift == 0);
                        ++mod_dones;
                        if (gone < 0)
                            gone = now();
                    }
                };
                for (int q : {24, 3, 0, 4, 13, 5})
                    ask(q, -1, 0, q == 3 ? 3 : 0);
                ask(28);
                const double tyres_at = 4.47;
                double crew_down_from = -1;
                float crew_lift = 0;
                bool fitted = false, crew_done = false;
                while (now() < 12 && gone < 0)
                {
                    ms += 25;
                    const double t = now();
                    if (press && pressed < 0 && t >= 1.1 && *s.press(ms) == '\0')
                        pressed = t;
                    if (t < 1.25)
                        ask(36, -1, 0.3f);                      // 1 L in 1.2 s
                    if (!fitted && t >= tyres_at)
                    {
                        fitted = true;
                        for (int w = 0; w < 4; ++w)
                            ask(2, w, 0, 4), ask(32, w), ask(25, w), ask(31, w);
                        // Alone the crew waits 0.78 s, after a press not at all (as seen).
                        crew_down_from = t + (pressed >= 0 ? 0.0 : 0.78);
                    }
                    if (crew_done)
                    {
                        // The crew is silent; the pit menu still updates (crew_log::tick: the mod only acts while it works).
                        const bool works = s.working();
                        const auto e = s.tick(ms);
                        CHECK(works || (!e.lift && !e.done));
                        if (e.lift)
                        {
                            CHECK(e.lift_to <= lift);
                            if (e.lift_to < lift - 0.0001f && first_down < 0)
                                first_down = now();
                            lift = e.lift_to;
                        }
                        if (e.done)
                        {
                            CHECK(lift == 0);
                            ++mod_dones;
                            gone = now();
                        }
                        continue;
                    }
                    if (t < 1.0)
                        crew_lift = std::min(0.17f, static_cast<float>(0.17 * t));
                    else if (crew_down_from < 0 || t < crew_down_from)
                        crew_lift = 0.17f;
                    else
                        crew_lift = std::max(0.0f, 0.17f * static_cast<float>(1.0 - (t - crew_down_from) / 0.97));
                    top = std::max(top, crew_lift);
                    ask(30, -1, crew_lift);
                    if (crew_down_from >= 0 && t >= crew_down_from + 0.97)
                    {
                        ask(29);
                        crew_done = true;
                    }
                }
                CHECK(gone > 0);
                if (!press)
                {
                    CHECK(std::fabs(gone - 6.22) < 0.06 && kept_done == 0 && mod_dones == 0);      // nothing changes without a press
                    continue;
                }
                if (!wait_go)
                {
                    CHECK(std::fabs(gone - 5.45) < 0.06 && kept_done == 0 && mod_dones == 0);      // as before v0.35.0: 0.77 s too soon
                    continue;
                }
                // Never sooner than the crew alone (6.22 s), at most half a second later; the car comes down no sooner than the crew's wait.
                CHECK(kept_done == 1 && mod_dones == 1);
                CHECK(gone >= 6.22 - 0.03 && gone < 6.22 + 0.5);
                CHECK(first_down >= tyres_at + 0.73 && first_down < tyres_at + 0.9);
            }
    }

    // v0.37.0: the crew's fuel count is ended after the press (crew_log, fuel_count.h), so the crew stops fuelling, fits the rear tyres
    // when it would, waits, lets the car down and asks for "stop done" itself. BMW: front tyres 8.0 s, rear ones 14.55 s at the earliest.
    struct Finish
    {
        bool wait_go = false, end_count = true;
        double crew_rear = 14.55;       // when the crew fits the rear tyres itself (after its count)
        double crew_wait = 0.32;        // from its last tyre to its first step down
        bool silent = false;            // the crew says nothing after its tyres
        bool keeps_fuelling = false;    // the crew did not take the end of its count
        double press_at = 3.0;

        double gone = -1, first_down = -1, crew_done_at = -1;
        int kept_done = 0, mod_dones = 0, kept_tyres = 0, mod_rear = 0, fuel_after = 0;
        float lift = 0, tank_at_press = -1, tank = 10;
        CrewStop s;

        void run()
        {
            s.set_car(bmw());
            s.wait_for_go(wait_go);
            uint64_t ms = 50000;
            const uint64_t t0 = ms;
            const auto now = [&] { return static_cast<double>(ms - t0) / 1000.0; };
            const auto ask = [&](int number, int wheel = -1, float value = 0, int answer = 0) {
                CrewStop::Request r;
                r.ms = ms, r.number = number, r.wheel = wheel, r.value = value, r.answer = answer;
                r.yes = answer != 0 && number != 3;
                r.share = number != 25 ? 0.0f : wheel < 2 ? 0.745f : 0.795f;
                const float v = s.before(r);
                if (s.keep_back(r))
                {
                    if (number == 29)
                        ++kept_done;
                    else
                        ++kept_tyres;
                    return;
                }
                if (number == 36)
                    tank += v;
                if (number == 30)
                {
                    if (v < lift - 0.0001f && first_down < 0 && now() > 1)
                        first_down = now();
                    lift = v;
                }
                if (number == 29 && gone < 0)
                {
                    CHECK(lift == 0);
                    gone = now();
                }
                const auto e = s.after(r);
                if (e.rear_tyres)
                {
                    s.rear_fitted(true);
                    ++mod_rear;
                }
                if (e.lift)
                {
                    CHECK(e.lift_to <= lift);
                    if (e.lift_to < lift - 0.0001f && first_down < 0)
                        first_down = now();
                    lift = e.lift_to;
                }
                if (e.done)
                {
                    CHECK(lift == 0);
                    ++mod_dones;
                    if (gone < 0)
                        gone = now();
                }
            };
            for (int q : {24, 3, 0, 4, 13, 5})
                ask(q, -1, 0, q == 3 ? 3 : 0);
            ask(28);
            bool count_over = false, front = false, rear = false;
            double crew_last_tyre = -1;
            float crew_lift = 0;
            while (now() < 40 && gone < 0)
            {
                ms += 25;
                const double t = now();
                if (tank_at_press < 0 && t >= press_at && *s.press(ms) == '\0')
                {
                    tank_at_press = tank;
                    if (end_count)
                    {
                        s.count_ended();
                        count_over = !keeps_fuelling;
                    }
                }
                if (t >= 0.95 && !count_over && t < 29.5)
                {
                    ask(36, -1, 0.07f);
                    if (tank_at_press >= 0)
                        ++fuel_after;
                }
                const auto fit = [&](int w) { ask(2, w, 0, 4), ask(32, w), ask(25, w), ask(31, w); };
                if (!front && t >= 8.0)
                {
                    front = true;
                    fit(0), fit(1);
                    crew_last_tyre = t;
                }
                if (!rear && t >= crew_rear && (count_over || t >= 29.5))
                {
                    rear = true;
                    fit(2), fit(3);
                    crew_last_tyre = t;
                }
                if (t > 0.14 && t < 0.9)
                    crew_lift = std::min(0.15f, crew_lift + 0.005f);
                else if (rear && !silent && t >= crew_last_tyre + crew_wait)
                    crew_lift = std::max(0.0f, crew_lift - 0.005f);
                if (!(rear && silent))
                    ask(30, -1, crew_lift);
                if (rear && !silent && crew_lift == 0 && crew_done_at < 0)
                {
                    crew_done_at = t;
                    ask(29);
                }
                if (s.working())
                {
                    const auto e = s.tick(ms);
                    if (e.lift)
                    {
                        CHECK(e.lift_to <= lift);
                        if (e.lift_to < lift - 0.0001f && first_down < 0)
                            first_down = now();
                        lift = e.lift_to;
                    }
                    if (e.done)
                    {
                        CHECK(lift == 0);
                        ++mod_dones;
                        if (gone < 0)
                            gone = now();
                    }
                }
            }
        }
    };

    void crew_finishes_the_stop()
    {
        const double down = 0.76 + 0.025;                       // the way up of these stops (0.14 to 0.9 s)
        const double wait = CrewStop::wait_s(6.2f, 6.5f, 3);    // 1.0 s, the crew kind's
        {
            Finish f;                                           // the mod fits the rear tyres first (14.6 s); the crew takes its time
            f.crew_rear = 15.0;
            f.crew_wait = 1.5;
            f.run();
            const double go = 14.6 + wait + down;
            CHECK(f.mod_rear == 1 && f.kept_tyres == 4 && f.fuel_after == 0 && f.tank == f.tank_at_press);
            CHECK(f.s.crew_ended() && !f.s.crew_late() && f.mod_dones == 0 && f.kept_done == 0);       // the crew's own "stop done" went on
            CHECK(f.gone >= go && std::fabs(f.gone - f.crew_done_at) < 0.001 && f.first_down >= go - 0.03);
        }
        {
            Finish f;                                           // the crew lets the car down too soon: kept back, the mod goes at the usual time
            f.crew_rear = 15.0;
            f.crew_wait = 0.1;
            f.run();
            const double go = 14.6 + wait + down;
            CHECK(f.kept_done == 1 && f.mod_dones == 1 && !f.s.crew_ended());
            CHECK(f.gone >= go - 0.03 && f.gone < go + 0.1 && f.first_down >= 14.6 + wait - 0.03);
        }
        {
            Finish f;                                           // the crew says nothing after its tyres: the mod ends it 4 s later
            f.crew_rear = 15.0;
            f.silent = true;
            f.run();
            const double go = 14.6 + wait + down;
            CHECK(f.s.crew_late() && f.mod_dones == 1 && !f.s.crew_ended());
            CHECK(f.gone >= go + 4.0 + down - 0.06 && f.gone < go + 4.0 + down + 0.25 && f.first_down >= go + 4.0 - 0.03);
        }
        for (bool wait_go : {true, false})
        {
            Finish f;                                           // the crew is first with its rear tyres (14.55 s)
            f.wait_go = wait_go;
            f.crew_wait = 0.1;
            f.run();
            const double go = 14.55 + wait + down;
            CHECK(f.mod_rear == 0 && f.kept_tyres == 0 && f.mod_dones == 1 && f.kept_done == 1 && !f.s.crew_ended());
            CHECK(f.gone >= go - 0.03 && f.gone < go + 0.1);
            if (wait_go)                                        // held up as in v0.35.0
                CHECK(f.first_down >= 14.55 + wait - 0.03);
        }
        {
            Finish f, before;                                   // the crew did not take it: the same as without
            f.keeps_fuelling = true;
            f.run();
            before.end_count = false;
            before.run();
            CHECK(f.s.count_failed() && !f.s.crew_ends() && !before.s.count_failed());
            CHECK(f.gone > 0 && std::fabs(f.gone - before.gone) < 0.03 && f.mod_dones == before.mod_dones && f.kept_tyres == before.kept_tyres);
            CHECK(f.tank == f.tank_at_press && f.fuel_after > 10);
        }
        {
            CrewStop s;                                         // only after a press, in a stop
            s.count_ended();
            CHECK(!s.crew_ends());
        }
    }

    // v0.37.0: finding the crew's own fuel count among its values (fuel_count.h). A made-up script memory: 16-byte values, the type at
    // +1, the number at +8; the fuel step's value at the middle.
    struct Script
    {
        alignas(16) uint8_t mem[pitmod::FuelCount::kSize + 64] = {};
        uintptr_t at() const { return reinterpret_cast<uintptr_t>(mem) + pitmod::FuelCount::kBelow; }
        void put(long long slot, float f, uint8_t type = 3)     // slot: values from the fuel step's one
        {
            uint8_t *v = mem + pitmod::FuelCount::kBelow + slot * 16;
            v[1] = type;
            std::memcpy(v + 8, &f, 4);
        }
        float get(long long slot) const
        {
            float f;
            std::memcpy(&f, mem + pitmod::FuelCount::kBelow + slot * 16 + 8, 4);
            return f;
        }
    };

    void fuel_count_is_found()
    {
        using pitmod::FuelCount;
        const auto run = [](Script &m, FuelCount &c, int steps, long long added, long long left, bool after_call, uint8_t type = 3, float target = 33) {
            float sum = 0, clock = 0;
            for (int i = 0; i < steps; ++i)
            {
                const float step = 0.133f + 0.012f * static_cast<float>(i % 3);
                m.put(0, step);
                m.put(-2, step);                                // a copy of the step: no count
                m.put(-3, clock);                               // a clock of the stop: follows the fuel, but in seconds
                m.put(-12, 7.5f);
                if (!after_call)
                    sum += step;
                if (added != 0)
                    m.put(added, sum, type);
                if (left != 0)
                    m.put(left, target - sum, type);
                c.step(m.at(), m.at() - FuelCount::kBelow, m.mem, FuelCount::kSize, step);
                if (after_call)
                    sum += step;
                clock += step / 12.1f;
            }
        };
        {
            Script m;
            FuelCount c;
            c.target(33);
            Script m9;
            FuelCount c9;
            c9.target(33);
            run(m9, c9, FuelCount::kConfirm - 1, -5, 0, false);
            CHECK(!c9.found());
            run(m, c, FuelCount::kConfirm, -5, 0, false);
            CHECK(c.found() && c.kind() == FuelCount::Kind::added && c.address() == m.at() - 5 * 16 + 8);
            CHECK(c.end_value() == 33.0f && std::fabs(c.expected() - m.get(-5)) < 0.01f);
            CHECK(c.describe().starts_with("litres so far at -0x48 from the fuel step's value"));
        }
        {
            Script m;                                           // counted after the step went to the game
            FuelCount c;
            c.target(33);
            run(m, c, 12, -7, 0, true);
            CHECK(c.found() && c.kind() == FuelCount::Kind::added && c.address() == m.at() - 7 * 16 + 8);
        }
        {
            Script m;                                           // litres left
            FuelCount c;
            c.target(33);
            run(m, c, 12, 0, -9, false);
            CHECK(c.found() && c.kind() == FuelCount::Kind::left && c.end_value() == 0.0f && c.address() == m.at() - 9 * 16 + 8);
        }
        {
            Script m;                                           // litres so far, but not what it counts to: found, can't be ended
            FuelCount c;
            run(m, c, 12, -5, 0, false);
            CHECK(c.found() && std::isnan(c.end_value()));
        }
        {
            Script m;                                           // no count at all: given up, the clock only in the description
            FuelCount c;
            c.target(33);
            run(m, c, FuelCount::kGiveUp, 0, 0, false);
            CHECK(!c.found() && c.given_up() && c.describe().find("-0x28 0.0826 per litre") != std::string::npos);
        }
        {
            Script m;                                           // not a number of the script's own
            FuelCount c;
            c.target(33);
            run(m, c, 20, -5, 0, false, 2);
            CHECK(!c.found());
        }
        {
            Script m;                                           // the values moved: start over
            FuelCount c;
            c.target(33);
            run(m, c, 8, -5, 0, false);
            c.step(m.at() + 16, m.at() + 16 - FuelCount::kBelow, m.mem, FuelCount::kSize - 16, 0.13f);
            CHECK(!c.found());
            c.reset();
            CHECK(c.steps() == 0 && c.litres() == 0);
        }
        {
            Script m;                                           // found, then it stops following the fuel: not used any more
            FuelCount c;
            c.target(33);
            run(m, c, 12, -5, 0, false);
            CHECK(c.found());
            m.put(-5, 99);
            c.step(m.at(), m.at() - FuelCount::kBelow, m.mem, FuelCount::kSize, 0.13f);
            CHECK(!c.found());
        }
        {
            Script m;                                           // part of the memory could not be read: only that part is looked at
            FuelCount c;
            c.target(33);
            for (int i = 0; i < 12; ++i)
            {
                m.put(-5, static_cast<float>(i + 1) * 0.1f);
                const size_t skip = 0x100;
                c.step(m.at(), m.at() - FuelCount::kBelow + skip, m.mem + skip, FuelCount::kSize - skip, 0.1f);
            }
            CHECK(c.found() && c.address() == m.at() - 5 * 16 + 8);
            c.step(m.at(), m.at() - FuelCount::kBelow, m.mem, FuelCount::kSize, 0.0f);      // 0 litres: not a step
            CHECK(c.steps() == 12);
        }
    }

    // v0.48.0: the repair phase for REPAIRING on the fuel bar. The monitor calls repair_tick every tick, as here after every step.
    void repair_phase()
    {
        const auto run = [](Crew &c, double t, bool playing = true) {
            while (c.now() < t)
            {
                c.step();
                c.s.repair_tick(c.ms, playing);
            }
        };
        // A stop with damage (#4 yes), 10 L and four tyres, the crew repairs until 25 s, nobody presses.
        Crew c;
        c.other_damage = 4;
        c.litres = 10;
        c.repair_until = 25;
        c.begin();
        CHECK(c.s.repair_stop());
        run(c, 10);                                     // fuel done at ~4.5 s, the rear tyres not yet on
        CHECK(!c.s.repairing() && !c.s.repair_box() && c.s.repair_s(c.ms) == -1);
        run(c, 14.5);
        CHECK(!c.s.repairing());
        run(c, 14.65);                                  // the rear tyres at 14.55 s: the repair phase begins
        CHECK(c.s.repairing() && c.s.repair_box() && !c.s.repair_pressed() && !c.s.repair_message(c.ms));
        run(c, 20);
        CHECK(std::fabs(c.s.repair_s(c.ms) - (20 - 14.55)) < 0.1);
        CHECK(!c.s.repair_pressed() && c.gone_at < 0);
        // Paused for 5 s: the crew is silent and the counter stands still.
        const float before = c.s.repair_s(c.ms);
        for (int i = 0; i < 200; ++i)
        {
            c.ms += 25;
            c.s.repair_tick(c.ms, false);
        }
        c.t0 += 5000;                                   // the crew's own times go on after the pause, as in the game
        c.s.repair_tick(c.ms, true);
        CHECK(std::fabs(c.s.repair_s(c.ms) - before) < 0.05f && c.s.repairing());
        run(c, 40);
        CHECK(!c.s.repairing() && !c.s.repair_box() && c.s.repair_s(c.ms) == -1);    // the crew's "stop done": the normal ending
        CHECK(c.gone_at == c.crew_end && c.gone_at >= 25 && c.dones == 0);

        // The same stop, pressed in the repair phase: refused (no fuel going in), the box blinks, the message for 3 s, then the counter.
        // The stop is exactly as long as without the press.
        Crew p;
        p.other_damage = 4;
        p.litres = 10;
        p.repair_until = 25;
        p.begin();
        run(p, 18);
        CHECK(p.s.repairing() && !p.s.repair_pressed());
        CHECK(*p.s.press(p.ms) != '\0' && !p.s.pressed());
        CHECK(p.s.repair_pressed() && p.s.repair_box() && p.s.repair_message(p.ms));
        run(p, 20.9);
        CHECK(p.s.repair_message(p.ms) && std::fabs(p.s.repair_s(p.ms) - (20.9 - 14.55)) < 0.1);
        run(p, 21.1);
        CHECK(!p.s.repair_message(p.ms) && p.s.repair_pressed());     // the counter is back, still blinking
        CHECK(*p.s.press(p.ms) != '\0' && p.s.repair_message(p.ms)); // another press: the message again
        run(p, 40);
        CHECK(!p.s.repair_box() && p.dones == 0 && p.kept == 0 && std::fabs(p.gone_at - 25.75) < 0.1);
        Crew alone;                                     // the same stop without any press
        alone.other_damage = 4;
        alone.litres = 10;
        alone.repair_until = 25;
        alone.begin();
        alone.until(40);
        CHECK(std::fabs(alone.gone_at - p.gone_at) < 0.001 && alone.tank == p.tank);

        // Pressed during the fuel (taken: the fuel stops): FUEL STOPPED while the tyres go on, then REPAIRING blinks once only the
        // repair is left, with the message for 3 s from then. The crew ends the stop (a repair the mod can't follow), never sooner.
        Crew f;
        f.other_damage = 4;
        f.litres = 40;
        f.repair_until = 25;
        f.begin();
        run(f, 5);
        const float tank = f.tank;
        CHECK(*f.s.press(f.ms) == '\0' && f.s.pressed() && f.s.never());
        run(f, 10);
        CHECK(!f.s.repair_box() && !f.s.repair_pressed());          // still FUEL STOPPED: the tyres are not on
        while (!f.s.repairing() && f.now() < 24)
            run(f, f.now() + 0.01);
        CHECK(f.s.repairing() && f.s.repair_pressed() && f.s.repair_message(f.ms));
        const double from = f.now() - f.s.repair_s(f.ms);
        CHECK(from > 14.5 && from < 16.5);
        run(f, from + 2.9);
        CHECK(f.s.repair_message(f.ms));
        run(f, from + 3.1);
        CHECK(!f.s.repair_message(f.ms));
        run(f, 40);
        CHECK(!f.s.repair_box() && f.tank == tank && f.dones == 0 && f.gone_at == f.crew_end && f.gone_at >= 25);

        // A 0 L stop with four tyres and damage: a press is refused as before (no fuel going in), and now REPAIRING blinks at once, with
        // "Repair not finished" and no counter while the tyres go on; the counter begins with the repair phase.
        Crew z;
        z.other_damage = 4;
        z.litres = 0;
        z.repair_until = 25;
        z.begin();
        run(z, 5);
        CHECK(!z.s.repair_box() && *z.s.press(z.ms) != '\0' && !z.s.pressed());
        CHECK(z.s.repair_box() && z.s.repair_pressed() && z.s.repair_message(z.ms) && z.s.repair_s(z.ms) == -1 && !z.s.repairing());
        run(z, 16);
        CHECK(z.s.repairing() && z.s.repair_message(z.ms) && z.s.repair_s(z.ms) > 1.0f);
        run(z, 18);
        CHECK(!z.s.repair_message(z.ms) && z.s.repair_pressed());
        run(z, 40);
        CHECK(!z.s.repair_box() && z.dones == 0 && z.gone_at == z.crew_end && z.gone_at >= 25);
        // ... a press in its first second (the stop has only just begun) is too early to know that no fuel comes: nothing shown.
        Crew e;
        e.other_damage = 4;
        e.litres = 0;
        e.tyres = 0;
        e.repair_until = 25;
        e.begin();
        run(e, 0.5);
        CHECK(*e.s.press(e.ms) != '\0' && !e.s.repair_box());
        run(e, 3.8);                                    // no tyres and no fuel: after 3 s none comes, the repair phase begins
        CHECK(e.s.repairing() && std::fabs(e.s.repair_s(e.ms) - 0.8) < 0.1);

        // A suspension repair (#14 yes) is a repair stop too; #6, #8 and #15 (yes in nearly every stop) are not.
        Crew w;
        w.brakes = true;
        w.litres = 10;
        w.begin();
        CHECK(w.s.repair_stop());
        Crew n;
        n.litres = 10;
        n.small_damage = true;
        n.repair_until = 25;                            // even a stop that takes long
        n.begin();
        CHECK(!n.s.repair_stop());
        run(n, 20);
        CHECK(!n.s.repairing() && *n.s.press(n.ms) != '\0' && !n.s.repair_box());
        run(n, 40);
        CHECK(!n.s.repair_box());

        // A pause during the fuel of a stop without tyres: the fuel requests stop with it, but that is no repair phase.
        Crew q;
        q.other_damage = 4;
        q.tyres = 0;
        q.litres = 20;
        q.repair_until = 25;
        q.begin();
        run(q, 4);
        for (int i = 0; i < 80; ++i)
        {
            q.ms += 25;
            q.s.repair_tick(q.ms, false);
        }
        q.t0 += 2000;
        q.ms += 25;
        q.s.repair_tick(q.ms, true);
        CHECK(!q.s.repairing());
        run(q, 5);
        CHECK(!q.s.repairing());
        run(q, 9);                                      // 20 L at 2.8 L/s from 0.95 s: done at ~8.1 s, plus 0.7 s
        CHECK(q.s.repairing());
    }

int main()
{
#if PITMOD_DEV
    crew_wait_is_measured();
#endif
    nothing_changes_without_a_press();
    press_at_any_moment();
    rear_tyres_never_early();
    other_cars();
    fuelled_first();
    seconds_left();
    all_four_together();
    leaves_like_the_crew();
    short_fuel();
    crew_data();
    formula_with_a_lot_of_fuel();
    every_stop_of_a_session();
    where_the_button_works();
    no_tyres_needs_both_signs();
    refused();
    repairs_come_first();
    unclear_stops_are_left_to_the_crew();
    open_wheel_crew_waits_for_its_go();
    crew_finishes_the_stop();
    fuel_count_is_found();
    repair_phase();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
