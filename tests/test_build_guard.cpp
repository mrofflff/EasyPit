// Offline tests for the build guard (src/build_guard.h): which build is known, the modes, faults, and the installed game files.
#include "build_guard.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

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

    using namespace pitmod::build_guard;

    Identity avx()
    {
        Identity id;
        std::strcpy(id.exe, "ams2avx.exe");
        std::strcpy(id.version, "1.6.9.96");
        id.file_size = 42980424;
        id.pe_time = 0x6AAABF2C;
        id.image_size = 0x2EE1000;
        std::strcpy(id.sha256, "AA43BD68C245A8DB0874FF28278BD4DC1BA9DE9DEB446FB3C1EBD8E3380D8B07");
        return id;
    }

    void known_builds()
    {
        const char *why = "";
        Identity id = avx();
        CHECK(match(id, kKnown, kKnownCount, &why) == &kKnown[0] && *why == '\0');
        std::strcpy(id.sha256, "aa43bd68c245a8db0874ff28278bd4dc1ba9de9deb446fb3c1ebd8e3380d8b07");   // case does not matter
        CHECK(match(id, kKnown, kKnownCount, &why) != nullptr);

        id = avx();
        std::strcpy(id.version, "1.7.0.0");                     // the update
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr && std::strcmp(why, "another game version") == 0);
        id = avx();
        id.pe_time += 1;                                        // a hotfix that kept the version number
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr && std::strstr(why, "another game file") != nullptr);
        id = avx();
        id.sha256[10] = '0';                                    // same size and header, other bytes
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr && std::strstr(why, "other contents") != nullptr);
        id = avx();
        std::strcpy(id.exe, "ams2.exe");                        // the other exe with the AVX file's numbers
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr);
        id = avx();
        id.sha256[0] = '\0';                                    // not hashed
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr);

        // 1.7.0.24 (2026-12-19): its own table of addresses; AMS2.exe never gets one, so its features stay off.
        id = avx();
        std::strcpy(id.version, "1.7.0.24");
        id.file_size = 43051592;
        id.pe_time = 0x6B255D25;
        id.image_size = 0x2EF4000;
        std::strcpy(id.sha256, "42E6D5263F8D0E039AE0D5A82D8B5D343BCFD2596AE7C215A373125842FB0ACE");
        const KnownBuild *k17 = match(id, kKnown, kKnownCount, &why);
        CHECK(k17 != nullptr && k17->addresses == &pitmod::game_build::k17024 && match(avx(), kKnown, kKnownCount, &why)->addresses == &pitmod::game_build::k16996);
        id.pe_time += 1;
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr && std::strstr(why, "another game file") != nullptr);

        // 1.7.0.25 (2026-12-19 18:22): same size and image as 1.7.0.24, its own header time and hash, its own table (1.7.0.24's addresses).
        std::strcpy(id.version, "1.7.0.25");
        id.pe_time = 0x6B267352;
        std::strcpy(id.sha256, "D3E7D382F058D2C258CA36108FB849ADEECD72DF0AF15B6D034913484892ACED");
        const KnownBuild *k25 = match(id, kKnown, kKnownCount, &why);
        CHECK(k25 != nullptr && k25->addresses == &pitmod::game_build::k17025 && std::strcmp(k25->addresses->build, "1.7.0.25") == 0);
        CHECK(k25 != nullptr && k25->addresses->crew_fn == pitmod::game_build::k17024.crew_fn && k25->addresses->car_fuel == pitmod::game_build::k17024.car_fuel);
        std::strcpy(id.sha256, "42E6D5263F8D0E039AE0D5A82D8B5D343BCFD2596AE7C215A373125842FB0ACE");   // 1.7.0.24's hash with 1.7.0.25's header
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr);
        std::strcpy(id.exe, "ams2.exe");
        std::strcpy(id.sha256, "B273F62A44046052EDA36BE1019A205E3811F4A6414905E406B152DC63E829BB");
        id.file_size = 43256904;
        id.pe_time = 0x6B267454;
        id.image_size = 0x2F25000;
        const KnownBuild *k25plain = match(id, kKnown, kKnownCount, &why);
        CHECK(k25plain != nullptr && k25plain->addresses == nullptr);   // AMS2.exe 1.7.0.25: known, no table

        // 1.7.1.0 (2026-12-30): its own table, with other weather offsets; AMS2.exe known without one.
        id = avx();
        std::strcpy(id.version, "1.7.1.0");
        id.file_size = 43061832;
        id.pe_time = 0x6B3408D1;
        id.image_size = 0x2EF6000;
        std::strcpy(id.sha256, "E7EEE338FC3463AABC92806DAF13FA3343C74A12C3732A277AB7A3822C435555");
        const KnownBuild *k171 = match(id, kKnown, kKnownCount, &why);
        CHECK(k171 != nullptr && k171->addresses == &pitmod::game_build::k1710 && std::strcmp(k171->addresses->build, "1.7.1.0") == 0);
        CHECK(pitmod::game_build::k1710.weather.forecast == 0x11F80 && pitmod::game_build::k17025.weather.forecast == 0x11F00);
        std::strcpy(id.sha256, "D3E7D382F058D2C258CA36108FB849ADEECD72DF0AF15B6D034913484892ACED");   // 1.7.0.25's hash with 1.7.1.0's header
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr);
        std::strcpy(id.exe, "ams2.exe");
        std::strcpy(id.sha256, "C0894BDDD45B33D27461547B95D9C0892D071432C52B40DB35F163718772866C");
        id.file_size = 43267144;
        id.pe_time = 0x6B3409DC;
        id.image_size = 0x2F28000;
        const KnownBuild *k171plain = match(id, kKnown, kKnownCount, &why);
        CHECK(k171plain != nullptr && k171plain->addresses == nullptr);

        // 1.7.1.1 (2026-12-31), the hotfix: same sizes as 1.7.1.0, its own table; the two are never mixed up.
        id = avx();
        std::strcpy(id.version, "1.7.1.1");
        id.file_size = 43061832;
        id.pe_time = 0x6B36116C;
        id.image_size = 0x2EF6000;
        std::strcpy(id.sha256, "8569F471FB1FD0637C340474BF725ED781D772CE1253D8BE43B377B8A6D420FD");
        const KnownBuild *k1711 = match(id, kKnown, kKnownCount, &why);
        CHECK(k1711 != nullptr && k1711->addresses == &pitmod::game_build::k1711 && std::strcmp(k1711->addresses->build, "1.7.1.1") == 0);
        std::strcpy(id.sha256, "E7EEE338FC3463AABC92806DAF13FA3343C74A12C3732A277AB7A3822C435555");   // 1.7.1.0's hash with 1.7.1.1's header
        CHECK(match(id, kKnown, kKnownCount, &why) == nullptr);
        for (size_t i = 0; i < kKnownCount; ++i)
            CHECK((std::strcmp(kKnown[i].exe, "ams2avx.exe") == 0) == (kKnown[i].addresses != nullptr && kKnown[i].addresses->known() &&
                std::strcmp(kKnown[i].addresses->build, kKnown[i].version) == 0));
        CHECK(!pitmod::game_build::current().known());           // nothing until build_guard found the build
    }

    void modes()
    {
        const KnownBuild *k = &kKnown[0];
        CHECK(decide(false, true, k, false) == Mode::full);
        CHECK(decide(false, true, nullptr, false) == Mode::safe);
        CHECK(decide(false, true, k, true) == Mode::safe);       // Testing: pretend unknown
        CHECK(decide(false, false, k, false) == Mode::checking); // nothing starts before the hash is done
        CHECK(decide(true, true, k, false) == Mode::off);        // shared memory of another version beats everything
        CHECK(decide(true, false, nullptr, true) == Mode::off);
        // v0.46.0 self-check: an unknown build (or pretend) waits for it, then Unverified if anything passed, else Safe.
        CHECK(decide(false, true, nullptr, false, false, 0) == Mode::checking);
        CHECK(decide(false, true, nullptr, false, true, 3) == Mode::unverified);
        CHECK(decide(false, true, nullptr, false, true, 0) == Mode::safe);
        CHECK(decide(false, true, k, true, true, 8) == Mode::unverified);   // pretend unknown now exercises the orange path
        CHECK(decide(false, true, k, false, false, 0) == Mode::full);       // a known build does not wait for it
        CHECK(decide(true, true, nullptr, false, true, 8) == Mode::off);

        force_mode_for_test(Mode::safe);
        for (int i = 0; i < kFeatures; ++i)
            CHECK(!allows(static_cast<Feature>(i)));
        bool on = true;
        CHECK(feature_state(Feature::tyre_set, &on).find("not available on this game version") != std::string::npos && !on);
        force_mode_for_test(Mode::unverified);                 // no self-check result: nothing passes
        for (int i = 0; i < kFeatures; ++i)
            CHECK(!allows(static_cast<Feature>(i)) && light(static_cast<Feature>(i)) == Light::red);
        force_mode_for_test(Mode::checking);
        CHECK(!allows(Feature::game_reads));
        force_mode_for_test(Mode::off);
        CHECK(!allows(Feature::crew));
        force_mode_for_test(Mode::full);
        for (int i = 0; i < kFeatures; ++i)
            CHECK(allows(static_cast<Feature>(i)));
    }

    void faults()
    {
        Faults f;
        CHECK(f.fault(Feature::tyre_set) && f.off(Feature::tyre_set));          // a hook: the first fault
        CHECK(!f.off(Feature::crew) && !f.off(Feature::game_reads));           // the others go on
        for (int i = 1; i < max_faults(Feature::game_reads); ++i)
            CHECK(!f.fault(Feature::game_reads) && !f.off(Feature::game_reads));
        CHECK(f.fault(Feature::game_reads) && f.off(Feature::game_reads));
        CHECK(!f.fault(Feature::game_reads));                                  // reported once
        f.disable(Feature::pit_button, "test");
        CHECK(f.off(Feature::pit_button) && std::strcmp(f.why(Feature::pit_button), "test") == 0);
        CHECK(std::strcmp(f.why(Feature::crew), "") == 0);
        f.reset();
        for (int i = 0; i < kFeatures; ++i)
            CHECK(!f.off(static_cast<Feature>(i)));

        force_mode_for_test(Mode::full);
        fault(Feature::input_hooks);
        CHECK(!allows(Feature::input_hooks) && allows(Feature::tyre_set));
        disable(Feature::tyre_set, "the names say other numbers");
        bool on = true;
        CHECK(!allows(Feature::tyre_set) && feature_state(Feature::tyre_set, &on) == "off: the names say other numbers" && !on);
        force_mode_for_test(Mode::full);                                       // also clears the faults
        CHECK(allows(Feature::tyre_set) && allows(Feature::input_hooks));
    }

    void bytes()
    {
        const uint8_t code[] = {0x40, 0x55, 0x48, 0x83};
        const uint8_t same[] = {0x40, 0x55, 0x48, 0x83}, other[] = {0x40, 0x55, 0x48, 0x84};
        CHECK(same_bytes(code, same, 4) && !same_bytes(code, other, 4));
        CHECK(!same_bytes(reinterpret_cast<const void *>(0x10), same, 4));     // unreadable: not the same, no crash
        void *page = VirtualAlloc(nullptr, 4096, MEM_RESERVE, PAGE_NOACCESS);  // reserved, not committed
        CHECK(page != nullptr && !same_bytes(page, same, 4));
        VirtualFree(page, 0, MEM_RELEASE);
    }

    void files()
    {
        wchar_t dir[MAX_PATH] = L"";
        GetTempPathW(MAX_PATH, dir);
        const std::wstring file = std::wstring(dir) + L"ams2pitmod_build_guard_test.bin";
        HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD wrote = 0;
        CHECK(h != INVALID_HANDLE_VALUE && WriteFile(h, "abc", 3, &wrote, nullptr) && wrote == 3);
        CloseHandle(h);
        char sha[65] = "";
        CHECK(hash_file(file.c_str(), sha) && std::strcmp(sha, "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD") == 0);
        DeleteFileW(file.c_str());
        CHECK(!hash_file(L"C:\\no such folder\\no such file.exe", sha));
        Identity id;
        CHECK(!read_identity(L"C:\\no such folder\\no such file.exe", &id));

        // This test program itself: a PE file with a header we can read.
        wchar_t self[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        CHECK(read_identity(self, &id) && id.pe_time != 0 && id.image_size != 0 && std::strcmp(id.exe, "test_build_guard.exe") == 0);

        // The installed game, read only: both files must be known builds (until the update comes; then this check tells us).
        const wchar_t *game = L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Automobilista 2\\";
        for (const wchar_t *exe : {L"AMS2AVX.exe", L"AMS2.exe"})
        {
            const std::wstring path = std::wstring(game) + exe;
            if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
            {
                std::printf("  (no installed %ls, skipped)\n", exe);
                continue;
            }
            CHECK(read_identity(path.c_str(), &id) && hash_file(path.c_str(), id.sha256));
            const char *why = "";
            const KnownBuild *k = match(id, kKnown, kKnownCount, &why);
            std::printf("  installed %ls: version %s, PE time 0x%08X: %s\n", exe, id.version, id.pe_time, k != nullptr ? "known build" : why);
            CHECK(k != nullptr);
        }
    }
}

int main()
{
    known_builds();
    modes();
    faults();
    bytes();
    files();
    std::printf("build_guard: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
