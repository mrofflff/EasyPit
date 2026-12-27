// Offline tests for src/crew_log (Step 10): the listener must pass every call on untouched, note only the player's crew, and
// keep the log short. Plus a read-only check of the installed game file.

#include "crew_log.h"

#include "game_files.h"
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace pitmod::crew_log;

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

    Value number(float f)
    {
        Value v;
        v.type = Value::Type::number;
        std::memcpy(&v.bits, &f, 4);
        return v;
    }
    Value integer(int i)
    {
        Value v;
        v.type = Value::Type::integer;
        v.bits = static_cast<uint32_t>(i);
        return v;
    }
    Call call(uint64_t ms, int request, Value out = {}, Value in = {})
    {
        Call c;
        c.ms = ms;
        c.request = request;
        c.count = value_count(request);
        c.in[0] = in;
        c.out = out;
        return c;
    }

    void keeps_the_log_short()
    {
        CrewLog l;
        l.stopped(1000);
        l.add(call(1250, 0, number(80)));
        auto s = l.take();
        CHECK(s.size() == 2 && s[1] == "Crew:   0.25 s  #0 () -> 80.000");
        for (int i = 0; i < 100; ++i)
            l.add(call(1260 + i * 10, 0, number(80)));                       // the same again and again
        CHECK(l.take().empty());
        l.add(call(2300, 0, number(81)));
        s = l.take();
        CHECK(s.size() == 1 && s[0] == "Crew:   1.30 s  #0 () -> 81.000  [100 not written]");
        for (int i = 0; i < 200; ++i)
            l.add(call(3000 + i * 10, 36, {}, number(static_cast<float>(i))));   // runs for 2 s
        CHECK(l.take().size() == 4);
        l.add(call(5000, 34, {}, integer(0)));                               // wheels are kept apart
        l.add(call(5001, 34, {}, integer(3)));
        l.add(call(5002, 34, {}, integer(0)));
        CHECK(l.take().size() == 2);
        l.add(call(9000, 34, {}, integer(0)));                               // after a pause it is news again
        CHECK(l.take().size() == 1);
        l.left(9500);
        s = l.take();
        CHECK(s.size() == 5 && s[0] == "Crew: the car left the box after 8.50 s" && s[1] == "Crew: total #0/0: 102 times, from 0.25 to 1.30 s");
        l.add(call(9600, 29));
        s = l.take();
        CHECK(s.size() == 1 && s[0] == "Crew: not in the box  #29 () -> -");
        l.add(call(9600, -1));
        l.add(call(9600, 48));
        CHECK(l.take().empty());
        for (int i = 0; i < 5000; ++i)
            l.add(call(10000 + i, 1, integer(i), integer(i)));
        CHECK(l.take().size() < CrewLog::kMaxLines);                         // capped
        l.add(call(20000, 2));
        CHECK(l.take().empty());
        l.reset();
        l.add(call(20001, 2));
        CHECK(l.take().size() == 1);
    }

#if PITMOD_DEV
    // v0.47.0, test D0b: the damage next to repair requests, and a repair request whose number changes. Dev build only (v0.48.1).
    void damage_next_to_repairs()
    {
        CrewLog l;
        l.stopped(1000);
        l.add(call(1010, 17, number(0.141f)));
        auto s = l.take();
        CHECK(s.size() == 2 && s[1] == "Crew:   0.01 s  #17 () -> 0.141");   // off: as before
        pitmod::damage::Values v;
        v.aero = 0.141f;
        l.set_damage(v, true);
        l.add(call(1020, 34, {}, integer(0)));
        s = l.take();
        CHECK(s.size() == 1 && s[0] == "Crew:   0.02 s  #34 (0) -> -  | Damage: crash 0, aero 0.141, engine 0.000, suspension 0.000 0.000 0.000 0.000, brake 0.000 0.000 0.000 0.000");
        l.add(call(1030, 36, {}, number(0.1f)));                             // fuel: no damage
        s = l.take();
        CHECK(s.size() == 1 && s[0] == "Crew:   0.03 s  #36 (0.100) -> -");
        l.add(call(1700, 17, number(0.100f)));                               // the same request, only its number changed
        s = l.take();
        CHECK(s.size() == 1 && s[0].find("#17 () -> 0.100  Repair progress?  | Damage: crash 0, aero 0.141") != std::string::npos);
        l.add(call(9000, 17, number(0.050f)));                               // after a pause: news, not progress
        s = l.take();
        CHECK(s.size() == 1 && s[0].find("Repair progress?") == std::string::npos && s[0].find("| Damage:") != std::string::npos);
        l.add(call(9010, 40));                                               // no name yet: counts as repair-related
        s = l.take();
        CHECK(s.size() == 1 && s[0].find("#40 () -> -  | Damage:") != std::string::npos);
        l.set_damage({}, false);
        l.add(call(9020, 41));
        s = l.take();
        CHECK(s.size() == 1 && s[0] == "Crew:   8.02 s  #41 () -> -");
    }
#endif

    // A fake game: drivers at +0x629710, the player's car with crew number 5.
    uint8_t g_drivers[0x1000], g_car[0x2000];
    void *g_seen[4];
    int g_calls = 0;
    uint64_t fake_crew(void *object, int request, void *result, void **values)
    {
        ++g_calls;
        g_seen[0] = object;
        g_seen[1] = reinterpret_cast<void *>(static_cast<intptr_t>(request));
        g_seen[2] = result;
        g_seen[3] = values;
        auto *r = static_cast<uint8_t *>(result);
        const float f = 80;
        r[1] = 3;
        std::memcpy(r + 8, &f, 4);
        return 0x123456789ABCull;
    }

    void passes_every_call_on()
    {
        auto *image = static_cast<uint8_t *>(VirtualAlloc(nullptr, 0x700000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        CHECK(image != nullptr);
        if (image == nullptr)
            return;
        const void *drivers = g_drivers, *car = g_car;
        uint8_t code[11] = {0x48, 0xB8};                                     // mov rax, drivers; ret
        std::memcpy(code + 2, &drivers, 8);
        code[10] = 0xC3;
        std::memcpy(image + 0x629710, code, sizeof(code));
        std::memcpy(g_drivers + 0xF40, &car, 8);
        const int mine = 5;
        std::memcpy(g_car + 0x1528, &mine, 4);
        CrewLog &log = use_for_test(image, &fake_crew);

        int crew = 5, object = 0;
        uint8_t self[16] = {}, wheel[16] = {}, result[16] = {};
        const void *crew_ptr = &crew;
        self[1] = 7;
        std::memcpy(self + 8, &crew_ptr, 8);
        wheel[1] = 2;
        wheel[8] = 3;
        void *values[4] = {self, wheel, nullptr, nullptr};
        const auto run = [&](int request, void **v) {
            g_calls = 0;
            const uint64_t r = hooked_call(&object, request, result, v);
            CHECK(g_calls == 1 && r == 0x123456789ABCull && g_seen[0] == &object && g_seen[1] == reinterpret_cast<void *>(static_cast<intptr_t>(request)) &&
                g_seen[2] == result && g_seen[3] == v);
            return log.take();
        };
        auto s = run(1, values);
        CHECK(s.size() == 1 && s[0] == "Crew: not in the box  #1 (3) -> 80.000");
        CHECK(run(25, values).size() == 1);                                  // an empty value is no problem
        CHECK(run(60, values).empty());
        CHECK(run(-1, values).empty());
        crew = 6;                                                            // another car's crew
        CHECK(run(2, values).empty());
        crew = 5;
        self[1] = 2;
        CHECK(run(2, values).empty());
        self[1] = 7;
        CHECK(take_other_stops().empty());                                   // off: nothing is noted
        listen_to_others(true);
        crew = 6;
        uint8_t share[16] = {};
        share[1] = 3;
        void *one[4] = {self, share, nullptr, nullptr};
        const auto with = [&](int request, float f) { std::memcpy(share + 8, &f, 4); CHECK(run(request, one).empty()); };
        CHECK(run(24, values).empty() && run(3, values).empty() && run(0, values).empty() && run(28, values).empty());
        for (float f : {0.0f, 0.05f, 0.1f, 0.15f})
            with(30, f);
        with(36, 2.5f);
        with(36, 2.5f);
        CHECK(run(31, values).empty());
        with(30, 0.1f);
        CHECK(take_other_stops().empty());                                   // one line, when the stop is done
        CHECK(run(29, values).empty());
        auto stops = take_other_stops();
        CHECK(stops.size() == 1 && stops[0].crew == 6 && stops[0].text.starts_with("tyres 80, asked 80.0 L, 5.0 L in; ") && stops[0].text.find("tyres on - - - 0.") != std::string::npos);
        CHECK(run(29, values).empty() && take_other_stops().empty());        // without a begin it is no stop
        void *odd[4] = {self, reinterpret_cast<void *>(0x7FF000000000ull), nullptr, nullptr};
        CHECK(run(36, odd).empty());                                         // unreadable: passed on, only this listening stops
        CHECK(run(28, values).empty() && run(29, values).empty() && take_other_stops().empty());
        crew = 5;
        CHECK(run(21, values).size() == 1);
        listen_to_others(false);

        pitmod::OtherCrews two;                                              // two cars in their boxes at the same time
        for (int car_no : {1, 2})
            for (int q : {24, 3, 0, 28})
                two.add(car_no, 1000u * static_cast<unsigned>(car_no), q, -1, 0, q == 3 ? 3.0f : q == 0 ? 40.0f : 0.0f);
        for (int i = 1; i <= 400; ++i)
            for (unsigned n : {1u, 2u})
            {
                const double t = i * 0.025;
                const uint64_t ms = 1000 * n + static_cast<uint64_t>(i) * 25;
                const int c = static_cast<int>(n);
                if (t <= 1)
                    two.add(c, ms, 30, -1, static_cast<float>(t * 0.15), 0);
                if (t > 0.5 && t <= 5.5)
                    two.add(c, ms, 36, -1, 0.2f, 0);
                if (i == 240)
                    for (int w = 0; w < 4; ++w)
                        two.add(c, ms, 31, w, 0, 0);
                if (t >= 7 && t <= 8)
                    two.add(c, ms, 30, -1, static_cast<float>((8 - t) * 0.15), 0);
                if (i == 321)
                    two.add(c, ms, 29, -1, 0, 0);
            }
        stops = two.take();
        CHECK(stops.size() == 2 && stops[0].text == stops[1].text && stops[0].text ==
            "tyres 3, asked 40.0 L, 40.0 L in; s after the begin: up 0.03 to 1.00, fuel 0.53 to 5.50, tyres on 6.00 6.00 6.00 6.00, down from 7.03, done 8.03");

        const void *no_car = nullptr;
        std::memcpy(g_drivers + 0xF40, &no_car, 8);
        CHECK(run(2, values).empty());
        std::memcpy(g_drivers + 0xF40, &car, 8);
        void *bad[4] = {self, reinterpret_cast<void *>(0x7FF000000000ull), nullptr, nullptr};
        CHECK(run(1, bad).empty());                                          // unreadable: passed on, and listening stops
        CHECK(run(2, values).empty());
        use_for_test(image, &fake_crew);
        CHECK(run(2, values).size() == 1);
        VirtualFree(image, 0, MEM_RELEASE);
    }

    // The button through the real hook: the fake game sees 0 litres, the car put down and one "stop done".
    struct Got
    {
        void *object, *self;
        int request;
        float value;
    };
    std::vector<Got> g_got;
    uint64_t recording_crew(void *object, int request, void *result, void **values)
    {
        Got g{object, values[0], request, 0};
        if (request == 30 || request == 36)
            std::memcpy(&g.value, static_cast<uint8_t *>(values[1]) + 8, 4);
        g_got.push_back(g);
        auto *r = static_cast<uint8_t *>(result);
        if (r[0] == 1)
            return 0;
        if (request == 3)
        {
            const int both = 3;
            r[1] = 2;
            std::memcpy(r + 8, &both, 4);
        }
        return 0;
    }

    void button_through_the_hook()
    {
        auto *image = static_cast<uint8_t *>(VirtualAlloc(nullptr, 0x700000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        CHECK(image != nullptr);
        if (image == nullptr)
            return;
        const void *drivers = g_drivers, *car = g_car;
        uint8_t code[11] = {0x48, 0xB8};
        std::memcpy(code + 2, &drivers, 8);
        code[10] = 0xC3;
        std::memcpy(image + 0x629710, code, sizeof(code));
        std::memcpy(g_drivers + 0xF40, &car, 8);
        int crew = 5, object = 0;
        const void *crew_ptr = &crew;
        CrewLog &log = use_for_test(image, &recording_crew);
        uint8_t self[16] = {}, a[16] = {}, b[16] = {};
        self[1] = 7;
        std::memcpy(self + 8, &crew_ptr, 8);
        const auto ask = [&](int request, bool whole = false, int wheel = 0, float value = 0) {
            uint8_t result[16] = {};
            a[1] = whole ? 2 : 3;
            std::memcpy(a + 8, whole ? static_cast<const void *>(&wheel) : &value, 4);
            b[1] = 3;
            void *values[4] = {self, a, b, nullptr};
            hooked_call(&object, request, result, values);
            float kept;
            std::memcpy(&kept, a + 8, 4);
            CHECK(whole || kept == value);                                   // the crew's own value is never written to
        };
        ask(3);
        ask(28);
        ask(30, false, 0, 0.05f);
        ask(36, false, 0, 0.07f);
        CHECK(*press(GetTickCount64()) != '\0');                             // too early
        Sleep(2100);
        ask(36, false, 0, 0.07f);
        set_button(false);
        CHECK(*press(GetTickCount64()) != '\0');
        set_button(true);
        CHECK(button_state(GetTickCount64()).can_press && *press(GetTickCount64()) == '\0');
        g_got.clear();
        ask(36, false, 0, 0.07f);
        CHECK(g_got.size() == 1 && g_got[0].request == 36 && g_got[0].value == 0);
        for (int w = 0; w < 4; ++w)
        {
            CHECK(!button_state(GetTickCount64()).released);
            ask(32, true, w);
            ask(31, true, w);
            ask(36, false, 0, 0.07f);
        }
        for (int i = 0; i < 200 && !button_state(GetTickCount64()).released; ++i)
        {
            Sleep(5);
            ask(36, false, 0, 0.07f);
        }
        CHECK(button_state(GetTickCount64()).released && g_got.back().request == 29 && g_got.back().object == &object && g_got.back().self == self);
        CHECK(g_got[g_got.size() - 2].request == 30 && g_got[g_got.size() - 2].value == 0);
        g_got.clear();
        ask(30, false, 0, 0.15f);                                            // the crew's own end comes later
        ask(36, false, 0, 0.07f);
        ask(29);
        CHECK(g_got.size() == 3 && g_got[0].value == 0 && g_got[1].value == 0 && g_got[2].request == 29);
        ask(28);                                                             // the next stop is normal again
        ask(36, false, 0, 0.07f);
        CHECK(g_got.back().value == 0.07f && !button_state(GetTickCount64()).pressed);
        bool said = false;
        for (const auto &l : log.take())
            said = said || l.find("STOP DONE sent") != std::string::npos;
        CHECK(said);
        VirtualFree(image, 0, MEM_RELEASE);
    }

    // The rear tyres: the crew's four requests for each, with the compound the game answers, and the crew's own later ones kept back.
    uint64_t g_ms = 0;
    uint64_t made_up_clock() { return g_ms; }
    struct Full
    {
        int request, a, whole;
        float f;
        uint8_t type_b;
    };
    std::vector<Full> g_full;
    bool g_odd_answer = false;
    int g_compound = 5;
    uint64_t answering_crew(void *, int request, void *result, void **values)
    {
        Full g{request, -1, -1, -1, 0};
        auto *a = static_cast<uint8_t *>(values[1]), *b = static_cast<uint8_t *>(values[2]);
        if (a != nullptr && a[1] == 2)
            std::memcpy(&g.a, a + 8, 4);
        if (b != nullptr && (request == 25 || request == 31 || request == 32))
        {
            g.type_b = b[1];
            std::memcpy(b[1] == 2 ? static_cast<void *>(&g.whole) : &g.f, b + 8, 4);
        }
        g_full.push_back(g);
        auto *r = static_cast<uint8_t *>(result);
        const int tyres = 3, compound = g_compound;
        const float state = 0.25f;
        if (request == 3 || (request == 2 && (!g_odd_answer || g.a < 2)))
        {
            r[1] = 2;
            std::memcpy(r + 8, request == 3 ? &tyres : &compound, 4);
        }
        const float litres = 35.0f;
        if (request == 25 || request == 0)
        {
            r[1] = 3;
            std::memcpy(r + 8, request == 0 ? &litres : &state, 4);
        }
        return 0;
    }

    void rear_tyres_through_the_hook()
    {
        auto *image = static_cast<uint8_t *>(VirtualAlloc(nullptr, 0x700000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        CHECK(image != nullptr);
        if (image == nullptr)
            return;
        const void *drivers = g_drivers, *car = g_car;
        uint8_t code[11] = {0x48, 0xB8};
        std::memcpy(code + 2, &drivers, 8);
        code[10] = 0xC3;
        std::memcpy(image + 0x629710, code, sizeof(code));
        std::memcpy(g_drivers + 0xF40, &car, 8);
        for (bool odd : {false, true})
        {
            g_odd_answer = odd;
            g_full.clear();
            g_ms = 1000;
            CrewLog &log = use_for_test(image, &answering_crew, &made_up_clock);
            set_car({6.2f, 6.5f, {{5, 0.732f, 0.766f}}});
            log.stopped(g_ms);
            CHECK(stop_facts().fuel_calls == 0 && stop_facts().tyres == 0 && stop_facts().mod_tyres == 0 && !stop_facts().done);
            pitmod::RearShare learned;
            int crew = 5, object = 0;
            const void *crew_ptr = &crew;
            uint8_t self[16] = {}, a[16] = {}, b[16] = {};
            self[1] = 7;
            std::memcpy(self + 8, &crew_ptr, 8);
            const auto ask = [&](int request, int wheel = -1, float value = 0) {
                uint8_t result[16] = {};
                a[1] = wheel >= 0 ? 2 : 3;
                std::memcpy(a + 8, wheel >= 0 ? static_cast<const void *>(&wheel) : &value, 4);
                b[1] = 3;
                const float share = request != 25 ? 0.0f : wheel < 2 ? 0.732f : 0.766f;
                std::memcpy(b + 8, &share, 4);
                void *values[4] = {self, a, b, nullptr};
                hooked_call(&object, request, result, values);
            };
            ask(3);
            ask(28);
            bool front = false;
            size_t jobs_at = 0;
            for (g_ms = 1025; g_ms < 1000 + 20000; g_ms += 25)
            {
                if (g_ms == 4000)
                    CHECK(*press(g_ms) == '\0');
                if (g_ms >= 8930 && !front)
                {
                    front = true;
                    for (int w : {0, 1})
                        ask(2, w), ask(32, w), ask(25, w), ask(31, w);
                    g_full.clear();
                }
                ask(36, -1, 0.07f);
                crew = 6;                                                    // another car in its box: everything as it came
                const size_t before = g_full.size();
                for (int request : {3, 28, 36, 32, 31, 30, 29})
                    request == 31 || request == 32 ? ask(request, 2, 0) : ask(request, -1, 0.07f);
                CHECK(g_full.size() == before + 7);
                g_full.resize(before);
                crew = 5;
                if (jobs_at == 0 && std::count_if(g_full.begin(), g_full.end(), [](const Full &g) { return g.request == 31; }) > 0)
                    jobs_at = static_cast<size_t>(g_ms);
            }
            // For the pictures: the other car's requests do not count.
            CHECK(stop_facts().tyres == 2 && stop_facts().mod_tyres == (odd ? 0u : 2u) && stop_facts().done != odd && stop_facts().fuel_calls == 799 && stop_facts().fuel_ms == g_ms - 25);
            std::vector<Full> jobs;
            for (const Full &g : g_full)
                if (g.request != 36 && g.request != 30)
                    jobs.push_back(g);
            if (odd)
            {
                CHECK(jobs.size() == 1 && jobs[0].request == 2);   // only asked, nothing done, not tried again
                CHECK(!button_state(g_ms).released);
            }
            else
            {
                CHECK(jobs.size() == 9 && jobs_at >= 1000 + 14530 && jobs_at < 1000 + 14650);
                for (size_t i = 0; i < 2 && jobs.size() == 9; ++i)
                {
                    const int w = static_cast<int>(i) + 2;
                    const Full &compound = jobs[2 + 3 * i], &question = jobs[3 + 3 * i], &on = jobs[4 + 3 * i];
                    CHECK(jobs[i].request == 2 && jobs[i].a == w);
                    CHECK(compound.request == 32 && compound.a == w && compound.type_b == 2 && compound.whole == 5);
                    CHECK(question.request == 25 && question.a == w && question.type_b == 3 && question.f == 0.766f);
                    CHECK(on.request == 31 && on.a == w && on.type_b == 3 && on.f == 0.25f);
                }
                CHECK(jobs.back().request == 29 && button_state(g_ms).released);
            }
            g_full.clear();                                                  // now the crew gets to them
            for (int w : {2, 3})
                ask(2, w), ask(32, w), ask(25, w), ask(31, w);
            CHECK(std::count_if(g_full.begin(), g_full.end(), [](const Full &g) { return g.request == 31 || g.request == 32; }) == (odd ? 4 : 0));
            CHECK(odd ? !take_learned(&learned) : take_learned(&learned) && learned.compound == 5 && learned.front == 0.732f && learned.rear == 0.766f);
            CHECK(!take_learned(&learned));
            // v1.1.21: the litres the crew was told (#0), for the fuel bar's box. Also when it asked just before we saw the car stop.
            CHECK(stop_facts().fuel_told == -1.0f);
            ask(0);
            CHECK(stop_facts().fuel_told == 35.0f);
            log.left(g_ms);
            CHECK(stop_facts().fuel_told == -1.0f);
            log.stopped(g_ms + 60000);                                       // the next stop: not the last one's litres
            CHECK(stop_facts().fuel_told == -1.0f);
            log.left(g_ms + 61000);
            g_ms += 90000;
            ask(0);
            log.stopped(g_ms + 20);
            CHECK(stop_facts().fuel_told == 35.0f);
            log.reset();
        }
        VirtualFree(image, 0, MEM_RELEASE);
    }

    // v0.37.0: a made-up crew script with its own fuel count among its values, the way fuel_count.h expects it. After the press the mod
    // finds the count, ends it in the crew's own call, the script stops fuelling and ends the stop itself; its "stop done" reaches the game.
    std::vector<int> g_script_asked;
    uint64_t script_game(void *, int request, void *result, void **)
    {
        g_script_asked.push_back(request);
        auto *r = static_cast<uint8_t *>(result);
        if (request == 0)
        {
            const float litres = 20;
            r[1] = 3;
            std::memcpy(r + 8, &litres, 4);
        }
        return 0;
    }

    void crew_finishes_through_the_hook()
    {
        auto *image = static_cast<uint8_t *>(VirtualAlloc(nullptr, 0x700000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        CHECK(image != nullptr);
        if (image == nullptr)
            return;
        const void *drivers = g_drivers, *car = g_car;
        uint8_t code[11] = {0x48, 0xB8};
        std::memcpy(code + 2, &drivers, 8);
        code[10] = 0xC3;
        std::memcpy(image + 0x629710, code, sizeof(code));
        std::memcpy(g_drivers + 0xF40, &car, 8);
        for (int mode = 0; mode < 3; ++mode)                                 // 0: on, 1: setting off, 2: the count is not among the values
        {
            g_script_asked.clear();
            g_ms = 1000;
            CrewLog &log = use_for_test(image, &script_game, &made_up_clock);
            set_crew_finish(mode != 1);
            request_without_tyres(true);
            log.stopped(g_ms);
            int crew = 5, object = 0;
            const void *crew_ptr = &crew;
            alignas(16) static uint8_t script[0x1000];                       // the script's values; the fuel step's one at +0x900
            std::memset(script, 0, sizeof(script));
            uint8_t *step_value = script + 0x900, *count = step_value - 6 * 16;
            uint8_t self[16] = {};
            self[1] = 7;
            std::memcpy(self + 8, &crew_ptr, 8);
            const auto ask = [&](int request, float value = 0) {
                uint8_t result[16] = {};
                step_value[1] = 3;
                std::memcpy(step_value + 8, &value, 4);
                void *values[4] = {self, step_value, nullptr, nullptr};
                hooked_call(&object, request, result, values);
            };
            for (int q : {24, 0, 4, 5, 13})
                ask(q);
            ask(28);
            float sum = 0;
            count[1] = mode == 2 ? 0 : 3;
            const auto counted = [&] { float f; std::memcpy(&f, count + 8, 4); return f; };
            uint64_t over = 0, crew_done = 0, mod_done = 0;
            for (g_ms = 1025; g_ms < 30000 && crew_done == 0 && mod_done == 0; g_ms += 25)
            {
                if (g_ms == 4000)
                    CHECK(*press(g_ms) == '\0');
                if (over == 0 && counted() < 20)                             // the script: one step a frame until its count is done
                {
                    ask(36, 0.07f);
                    sum = (mode == 2 ? sum : counted()) + 0.07f;             // as a script does: what is in its value, plus the step
                    std::memcpy(count + 8, &sum, 4);
                    if (mode == 2)
                        std::memset(count + 8, 0, 4);
                }
                else if (over == 0)
                    over = g_ms;
                else if (g_ms >= over + 1500)                                // hose off, the go sign, then "stop done"
                {
                    ask(29);
                    crew_done = g_ms;
                }
                set_playing(g_ms, true);
                tick(g_ms);
                if (button_state(g_ms).released)
                    mod_done = g_ms;
            }
            std::string all;
            for (const auto &l : log.take())
                all += l + "\n";
            const auto dones = std::count(g_script_asked.begin(), g_script_asked.end(), 29);
            if (mode == 0)
            {
                CHECK(over > 4000 && over < 4200 && counted() >= 20.0f && counted() < 20.1f);   // ended right after the press, to what the crew read
                CHECK(crew_done != 0 && mod_done == 0 && dones == 1 && button_state(g_ms).crew_ended);
                CHECK(all.find("Pit button: ended the crew's fuel count (litres so far at -0x58") != std::string::npos);
                CHECK(all.find("Pit button: the crew ended the stop itself (hose off, go sign)") != std::string::npos);
            }
            else
            {
                CHECK(mod_done != 0 && mod_done < 6000 && dones == 1 && !button_state(g_ms).crew_ended);   // the mod ends it, as before
                CHECK((all.find("the crew's fuel count was not found") != std::string::npos) == (mode == 2));
                CHECK(all.find("ended the crew's fuel count") == std::string::npos);
            }
        }
        VirtualFree(image, 0, MEM_RELEASE);
    }

    // A car that is fuelled first: the crew stops talking after its fuel, the pit menu's update goes on.
    void tyres_while_the_crew_is_silent()
    {
        auto *image = static_cast<uint8_t *>(VirtualAlloc(nullptr, 0x700000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        CHECK(image != nullptr);
        if (image == nullptr)
            return;
        const void *drivers = g_drivers, *car = g_car;
        uint8_t code[11] = {0x48, 0xB8};
        std::memcpy(code + 2, &drivers, 8);
        code[10] = 0xC3;
        std::memcpy(image + 0x629710, code, sizeof(code));
        std::memcpy(g_drivers + 0xF40, &car, 8);
        g_odd_answer = false;
        g_compound = 4;
        for (int way = 0; way < 4; ++way)               // 0: as it should be, 1: other thread, 2: game not playing, 3: no longer the player's crew
        {
            g_full.clear();
            g_ms = 1000;
            CrewLog &log = use_for_test(image, &answering_crew, &made_up_clock);
            set_car({8.2f, 8.9f, {}, {0.725f, 0.725f, 0.72f, 0.72f}});
            int crew = 5, object = 0;
            const void *crew_ptr = &crew;
            uint8_t self[16] = {}, a[16] = {}, b[16] = {};
            self[1] = 7;
            std::memcpy(self + 8, &crew_ptr, 8);
            const auto ask = [&](int request, float value = 0) {
                uint8_t result[16] = {};
                a[1] = 3;
                std::memcpy(a + 8, &value, 4);
                void *values[4] = {self, a, b, nullptr};
                hooked_call(&object, request, result, values);
            };
            ask(3);
            ask(28);
            for (g_ms = 1025; g_ms < 1000 + 7000; g_ms += 25)
            {
                if (g_ms == 3000)
                    CHECK(*press(g_ms) == '\0');
                ask(36, 0.07f);
                tick(g_ms);                             // the crew is talking: nothing
            }
            g_full.clear();
            if (way == 3)
                crew = 6;
            for (; g_ms < 1000 + 30000; g_ms += 25)
            {
                set_playing(g_ms, way != 2);
                if (way == 1)
                    std::thread([] { tick(g_ms); }).join();
                else
                    tick(g_ms);
            }
            std::vector<Full> jobs;
            for (const Full &g : g_full)
                if (g.request != 30)
                    jobs.push_back(g);
            if (way == 0)
            {
                CHECK(jobs.size() == 17 && jobs.back().request == 29 && button_state(g_ms).released);
                for (size_t i = 0; i < 16 && jobs.size() == 17; ++i)
                {
                    const int w = static_cast<int>(i / 8) * 2 + static_cast<int>(i % 8 < 2 ? i % 8 : (i % 8 - 2) / 3);
                    const int order[] = {2, 2, 32, 25, 31, 32, 25, 31};
                    CHECK(jobs[i].request == order[i % 8] && jobs[i].a == w);
                    if (jobs[i].request == 25)
                        CHECK(jobs[i].f == (w < 2 ? 0.725f : 0.72f));
                    if (jobs[i].request == 32)
                        CHECK(jobs[i].whole == 4);
                }
            }
            else
                CHECK(g_full.empty() && !button_state(g_ms).released);
            log.take();
        }
        VirtualFree(image, 0, MEM_RELEASE);
    }

    // v1.1.0: the questions of a stop with damage, in the order of the log of 20 Dec 02:15 (aero 0.282, suspension FR 0.914), asked the way
    // the crew's script does it: #40 to #42 only after a yes to #4, #34 only after a yes to #14.
    float g_aero = 0, g_susp[4] = {};
    bool g_parts = false, g_bad_number = false;
    std::vector<int> g_asked;
    uint64_t damaged_car(void *, int request, void *result, void **values)
    {
        g_asked.push_back(request);
        auto *r = static_cast<uint8_t *>(result);
        if (r[0] == 1)
            return 0;
        int w = 0;
        if (values[1] != nullptr && static_cast<uint8_t *>(values[1])[1] == 2)
            std::memcpy(&w, static_cast<uint8_t *>(values[1]) + 8, 4);
        const auto yes = [&](bool b) { r[1] = 1; r[8] = b ? 1 : 0; };
        const auto num = [&](float f) { r[1] = g_bad_number ? 2 : 3; std::memcpy(r + 8, &f, 4); };
        switch (request)
        {
        case 3: r[1] = 2; break;                        // 0: no new tyres
        case 4: yes(g_aero > 0); break;
        case 13: yes(g_parts); break;
        case 14: yes(g_susp[w] > 0); break;
        case 6: case 15: yes(true); break;
        case 5: case 7: case 8: case 9: case 10: case 11: case 12: yes(false); break;
        case 17: num(g_aero); break;
        case 18: num(0.01f); break;
        case 21: num(g_susp[w]); break;
        default: break;
        }
        return 0x77;
    }

    void repairs_through_the_hook()
    {
        namespace rp = pitmod::repair;
        auto *image = static_cast<uint8_t *>(VirtualAlloc(nullptr, 0x700000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        CHECK(image != nullptr);
        if (image == nullptr)
            return;
        const void *drivers = g_drivers, *car = g_car;
        uint8_t code[11] = {0x48, 0xB8};
        std::memcpy(code + 2, &drivers, 8);
        code[10] = 0xC3;
        std::memcpy(image + 0x629710, code, sizeof(code));
        std::memcpy(g_drivers + 0xF40, &car, 8);
        int crew = 5, object = 0;
        const void *crew_ptr = &crew;
        uint8_t self[16] = {};
        self[1] = 7;
        std::memcpy(self + 8, &crew_ptr, 8);
        g_ms = 100000;
        CrewLog &log = use_for_test(image, &damaged_car, &made_up_clock);

        struct Repairs { bool aero = false, wheel[4] = {}, engine = false, brake[4] = {}; };
        uint8_t first = 0;                              // result[0]: 1 = the script takes no answer
        const auto ask = [&](int request, int wheel = -1) {
            uint8_t result[16] = {}, a[16] = {};
            result[0] = first;
            a[1] = 2;
            std::memcpy(a + 8, &wheel, 4);
            void *values[4] = {self, wheel >= 0 ? a : nullptr, nullptr, nullptr};
            CHECK(hooked_call(&object, request, result, values) == (first == 1 ? 0u : 0x77u));
            for (int i = 9; i < 16; ++i)
                CHECK(result[i] == 0 || result[1] == 3 || result[1] == 2);
            return result[1] == 1 && result[8] != 0;
        };
        const auto stop = [&] {
            Repairs r;
            ask(24);
            ask(3);
            const bool body = ask(4);
            ask(13);
            if (body)
                for (int q : {40, 17, 41, 42})
                    ask(q), r.aero = true;
            ask(5);
            if (ask(6))
                r.engine = true;
            for (int q : {7, 8, 9, 10, 11, 12, 18, 37})
                ask(q);
            for (int w = 0; w < 4; ++w)
            {
                if (ask(14, w))
                    ask(34, w), ask(21, w), r.wheel[w] = true;
                if (ask(15, w))
                    ask(35, w), r.brake[w] = true;
            }
            ask(28);
            return r;
        };
        const auto lines = [&](const char *what) {
            int n = 0;
            for (const auto &l : log.take())
                n += l.find(what) != std::string::npos ? 1 : 0;
            return n;
        };
        const auto others = [](const Repairs &r) { return r.engine && r.brake[0] && r.brake[1] && r.brake[2] && r.brake[3]; };
        const auto box = [&] {                          // REPAIRING on the fuel bar, 5 s into a stop without tyres and fuel
            for (int i = 0; i < 100; ++i)
                repair_tick(g_ms += 50, true);
            return button_state(g_ms).repair_box;
        };
        rp::Settings s;
        rp::Stop done;
        g_aero = 0.282f;
        g_susp[1] = 0.914f;

        // Not allowed: every call and answer as the game gives it, nothing extra asked, no line.
        g_asked.clear();
        Repairs r = stop();
        const size_t plain = g_asked.size();
        CHECK(r.aero && r.wheel[1] && !r.wheel[0] && others(r) && lines("Repair control") == 0 && !take_repair_stop(&done));
        set_repair_control(g_ms, s, false);
        g_asked.clear();
        r = stop();
        CHECK(r.aero && r.wheel[1] && g_asked.size() == plain && lines("Repair control") == 0);

        // Repairs OFF, the default: no aero and no suspension, whatever the damage; engine and brakes as the game wants.
        set_repair_control(g_ms, s, true);
        r = stop();
        CHECK(!r.aero && !r.wheel[1] && others(r) && !box());
        CHECK(take_repair_stop(&done) && done.aero_skipped && done.wheels_asked == 2 && done.wheels_skipped == 2);
        CHECK(lines("repairs OFF -> skipped") == 2);

        // ON without limits: exactly the game's own stop, nothing extra asked, no line.
        s.on = true;
        set_repair_control(g_ms, s, true);
        g_asked.clear();
        r = stop();
        CHECK(r.aero && r.wheel[1] && others(r) && g_asked.size() == plain && lines("Repair control") == 0 && !take_repair_stop(&done));
        s.custom = true;

        // ON with limits: aero 28 % is under 50 %, the suspension is over 30 %.
        set_repair_control(g_ms, s, true);
        r = stop();
        CHECK(!r.aero && r.wheel[1] && !r.wheel[0] && others(r));
        CHECK(take_repair_stop(&done) && done.aero_skipped && done.aero == 0.282f && done.wheels_asked == 2 && done.wheels_skipped == 0 && done.suspension[1] == 0.914f && !done.parts_off);
        CHECK(!take_repair_stop(&done));
        const auto text = log.take();
        const auto has = [&](const char *t) { return std::any_of(text.begin(), text.end(), [&](const std::string &l) { return l.find(t) != std::string::npos; }); };
        CHECK(has("Repair control: aero 0.282 < limit 0.50 -> skipped (#4 no)") && has("Repair control: suspension FR 0.914 >= limit 0.30 -> repaired (#14(1) yes)"));
        CHECK(has("#4 () -> no"));                      // the log shows what the crew was told
        CHECK(box());                                   // the suspension is still repaired

        // Everything under its limit: all skipped, no REPAIRING.
        g_susp[1] = 0.1f;
        set_repair_control(g_ms, s, true);
        r = stop();
        CHECK(!r.aero && !r.wheel[1] && others(r) && !box());
        CHECK(take_repair_stop(&done) && done.aero_skipped && done.wheels_skipped == 2);

        // Over the limits: repaired.
        g_aero = 0.67f;
        set_repair_control(g_ms, s, true);
        CHECK(stop().aero && box());

        // Per part: never and always.
        s.aero.mode = rp::Mode::never;
        s.suspension[1].mode = rp::Mode::always;
        s.suspension[2].mode = rp::Mode::never;
        g_susp[2] = 0.95f;
        set_repair_control(g_ms, s, true);
        r = stop();
        CHECK(!r.aero && r.wheel[1] && !r.wheel[2]);

        // A body part has come off: #13 stays yes, it is only noted.
        g_parts = true;
        log.take();
        set_repair_control(g_ms, s, true);
        r = stop();
        CHECK(!r.aero && lines("a body part has come off") == 1 && take_repair_stop(&done) && done.parts_off);
        g_parts = false;

        // An undamaged car: nothing to decide, and a no is never made a yes.
        g_aero = 0;
        std::memset(g_susp, 0, sizeof(g_susp));
        set_repair_control(g_ms, s, true);
        r = stop();
        CHECK(!r.aero && !r.wheel[0] && !take_repair_stop(&done));

        // The game's number makes no sense: with a limit the crew repairs.
        g_aero = 0.1f;
        g_bad_number = true;
        s = {};
        s.on = s.custom = true;
        set_repair_control(g_ms, s, true);
        CHECK(stop().aero);
        g_bad_number = false;

        // The permission runs out when the monitor says nothing any more.
        set_repair_control(g_ms, s, true);
        g_ms += kRepairMs - 1;
        CHECK(!stop().aero);
        g_ms += 1;
        CHECK(stop().aero);

        // Another car's crew, and a call whose answer nobody wants: untouched.
        set_repair_control(g_ms, s, true);
        crew = 6;
        g_asked.clear();
        CHECK(ask(4) && g_asked.size() == 1);
        crew = 5;
        first = 1;
        CHECK(!ask(4));
        first = 0;
        CHECK(!ask(4));
        VirtualFree(image, 0, MEM_RELEASE);
    }

    void text_under_the_bar()
    {
        pitmod::crew_log::ButtonState s;
        CHECK(button_text(s) == "");
        s.can_press = true;
        CHECK(button_text(s) == "Pit button: stop the fuel and go");
        s.can_press = false;
        s.pressed = true;
        CHECK(button_text(s) == "Fuel stopped");
        s.left_s = 1.4f;
        CHECK(button_text(s) == "Fuel stopped, 2 s left");
        s.left_s = -1;
        s.holding = "tyres";
        CHECK(button_text(s) == "Fuel stopped, changing tyres");
        s.left_s = 11.2f;
        CHECK(button_text(s) == "Fuel stopped, changing tyres, 12 s left");
        s.left_s = 0;
        CHECK(button_text(s) == "Fuel stopped, changing tyres, 1 s left");
        s.never = true;
        CHECK(button_text(s) == "Fuel stopped, the crew finishes");
        s.never = false;
        s.holding = "repairs";
        CHECK(button_text(s) == "Fuel stopped, the crew finishes");
        s.released = true;
        CHECK(button_text(s) == "GO!");
        // v0.48.0: the repair phase, with and without a press (the fuel bar draws REPAIRING itself)
        pitmod::crew_log::ButtonState r;
        r.repair_box = true;
        r.repair_s = 3.2f;
        CHECK(button_text(r) == "Repairing");
        r.pressed = r.repair_pressed = true;
        r.holding = "a repair the mod can't follow";
        CHECK(button_text(r) == "Repairing, repair not finished, the crew finishes");
    }

    // Every game file on this PC with the table of its build (game_files.h): the installed one and the copy of 1.6.9.96.
    void game_file_matches()
    {
        for (const test_game_files::GameFile &f : test_game_files::game_files())
        {
            CHECK(f.addresses != nullptr);
            if (f.addresses == nullptr)
                continue;
            const pitmod::game_build::Addresses &a = *f.addresses;
            pitmod::game_build::select(&a);
            uint64_t base = 0;
            std::vector<uint8_t> image = test_game_files::image_of(f.path, &base);
            const char *why = "";
            CHECK(verify(image.data(), image.size(), base, &why));
            CHECK(verify_button(image.data(), image.size()));
            std::printf("  game file %s: %s, button code %s\n", f.version.c_str(), *why ? why : "matches", verify_button(image.data(), image.size()) ? "matches" : "DIFFERENT");
            CHECK(!verify(image.data(), 4096, base, &why) && *why != '\0');
            CHECK(!verify_button(image.data(), 4096));
            for (const pitmod::game_build::Range &r : a.button_code)
                for (size_t off : {size_t{r.from}, size_t{r.to - 1}, size_t{(r.from + r.to) / 2}})
                {
                    image[off] ^= 1;
                    CHECK(!verify_button(image.data(), image.size()));
                    image[off] ^= 1;
                }
            for (size_t off : {size_t{a.crew_fn}, size_t{a.crew_checks[1].rva + 4}, size_t{a.crew_checks[2].rva}, size_t{a.drivers_fn}, size_t{a.crew_slot}})
            {
                image[off] ^= 1;
                CHECK(!verify(image.data(), image.size(), base, &why) && *why != '\0');
                image[off] ^= 1;
            }
            // The table of the other build never matches this file.
            pitmod::game_build::select(&a == &pitmod::game_build::k16996 ? &pitmod::game_build::k17024 : &pitmod::game_build::k16996);
            CHECK(!verify(image.data(), image.size(), base, &why) && !verify_button(image.data(), image.size()));
            pitmod::game_build::select(nullptr);
            CHECK(!verify(image.data(), image.size(), base, &why) && !verify_button(image.data(), image.size()));
        }
        pitmod::game_build::select(&pitmod::game_build::k16996);
    }
}

int main()
{
    pitmod::game_build::select(&pitmod::game_build::k16996);   // the fake games below are laid out like 1.6.9.96
    keeps_the_log_short();
#if PITMOD_DEV
    damage_next_to_repairs();
#endif
    passes_every_call_on();
    button_through_the_hook();
    rear_tyres_through_the_hook();
    tyres_while_the_crew_is_silent();
    crew_finishes_through_the_hook();
    repairs_through_the_hook();
    text_under_the_bar();
    game_file_matches();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
