#include "build_guard.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <vector>

#include "log.h"
#include "self_check.h"

using namespace pitmod::build_guard;

// The builds the mod was made and tested with. A new game version is added here only after every game-code feature was checked
// against it again (the update plan, after-update checklist).
const KnownBuild pitmod::build_guard::kKnown[] = {
    {"ams2avx.exe", "1.6.9.96", 42980424, 0x6AAABF2C, 0x2EE1000, "AA43BD68C245A8DB0874FF28278BD4DC1BA9DE9DEB446FB3C1EBD8E3380D8B07", &pitmod::game_build::k16996},
    {"ams2.exe", "1.6.9.96", 43185224, 0x6AAAC01D, 0x2F13000, "4B6B515A4C22D2E4D753334883A9FECB5DA3AC2D4CDB5F4894B863A85F010223", nullptr},
    // Steam build 27514422, 2026-12-19 (port: dev notes "Port to 1.7.0.24")
    {"ams2avx.exe", "1.7.0.24", 43051592, 0x6B255D25, 0x2EF4000, "42E6D5263F8D0E039AE0D5A82D8B5D343BCFD2596AE7C215A373125842FB0ACE", &pitmod::game_build::k17024},
    {"ams2.exe", "1.7.0.24", 43256904, 0x6B255DF4, 0x2F25000, "E2F959D1558DF84F461C76F5E6807B358A25B18EA571F6DE2A11CCFE4F093970", nullptr},
    // Steam build 27533203, 2026-12-19 18:22 (port: dev notes "Port to 1.7.0.25"; every address the same as 1.7.0.24)
    {"ams2avx.exe", "1.7.0.25", 43051592, 0x6B267352, 0x2EF4000, "D3E7D382F058D2C258CA36108FB849ADEECD72DF0AF15B6D034913484892ACED", &pitmod::game_build::k17025},
    {"ams2.exe", "1.7.0.25", 43256904, 0x6B267454, 0x2F25000, "B273F62A44046052EDA36BE1019A205E3811F4A6414905E406B152DC63E829BB", nullptr},
    // Steam build 27791525, 2026-12-30 (port: dev notes "port to AMS2 1.7.1.0")
    {"ams2avx.exe", "1.7.1.0", 43061832, 0x6B3408D1, 0x2EF6000, "E7EEE338FC3463AABC92806DAF13FA3343C74A12C3732A277AB7A3822C435555", &pitmod::game_build::k1710},
    {"ams2.exe", "1.7.1.0", 43267144, 0x6B3409DC, 0x2F28000, "C0894BDDD45B33D27461547B95D9C0892D071432C52B40DB35F163718772866C", nullptr},
    // Steam build 27820162, 2026-12-31
    {"ams2avx.exe", "1.7.1.1", 43061832, 0x6B36116C, 0x2EF6000, "8569F471FB1FD0637C340474BF725ED781D772CE1253D8BE43B377B8A6D420FD", &pitmod::game_build::k1711},
    {"ams2.exe", "1.7.1.1", 43267144, 0x6B360FA2, 0x2F28000, "2A85325E720427666F9DDCFD86FDFCFF5652382AE3B675575B70CFC4639B6F87", nullptr},
};
const size_t pitmod::build_guard::kKnownCount = sizeof(kKnown) / sizeof(kKnown[0]);

const char *pitmod::build_guard::mode_name(Mode m)
{
    switch (m)
    {
    case Mode::checking: return "checking";
    case Mode::full: return "Full";
    case Mode::unverified: return "Unverified";
    case Mode::safe: return "Safe";
    case Mode::off: return "Off";
    }
    return "?";
}

const char *pitmod::build_guard::feature_name(Feature f)
{
    switch (f)
    {
    case Feature::tyre_set: return "tyre and fuel pick sent to the game";
    case Feature::saved_setups: return "saved pit setups kept as they are";
    case Feature::tyre_names: return "tyre numbers checked by name";
    case Feature::crew: return "pit crew (for the pit button)";
    case Feature::pit_button: return "pit button (early release)";
#if PITMOD_DEV
    case Feature::other_crews: return "other cars' crews (log only)";
#else
    case Feature::other_crews: return "-";   // dev build only
#endif
    case Feature::game_reads: return "rain forecast, pit and crew data";
#if PITMOD_DEV
    case Feature::memory_hunt: return "memory hunt (debug)";
#else
    case Feature::memory_hunt: return "-";   // dev build only
#endif
    case Feature::input_hooks: return "D-pad filter (input hooks)";
    case Feature::count: break;
    }
    return "?";
}

int pitmod::build_guard::max_faults(Feature f)
{
    // Hooks and anything that calls game code: the first fault is enough. Plain reads may meet a pointer that is being rebuilt while a
    // session loads.
    return f == Feature::game_reads || f == Feature::tyre_names || f == Feature::other_crews || f == Feature::memory_hunt ? 5 : 1;
}

const KnownBuild *pitmod::build_guard::match(const Identity &id, const KnownBuild *table, size_t n, const char **why)
{
    // With several builds in the table, the reason of the closest one is kept (same version beats another version).
    static const char *const kWhy[] = {"this game file is not in the list of known builds", "another game version",
        "same version number, but another game file", "same version number and size, but other contents"};
    int best = 0;
    for (size_t i = 0; i < n; ++i)
    {
        const KnownBuild &k = table[i];
        int now = 0;
        if (std::strcmp(id.exe, k.exe) != 0)
            continue;
        if (std::strcmp(id.version, k.version) != 0)
            now = 1;
        else if (id.file_size != k.file_size || id.pe_time != k.pe_time || id.image_size != k.image_size)
            now = 2;
        else if (_stricmp(id.sha256, k.sha256) != 0)
            now = 3;
        else
        {
            *why = "";
            return &k;
        }
        best = now > best ? now : best;
    }
    *why = kWhy[best];
    return nullptr;
}

Mode pitmod::build_guard::decide(bool shm_off, bool hashed, const KnownBuild *known, bool pretend_unknown, bool checked, int passed)
{
    if (shm_off)
        return Mode::off;
    if (!hashed)
        return Mode::checking;
    if (known != nullptr && !pretend_unknown)
        return Mode::full;
    if (!checked)
        return Mode::checking;
    return passed > 0 ? Mode::unverified : Mode::safe;
}

bool Faults::fault(Feature f)
{
    const int i = static_cast<int>(f);
    if (i < 0 || i >= kFeatures)
        return false;
    const int n = m_count[i].fetch_add(1) + 1;
    if (n < max_faults(f))
        return false;
    const char *none = nullptr;
    return m_why[i].compare_exchange_strong(none, "an error while reading the game's memory");
}

void Faults::disable(Feature f, const char *why)
{
    const int i = static_cast<int>(f);
    if (i < 0 || i >= kFeatures)
        return;
    const char *none = nullptr;
    m_why[i].compare_exchange_strong(none, why != nullptr && *why != '\0' ? why : "switched off");
}

bool Faults::off(Feature f) const
{
    const int i = static_cast<int>(f);
    return i < 0 || i >= kFeatures || m_why[i].load() != nullptr;
}

const char *Faults::why(Feature f) const
{
    const int i = static_cast<int>(f);
    const char *w = i < 0 || i >= kFeatures ? "?" : m_why[i].load();
    return w != nullptr ? w : "";
}

int Faults::count(Feature f) const
{
    const int i = static_cast<int>(f);
    return i < 0 || i >= kFeatures ? 0 : m_count[i].load();
}

void Faults::reset()
{
    for (int i = 0; i < kFeatures; ++i)
    {
        m_count[i] = 0;
        m_why[i] = nullptr;
    }
}

namespace
{
    // SHA-256 a piece at a time.
    class Hasher
    {
    public:
        ~Hasher() { close(); }
        bool open(const wchar_t *path)
        {
            close();
            m_file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (m_file == INVALID_HANDLE_VALUE)
                return false;
            if (BCryptOpenAlgorithmProvider(&m_alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0 || BCryptCreateHash(m_alg, &m_hash, nullptr, 0, nullptr, 0, 0) != 0)
            {
                close();
                return false;
            }
            m_buffer.resize(kChunk);
            return true;
        }
        // false = failed; *done once the whole file is in.
        bool next(bool *done, char out[65])
        {
            *done = false;
            if (m_hash == nullptr)
                return false;
            DWORD got = 0;
            if (!ReadFile(m_file, m_buffer.data(), static_cast<DWORD>(m_buffer.size()), &got, nullptr))
                return false;
            if (got > 0)
                return BCryptHashData(m_hash, m_buffer.data(), got, 0) == 0;
            uint8_t digest[32];
            if (BCryptFinishHash(m_hash, digest, sizeof(digest), 0) != 0)
                return false;
            for (int i = 0; i < 32; ++i)
                std::snprintf(out + 2 * i, 3, "%02X", digest[i]);
            *done = true;
            close();
            return true;
        }
        void close()
        {
            if (m_hash != nullptr)
                BCryptDestroyHash(m_hash);
            if (m_alg != nullptr)
                BCryptCloseAlgorithmProvider(m_alg, 0);
            if (m_file != INVALID_HANDLE_VALUE)
                CloseHandle(m_file);
            m_hash = nullptr;
            m_alg = nullptr;
            m_file = INVALID_HANDLE_VALUE;
            std::vector<uint8_t>().swap(m_buffer);
        }
        bool busy() const { return m_hash != nullptr; }

    private:
        static constexpr size_t kChunk = 2 << 20;   // about 2 ms of reading and hashing per tick
        HANDLE m_file = INVALID_HANDLE_VALUE;
        BCRYPT_ALG_HANDLE m_alg = nullptr;
        BCRYPT_HASH_HANDLE m_hash = nullptr;
        std::vector<uint8_t> m_buffer;
    };

    int filter(unsigned long code)
    {
        return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR || code == STATUS_GUARD_PAGE_VIOLATION
            ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }

    bool guarded_compare(const void *at, const void *expected, size_t n, bool *same)
    {
        __try
        {
            *same = std::memcmp(at, expected, n) == 0;
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    bool loaded_header(uint32_t *pe_time, uint32_t *image_size)
    {
        __try
        {
            const auto *base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
            const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
            *pe_time = nt->FileHeader.TimeDateStamp;
            *image_size = nt->OptionalHeader.SizeOfImage;
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    // Live state. Only the logic tick changes it, except the fault counters.
    std::recursive_mutex g_mutex;
    Identity g_id;
    Hasher g_hasher;
    wchar_t g_path[MAX_PATH] = L"";
    enum class Stage { start, hashing, done } g_stage = Stage::start;
    pitmod::self_check::Checker g_checker;
    bool g_check_started = false, g_check_logged = false;
    ULONGLONG g_check_ms = 0;
    pitmod::game_build::Addresses g_checked = {};              // the self-check's table (Unverified mode)
    const pitmod::game_build::Addresses *g_selected = nullptr;
    std::atomic<bool> g_force_red{false};
    bool g_live_ok[kFeatures] = {};
    char g_live_why[kFeatures][160] = {};
    bool g_hash_failed = false;
    const KnownBuild *g_known = nullptr;
    const char *g_why = "checking the game file";
    const char *g_match_why = "";
    std::atomic<Mode> g_mode{Mode::checking};
    std::atomic<bool> g_shm_off{false}, g_pretend{false};
    Faults g_faults;
    bool g_logged_off[kFeatures] = {};
    Mode g_logged_mode = Mode::checking;
    bool g_forced = false;
}

bool pitmod::build_guard::same_bytes(const void *at, const void *expected, size_t n)
{
    bool same = false;
    return at != nullptr && guarded_compare(at, expected, n, &same) && same;
}

bool pitmod::build_guard::read_identity(const wchar_t *path, Identity *id)
{
    *id = Identity{};
    const wchar_t *name = std::wcsrchr(path, L'\\');
    name = name != nullptr ? name + 1 : path;
    size_t k = 0;
    for (; name[k] != 0 && k + 1 < sizeof(id->exe); ++k)
        id->exe[k] = name[k] < 0x80 ? static_cast<char>(std::tolower(static_cast<int>(name[k]))) : '?';
    id->exe[k] = '\0';

    WIN32_FILE_ATTRIBUTE_DATA a = {};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a))
        return false;
    id->file_size = (static_cast<uint64_t>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;

    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    uint8_t head[4096] = {};
    DWORD got = 0;
    const bool read = ReadFile(f, head, sizeof(head), &got, nullptr) != 0;
    CloseHandle(f);
    if (!read || got < 0x200)
        return false;
    uint32_t pe = 0;
    std::memcpy(&pe, head + 0x3C, 4);
    if (head[0] != 'M' || head[1] != 'Z' || pe + 0x58 > got || std::memcmp(head + pe, "PE\0\0", 4) != 0)
        return false;
    std::memcpy(&id->pe_time, head + pe + 8, 4);
    std::memcpy(&id->image_size, head + pe + 24 + 56, 4);

    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path, &ignored);
    if (size != 0)
    {
        std::vector<uint8_t> info(size);
        VS_FIXEDFILEINFO *v = nullptr;
        UINT len = 0;
        if (GetFileVersionInfoW(path, 0, size, info.data()) && VerQueryValueW(info.data(), L"\\", reinterpret_cast<void **>(&v), &len) && v != nullptr && len >= sizeof(*v))
            std::snprintf(id->version, sizeof(id->version), "%u.%u.%u.%u", HIWORD(v->dwFileVersionMS), LOWORD(v->dwFileVersionMS),
                HIWORD(v->dwFileVersionLS), LOWORD(v->dwFileVersionLS));
    }
    return true;
}

bool pitmod::build_guard::hash_file(const wchar_t *path, char out[65])
{
    Hasher h;
    if (!h.open(path))
        return false;
    for (bool done = false; !done;)
        if (!h.next(&done, out))
            return false;
    return true;
}

void pitmod::build_guard::begin()
{
    std::lock_guard lock(g_mutex);
    g_hasher.close();
    g_id = Identity{};
    g_stage = Stage::start;
    g_hash_failed = false;
    g_known = nullptr;
    pitmod::game_build::select(nullptr);
    g_selected = nullptr;
    g_checker = pitmod::self_check::Checker{};
    g_check_started = g_check_logged = false;
    std::fill(std::begin(g_live_ok), std::end(g_live_ok), false);
    g_why = "checking the game file";
    g_match_why = "";
    g_mode = Mode::checking;
    g_faults.reset();
    std::fill(std::begin(g_logged_off), std::end(g_logged_off), false);
    g_logged_mode = Mode::checking;
}

void pitmod::build_guard::end()
{
    std::lock_guard lock(g_mutex);
    g_hasher.close();
}

namespace
{
    bool check_done() { return g_check_started && g_checker.done(); }
    bool verdict(Feature f) { return check_done() && !g_force_red && g_checker.result().f[static_cast<int>(f)].pass; }

    void update_mode()
    {
        if (g_forced)
            return;
        const bool hashed = g_stage == Stage::done;
        const bool checked = g_hash_failed || check_done();
        const int passed = g_hash_failed || g_force_red || !check_done() ? 0 : g_checker.result().passed;
        Mode m = decide(g_shm_off, hashed, g_known, g_pretend || g_force_red, checked, passed);
        if (m == Mode::checking && g_hash_failed)
            m = Mode::safe;
        g_why = m == Mode::off ? "the shared memory is not the version this mod was made for" :
                m == Mode::checking ? (hashed ? "checking the game's code" : "checking the game file") :
                g_hash_failed ? "the game file could not be read" :
#if PITMOD_DEV
                g_force_red ? "Testing: forced red, every feature fails the check" :
                g_known != nullptr && g_pretend && m == Mode::unverified ? "Testing: pretending this game version is unknown; checks passed" :
                g_known != nullptr && g_pretend ? "Testing: pretending this game version is unknown; no check passed" :
#endif
                m == Mode::unverified ? "unverified game version, the mod's checks passed" :
                g_known == nullptr ? g_match_why : "known game build";
        g_mode = m;
        // Full: the known build's table. Unverified: what the self-check found. Otherwise nothing runs, keep the known one (if any).
        const pitmod::game_build::Addresses *want = m == Mode::unverified ? &g_checked : g_known != nullptr ? g_known->addresses : nullptr;
        if (want != g_selected)
        {
            g_selected = want;
            pitmod::game_build::select(want);
        }
    }

    const char *light_name(bool pass) { return pass ? "ORANGE" : "RED"; }

    void log_check()
    {
        using pitmod::self_check::Result;
        const Result &r = g_checker.result();
        pitmod::log::line("Self-check (%s): %d feature(s) pass, nearest known build %s, %s (%d of 22 checks found moved), %llu ms", g_known != nullptr ? "a known build, so not used" : "unknown game build",
            r.passed, r.nearest != nullptr ? r.nearest->build : "-", r.scanned ? "searched the game's code" : "no search needed", r.found_by_search, static_cast<unsigned long long>(g_check_ms));
        for (int i = 0; i < kFeatures; ++i)
        {
#if !PITMOD_DEV
            if (static_cast<Feature>(i) == Feature::memory_hunt || static_cast<Feature>(i) == Feature::other_crews)
                continue;
#endif
            pitmod::log::line("Self-check:   %s: %s (%s)", feature_name(static_cast<Feature>(i)), light_name(r.f[i].pass), r.f[i].why);
        }
    }
}

void pitmod::build_guard::step()
{
    std::lock_guard lock(g_mutex);
    if (g_stage == Stage::start)
    {
        GetModuleFileNameW(nullptr, g_path, MAX_PATH);
        const bool read = read_identity(g_path, &g_id);
        uint32_t pe_time = 0, image_size = 0;
        const bool loaded = loaded_header(&pe_time, &image_size);
        if (!read || !g_hasher.open(g_path))
        {
            g_hash_failed = true;
            g_stage = Stage::done;
            pitmod::log::line("Build guard: the game file %ls could not be read", g_path);
        }
        else if (!loaded || pe_time != g_id.pe_time || image_size != g_id.image_size)
        {
            g_hash_failed = true;      // what runs is not this file
            g_hasher.close();
            g_stage = Stage::done;
            pitmod::log::line("Build guard: the running game is not the file %ls (PE time 0x%08X / 0x%08X)", g_path, pe_time, g_id.pe_time);
        }
        else
            g_stage = Stage::hashing;
    }
    else if (g_stage == Stage::hashing)
    {
        bool done = false;
        if (!g_hasher.next(&done, g_id.sha256))
        {
            g_hash_failed = true;
            g_hasher.close();
            g_stage = Stage::done;
            pitmod::log::line("Build guard: reading the game file failed");
        }
        else if (done)
        {
            g_stage = Stage::done;
            const char *why = "";
            g_known = match(g_id, kKnown, kKnownCount, &why);
            pitmod::game_build::select(g_known != nullptr ? g_known->addresses : nullptr);
            g_match_why = why;
            pitmod::log::line("Build guard: game %s, version %s, %llu bytes, PE time 0x%08X, image 0x%X, SHA-256 %s: %s", g_id.exe,
                *g_id.version != '\0' ? g_id.version : "?", static_cast<unsigned long long>(g_id.file_size), g_id.pe_time, g_id.image_size,
                g_id.sha256, g_known != nullptr ? "a known build" : why);
        }
    }
    // The self-check, once the file is known (before anything is hooked: nothing hooks while the mode is "checking").
    if (g_stage == Stage::done && !g_hash_failed && !g_check_started)
    {
        g_check_started = true;
        const ULONGLONG t0 = GetTickCount64();
        g_checker.start(pitmod::self_check::running_game(), pitmod::game_build::kTables, pitmod::game_build::kTableCount);
        g_check_ms = GetTickCount64() - t0;
    }
    else if (g_check_started && !g_checker.done())
    {
        const ULONGLONG t0 = GetTickCount64();
        g_checker.step(4u << 20);           // about 4 MB of the game's code per tick
        g_check_ms += GetTickCount64() - t0;
    }
    if (check_done() && !g_check_logged)
    {
        g_check_logged = true;
        g_checked = g_checker.result().table;
        log_check();
    }
    update_mode();

    const Mode m = g_mode;
    if (m != g_logged_mode && m != Mode::checking)
    {
        pitmod::log::line("Build guard: mode %s (%s)", mode_name(m), g_why);
        g_logged_mode = m;
        log_features("mode changed");
    }
    for (int i = 0; i < kFeatures; ++i)
        if (g_faults.off(static_cast<Feature>(i)) && !g_logged_off[i])
        {
            g_logged_off[i] = true;
            pitmod::log::line("Build guard: %s switched off: %s (%d fault(s)), the rest goes on", feature_name(static_cast<Feature>(i)),
                g_faults.why(static_cast<Feature>(i)), g_faults.count(static_cast<Feature>(i)));
        }
}

void pitmod::build_guard::set_shared_memory_off(bool off) { g_shm_off = off; }
#if PITMOD_DEV
void pitmod::build_guard::set_pretend_unknown(bool on) { g_pretend = on; }   // Testing tab, dev build only
void pitmod::build_guard::set_force_red(bool on) { g_force_red = on; }         // Testing tab, dev build only
#endif
Mode pitmod::build_guard::mode() { return g_mode; }
bool pitmod::build_guard::allows(Feature f)
{
    const Mode m = g_mode;
    if (g_faults.off(f))
        return false;
    if (m == Mode::full)
        return true;
    return m == Mode::unverified && f != Feature::memory_hunt && verdict(f);
}
void pitmod::build_guard::fault(Feature f) { g_faults.fault(f); }
void pitmod::build_guard::disable(Feature f, const char *why) { g_faults.disable(f, why); }
const Identity &pitmod::build_guard::identity() { return g_id; }
const char *pitmod::build_guard::mode_why() { return g_why; }

std::string pitmod::build_guard::feature_state(Feature f, bool *on)
{
    const Mode m = g_mode;
    *on = allows(f);
    if (m == Mode::checking)
        return "waiting: checking the game";
    if (m == Mode::off)
        return "off: shared memory of another version";
    if (g_faults.off(f))
        return std::string("off: ") + g_faults.why(f);
    if (m == Mode::full)
        return "on";
    std::lock_guard lock(g_mutex);
#if PITMOD_DEV
    if (g_force_red)
        return "off: Testing: forced red";
#endif
    if (!check_done())
        return "off: not available on this game version";
    const pitmod::self_check::FeatureResult &r = g_checker.result().f[static_cast<int>(f)];
    if (*on)
        return std::string("on: unverified game version, checks passed (") + r.why + (g_live_ok[static_cast<int>(f)] ? "; live data ok)" : ")");
    return std::string("off: ") + r.why;
}

Light pitmod::build_guard::light(Feature f)
{
    const Mode m = g_mode;
    if (m == Mode::checking)
        return Light::grey;
    if (!allows(f))
        return Light::red;
    return m == Mode::full ? Light::green : Light::orange;
}

void pitmod::build_guard::live(Feature f, bool ok, const char *what)
{
    const int i = static_cast<int>(f);
    if (i < 0 || i >= kFeatures || g_mode != Mode::unverified || !allows(f))
        return;
    std::lock_guard lock(g_mutex);
    if (ok)
    {
        if (!g_live_ok[i])
            pitmod::log::line("Self-check live: %s: ok (%s)", feature_name(f), what);
        g_live_ok[i] = true;
        return;
    }
    std::snprintf(g_live_why[i], sizeof(g_live_why[i]), "unverified game version, live data check failed: %s", what);
    g_faults.disable(f, g_live_why[i]);
    pitmod::log::line("Self-check live: %s: RED (%s)", feature_name(f), what);
}

void pitmod::build_guard::log_features(const char *when)
{
    std::lock_guard lock(g_mutex);
    pitmod::log::line("Build guard (%s): game %s %s, mode %s (%s)", when, g_id.exe, *g_id.version != '\0' ? g_id.version : "?", mode_name(g_mode), g_why);
    for (int i = 0; i < kFeatures; ++i)
    {
#if !PITMOD_DEV
        if (static_cast<Feature>(i) == Feature::memory_hunt || static_cast<Feature>(i) == Feature::other_crews)
            continue;   // not in the release
#endif
        bool on = false;
        const std::string s = feature_state(static_cast<Feature>(i), &on);
        pitmod::log::line("Build guard:   %s: %s", feature_name(static_cast<Feature>(i)), s.c_str());
    }
}

void pitmod::build_guard::force_mode_for_test(Mode m)
{
    std::lock_guard lock(g_mutex);
    g_forced = true;
    g_faults.reset();
    g_mode = m;
    g_why = "set by a test";
}
