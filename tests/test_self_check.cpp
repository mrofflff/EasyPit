// Offline tests for the self-check (src/self_check.h, v0.46.0) on the game files of this PC: an unknown build is simulated by checking an
// exe without its table entry (its SHA-256 "stripped"), against the other tables.
#include "self_check.h"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "game_files.h"

namespace
{
    int g_checks = 0, g_failed = 0;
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

    namespace sc = pitmod::self_check;
    namespace gb = pitmod::game_build;
    using pitmod::build_guard::Feature;
    using pitmod::build_guard::feature_name;

    constexpr Feature kHooks[] = {Feature::crew, Feature::pit_button, Feature::other_crews, Feature::tyre_set, Feature::saved_setups};
    constexpr Feature kChecked[] = {Feature::crew, Feature::pit_button, Feature::other_crews, Feature::tyre_set, Feature::saved_setups,
        Feature::game_reads, Feature::tyre_names};

    const sc::FeatureResult &F(const sc::Result &r, Feature f) { return r.f[static_cast<int>(f)]; }

    sc::Result check(const std::vector<uint8_t> &image, uint64_t base, std::vector<const gb::Addresses *> tables, double *ms = nullptr)
    {
        sc::Checker c;
        const auto t0 = std::chrono::steady_clock::now();
        c.start({image.data(), image.size(), base}, tables.data(), tables.size());
        int steps = 0;
        while (!c.step(4u << 20))
            ++steps;
        if (ms != nullptr)
            *ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return c.result();
    }

    void print(const char *title, const sc::Result &r)
    {
        std::printf("  %s: %d pass, nearest %s%s\n", title, r.passed, r.nearest != nullptr ? r.nearest->build : "-", r.scanned ? ", searched the code" : "");
        for (int i = 0; i < pitmod::build_guard::kFeatures; ++i)
            std::printf("    %-40s %s  %s\n", feature_name(static_cast<Feature>(i)), r.f[i].pass ? "ORANGE" : "RED   ", r.f[i].why);
    }

    // The fields a passed feature uses must be those of the real table of that build.
    void same_fields(const sc::Result &r, const gb::Addresses &truth)
    {
        const gb::Addresses &t = r.table;
        if (F(r, Feature::crew).pass)
            CHECK(t.crew_fn == truth.crew_fn && t.crew_slot == truth.crew_slot && t.drivers_fn == truth.drivers_fn);
        if (F(r, Feature::pit_button).pass)
            CHECK(t.game_mode == truth.game_mode);
        if (F(r, Feature::tyre_set).pass)
            CHECK(t.update_slot == truth.update_slot && t.update_fn == truth.update_fn && t.step_fn == truth.step_fn && t.mask_fn == truth.mask_fn &&
                  t.fuel_step_fn == truth.fuel_step_fn && t.strategy_fn == truth.strategy_fn && t.entry_fn == truth.entry_fn);
        if (F(r, Feature::saved_setups).pass)
            CHECK(t.profiles_fn == truth.profiles_fn && t.remove_fn == truth.remove_fn && t.save_fn == truth.save_fn && t.pass_on_fn == truth.pass_on_fn &&
                  t.saved_list == truth.saved_list);
        if (F(r, Feature::game_reads).pass)
            CHECK(std::memcmp(&t.weather, &truth.weather, sizeof(t.weather)) == 0);
        if (F(r, Feature::game_reads).pass)
            CHECK(t.env == truth.env && t.drivers == truth.drivers && t.strategies == truth.strategies && t.car_model == truth.car_model && t.car_fuel == truth.car_fuel);
        if (F(r, Feature::tyre_names).pass)
            CHECK(t.family_ptr == truth.family_ptr && t.table_ptr == truth.table_ptr);
    }

    void same_build_is_orange(const std::vector<uint8_t> &image, uint64_t base, const gb::Addresses &truth)
    {
        // 1.7.0.25, 1.7.1.0 or 1.7.1.1 with its hash stripped from the list: the same code as the tables, so every feature passes, nothing moved.
        const sc::Result r = check(image, base, {&gb::k16996, &gb::k17024, &gb::k17025, &gb::k1710, &gb::k1711});
        print("stripped hash, all tables", r);
        CHECK(r.done && !r.scanned);
        CHECK(r.nearest == &truth);
        for (Feature f : kChecked)
            CHECK(F(r, f).pass && !F(r, f).moved);
        for (Feature f : kHooks)
            CHECK(F(r, f).base == &truth && std::strstr(F(r, f).why, "byte-identical") != nullptr);
        CHECK(F(r, Feature::input_hooks).pass && std::strstr(F(r, Feature::input_hooks).why, "XInput import") != nullptr);
        CHECK(!F(r, Feature::memory_hunt).pass);
        same_fields(r, truth);
        CHECK(r.table.crew_checks[0].size == 24 && r.table.tyre_checks[0].size == 24);

        if (&truth != &gb::k17025)
            return;
        // Only 1.7.0.24's table (no function hashes: its exe is gone): it can't vouch for hooked code, the read-only parts pass.
        const sc::Result o = check(image, base, {&gb::k17024});
        for (Feature f : kHooks)
            CHECK(!F(o, f).pass && std::strstr(F(o, f).why, "can't vouch") != nullptr);
        CHECK(F(o, Feature::game_reads).pass && F(o, Feature::tyre_names).pass);
        CHECK(o.table.crew_checks[0].size == 0 && o.table.tyre_checks[0].size == 0);   // emptied: the byte check before a hook fails too
    }

    void changed_bytes(const std::vector<uint8_t> &image, uint64_t base, const gb::Addresses &truth)
    {
        // One byte inside the crew's function, after the 24 bytes the old check compares: the crew, pit button and listener go RED.
        std::vector<uint8_t> a = image;
        a[truth.crew_fn + 0x100] ^= 0x01;
        const sc::Result r = check(a, base, {&gb::k16996, &gb::k17024, &gb::k17025, &gb::k1710, &gb::k1711});
        CHECK(!F(r, Feature::crew).pass && !F(r, Feature::pit_button).pass && !F(r, Feature::other_crews).pass);
        CHECK(F(r, Feature::tyre_set).pass && F(r, Feature::saved_setups).pass && F(r, Feature::game_reads).pass);
        CHECK(!F(r, Feature::tyre_names).pass);          // something in the code changed: the data pointers are not trusted
        same_fields(r, truth);

        // One byte in the pit menu's update (51 bytes, past its check): the pit menu hook and the saved setups go RED, the crew stays.
        std::vector<uint8_t> b = image;
        b[truth.update_fn + 0x28] ^= 0x01;
        const sc::Result s = check(b, base, {&gb::k16996, &gb::k17024, &gb::k17025, &gb::k1710, &gb::k1711});
        CHECK(!F(s, Feature::tyre_set).pass && !F(s, Feature::saved_setups).pass);
        CHECK(F(s, Feature::crew).pass && F(s, Feature::pit_button).pass && F(s, Feature::game_reads).pass);
        CHECK(std::strstr(F(s, Feature::tyre_set).why, "pit menu's update") != nullptr);
        same_fields(s, truth);

        // The game's pointer to the crew's function holds something else: not found, RED.
        std::vector<uint8_t> c = image;
        c[truth.crew_slot] ^= 0x10;
        const sc::Result t = check(c, base, {&truth});
        CHECK(!F(t, Feature::crew).pass && std::strstr(F(t, Feature::crew).why, "pointer") != nullptr);
        CHECK(F(t, Feature::tyre_set).pass);

        // A lea of a getter that points elsewhere: the read-only part goes RED.
        std::vector<uint8_t> d = image;
        d[truth.env_lea] = 0x90;
        const sc::Result u = check(d, base, {&truth});
        CHECK(!F(u, Feature::game_reads).pass);
        CHECK(F(u, Feature::crew).pass && F(u, Feature::tyre_set).pass);
    }

    void old_build_new_tables(const std::vector<uint8_t> &image, uint64_t base)
    {
        // 1.6.9.96 against the 1.7 tables only: the code moved (0x2D00 to 0x56000), so the search runs. Hooked code is not byte-identical
        // (calls and data moved by other amounts): RED. Whatever passes must have found exactly the real 1.6.9.96 addresses.
        double ms = 0;
        const sc::Result r = check(image, base, {&gb::k17024, &gb::k17025}, &ms);
        print("1.6.9.96 against the 1.7 tables", r);
        std::printf("    (%.0f ms)\n", ms);
        CHECK(r.done && r.scanned);
        for (Feature f : kHooks)
            CHECK(!F(r, f).pass);
        CHECK(!F(r, Feature::tyre_names).pass);
        same_fields(r, gb::k16996);
        // Every check the search found must be exactly where the real 1.6.9.96 table has the same bytes.
        std::printf("    %d of 22 checks of %s found moved by the search\n", r.found_by_search, r.nearest->build);
        CHECK(r.found_by_search > 0);
        for (int i = 0; i < 22; ++i)
        {
            const gb::Check &mine = i < 4 ? r.nearest->crew_checks[i] : i < 11 ? r.nearest->tyre_checks[i - 4] : i < 15 ? r.nearest->saved_checks[i - 11] : r.nearest->probe_checks[i - 15];
            const gb::Check &real = i < 4 ? gb::k16996.crew_checks[i] : i < 11 ? gb::k16996.tyre_checks[i - 4] : i < 15 ? gb::k16996.saved_checks[i - 11] : gb::k16996.probe_checks[i - 15];
            if (r.located[i] && r.delta[i] != 0)
                CHECK(mine.rva + r.delta[i] == real.rva && std::memcmp(mine.bytes, real.bytes, mine.size) == 0);
        }

        // With its own table among them: everything passes in place, nearest 1.6.9.96, no search.
        const sc::Result o = check(image, base, {&gb::k16996, &gb::k17024, &gb::k17025, &gb::k1710, &gb::k1711});
        CHECK(!o.scanned && o.nearest == &gb::k16996);
        for (Feature f : kChecked)
            CHECK(F(o, f).pass && !F(o, f).moved && F(o, f).base == &gb::k16996);
        same_fields(o, gb::k16996);
    }

    void new_build_old_table(const std::vector<uint8_t> &image, uint64_t base)
    {
        // 1.7.0.25 against 1.6.9.96 only: the other way round, same rule.
        const sc::Result r = check(image, base, {&gb::k16996});
        print("1.7.0.25 against the 1.6.9.96 table", r);
        for (Feature f : kHooks)
            CHECK(!F(r, f).pass);
        same_fields(r, gb::k17025);
    }

    void next_build_old_tables(const std::vector<uint8_t> &image, uint64_t base)
    {
        // 1.7.1.0 as EasyPit 1.2 met it, without its table: the code moved, so nothing that hooks or reads the game may pass.
        const sc::Result r = check(image, base, {&gb::k16996, &gb::k17024, &gb::k17025});
        print("1.7.1.0 against the older tables", r);
        CHECK(r.scanned && r.nearest == &gb::k17025);
        for (Feature f : kChecked)
            CHECK(!F(r, f).pass);
    }

    void nothing_known()
    {
        std::vector<uint8_t> zeros(1 << 20, 0);
        const sc::Result r = check(zeros, 0x140000000ull, {&gb::k16996, &gb::k17024, &gb::k17025, &gb::k1710, &gb::k1711});
        for (Feature f : kChecked)
            CHECK(!F(r, f).pass);
        CHECK(r.passed == 0);
        const sc::Result n = check(zeros, 0x140000000ull, {});
        CHECK(n.passed == 0 && std::strstr(n.f[0].why, "no known game build") != nullptr);
    }

    void wrong_table_never_matches()
    {
        // Each game file against the list without its own rows: never a match (the hash decides alone, the self-check only advises).
        using namespace pitmod::build_guard;
        for (const test_game_files::GameFile &g : test_game_files::game_files())
        {
            Identity id;
            CHECK(read_identity(g.path.c_str(), &id) && hash_file(g.path.c_str(), id.sha256));
            std::vector<KnownBuild> others;
            for (size_t i = 0; i < kKnownCount; ++i)
                if (std::strcmp(kKnown[i].version, id.version) != 0)
                    others.push_back(kKnown[i]);
            const char *why = "";
            CHECK(match(id, others.data(), others.size(), &why) == nullptr && *why != '\0');
            std::vector<KnownBuild> stripped(kKnown, kKnown + kKnownCount);
            for (KnownBuild &k : stripped)
                if (std::strcmp(k.version, id.version) == 0)
                    k.sha256 = "0000000000000000000000000000000000000000000000000000000000000000";
            CHECK(match(id, stripped.data(), stripped.size(), &why) == nullptr && std::strstr(why, "other contents") != nullptr);
        }
    }
}

int main()
{
    std::printf("test_self_check\n");
    nothing_known();
    wrong_table_never_matches();
    bool new_seen = false, old_seen = false, next_seen = false, hotfix_seen = false;
    for (const test_game_files::GameFile &g : test_game_files::game_files())
    {
        uint64_t base = 0;
        const std::vector<uint8_t> image = test_game_files::image_of(g.path, &base);
        std::printf("  game file %s\n", g.version.c_str());
        if (g.version == "1.7.0.25")
        {
            new_seen = true;
            same_build_is_orange(image, base, gb::k17025);
            changed_bytes(image, base, gb::k17025);
            new_build_old_table(image, base);
        }
        else if (g.version == "1.7.1.0")
        {
            next_seen = true;
            same_build_is_orange(image, base, gb::k1710);
            changed_bytes(image, base, gb::k1710);
            next_build_old_tables(image, base);
        }
        else if (g.version == "1.7.1.1")
        {
            hotfix_seen = true;
            same_build_is_orange(image, base, gb::k1711);
            changed_bytes(image, base, gb::k1711);
            next_build_old_tables(image, base);
            // As the 1.7.1.0 test build met it on 2027-01-01: nothing on, not even with the table of the build right before it.
            const sc::Result r = check(image, base, {&gb::k16996, &gb::k17024, &gb::k17025, &gb::k1710});
            CHECK(r.scanned && r.nearest == &gb::k1710);
            for (Feature f : kChecked)
                CHECK(!F(r, f).pass);
        }
        else if (g.version == "1.6.9.96")
        {
            old_seen = true;
            old_build_new_tables(image, base);
        }
    }
    if (!new_seen || !old_seen || !next_seen || !hotfix_seen)
        std::printf("  (1.7.1.1 %s, 1.7.1.0 %s, 1.7.0.25 %s, 1.6.9.96 %s)\n", hotfix_seen ? "checked" : "not here", next_seen ? "checked" : "not here", new_seen ? "checked" : "not here", old_seen ? "checked" : "not here");
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
