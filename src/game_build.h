// EasyPit: where things are in each game build the mod knows (AMS2AVX.exe only). One table per build; build_guard picks the one of
// the running exe once its SHA-256 matches, and every feature takes its addresses from current(). An unknown build (or AMS2.exe) gets an
// empty table: every code check fails, so nothing is hooked or read even if a feature were asked to start.
//
// 1.6.9.96: dev notes Steps 5, 6, 9, 10 and later. 1.7.0.24: ported on 2026-12-19 by comparing the code of both exes function by function
// (tools/port_diff.py, dev notes "Port to 1.7.0.24"); only addresses moved, plus the struct offsets listed in the table. 1.7.0.25: every
// check and code hash of the 1.7.0.24 table matches the new exe at the same place, and so do the slots, objects and offsets
// (tools/check_table.py, dev notes "Port to 1.7.0.25"). 1.7.1.0: the same code moved, and other weather offsets (tools/build_map.py,
// dev notes "port to AMS2 1.7.1.0").
#pragma once

#include <cstddef>
#include <cstdint>

namespace pitmod::game_build
{
    struct Check            // these bytes must be at rva before anything of the feature is used
    {
        uint32_t rva;
        uint8_t size;
        uint8_t bytes[24];
    };
    struct Range            // FNV-1a of the code from..to
    {
        uint32_t from, to;
        uint64_t hash;
    };

    struct Addresses
    {
        const char *build;

        // crew_log: the crew's request function, found by the game through one pointer.
        uint32_t crew_slot, crew_fn;
        uint32_t drivers_fn;                 // () -> drivers; +0xF40 -> the player's car; its crew number at car +0x1528
        Check crew_checks[4];
        Range button_code[7];                // the crew's function with its table of 48, the functions behind #28..#36, #2, #25, and
                                             // where the game keeps "offline or online": () -> session, its tests for 1 and 2
        uint32_t game_mode;                  // session object + the offline/online int (read only)

        // game_tyre: the pit menu's update (vtable entry 4), the tyre and fuel step functions, the pit request.
        uint32_t update_slot, update_fn, step_fn, mask_fn, fuel_step_fn;
        uint32_t strategy_fn;                // () -> strategies; +0x2B80 = number of the one in use
        uint32_t entry_fn;                   // (drivers, car id, strategy) -> entry; the pit request is at +0x108
        Check tyre_checks[7];
        // Saved pit setups: profile = [profiles_fn() + 0x968], the list at profile + saved_list.
        uint32_t profiles_fn, remove_fn, save_fn, pass_on_fn;
        uint32_t saved_list;
        Check saved_checks[4];

        // game_probe (read only): the objects the getters return, their "lea rax, [object]", and the functions whose layout we rely on.
        uint32_t env, drivers, strategies;
        uint32_t env_lea, drivers_lea, strategies_lea;
        Check probe_checks[7];
        uint32_t car_model;                  // car + this -> model (folder name)
        uint32_t car_fuel;                   // car + this: +0xA20 litres in the tank, +0xB20 capacity

        // tyre_names (read only): the player's tyre family name (char*) and the game's tyre table.
        uint32_t family_ptr, table_ptr;

        // Self-check (v0.46.0): FNV-1a of each whole function the mod hooks or calls (its .pdata entry, tools/fn_hashes.py). Only used
        // when the running build is not in the table: a hooked or called function must be byte-identical to this build's. 0 = not known.
        struct FnHashes
        {
            uint64_t crew, drivers, update, step, fuel_step, mask, strategy, entry, profiles, remove, save, pass_on;
        } fn;

        // game_probe (read only), the weather: offsets in the environment object (types, state, the forecast list, its clock and rate) and
        // in its state (type now, type next, how far between them). The defaults hold for 1.6.9.96 to 1.7.0.25.
        struct Weather
        {
            uint32_t types = 0x448, state = 0x4B10, forecast = 0x11F00, clock = 0x120A4, rate = 0x120A8;
            uint32_t now = 0x4658, next = 0x465C, mix = 0x4660;
        } weather;

        bool known() const { return crew_fn != 0; }
    };

    extern const Addresses k16996;           // AMS2AVX.exe 1.6.9.96
    extern const Addresses k17024;           // AMS2AVX.exe 1.7.0.24
    extern const Addresses k17025;           // AMS2AVX.exe 1.7.0.25 (the same addresses as 1.7.0.24)
    extern const Addresses k1710;            // AMS2AVX.exe 1.7.1.0
    extern const Addresses k1711;            // AMS2AVX.exe 1.7.1.1

    // The tables a self-check may start from, oldest first (k17024 has no function hashes: its exe is gone).
    extern const Addresses *const kTables[];
    extern const size_t kTableCount;

    const Addresses &current();              // the running build's; an empty table (known() false) until build_guard found it
    void select(const Addresses *a);         // build_guard, once the build is known; nullptr = none (also offline tests)
}
