// Offline unit tests for src/game_tyre (Step 6): a fake pit menu object and fake game functions that behave like the
// ones in the game. If the game is installed, its exe file is also checked against verify() (read only).

#include "game_tyre.h"

#include "game_files.h"
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace pitmod;
using namespace pitmod::game_tyre;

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

    template <class T>
    void put(std::vector<uint8_t> &b, size_t off, T v) { std::memcpy(b.data() + off, &v, sizeof(v)); }

    constexpr uint32_t kRsr = 0x17, kGt3 = 0x14;   // Hard Medium Soft Wet / Soft Wet
    uint32_t g_mask = kRsr;
    int g_steps = 0, g_masks = 0;
    const char *kName = "ChangeTires";
    int g_request = 0;                             // tyre in the fake pit request, -1 = no record
    bool g_request_writable = true;
    Setter *g_end_session = nullptr;               // set: the session ends while the game function runs

    // Refuelling: the litres in the fake pit request, and what the fake game function does.
    const char *kFuelName = "RefuelCar", *kFuelText = "RefuelCarDesc";
    constexpr int kTank = 93;
    float g_fuel = 0;
    int g_fuel_steps = 0;
    bool g_fuel_writable = true;

    struct Fake
    {
        std::vector<uint8_t> fuel = std::vector<uint8_t>(0x1D0), text = std::vector<uint8_t>(0x1D0);
        void set_fuel(int item_value, float request)
        {
            put(mgr, 0x58, fuel.data());
            put(mgr, 0x60, text.data());
            put(fuel, 0x30, kFuelName);
            put(text, 0x30, kFuelText);
            put(fuel, 0x18C, item_value);
            g_fuel = request;
            g_fuel_steps = 0;
            g_fuel_writable = true;
        }
        std::vector<uint8_t> mgr = std::vector<uint8_t>(0x400), item = std::vector<uint8_t>(0x1D0);
        Fake(int value, uint32_t mask)
        {
            put(mgr, 0x48, item.data());
            put(item, 0x30, kName);
            set(value);
            g_mask = mask;
            g_request = value;
            g_request_writable = true;
            g_steps = g_masks = 0;
        }
        int value() const
        {
            int v;
            std::memcpy(&v, item.data() + 0x18C, 4);
            return v;
        }
        void set(int v)
        {
            put(item, 0x18C, v);
            g_request = v;
        }
    };

    uint32_t fake_mask(int, uint8_t)
    {
        ++g_masks;
        return g_mask;
    }

    // Same logic as the game's 0xA7F00.
    void fake_step(void *manager, int step)
    {
        ++g_steps;
        if (g_end_session != nullptr)
            g_end_session->disallow();   // would deadlock if our lock were held during the call
        uint8_t *item;
        std::memcpy(&item, static_cast<uint8_t *>(manager) + 0x48, 8);
        int v;
        std::memcpy(&v, item + 0x18C, 4);
        v += step;
        if (v <= 0)
            v = 0;
        else
        {
            if (v > 8)
                v = 8;
            while (v != 0 && v != 7 && (g_mask & (1u << (v - 1))) == 0)
            {
                v += step > 0 ? 1 : -1;
                if (v > 8)
                    v = 0;
            }
        }
        std::memcpy(item + 0x18C, &v, 4);
        if (g_request >= 0 && g_request_writable)
            g_request = v;
    }
    int fake_request() { return g_request; }
    int bad_request()
    {
        RaiseException(static_cast<DWORD>(EXCEPTION_ACCESS_VIOLATION), 0, 0, nullptr);
        return 0;
    }
    void bad_step(void *, int) { RaiseException(static_cast<DWORD>(EXCEPTION_ACCESS_VIOLATION), 0, 0, nullptr); }
    // Same logic as the game's 0xA8250: nothing happens if the menu value stays the same.
    void fake_fuel_step(void *manager, int step)
    {
        ++g_fuel_steps;
        if (g_end_session != nullptr)
            g_end_session->disallow();
        uint8_t *item;
        std::memcpy(&item, static_cast<uint8_t *>(manager) + 0x58, 8);
        int old;
        std::memcpy(&old, item + 0x18C, 4);
        const int v = old + step <= 0 ? 0 : old + step >= kTank ? kTank : old + step;
        if (v == old)
            return;
        std::memcpy(item + 0x18C, &v, 4);
        if (g_fuel_writable)
            g_fuel = static_cast<float>(v);
    }
    float fake_fuel_request() { return g_fuel; }
    float bad_fuel_request()
    {
        RaiseException(static_cast<DWORD>(EXCEPTION_ACCESS_VIOLATION), 0, 0, nullptr);
        return 0;
    }
    const Functions kFn{fake_step, fake_mask, fake_request, fake_fuel_step, fake_fuel_request, nullptr, nullptr, nullptr};

    // The driver's saved pit setups, changed by the fake game functions like 0xA8090 does it.
    constexpr const wchar_t *kDefault = L"Default", *kCar = L"BMW M8 GTE";
    std::vector<std::pair<std::wstring, bool>> g_saved;   // name, automatic
    std::map<std::wstring, std::pair<int, float>> g_contents;   // tyre and litres in each saved setup
    bool g_restore_works = true;
    int g_restores = 0;
    std::wstring g_in_car;                                // name of the setup the car is on
    int g_removes = 0, g_saves = 0;
    bool g_remove_works = true;

    bool fake_remove(const wchar_t *name)
    {
        ++g_removes;
        if (!g_remove_works)
            return false;
        for (size_t i = 0; i < g_saved.size(); ++i)
            if (g_saved[i].first == name)
            {
                g_saved.erase(g_saved.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
        return false;
    }
    void fake_pass_on()
    {
        if (g_in_car == kDefault)
            g_in_car = kCar;
        const int removes = g_removes;
        const bool works = g_remove_works;
        g_remove_works = true;
        fake_remove(g_in_car.c_str());
        g_remove_works = works;
        g_removes = removes;
        if (g_saved.size() < 10)
            g_saved.emplace_back(g_in_car, false);
        g_contents[g_in_car] = {g_request, g_fuel};
        ++g_saves;
    }
    void saving_step(void *manager, int step)
    {
        fake_step(manager, step);
        fake_pass_on();
    }
    void saving_fuel_step(void *manager, int step)
    {
        fake_fuel_step(manager, step);
        fake_pass_on();
    }
    bool fake_saved(SavedList *l)
    {
        l->count = 0;
        for (const auto &s : g_saved)
        {
            l->data[l->count][0] = s.second;
            const auto &c = g_contents[s.first];
            std::memcpy(&l->data[l->count][4], &c.second, 4);
            l->data[l->count][0x2A] = static_cast<uint8_t>(c.first);
            wcscpy_s(l->names[l->count++], s.first.c_str());
        }
        return true;
    }
    bool fake_restore(const wchar_t *name, const uint8_t *data)
    {
        ++g_restores;
        if (!g_restore_works)
            return false;
        auto &c = g_contents[name];
        std::memcpy(&c.second, data + 4, 4);
        c.first = data[0x2A];
        return true;
    }
    bool bad_saved(SavedList *)
    {
        RaiseException(static_cast<DWORD>(EXCEPTION_ACCESS_VIOLATION), 0, 0, nullptr);
        return true;
    }
    const Functions kSaving{saving_step, fake_mask, fake_request, saving_fuel_step, fake_fuel_request, fake_saved, fake_remove, fake_restore};

    Snapshot run(Setter &s, Fake &f, const Functions &fn, uint64_t from, uint64_t to)
    {
        for (uint64_t t = from; t <= to; t += 10)
        {
            s.allow(t);
            s.on_update(f.mgr.data(), fn, t, 1);
            s.poll(t);
        }
        return s.poll(to);
    }

    void sets_fuel_after_the_tyre()
    {
        for (int item : {0, 26, 60, kTank})            // what the game's menu shows may be out of date
            for (float before : {0.0f, 26.0f, 60.0f})
                for (int litres : {0, 1, 26, kTank})
                {
                    Fake f(3, kRsr);
                    f.set_fuel(item, before);
                    Setter s;
                    s.allow(0);
                    s.request_set(5, 0, litres);
                    Snapshot r = run(s, f, kFn, 10, 400);
                    CHECK(r.status == Status::pending && r.fuel_status == Status::pending && g_fuel_steps == 0 && g_fuel == before);
                    r = run(s, f, kFn, 410, 900);
                    CHECK(r.status == Status::ok && r.fuel_status == Status::ok && f.value() == 5 && g_request == 5);
                    CHECK(g_fuel == static_cast<float>(litres) && r.fuel_before == before && r.fuel_after == g_fuel && g_fuel_steps <= 2);
                    g_fuel = 50;                       // the driver changes it later: left alone
                    run(s, f, kFn, 910, 2500);
                    CHECK(g_fuel == 50);
                }
    }

    void fuel_is_left_alone_unless_asked()
    {
        Fake f(3, kRsr);
        f.set_fuel(10, 10);
        Setter s;
        s.allow(0);
        s.request_set(5, 0);
        const Snapshot r = run(s, f, kFn, 10, 2000);
        CHECK(r.status == Status::ok && r.fuel_status == Status::idle && g_fuel == 10 && g_fuel_steps == 0);

        Fake g(3, kRsr);                                // tyre refused: no fuel either
        g.set_fuel(10, 10);
        s.request_set(4, 2010, 40);
        const Snapshot q = run(s, g, kFn, 2010, 4000);
        CHECK(q.status == Status::failed && q.fuel_status == Status::failed && g_fuel == 10 && g_fuel_steps == 0);
    }

    void fuel_problems_keep_the_tyre()
    {
        const char *other = "FixDamage";
        for (int kind = 0; kind < 5; ++kind)
        {
            Fake f(3, kRsr);
            f.set_fuel(10, 10);
            Functions fn = kFn;
            if (kind == 0)
                put(f.fuel, 0x30, other);
            else if (kind == 1)
                put<uint64_t>(f.mgr, 0x58, 0x10);       // bad pointer
            else if (kind == 2)
                fn.fuel_request = bad_fuel_request;
            else if (kind == 3)
                fn.fuel_step = bad_step;
            else
                g_fuel_writable = false;                // the game does not take it
            Setter s;
            s.allow(0);
            s.request_set(5, 0, 40);
            Snapshot r = run(s, f, fn, 10, 3000);
            CHECK(r.status == Status::ok && r.fuel_status == Status::failed && r.fuel_error[0] != '\0' && f.value() == 5 && g_fuel == 10);
            s.request_set(1, 3010, 40);                 // the tyre part still works
            r = run(s, f, fn, 3010, 6000);
            CHECK(r.status == Status::ok && f.value() == 1 && r.fuel_status == Status::failed);
        }
        Fake f(3, kRsr);                                // no refuelling item at all: gives up
        Setter s;
        s.allow(0);
        s.request_set(5, 0, 40);
        const Snapshot r = run(s, f, kFn, 10, 3000);
        CHECK(r.status == Status::ok && r.fuel_status == Status::failed);
    }

    void session_ends_during_the_fuel_call()
    {
        Fake f(3, kRsr);
        f.set_fuel(0, 0);
        Setter s;
        s.allow(0);
        s.request_set(5, 0, 40);
        run(s, f, kFn, 10, 410);
        g_end_session = &s;
        s.on_update(f.mgr.data(), kFn, 420, 1);
        g_end_session = nullptr;
        const Snapshot r = s.poll(430);
        CHECK(r.status == Status::idle && r.fuel_status == Status::idle && r.fuel_target == -1);
    }

    Snapshot pick(Setter &s, const Functions &fn, int tyre, int litres, uint64_t at)
    {
        Fake f(3, kRsr);
        f.set_fuel(10, 10);
        s.allow(at);
        s.request_set(tyre, at, litres);
        return run(s, f, fn, at + 10, at + 2000);
    }

    void leaves_no_setup_behind()
    {
        using List = std::vector<std::pair<std::wstring, bool>>;
        const List lists[] = {
            {},
            {{kDefault, true}},
            {{kDefault, true}, {L"Le Mans", false}},
            {{L"Wet race", false}, {kDefault, true}, {L"Le Mans", false}, {L"Short", false}},
            {{kDefault, true}, {L"1", false}, {L"2", false}, {L"3", false}, {L"4", false}, {L"5", false}, {L"6", false}, {L"7", false}, {L"8", false}},   // the last free place
            {{kDefault, true}, {L"1", false}, {L"2", false}, {L"3", false}, {L"4", false}, {L"5", false}, {L"6", false}, {L"7", false}, {L"8", false}, {L"9", false}},   // full
        };
        for (const List &list : lists)
            for (Cleanup mode : {Cleanup::off, Cleanup::watch, Cleanup::remove, Cleanup::protect})
            {
                const bool removing = mode == Cleanup::remove || mode == Cleanup::protect;
                g_contents.clear();
                g_saved = list;
                g_in_car = kDefault;
                g_removes = g_saves = 0;
                Setter s;
                s.set_cleanup(mode);
                for (int n = 0; n < 3; ++n)            // several picks in one race
                {
                    const Snapshot r = pick(s, kSaving, n == 1 ? 3 : 5, 40 + n, 10000u * static_cast<uint64_t>(n + 1));
                    CHECK(r.status == Status::ok && r.fuel_status == Status::ok && g_fuel == static_cast<float>(40 + n) && r.saved.error[0] == '\0');
                    CHECK((r.saved.calls == 0) == (mode == Cleanup::off));
                    if (removing)
                        CHECK(g_saved == list && r.saved.now == static_cast<int>(list.size()));
                    else
                        CHECK(g_removes == 0 && g_saved.size() == (list.size() < 10 ? list.size() + 1 : 10));
                }
                CHECK(g_saves >= 6 && (!removing || list.size() == 10 || g_removes == g_saves));
            }
    }

    // Setups that were there before our change stay, whoever made them and whatever their name is.
    void never_removes_the_drivers_setups()
    {
        for (const wchar_t *in_car : {kDefault, kCar, L"Le Mans"})
        {
            g_saved = {{kDefault, true}, {kCar, false}, {L"Le Mans", false}};   // one has the name the game uses for its copy
            g_in_car = in_car;
            g_removes = 0;
            Setter s;
            s.set_cleanup(Cleanup::remove);
            pick(s, kSaving, 5, 40, 0);
            const Snapshot r = pick(s, kSaving, 3, 50, 10000);
            CHECK(r.status == Status::ok && r.saved.error[0] == '\0' && !r.saved.removed && r.saved.added[0] == '\0');
            CHECK(std::count(r.saved.list, r.saved.list + std::strlen(r.saved.list), '"') == 6 && std::strstr(r.saved.list, "\"Le Mans\"") != nullptr);
            CHECK(g_removes == 0 && g_saved.size() == 3);
            for (const wchar_t *n : {kDefault, kCar, L"Le Mans"})
                CHECK(std::count_if(g_saved.begin(), g_saved.end(), [&](const auto &x) { return x.first == n; }) == 1);
        }

        // The driver saves one between two of our changes: it was there before the second one.
        g_saved = {{kDefault, true}};
        g_in_car = kDefault;
        Setter s;
        s.set_cleanup(Cleanup::remove);
        pick(s, kSaving, 5, -1, 0);
        g_saved.emplace_back(L"Mine", false);
        g_in_car = L"Mine";
        g_removes = 0;
        pick(s, kSaving, 3, 30, 10000);
        CHECK(g_removes == 0 && g_saved.size() == 2 && g_saved[1].first == L"Mine");
    }

    // The rule: saved setups stay as they are, and can be used; our menu only changes what the car does now.
    void saved_setups_keep_their_contents()
    {
        const std::map<std::wstring, std::pair<int, float>> contents = {{kDefault, {0, 0.0f}}, {kCar, {1, 12.0f}}, {L"Le Mans", {2, 80.0f}}};
        for (const wchar_t *in_car : {kDefault, kCar, L"Le Mans"})
            for (int litres : {-1, 40})
                for (Cleanup mode : {Cleanup::watch, Cleanup::remove, Cleanup::protect})
                {
                    g_saved = {{L"Le Mans", false}, {kCar, false}, {kDefault, true}};
                    g_contents = contents;
                    g_in_car = in_car;
                    g_removes = g_restores = 0;
                    Setter s;
                    s.set_cleanup(mode);
                    for (int n = 0; n < 3; ++n)
                    {
                        const int tyre = n == 1 ? 3 : 5;
                        const Snapshot r = pick(s, kSaving, tyre, litres, 10000u * static_cast<uint64_t>(n + 1));
                        CHECK(r.status == Status::ok && g_request == tyre && r.saved.error[0] == '\0' && r.saved.changed[0] != '\0');
                        CHECK(litres < 0 || (r.fuel_status == Status::ok && g_fuel == 40));   // the car has the pick
                        CHECK(r.saved.restored == (mode == Cleanup::protect) && g_saved.size() == 3 && g_removes == 0);
                        CHECK((g_contents == contents) == (mode == Cleanup::protect));
                    }
                    CHECK((g_restores > 0) == (mode == Cleanup::protect));
                }

        g_saved = {{kDefault, true}, {L"Le Mans", false}};   // it can't be put back: said so, and not tried again
        g_contents = contents;
        g_in_car = L"Le Mans";
        g_restores = 0;
        g_restore_works = false;
        Setter s;
        s.set_cleanup(Cleanup::protect);
        Snapshot r = pick(s, kSaving, 5, -1, 0);
        CHECK(r.status == Status::ok && g_request == 5 && r.saved.error[0] != '\0' && !r.saved.restored && g_restores == 1);
        r = pick(s, kSaving, 3, -1, 10000);
        CHECK(r.status == Status::ok && g_request == 3 && g_restores == 1);
        g_restore_works = true;
    }

    // Test D, 21:24: the game's own menu was open and took the presses for our menu too (Hard -> Medium -> Soft), and saved that.
    void game_menu_reacts_to_the_same_presses()
    {
        const std::map<std::wstring, std::pair<int, float>> contents = {{kDefault, {0, 0.0f}}, {L"test", {1, 20.0f}}};
        for (const wchar_t *in_car : {kDefault, L"test"})
            for (int litres : {-1, 40})
                for (bool told : {true, false})        // false: as it was in v0.11.2
                {
                    g_saved = {{L"test", false}, {kDefault, true}};
                    g_contents = contents;
                    g_in_car = in_car;
                    Setter s;
                    s.set_cleanup(Cleanup::protect);
                    Fake f(1, kRsr);
                    f.set_fuel(20, 20);
                    if (told)
                        s.menu_opened();
                    run(s, f, kSaving, 0, 50);
                    saving_step(f.mgr.data(), 2);       // the game's menu: Soft, saved by the game
                    CHECK(g_contents != contents);
                    s.allow(100);
                    s.request_set(5, 100, litres);
                    Snapshot r = run(s, f, kSaving, 110, 1500);
                    CHECK(r.status == Status::ok && g_request == 5 && (litres < 0 || g_fuel == 40));
                    CHECK(r.saved.error[0] == '\0' && r.saved.earlier == (told && litres < 0));
                    if (!told)
                        continue;
                    CHECK(g_saved.size() == 2 && g_contents[L"test"] == contents.at(L"test") && g_contents[kDefault] == contents.at(kDefault));

                    s.menu_closed();                    // later changes by the driver are kept
                    g_contents[L"test"] = {2, 30.0f};
                    g_in_car = L"test";
                    s.allow(5000);
                    s.request_set(3, 5000, -1);
                    r = run(s, f, kSaving, 5010, 6500);
                    CHECK(r.status == Status::ok && g_request == 3 && !r.saved.earlier && r.saved.restored);
                    CHECK(g_contents[L"test"] == std::make_pair(2, 30.0f));
                }
    }

    // v0.14.0: the tyre goes out with the fuel to the finish, then the driver picks another amount: the same tyre again, at any time.
    void fuel_picked_after_the_tyre()
    {
        const std::map<std::wstring, std::pair<int, float>> contents = {{kDefault, {0, 0.0f}}, {L"test", {1, 20.0f}}};
        for (const wchar_t *in_car : {kDefault, L"test"})
            for (int first : {-1, 57})
                for (int second : {0, 31, 57, kTank})
                    for (uint64_t at : {uint64_t{150}, uint64_t{450}, uint64_t{600}, uint64_t{1000}, uint64_t{4000}})
                    {
                        g_saved = {{L"test", false}, {kDefault, true}};
                        g_contents = contents;
                        g_in_car = in_car;
                        Setter s;
                        s.set_cleanup(Cleanup::protect);
                        Fake f(1, kRsr);
                        f.set_fuel(20, 20);
                        s.allow(0);
                        s.menu_opened();
                        run(s, f, kSaving, 0, 90);
                        s.request_set(5, 100, first);
                        run(s, f, kSaving, 110, at);
                        s.allow(at);
                        s.request_set(5, at, second);
                        const Snapshot r = run(s, f, kSaving, at + 10, at + 2000);
                        CHECK(r.status == Status::ok && r.fuel_status == Status::ok && g_request == 5 && g_fuel == static_cast<float>(second));
                        CHECK(r.saved.error[0] == '\0' && g_saved.size() == 2 && g_contents[L"test"] == contents.at(L"test") && g_contents[kDefault] == contents.at(kDefault));
                    }
    }

    // v0.17.0: a new pit request sets None (with the fuel), a tyre picked at any moment after it wins. Saved setups stay as they were,
    // none is added, also if the game's own menu moves on the same presses.
    void no_tyre_by_default()
    {
        const std::map<std::wstring, std::pair<int, float>> contents = {{kDefault, {0, 0.0f}}, {L"test", {1, 20.0f}}};
        for (const wchar_t *in_car : {kDefault, L"test"})
            for (int from : {0, 1, 5, 7})
                for (int litres : {-1, 57})
                    for (uint64_t pick_at : {uint64_t{0}, uint64_t{120}, uint64_t{450}, uint64_t{700}, uint64_t{4000}})
                        for (bool nudged : {false, true})
                        {
                            g_saved = {{L"test", false}, {kDefault, true}};
                            g_contents = contents;
                            g_in_car = in_car;
                            Setter s;
                            s.set_cleanup(Cleanup::protect);
                            Fake f(from, kRsr);
                            f.set_fuel(20, 20);
                            s.allow(0);
                            s.menu_opened();
                            s.request_set(tyre_none, 10, litres);
                            run(s, f, kSaving, 20, 100);
                            CHECK(g_request == 0);
                            if (nudged)
                                saving_step(f.mgr.data(), 1);       // the game's menu: Hard
                            Snapshot r;
                            if (pick_at == 0)
                                r = run(s, f, kSaving, 110, 2000);
                            else
                            {
                                run(s, f, kSaving, 110, pick_at);
                                s.allow(pick_at);
                                s.request_set(3, pick_at, litres);
                                r = run(s, f, kSaving, pick_at + 10, pick_at + 2000);
                            }
                            CHECK(r.status == Status::ok && g_request == (pick_at == 0 ? 0 : 3) && g_fuel == (litres < 0 ? 20.0f : 57.0f));
                            CHECK(r.fuel_status == (litres < 0 ? Status::idle : Status::ok));
                            CHECK(r.saved.error[0] == '\0' && s.cleanup_works() && g_saved.size() == 2 && g_contents[L"test"] == contents.at(L"test") && g_contents[kDefault] == contents.at(kDefault));
                        }
    }

    // v1.1.15, only the fuel: the tyre in the pit request stays, whatever it is and whatever the game's menu still shows, and so do the
    // saved setups. A pick later on replaces both. With our menu off nobody calls menu_opened().
    void fuel_with_the_tyre_as_it_is()
    {
        const std::map<std::wstring, std::pair<int, float>> contents = {{kDefault, {0, 0.0f}}, {L"test", {1, 20.0f}}};
        for (const wchar_t *in_car : {kDefault, L"test"})
            for (int plan : {0, 1, 3, 5, 7})
                for (int shown : {0, 3, 7})
                    for (int litres : {0, 20, 57})
                        for (bool opened : {false, true})
                            for (uint64_t pick_at : {uint64_t{0}, uint64_t{120}, uint64_t{700}, uint64_t{4000}})
                            {
                                g_saved = {{L"test", false}, {kDefault, true}};
                                g_contents = contents;
                                g_in_car = in_car;
                                Setter s;
                                s.set_cleanup(Cleanup::protect);
                                Fake f(shown, kRsr);
                                g_request = plan;
                                f.set_fuel(20, 20);
                                s.allow(0);
                                if (opened)
                                    s.menu_opened();
                                s.request_set(tyre_keep, 10, litres);
                                Snapshot r = run(s, f, kSaving, 20, pick_at == 0 ? 2000 : pick_at);
                                CHECK(g_request == plan && r.target == plan && r.before == plan);
                                if (pick_at != 0)
                                {
                                    s.request_set(3, pick_at, 40);
                                    r = run(s, f, kSaving, pick_at + 10, pick_at + 2000);
                                }
                                CHECK(r.status == Status::ok && r.fuel_status == Status::ok);
                                CHECK(g_request == (pick_at == 0 ? plan : 3) && g_fuel == (pick_at == 0 ? static_cast<float>(litres) : 40.0f));
                                CHECK(r.saved.error[0] == '\0' && s.cleanup_works() && g_saved.size() == 2 && g_contents[L"test"] == contents.at(L"test") && g_contents[kDefault] == contents.at(kDefault));
                            }
        Fake f(3, kRsr);                                // no pit request record: gives up, nothing touched
        f.set_fuel(20, 20);
        g_request = -1;
        Setter s;
        s.allow(0);
        s.request_set(tyre_keep, 0, 57);
        const Snapshot r = run(s, f, kFn, 10, 2000);
        CHECK(r.status == Status::failed && r.fuel_status == Status::failed && g_steps == 0 && g_fuel_steps == 0 && g_fuel == 20);
    }

    // The list as it lies in the game's memory: 3 setups in the first block, 2 in the second, junk in the unused bytes.
    void reads_the_games_list()
    {
        constexpr size_t kList = 0x16E50, kStride = 0x50;
        std::vector<uint8_t> profile(kList + 0x80), data[2], block[2];
        std::wstring names[5] = {L"1", L"Toyota", L"BMW M8 GTE", L"2", L"Default"};
        for (int b = 0; b < 2; ++b)
        {
            const int n = b == 0 ? 3 : 2;
            data[b].resize(kStride * 4);
            block[b].resize(0x30);
            put(block[b], 8, data[b].data());
            put(block[b], 0x2C, n);
            for (int i = 0; i < n; ++i)
            {
                const size_t at = kStride * static_cast<size_t>(i);
                const int k = b * 3 + i;
                for (size_t j = 0x18; j < kStride; ++j)
                    data[b][at + j] = static_cast<uint8_t>(0x40 + k);
                put(data[b], at + 0x10, names[k].c_str());
                data[b][at + 0x18] = k == 4;
                data[b][at + 0x1A] = data[b][at + 0x1B] = data[b][at + 0x2F] = static_cast<uint8_t>(0xA0 + k);
            }
        }
        put(block[0], 0x18, block[1].data());
        put<uint32_t>(profile, kList, kStride);
        put(profile, kList + 0x20, block[0].data());
        put<uint32_t>(profile, kList + 0x48, 5);

        SavedList a;
        CHECK(read_saved(profile.data(), &a) && a.count == 5);
        for (int i = 0; i < 5; ++i)
            CHECK(names[i] == a.names[i] && a.data[i][0] == (i == 4) && a.data[i][1] == 0x40 + i && a.data[i][2] == 0 && a.data[i][SavedList::kDataSize - 1] == 0x40 + i);

        const std::vector<uint8_t> old = data[0], other = data[1];
        for (size_t j = 0x18; j < kStride; ++j)             // the game writes into the BMW's setup
            data[0][2 * kStride + j] = 0x77;
        const std::vector<uint8_t> junk = data[0];
        CHECK(restore_saved(profile.data(), L"BMW M8 GTE", a.data[2]) && data[1] == other);
        for (size_t j = 0; j < data[0].size(); ++j)         // all values are back; unused bytes and everything else untouched
        {
            const size_t in = j < 2 * kStride || j >= 3 * kStride ? 0 : j - 2 * kStride;
            CHECK(data[0][j] == (in == 0x1A || in == 0x1B || in == 0x2F || in >= 0x4B ? junk[j] : old[j]));
        }
        SavedList b;
        CHECK(read_saved(profile.data(), &b) && std::memcmp(a.data, b.data, sizeof(a.data)) == 0);
        CHECK(!restore_saved(profile.data(), L"Not there", a.data[2]));

        const std::wstring longest(SavedList::kNameMax - 1, L'x'), too_long(SavedList::kNameMax, L'x');
        put(data[0], 0x10, longest.c_str());
        CHECK(read_saved(profile.data(), &b) && longest == b.names[0]);
        put(data[0], 0x10, too_long.c_str());
        CHECK(!read_saved(profile.data(), &b));
        put(data[0], 0x10, names[0].c_str());
        for (uint32_t count : {4u, 6u, 11u})                // does not fit the blocks, or more than the game allows
        {
            put(profile, kList + 0x48, count);
            CHECK(!read_saved(profile.data(), &b));
        }
        put<uint32_t>(profile, kList + 0x48, 0);
        CHECK(read_saved(profile.data(), &b) && b.count == 0);
        put<uint32_t>(profile, kList, 0x20);
        CHECK(!read_saved(profile.data(), &b) && !read_saved(nullptr, &b));
    }

    bool g_add_two = false, g_new_default = false, g_drop_other = false;
    void odd_step(void *manager, int step)
    {
        fake_step(manager, step);
        if (g_add_two)
            g_saved.insert(g_saved.end(), {{L"A", false}, {L"B", false}});
        if (g_new_default)
            g_saved.emplace_back(L"Standard", true);
        if (g_drop_other)
        {
            g_saved.erase(g_saved.begin());
            g_saved.insert(g_saved.end(), {{L"A", false}, {L"B", false}});
        }
    }

    void unexpected_lists_are_left_alone()
    {
        for (int kind = 0; kind < 5; ++kind)
        {
            g_saved = {{kDefault, true}, {L"Le Mans", false}};
            g_in_car = kDefault;
            g_removes = 0;
            g_add_two = kind == 0;
            g_new_default = kind == 1;
            g_drop_other = kind == 2;
            g_remove_works = kind != 4;
            Functions fn = kSaving;
            if (kind < 3)
                fn.step = odd_step;
            if (kind == 3)
                fn.saved = bad_saved;
            Setter s;
            s.set_cleanup(Cleanup::remove);
            const Snapshot r = pick(s, fn, 5, -1, 0);
            CHECK(r.status == Status::ok && g_request == 5 && r.saved.error[0] != '\0' && !r.saved.removed);   // the tyre still works
            CHECK(g_removes == (kind == 4 ? 1 : 0));
            if (kind >= 3)                                  // and it does not try again
            {
                const int removes = g_removes;
                const Snapshot q = pick(s, kSaving, 3, 40, 10000);
                CHECK(q.status == Status::ok && q.fuel_status == Status::ok && q.saved.calls == r.saved.calls && g_removes == removes);
            }
            g_add_two = g_new_default = g_drop_other = false;
            g_remove_works = true;
        }
        // The game function crashes: nothing is removed.
        g_saved = {{kDefault, true}};
        g_removes = 0;
        Functions fn = kSaving;
        fn.step = bad_step;
        Setter s;
        s.set_cleanup(Cleanup::remove);
        const Snapshot r = pick(s, fn, 5, 40, 0);
        CHECK(r.status == Status::failed && g_removes == 0 && g_saved.size() == 1);
    }

    void session_ends_during_the_clean_up()
    {
        g_saved = {{kDefault, true}};
        g_in_car = kDefault;
        Fake f(3, kRsr);
        Setter s;
        s.set_cleanup(Cleanup::remove);
        s.allow(0);
        s.request_set(5, 0);
        g_end_session = &s;
        s.on_update(f.mgr.data(), kSaving, 10, 1);
        g_end_session = nullptr;
        const Snapshot r = s.poll(20);
        CHECK(r.status == Status::idle && r.saved.removed && g_saved.size() == 1);
    }

    void names_and_masks()
    {
        CHECK(to_game(Compound::hard) == 1 && to_game(Compound::medium) == 2 && to_game(Compound::soft) == 3);
        CHECK(to_game(Compound::inter) == 4 && to_game(Compound::wet) == 5);
        CHECK(mask_to_menu(kRsr) == (kUsualCompounds & ~compound_bit(Compound::inter)));
        CHECK(mask_to_menu(0x3F) == kAllCompounds && to_game(Compound::extreme) == 6);
        CHECK(mask_to_menu(kGt3) == (compound_bit(Compound::soft) | compound_bit(Compound::wet)));
        CHECK(allowed(0, tyre_none) && allowed(0, tyre_auto) && !allowed(0x7F, 8) && !allowed(0x7F, -1));
    }

    void sets_every_allowed_tyre()
    {
        for (uint32_t mask : {kRsr, kGt3, 0x3Fu})
            for (int from = 0; from <= 7; ++from)
                for (int to = 0; to <= 7; ++to)
                {
                    if (!allowed(mask, from))
                        continue;
                    Fake f(from, mask);
                    Setter s;
                    s.allow(1000);
                    s.request_set(to, 1000);
                    s.on_update(f.mgr.data(), kFn, 1010, 7);
                    s.on_update(f.mgr.data(), kFn, 1200, 7);
                    if (!allowed(mask, to))
                    {
                        CHECK(s.poll(1210).status == Status::failed && f.value() == from && g_steps == 0);
                        continue;
                    }
                    CHECK(s.poll(1210).status == Status::pending);
                    s.on_update(f.mgr.data(), kFn, 1410, 7);
                    const Snapshot r = s.poll(1420);
                    CHECK(r.status == Status::ok && f.value() == to && r.before == from && r.after == to);
                    CHECK(g_steps == 1 && r.reapplied == 0 && r.thread_id == 7);
                }
    }

    void refresh_changes_nothing()
    {
        Fake f(3, kGt3);
        Setter s;
        s.allow(0);
        s.request_refresh();
        s.on_update(f.mgr.data(), kFn, 5, 1);
        s.on_update(f.mgr.data(), kFn, 10, 1);
        const Snapshot r = s.poll(10);
        CHECK(r.mask_known && r.mask == kGt3 && r.current == 3 && r.status == Status::idle);
        CHECK(g_steps == 0 && g_masks == 1 && f.value() == 3);
        s.disallow();
        CHECK(!s.poll(20).mask_known);
    }

    void does_nothing_unless_allowed()
    {
        Fake f(1, kRsr);
        Setter s;
        s.request_set(3, 0);
        s.on_update(f.mgr.data(), kFn, 1, 1);
        CHECK(f.value() == 1 && g_steps == 0);
        s.allow(0);
        s.on_update(f.mgr.data(), kFn, Setter::kAllowMs + 1, 1);   // permission too old
        CHECK(f.value() == 1 && g_steps == 0);
        CHECK(s.poll(Setter::kAnswerMs + 1).status == Status::failed);
        s.allow(2000);
        s.on_update(f.mgr.data(), kFn, 2001, 1);                   // a failed request is not done later
        CHECK(f.value() == 1 && g_steps == 0);
        s.request_set(3, 2100);
        s.disallow();
        s.allow(2110);
        s.on_update(f.mgr.data(), kFn, 2111, 1);                   // session ended: request dropped
        CHECK(f.value() == 1 && g_steps == 0);
    }

    void session_ends_during_the_call()
    {
        Fake f(1, kRsr);
        Setter s;
        s.allow(0);
        s.request_set(3, 0);
        g_end_session = &s;
        s.on_update(f.mgr.data(), kFn, 1, 1);
        g_end_session = nullptr;
        const Snapshot r = s.poll(2);
        CHECK(g_steps == 1 && r.status == Status::idle && !r.mask_known && r.after == -1);
    }

    void request_bytes()
    {
        CHECK(tyre_from_request(0, 4) == tyre_none && tyre_from_request(1, 0) == tyre_none && tyre_from_request(1, 3) == tyre_none);
        for (int id = 1; id <= 7; ++id)
            CHECK(tyre_from_request(1, static_cast<uint8_t>(1u << (id - 1))) == id);
    }

    // The game's own menu was never opened: its item still says None while the request already has a tyre.
    void works_before_games_menu_was_opened()
    {
        Fake f(0, kGt3);
        g_request = 5;
        Setter s;
        s.allow(0);
        s.request_refresh();
        s.on_update(f.mgr.data(), kFn, 1, 1);
        CHECK(s.poll(1).mask_known && s.poll(1).current == 5 && g_steps == 0);
        s.request_set(3, 2);
        s.on_update(f.mgr.data(), kFn, 3, 1);
        s.on_update(f.mgr.data(), kFn, 3 + Setter::kSettleMs, 1);
        const Snapshot r = s.poll(410);
        CHECK(r.status == Status::ok && r.before == 5 && r.after == 3 && g_request == 3 && g_steps == 1);
    }

    void only_ok_if_the_request_has_it()
    {
        Fake f(1, kRsr);
        g_request_writable = false;   // the menu value changes, the pit request does not
        Setter s;
        s.allow(0);
        s.request_set(3, 0);
        for (uint64_t t = 1; t < 450; t += 10)
            s.on_update(f.mgr.data(), kFn, t, 1);
        CHECK(s.poll(450).status == Status::failed && g_request == 1);
    }

    void waits_until_ready()
    {
        Fake f(1, kRsr);
        g_request = -1;
        Setter s;
        s.allow(0);
        s.request_set(2, 0);
        s.on_update(f.mgr.data(), kFn, 1, 1);
        CHECK(g_steps == 0 && s.poll(2).status == Status::pending);
        g_request = 0;
        s.on_update(f.mgr.data(), kFn, 3, 1);
        CHECK(f.value() == 2);
    }

    void same_press_moves_games_own_menu()
    {
        Fake f(1, kRsr);
        Setter s;
        s.allow(0);
        s.request_set(3, 0);
        s.on_update(f.mgr.data(), kFn, 1, 1);
        CHECK(f.value() == 3);
        f.set(5);   // the game reacts to the same D-pad press a moment later
        s.on_update(f.mgr.data(), kFn, 20, 1);
        CHECK(f.value() == 3);
        s.on_update(f.mgr.data(), kFn, 20 + Setter::kSettleMs, 1);
        const Snapshot r = s.poll(430);
        CHECK(r.status == Status::ok && r.reapplied == 1);
        f.set(1);   // later changes by the driver are left alone
        s.on_update(f.mgr.data(), kFn, 440, 1);
        CHECK(f.value() == 1);
    }

    void gives_up_when_game_insists()
    {
        Fake f(1, kRsr);
        Setter s;
        s.allow(0);
        s.request_set(3, 0);
        for (uint64_t t = 1; t < 20; ++t)
        {
            s.on_update(f.mgr.data(), kFn, t, 1);
            f.set(1);
        }
        CHECK(s.poll(20).status == Status::failed && g_steps == 1 + Setter::kMaxReapply);
    }

    void refuses_wrong_or_broken_objects()
    {
        const char *other = "ChangeBrakes";
        for (int kind = 0; kind < 4; ++kind)
        {
            Fake f(1, kRsr);
            Functions fn = kFn;
            if (kind == 0)
                put(f.item, 0x30, other);
            else if (kind == 1)
                put<uint64_t>(f.mgr, 0x48, 0x10);   // bad pointer
            else if (kind == 3)
                fn.request = bad_request;
            else
                fn.step = bad_step;                 // the game function crashes
            Setter s;
            s.allow(0);
            s.request_set(3, 0);
            s.on_update(f.mgr.data(), fn, 1, 1);
            CHECK(s.poll(2).status == Status::failed && g_steps == 0 && f.value() == 1);
            Fake good(1, kRsr);
            s.request_set(3, 3);
            s.on_update(good.mgr.data(), kFn, 4, 1);   // stays off
            CHECK(s.poll(5).status == Status::failed && g_steps == 0);
        }
    }

    void swaps_slot_once()
    {
        void **page = static_cast<void **>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        CHECK(page != nullptr);
        if (page == nullptr)
            return;
        int a = 0, b = 0;
        page[4] = &a;
        DWORD old = 0;
        VirtualProtect(page, 4096, PAGE_READONLY, &old);
        CHECK(swap_slot(&page[4], &a, &b) && page[4] == &b);
        CHECK(!swap_slot(&page[4], &a, &b) && page[4] == &b);
        CHECK(swap_slot(&page[4], &b, &a) && page[4] == &a);
        MEMORY_BASIC_INFORMATION mbi{};
        VirtualQuery(page, &mbi, sizeof(mbi));
        CHECK(mbi.Protect == PAGE_READONLY);   // protection restored
        VirtualFree(page, 0, MEM_RELEASE);
    }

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
            std::printf("  game file %s: %s\n", f.version.c_str(), *why ? why : "matches");
            CHECK(!verify(image.data(), 4096, base, &why));
            CHECK(verify_saved(image.data(), image.size()) && !verify_saved(image.data(), 4096));
            for (size_t off : {size_t{a.profiles_fn}, size_t{a.remove_fn + 13}, size_t{a.save_fn + 18}, size_t{a.pass_on_fn}})
            {
                image[off] ^= 1;
                CHECK(!verify_saved(image.data(), image.size()) && verify(image.data(), image.size(), base, &why));   // only the clean-up is off
                image[off] ^= 1;
            }
            for (size_t off : {size_t{a.step_fn}, size_t{a.fuel_step_fn}, size_t{a.update_slot}})
            {
                image[off] ^= 1;
                CHECK(!verify(image.data(), image.size(), base, &why));
                image[off] ^= 1;
            }
            pitmod::game_build::select(&a == &pitmod::game_build::k16996 ? &pitmod::game_build::k17024 : &pitmod::game_build::k16996);
            CHECK(!verify(image.data(), image.size(), base, &why) && !verify_saved(image.data(), image.size()));
            pitmod::game_build::select(nullptr);
            CHECK(!verify(image.data(), image.size(), base, &why) && !verify_saved(image.data(), image.size()));
        }
        pitmod::game_build::select(&pitmod::game_build::k16996);
    }
}

int main()
{
    pitmod::game_build::select(&pitmod::game_build::k16996);   // the fake games below are laid out like 1.6.9.96
    names_and_masks();
    sets_every_allowed_tyre();
    refresh_changes_nothing();
    does_nothing_unless_allowed();
    session_ends_during_the_call();
    request_bytes();
    works_before_games_menu_was_opened();
    only_ok_if_the_request_has_it();
    waits_until_ready();
    same_press_moves_games_own_menu();
    gives_up_when_game_insists();
    refuses_wrong_or_broken_objects();
    sets_fuel_after_the_tyre();
    fuel_is_left_alone_unless_asked();
    fuel_problems_keep_the_tyre();
    session_ends_during_the_fuel_call();
    leaves_no_setup_behind();
    never_removes_the_drivers_setups();
    saved_setups_keep_their_contents();
    game_menu_reacts_to_the_same_presses();
    fuel_picked_after_the_tyre();
    no_tyre_by_default();
    fuel_with_the_tyre_as_it_is();
    reads_the_games_list();
    unexpected_lists_are_left_alone();
    session_ends_during_the_clean_up();
    swaps_slot_once();
    game_file_matches();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
