// Offline unit tests for src/game_probe: a fake game image with the same layout, plus a read-only check of the
// installed game file. They show the reader follows the layout from the notes, not that the notes are right.

#include "game_probe.h"

#include "game_files.h"
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

using namespace pitmod::game_probe;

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

    // The fake game is laid out like the build whose table is selected (use()).
    size_t kEnv = 0, kDrivers = 0, kStrategies = 0, kModel = 0, kFuel = 0;
    pitmod::game_build::Addresses::Weather kWeather;
    void use(const pitmod::game_build::Addresses &a)
    {
        pitmod::game_build::select(&a);
        kEnv = a.env, kDrivers = a.drivers, kStrategies = a.strategies, kModel = a.car_model, kFuel = a.car_fuel, kWeather = a.weather;
    }
    using Bytes = std::vector<uint8_t>;
    template <class T>
    void put(Bytes &b, size_t off, T v) { std::memcpy(b.data() + off, &v, sizeof(v)); }
    void put_list(Bytes &b, size_t off, uint32_t stride, uint32_t count, const void *data)
    {
        put(b, off, stride);
        put(b, off + 0x48, count);
        put(b, off + 0x4C, count);
        put(b, off + 0x58, data);
    }

    struct Game
    {
        Bytes image = Bytes(0x29A0000), types = Bytes(0x200), slots = Bytes(0x1C * 4), car = Bytes(0x6000), entry = Bytes(0x400), active = Bytes(0x80);
        Bytes type[2] = {Bytes(0x40), Bytes(0x40)};
        const char *names[2] = {"Clear", "Storm"};
        const void *type_ptrs[2], *entry_ptrs[2];
        Game()
        {
            for (int i = 0; i < 2; ++i)
            {
                put(type[i], 8, names[i]);
                type_ptrs[i] = type[i].data();
            }
            put(image, kEnv + kWeather.types, types.data());
            put_list(types, 0x18, 8, 2, type_ptrs);
            put_list(image, kEnv + kWeather.forecast, 0x1C, 3, slots.data());
            for (int i = 0; i < 3; ++i)
            {
                put(slots, 0x1C * static_cast<size_t>(i), 14.0f + static_cast<float>(i));
                put(slots, 0x1C * static_cast<size_t>(i) + 8, i == 2 ? 1 : 0);
            }
            put(image, kEnv + kWeather.clock, 15.25f);
            put(image, kEnv + kWeather.rate, 1.0f);
            put(image, kEnv + kWeather.state + kWeather.now, 0);
            put(image, kEnv + kWeather.state + kWeather.next, 1);
            put(image, kEnv + kWeather.state + kWeather.mix, 0.25f);

            put(image, kDrivers + 0xF40, car.data());
            put(car, 0x15E0, uint32_t{0x1C5});
            put(image, kDrivers + 0x668 + 8 * 5, car.data());
            put(image, kStrategies + 0x2B80, uint32_t{1});
            entry_ptrs[0] = nullptr;
            entry_ptrs[1] = entry.data();
            put_list(car, 0x40 + 0x1488, 8, 2, entry_ptrs);
            put(car, kFuel + 0xA20, 31.5f);
            put(car, kFuel + 0xB20, 110.0f);
            put(entry, 0x108 + 0x1C, 42.0f);
            for (size_t i = 0; i < 4; ++i)
                put(entry, 0x108 + 0x30 + 4 * i, 0.7f + 0.01f * static_cast<float>(i));
            put(entry, 0x108 + 0x18, uint8_t{1});
            put(entry, 0x108 + 0x19, uint8_t{1});
            put(entry, 0x158 + 0x1C, 33.0f);
            put(entry, 0x2C, 4);
            put(entry, 0x34, 61.5f);
        }
    };

    void reads_forecast()
    {
        Game g;
        const Forecast f = read_forecast(g.image.data());
        CHECK(f.ok && f.count == 3);
        CHECK(f.slots[0].hour == 14 && f.slots[2].hour == 16 && f.slots[2].type == 1);
        CHECK(std::string(f.slots[0].name) == "Clear" && std::string(f.slots[2].name) == "Storm");
        CHECK(f.clock == 15.25f && f.mix == 0.25f && std::string(f.next_name) == "Storm");
    }

    void reads_pit()
    {
        Game g;
        Pit p = read_pit(g.image.data());
        CHECK(p.ok && !p.active && p.tank == 31.5f && p.capacity == 110 && p.request_add == 42);
        CHECK(p.share[0] == 0.7f && p.share[1] == 0.7f + 0.01f && p.share[2] == 0.7f + 0.01f * 2.0f && p.share[3] == 0.7f + 0.01f * 3.0f);
        CHECK(p.automatic == 1 && p.refuel == 1 && p.auto_add == 33 && p.state == 4 && p.stop_add == 61.5f);
        put(g.entry, 0x90, g.active.data());
        put(g.active, 0x1C, 12.5f);
        put(g.active, 0x04, 0.2f);
        put(g.active, 0x08, 1u);
        put(g.active, 0x38, 0.15f);
        p = read_pit(g.image.data());
        CHECK(p.ok && p.active && p.values[4] == 12.5f);
        CHECK(p.crew_ok && p.crew_f(7) == 12.5f && p.crew_f(1) == 0.2f && p.crew[2] == 1 && p.crew_f(14) == 0.15f);
    }

    void reads_every_crew()
    {
        static CrewCar out[kMaxCars];
        Game g;
        CHECK(read_crews(g.image.data(), out) == 0);        // no crew data yet
        Bytes model(0x400), ai(0x6000), ai_entry(0x400), ai_active(0x80), ai_model(0x400);
        const char *mine = "Vehicles\\Formula_C\\", *theirs = "Vehicles\\Stock\x01";
        const void *ai_entries[2] = {nullptr, ai_entry.data()};
        put(g.entry, 0x90, g.active.data());
        put(g.active, 0x00, 1.75f);
        CHECK(read_crews(g.image.data(), out) == 0);        // no folder
        put(g.car, kModel, model.data());
        put(model, 0x1C8, mine);
        put(model, 0x28, theirs);
        CHECK(read_crews(g.image.data(), out) == 1 && std::string(out[0].folder) == mine && out[0].f(0) == 1.75f);
        put(g.image, kDrivers + 0x668 + 8 * 63, ai.data());
        put_list(ai, 0x40 + 0x1488, 8, 2, ai_entries);
        put(ai_entry, 0x90, ai_active.data());
        put(ai_active, 0x08, 1u);
        put(ai, kModel, ai_model.data());
        put(ai_model, 0x1D0, uint8_t{1});
        put(ai_model, 0x28, theirs);
        CHECK(read_crews(g.image.data(), out) == 2 && std::string(out[1].folder) == "Vehicles\\Stock?" && out[1].crew[2] == 1);
        const std::string longer(300, 'x');
        put(ai_model, 0x28, longer.c_str());
        CHECK(read_crews(g.image.data(), out) == 2 && std::strlen(out[1].folder) == sizeof(out[1].folder) - 1);
        const auto *bad = reinterpret_cast<const uint8_t *>(0x7FF000000000ull);
        put(ai_model, 0x28, bad);
        CHECK(read_crews(g.image.data(), out) == 1);
        put(ai, kModel, bad);
        CHECK(read_crews(g.image.data(), out) == 1);
        put(g.image, kDrivers + 0x668 + 8 * 63, bad);
        CHECK(read_crews(g.image.data(), out) == 1);
        put(g.image, kStrategies + 0x2B80, uint32_t{7});
        CHECK(read_crews(g.image.data(), out) == 0);
    }

    void survives_bad_data()
    {
        const Bytes empty(0x29A0000);
        CHECK(!read_forecast(empty.data()).ok && !read_pit(empty.data()).ok);
        const auto *bad = reinterpret_cast<const uint8_t *>(0x7FF000000000ull);
        Game g;
        put(g.image, kEnv + kWeather.types, bad);
        CHECK(!read_forecast(g.image.data()).ok);
        Game s;
        put(s.image, kEnv + kWeather.forecast + 0x58, bad);
        CHECK(!read_forecast(s.image.data()).ok);
        put(s.image, kEnv + kWeather.forecast + 0x48, uint32_t{0xFFFFFFFF});
        CHECK(!read_forecast(s.image.data()).ok);
        Game n;
        put(n.slots, 0, std::numeric_limits<float>::quiet_NaN());
        CHECK(!read_forecast(n.image.data()).ok);
        Game t;
        put(t.slots, 8, 99);   // unknown type: no name, no crash
        CHECK(read_forecast(t.image.data()).ok && read_forecast(t.image.data()).slots[0].name[0] == '\0');
        Game c;
        put(c.image, kDrivers + 0x668 + 8 * 5, bad);
        CHECK(!read_pit(c.image.data()).ok);
        Game a;
        put(a.entry, 0x90, bad);
        CHECK(read_pit(a.image.data()).ok && !read_pit(a.image.data()).active);
        put(a.image, kStrategies + 0x2B80, uint32_t{7});
        CHECK(!read_pit(a.image.data()).ok);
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
            Bytes image = test_game_files::image_of(f.path, &base);
            CHECK(verify(image.data(), image.size()));
            std::printf("  game file %s: %s\n", f.version.c_str(), verify(image.data(), image.size()) ? "matches" : "DIFFERENT");
            CHECK(!verify(image.data(), 4096));
            for (size_t off : {size_t{a.env_lea + 3}, size_t{a.probe_checks[3].rva}, size_t{a.probe_checks[6].rva + 0x16}})
            {
                image[off] ^= 1;
                CHECK(!verify(image.data(), image.size()));
                image[off] ^= 1;
            }
            pitmod::game_build::select(&a == &pitmod::game_build::k16996 ? &pitmod::game_build::k17024 : &pitmod::game_build::k16996);
            CHECK(!verify(image.data(), image.size()));
            pitmod::game_build::select(nullptr);
            CHECK(!verify(image.data(), image.size()));
        }
    }
}

int main()
{
    for (const pitmod::game_build::Addresses *a : {&pitmod::game_build::k16996, &pitmod::game_build::k17024, &pitmod::game_build::k17025, &pitmod::game_build::k1710, &pitmod::game_build::k1711})
    {
        use(*a);
        reads_forecast();
        reads_pit();
        reads_every_crew();
        survives_bad_data();
    }
    game_file_matches();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
