// EasyPit: which game build is running, and what the mod may do in it. One place for every feature that reads or writes the
// game's memory or hooks game code (U1/U2/U4 of the update plan, dev notes 2026-12-18; the self-check v0.46.0).
//
// The build is identified once per game start, from the game's own .exe file: file version, PE timestamp, image size, file size and the
// SHA-256 of the whole file. The hash is worked out 2 MB per tick (no thread, no hitch), so for the first half second the mode is
// "checking" and nothing that needs the game's memory starts. Then the self-check (self_check.h) looks for the code of every feature in
// the running game, also on a known build (so "Pretend unknown" can switch at once). Then:
//   Full        GREEN: the build is in the known-builds table: every feature may run, each still checks the game code bytes it uses
//               before it hooks.
//   Unverified  ORANGE: unknown build (a small game patch), or "Pretend this game version is unknown" in the Testing tab, and at least one
//               feature passed the self-check: those features run, labelled "unverified game version, checks passed", with the
//               addresses the self-check found; the others are off (RED). A passed feature still goes RED if a live data check fails
//               (live()). Features that change the stop pass only with byte-identical hooked code (self_check.h).
//   Safe        RED: unknown build and nothing passed (or "Force red" in the Testing tab): only what shared memory gives (fuel bar, laps,
//               our menu with the D-pad and the wheel, the headset panel). No reads or writes of game memory, no hooks of game code or
//               of the game's input, no memory scans. The tyre menu says that the tyre choice is not available.
//   Off         the shared memory is not the version the mod was built for (mVersion != 14) or the mapping is too small: the mod shows
//               nothing.
//
// Every feature that needs the game asks allows(feature). A caught fault while reading the game's memory is reported with fault(): after
// kMaxFaults of them (1 for hooks, 5 for reads) that one feature is off until the game is started again; the others go on.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

#include "game_build.h"

namespace pitmod::build_guard
{
    enum class Mode : uint8_t { checking, full, unverified, safe, off };
    enum class Light : uint8_t { grey, green, orange, red };   // per feature, for the Settings tab

    enum class Feature : uint8_t
    {
        tyre_set,       // game_tyre: hooks the pit menu's update, calls the game's tyre and fuel step functions, reads the pit request
        saved_setups,   // game_tyre clean-up: reads the saved pit setups, removes the mod's copy, puts the contents of a changed one back
        tyre_names,     // tyre_names: reads the game's tyre table to check the tyre numbers by their names (U5)
        crew,           // crew_log: hooks the crew's request function, reads the crew's values (the player's car)
        pit_button,     // crew_log: early release; reads the game's online/offline value
        other_crews,    // crew_log: listens to the computer's crews (read only)
        game_reads,     // game_probe: rain forecast, pit request and crew data of every car (read only)
        memory_hunt,    // mem_hunt: debug scans of the game's memory (read only)
        input_hooks,    // dpad_hook: DirectInput vtables and the game's XInput import (hides presses from the game)
        count
    };
    constexpr int kFeatures = static_cast<int>(Feature::count);

    const char *mode_name(Mode m);
    const char *feature_name(Feature f);
    int max_faults(Feature f);

    struct Identity
    {
        char exe[64] = "";                 // file name, lower case
        char version[32] = "";             // file version, "1.6.9.96"; "" = none
        uint64_t file_size = 0;
        uint32_t pe_time = 0, image_size = 0;
        char sha256[65] = "";              // upper case; "" = not worked out
    };

    struct KnownBuild
    {
        const char *exe, *version;
        uint64_t file_size;
        uint32_t pe_time, image_size;
        const char *sha256;
        const game_build::Addresses *addresses;   // where things are in it; nullptr = none (AMS2.exe: the features stay off)
    };
    extern const KnownBuild kKnown[];
    extern const size_t kKnownCount;

    // Pure, tested offline.
    const KnownBuild *match(const Identity &id, const KnownBuild *table, size_t n, const char **why);
    // checked: the self-check is complete; passed: how many features passed it (both only matter for an unknown build or pretend).
    Mode decide(bool shm_off, bool hashed, const KnownBuild *known, bool pretend_unknown, bool checked = true, int passed = 0);

    // Counts faults per feature. Thread-safe (atomics): fault() is also called from the game's threads.
    class Faults
    {
    public:
        bool fault(Feature f);                    // true = this one switched the feature off
        void disable(Feature f, const char *why); // off at once
        bool off(Feature f) const;
        const char *why(Feature f) const;         // "" while on
        int count(Feature f) const;
        void reset();
    private:
        std::atomic<int> m_count[kFeatures] = {};
        std::atomic<const char *> m_why[kFeatures] = {};   // nullptr = on
    };

    // File identity, without the hash. False if the file can't be read.
    bool read_identity(const wchar_t *path, Identity *id);
    // SHA-256 of a whole file, in one go (tests and tools).
    bool hash_file(const wchar_t *path, char out[65]);

    // Compares n bytes of game memory with what we expect, with a guard: an unreadable address is "not the same".
    bool same_bytes(const void *at, const void *expected, size_t n);

    // Live game, from the logic tick (overlay or our timer thread).
    void begin();                                 // at load: forget everything, start over
    void step();                                  // every tick: goes on with the hash, logs what changed
    void end();                                   // at unload
    void set_shared_memory_off(bool off);         // shared memory of another version, or too small
#if PITMOD_DEV
    void set_pretend_unknown(bool on);            // Testing tab (dev build only): the self-check decides, as on an unknown build
    void set_force_red(bool on);                  // Testing tab (dev build only): every feature fails the self-check
#endif
    Mode mode();
    bool allows(Feature f);
    void fault(Feature f);                        // any thread, also inside an exception filter: no lock, no log
    void disable(Feature f, const char *why);
    const Identity &identity();                   // complete once mode() is no longer checking
    const char *mode_why();                       // why the mode is what it is
    void log_features(const char *when);          // one line per feature
    // For the Settings tab: "on", "on: unverified game version, checks passed (...)", "off: <why>"
    std::string feature_state(Feature f, bool *on);
    Light light(Feature f);
    // A check on live data in an Unverified game (fuel 0 to the tank, tyre names, setup names, offline/online value): a failure turns
    // that feature off (RED) until the game is started again; the first pass is logged. Does nothing in Full or Safe mode.
    void live(Feature f, bool ok, const char *what);

    // Offline tests only: fixes the mode (no game file is checked) and clears the faults.
    void force_mode_for_test(Mode m);
}
