#include "monitor.h"

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#include <reshade.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "after_stop.h"
#include "binds_draw.h"
#include "crew_log.h"
#include "dpad_hook.h"
#include "build_guard.h"
#include "dpad_input.h"
#include "fuel_bar.h"
#include "fuel_bar_draw.h"
#include "game_probe.h"
#include "game_tyre.h"
#include "input_probe.h"
#include "rain_forecast.h"
#include "rear_tyres.h"
#include "damage_draw.h"
#include "damage_log.h"
#include "pit_signals.h"
#include "layout_edit.h"
#include "log.h"
#include "names.h"
#include "session_guard.h"
#include "shm_note.h"
#include "shm_reader.h"
#include "tyre_menu.h"
#include "tyre_menu_draw.h"
#include "tab_draw.h"
#include "fuel_request.h"
#include "tyre_names.h"
#include "vr_draw.h"
#include "vr_setup.h"
#include "wheel_layout.h"
#if PITMOD_DEV   // testing features, not in the release
#include "mem_hunt.h"
#include "pit_shots.h"
#include "recorder.h"
#include "shot_camera.h"
#endif
#include "vr_panel.h"   // v0.38.0: the headset panel is in the release too (Experimental, off by default)

namespace
{
    constexpr const char *kSection = "EasyPit";
    constexpr const char *kOldSection = "AMS2PitMod";   // v0.49.0: the add-on's name before EasyPit

    // v0.49.0: the settings were in [AMS2PitMod]. Once, copy every key of that section that [EasyPit] does not have yet; the old
    // section stays (harmless, an older version still reads it). The keys come from ReShade.ini next to the game exe; the values go
    // through ReShade's own config calls.
    void migrate_old_section()
    {
        int done = 0;
        if (reshade::get_config_value(nullptr, kSection, "MigratedFromAMS2PitMod", done) && done != 0)
            return;
        wchar_t exe[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0)
            return;
        std::wstring ini = exe;
        ini = ini.substr(0, ini.find_last_of(L"\\/") + 1) + L"ReShade.ini";
        std::ifstream in(ini, std::ios::binary);
        if (!in)
            return;
        auto trim = [](std::string t) {
            const size_t a = t.find_first_not_of(" \t\r\n");
            const size_t b = t.find_last_not_of(" \t\r\n");
            return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
        };
        bool inside = false, found = false;
        int copied = 0;
        std::string line;
        while (std::getline(in, line))
        {
            line = trim(line);
            if (!line.empty() && line[0] == '[')
            {
                inside = line == std::string("[") + kOldSection + "]";
                found = found || inside;
                continue;
            }
            const size_t eq = line.find('=');
            if (!inside || eq == std::string::npos || eq == 0)
                continue;
            const std::string key = trim(line.substr(0, eq));
            size_t n = 0;
            if (key.empty() || reshade::get_config_value(nullptr, kSection, key.c_str(), nullptr, &n))
                continue;   // [EasyPit] has it already
            std::string value(4096, '\0');
            n = value.size() - 1;
            if (!reshade::get_config_value(nullptr, kOldSection, key.c_str(), value.data(), &n))
                continue;
            value.resize(std::min(n, value.size() - 1));   // a list (a value with commas) comes as elements, each ended by '\0'
            reshade::set_config_value(nullptr, kSection, key.c_str(), value.data(), value.size());
            ++copied;
        }
        if (!found)
            return;
        reshade::set_config_value(nullptr, kSection, "MigratedFromAMS2PitMod", 1);
        pitmod::log::line("Settings: %d values copied once from ReShade.ini [%s] to [%s] (the old section stays)", copied, kOldSection, kSection);
    }

    // The release has only the player's options. A testing option is a constant there (false, or true where the test passed and it
    // became the release default), so its code and texts are not compiled in; the dev build reads all of them from ReShade.ini.
    struct Settings
    {
#if PITMOD_DEV
        bool show_panel = true;
        bool show_dpad_panel = true;
        bool record = true;
        unsigned int dpad_debounce_ms = static_cast<unsigned int>(pitmod::DPadInput::kDefaultDebounceMs);
        bool probe = false;                  // Steps 9/10: read-only test logger, off unless the driver turns it on
        bool pretend_unknown = false;        // Testing: act as on an unknown game version (the self-check decides: orange or red)
        bool force_red = false;              // Testing: every feature fails the self-check (red, as the old Safe mode)
        bool fuel_choice = false;            // with set_fuel: the menu asks how much fuel after the tyre; only for testing since the pit button
        bool crew_log = false;               // Step 10: listen to the pit crew; a test, off unless the driver turns it on
        bool clean_setups = false;           // remove the saved pit setup our own change adds; off until tested in the game
        bool protect_setups = false;         // and put back a saved setup our change wrote into; off until tested in the game
        bool leave_early_race = false;       // the same in single-player races; needs leave_early; off until tested in the game
        bool leave_early = false;            // Step 10: the pit button stops the fuel and lets the car go; off until tested in the game
        bool no_tyre_default = false;        // a new pit request starts with no tyre change; off until tested in the game
        bool compound_layout = false;        // only the car's own tyres in the menu, in places that fit their number; off until tested in the game
        bool all_crews = true;               // one log line per pit stop of the computer's cars (read only); on until the crews are known
        bool shots = false;                  // pictures during a pit stop, for checking a test; off unless the driver turns it on
        bool dpad_filter = false;            // the game does not see the D-pad while our menu is open; off until tested in the game
        bool log_presses = false;            // every press on a wheel, gamepad or button box goes to the log (read only)
        bool damage_log = true;              // v0.47.0, test D0b: damage around pit stops and next to the crew's repair requests (read only)
        bool pit_signals = false;            // v1.1.5, test PL1: what the game knows on the way into the pits (read only)
        bool set_tyre = true;                // Step 6: a confirmed tyre is set in the game
        bool wait_for_crew = true;           // v0.35.0: after a press the car never goes sooner than the crew alone would let it (crew_stop.h)
        bool crew_finish = true;             // v0.37.0: a press ends the crew's own fuel count, the crew finishes the stop (fuel_count.h)
#else
        static constexpr bool show_panel = false, show_dpad_panel = false, record = false, probe = false, pretend_unknown = false, force_red = false,
            fuel_choice = false, crew_log = false, all_crews = false, shots = false, log_presses = false, damage_log = false, pit_signals = false;
        static constexpr unsigned int dpad_debounce_ms = static_cast<unsigned int>(pitmod::DPadInput::kDefaultDebounceMs);
        // Tested in the game and passed: always on in the release.
        static constexpr bool clean_setups = true, protect_setups = true, leave_early = true, leave_early_race = true, no_tyre_default = true,
            compound_layout = true, dpad_filter = true;
        // v1.1.15: no longer options for players; SetTyre, WaitForCrew and CrewFinish in ReShade.ini are not read.
        static constexpr bool set_tyre = true, wait_for_crew = true, crew_finish = true;
#endif
        bool tyre_menu = true;
        bool fuel_bar = true;                // Step 8: big fuel bar in the box
        unsigned int fuel_bar_bottom_px = pitmod::fuel_bar_draw::kBottomPx;   // only until the bar is moved in the edit mode
        pitmod::layout::Element fuel_bar_at{.alpha = pitmod::fuel_bar_draw::kAlpha};
        pitmod::layout::Element damage_at{.alpha = pitmod::damage_draw::kBoxAlpha};   // v1.1.0: the repair box
        pitmod::layout::Element menu_at{.alpha = pitmod::tyre_menu_draw::kAlpha};
        pitmod::layout::Grid grid;           // v1.1.14: of the edit mode on the flat screen (ini ScreenGrid, ScreenGridPx)
        float rain_minute = 0.0f;            // race minute when rain is expected, typed in by the driver, used if the forecast can't be read; 0 = off
        bool rain_forecast = true;           // Step 9: rain marker from the game's forecast (read only)
        float cooldown_laps = 1.0f;          // laps of fuel to have left at the finish
        bool fuel_margin = true;             // v1.1.16: the safety margin on top of the fuel needed (fuel_model.h); the driver may turn it off
        bool aim_for_rain = false;           // the zones and texts of the bar are for reaching the rain, not the finish
        bool set_fuel = true;                // a pit request sets the litres to add, with or without a tyre pick (v0.38.0: on by default, an ini value wins)
        pitmod::repair::Settings repair;     // v1.1.0, Damage tab: repairs ON / OFF (default), or by custom limits (repair_control.h)
        bool repair_box_always = false;      // v1.1.18: the repair box stays on the screen while driving, not only for a stop (ini RepairBoxAlways)
        int repair_box_show = pitmod::repair::kShowAlways;   // v1.1.18, with Always: the stop of the slider "Show for" (ini RepairBoxShowFor, seconds, 0 = always)
        bool wheel_input = true;             // the buttons in g_binds count; off: only the D-pad moves our menu
        bool hide_wheel_buttons = true;      // the game does not see the buttons and keys that move our menu while it is open
        unsigned int menu_bottom_px = pitmod::tyre_menu_draw::kBottomPx;      // the same for the tyre menu
        bool vr_panel = false;               // the bar, the menu and the repair box in the headset (EasyPitVR.dll), off by default
        pitmod::vr_draw::State vr;           // v1.1.11, VR tab: where each of them is in the headset, and the grid of its pictures
        // v0.38.0/v0.39.0, work in progress: the driver's own tyre layout (cross, row, 2 + 2, all 6, custom), off by default.
        bool custom_layout = false;
        pitmod::TyreLayout tyre_layout;
        bool double_press = true;            // v0.39.0: the first press highlights, the same again picks; off: one press picks
        bool rotary = false;                 // v0.43.0: the Controls tab shows Move left / Move right / Confirm instead of the cross (ini InputMode = 1)
    };

    constexpr const char *kCustomKeys[pitmod::kDPadDirCount] = {"TyreLayoutUp", "TyreLayoutDown", "TyreLayoutLeft", "TyreLayoutRight"};

    // The fields whose changes we log (and record immediately).
    struct Watched
    {
        unsigned int game = ~0u, session = ~0u, race = ~0u, pit_mode = ~0u, pit_schedule = ~0u;
        unsigned int dpad = ~0u, joypad0 = ~0u, laps_completed = ~0u;
        char compound[ams2::TYRE_COMPOUND_NAME_LENGTH_MAX] = {};
        char car[ams2::STRING_LENGTH_MAX] = {};
    };

    pitmod::ShmReader *g_reader = nullptr;
    pitmod::SessionGuard g_guard;
#if PITMOD_DEV
    pitmod::Recorder g_recorder;
#endif
    Settings g_settings;

    // v0.39.0: TyreLayoutPreset = Cross, Row, TwoTwo, Six or Custom; TyreLayoutBoxes = "Medium 1 0 Up; Soft 2 1 Right; ...".
    // Without TyreLayoutPreset (v0.38.0): the cross with TyreLayoutUp / Down / Left / Right.
    void load_tyre_layout()
    {
        using pitmod::TyreLayout;
        char text[512] = {};
        size_t size = sizeof(text) - 1;
        pitmod::LayoutPreset preset = pitmod::LayoutPreset::cross;
        if (!reshade::get_config_value(nullptr, kSection, "TyreLayoutPreset", text, &size) || text[0] == '\0')
        {
            pitmod::MenuOption at[pitmod::kDPadDirCount] = {pitmod::MenuOption::medium, pitmod::MenuOption::wet_entry, pitmod::MenuOption::hard, pitmod::MenuOption::soft};
            for (int i = 0; i < pitmod::kDPadDirCount; ++i)
            {
                char word[32] = {};
                size_t n = sizeof(word) - 1;
                if (reshade::get_config_value(nullptr, kSection, kCustomKeys[i], word, &n) && word[0] != '\0' && !pitmod::TyreMenu::custom_from_key(word, &at[i]))
                    pitmod::log::line("Settings: ReShade.ini %s \"%s\" is not used (Medium, Hard, Soft, WetMenu, Intermediate, Wet, Extreme or None)", kCustomKeys[i], word);
            }
            g_settings.tyre_layout = TyreLayout::cross(at);
            return;
        }
        if (!pitmod::layout_preset_from_key(text, &preset))
            pitmod::log::line("Settings: ReShade.ini TyreLayoutPreset \"%s\" is not used (Cross, Row, TwoTwo, Six or Custom)", text);
        TyreLayout l = TyreLayout::make(preset);
        size = sizeof(text) - 1;
        std::memset(text, 0, sizeof(text));
        TyreLayout stored = l;
        if (preset != pitmod::LayoutPreset::row && reshade::get_config_value(nullptr, kSection, "TyreLayoutBoxes", text, &size) && text[0] != '\0')
        {
            if (!stored.set_text(text))
                pitmod::log::line("Settings: ReShade.ini TyreLayoutBoxes \"%s\" is not used, the preset's boxes are", text);
            else if (preset == pitmod::LayoutPreset::custom)
            {
                stored.preset = preset;
                l = stored;
            }
            else if (stored.count == l.count)
                for (int i = 0; i < l.count; ++i)             // a preset keeps its places, the tyres and directions are the driver's
                {
                    l.box[i].option = stored.box[i].option;
                    l.box[i].dir = stored.box[i].dir;
                }
        }
        g_settings.tyre_layout = l;
    }

    void save_tyre_layout(const char *what)
    {
        const pitmod::TyreLayout &l = g_settings.tyre_layout;
        reshade::set_config_value(nullptr, kSection, "TyreLayoutPreset", pitmod::layout_preset_key(l.preset));
        reshade::set_config_value(nullptr, kSection, "TyreLayoutBoxes", l.text().c_str());
        pitmod::log::line("Own tyre layout %s: %s, %s", what, pitmod::layout_preset_key(l.preset), l.text().c_str());
    }

    Watched g_prev;
    pitmod::ShmNote g_shm_note;
    pitmod::ShmReader::Status g_prev_status = pitmod::ShmReader::Status::no_map;

    // Step 3: wheel D-pad presses from mDPad; the test panel shows every press.
    // Step 4: presses go to the tyre menu only while it is open and the game is INGAME_PLAYING with the guard active.
    pitmod::DPadInput g_dpad;
    pitmod::TyreMenu g_menu;
    ULONGLONG g_dpad_last_press_ms = 0;

    // Step 6: the tyre setter. g_tyre_sent: the last confirm was sent to the game (else it was a preview).
    pitmod::game_tyre::Snapshot g_tyre;
    pitmod::game_tyre::Status g_tyre_logged = pitmod::game_tyre::Status::idle;   // last status written to the log
    uint32_t g_saved_logged = 0;
    pitmod::game_tyre::Status g_pit_fuel_logged = pitmod::game_tyre::Status::idle;
    bool g_tyre_install_failed = false;
    bool g_tyre_sent = false;
    bool g_editing = false;              // the layout is being edited: sample content, and the mouse moves the elements
    bool g_edit_damage_only = false;     // v1.1.12: from the Damage tab, only its box; else (Layout tab) all three
    bool g_no_tyre_due = false;          // a new pit request: "no tyre change" still has to go to the game
    // v0.49.1, after a stop (update_after_stop):
    pitmod::AfterStop g_after_stop;
    int g_tyre_before_ours = -1;   // the game's tyre before our first change since the last stop, -1 = no change of ours yet
    int g_tyre_ours = -1;          // the tyre our last change left
    bool g_restoring = false;      // the change in flight is the put-back itself: not one of ours to undo
#if PITMOD_DEV
    float g_debug_panel_bottom = 0.0f;   // y below the debug panel, so the D-pad panel sits under it
#endif

    // Step 7/8: fuel model and in-box bar.
    pitmod::FuelModel g_fuel;
    pitmod::FuelBar g_fuel_bar;
    pitmod::RainForecast g_rain;         // Step 9
    ULONGLONG g_rain_at = 0;
    uint32_t g_fuel_lap = 0;
    char g_fuel_car[ams2::STRING_LENGTH_MAX] = {};

    // fuel_model.cpp, fuel_bar.cpp and the recordings use these numbers.
    static_assert(ams2::GAME_INGAME_PLAYING == 2 && ams2::SESSION_RACE == 5 && ams2::RACESTATE_RACING == 2 && ams2::PIT_MODE_NONE == 0 &&
        ams2::PIT_MODE_IN_PIT == 2 && ams2::FLAG_COLOUR_RED == 5 && ams2::FLAG_COLOUR_DOUBLE_YELLOW == 7);

    // Recorder debounce: when leaving a session the game flips between an empty and a full
    // session several times within a few ms (test 2026-12-11). The recorder only starts or stops
    // once the guard has kept the same decision for kGuardStableMs.
    constexpr ULONGLONG kGuardStableMs = 1000;
    ULONGLONG g_guard_since_ms = 0;
    bool g_guard_last_active = false;

    // Strings from shared memory are not guaranteed to be terminated.
    template <size_t N>
    void copy_str(char (&dst)[N], const char *src)
    {
        std::memcpy(dst, src, N);
        dst[N - 1] = '\0';
    }

    float fuel_litres(const ams2::SharedMemory &sm) { return sm.mFuelLevel * sm.mFuelCapacity; }

    const ams2::ParticipantInfo *viewed(const ams2::SharedMemory &sm)
    {
        const int i = sm.mViewedParticipantIndex;
        return (i >= 0 && i < ams2::STORED_PARTICIPANTS_MAX) ? &sm.mParticipantInfo[i] : nullptr;
    }

    const char *status_name(pitmod::ShmReader::Status s)
    {
        switch (s)
        {
        case pitmod::ShmReader::Status::no_map: return "not available";
        case pitmod::ShmReader::Status::version_mismatch: return "wrong version";
        case pitmod::ShmReader::Status::torn: return "torn read (kept last)";
        case pitmod::ShmReader::Status::ok: return "ok";
        }
        return "?";
    }

#if PITMOD_DEV
    // To learn which button the player has for something in the game: what is held at the moment the game reacts. Only a log line.
    void log_held(const ams2::SharedMemory &sm, const char *what)
    {
        if (g_guard.active())
            pitmod::log::line("Input: %s, mJoyPad0 0x%X, mDPad 0x%X, held: %s", what, sm.mJoyPad0, sm.mDPad, pitmod::input_probe::held_line(GetTickCount64()).c_str());
    }

#endif

    // Returns true if anything watched changed (the recorder then writes a record right away). The release only logs a new car.
    bool log_changes(const ams2::SharedMemory &sm)
    {
        bool changed = false;
#if PITMOD_DEV
        const auto *p = viewed(sm);
        const unsigned int laps = p ? p->mLapsCompleted : 0;
        const float fuel = fuel_litres(sm);

        auto check = [&](unsigned int &prev, unsigned int now, const char *what, const char *(*name)(unsigned int)) {
            if (prev == now)
                return;
            if (name != nullptr)
                pitmod::log::line("%s: %s -> %s  (fuel %.2f L, laps %u)", what, prev == ~0u ? "-" : name(prev), name(now), fuel, laps);
            else
                pitmod::log::line("%s: 0x%X -> 0x%X", what, prev == ~0u ? 0u : prev, now);
            prev = now;
            changed = true;
        };
        if (sm.mPitSchedule == ams2::PIT_SCHEDULE_PLAYER_REQUESTED && g_prev.pit_schedule != ~0u && g_prev.pit_schedule != sm.mPitSchedule)
            log_held(sm, "pit request turned on");
        // The game does not say whether its pit menu is open, so every new D-pad direction while driving.
        if (g_prev.dpad != ~0u && (sm.mDPad & ~g_prev.dpad & pitmod::kDPadMask) != 0 && sm.mGameState == ams2::GAME_INGAME_PLAYING)
            log_held(sm, "the game sees the D-pad");
        check(g_prev.game, sm.mGameState, "Game state", pitmod::names::game_state);
        check(g_prev.session, sm.mSessionState, "Session", pitmod::names::session_state);
        check(g_prev.race, sm.mRaceState, "Race state", pitmod::names::race_state);
        check(g_prev.pit_mode, sm.mPitMode, "Pit mode", pitmod::names::pit_mode);
        check(g_prev.pit_schedule, sm.mPitSchedule, "Pit schedule", pitmod::names::pit_schedule);
        check(g_prev.dpad, sm.mDPad, "mDPad", nullptr);
        check(g_prev.joypad0, sm.mJoyPad0, "mJoyPad0", nullptr);

        if (laps != g_prev.laps_completed)
        {
            if (g_prev.laps_completed != ~0u)
                pitmod::log::line("Laps completed: %u -> %u  (fuel %.2f L, last lap %.3f s, time left raw %.1f)",
                    g_prev.laps_completed, laps, fuel, sm.mLastLapTime, sm.mEventTimeRemaining);
            g_prev.laps_completed = laps;
            changed = true;
        }
#endif

#if PITMOD_DEV
        char compound[sizeof(g_prev.compound)];
        copy_str(compound, sm.mTyreCompound[0]);
        if (std::strcmp(compound, g_prev.compound) != 0)
        {
            char fr[sizeof(compound)], rl[sizeof(compound)], rr[sizeof(compound)];
            copy_str(fr, sm.mTyreCompound[1]);
            copy_str(rl, sm.mTyreCompound[2]);
            copy_str(rr, sm.mTyreCompound[3]);
            pitmod::log::line("Tyre compound: '%s' -> FL '%s' FR '%s' RL '%s' RR '%s'", g_prev.compound, compound, fr, rl, rr);
            std::memcpy(g_prev.compound, compound, sizeof(compound));
            changed = true;
        }
#endif

        char car[sizeof(g_prev.car)];
        copy_str(car, sm.mCarName);
        if (std::strcmp(car, g_prev.car) != 0)
        {
            char track[ams2::STRING_LENGTH_MAX], variation[ams2::STRING_LENGTH_MAX];
            copy_str(track, sm.mTrackLocation);
            copy_str(variation, sm.mTrackVariation);
            pitmod::log::line("Car '%s' at '%s' / '%s': fuel capacity %.1f L, laps in event %u, session %.0f s = %.1f min (+%d laps), participants %d",
                car, track, variation, sm.mFuelCapacity, sm.mLapsInEvent, sm.mSessionDuration, sm.mSessionDuration / 60.0f, sm.mSessionAdditionalLaps,
                sm.mNumParticipants);
            std::memcpy(g_prev.car, car, sizeof(car));
            changed = true;
        }
        return changed;
    }

    void format_time(char *buf, size_t n, float seconds)
    {
        if (!(seconds >= 0.0f))
        {
            std::snprintf(buf, n, "-");
            return;
        }
        const int s = static_cast<int>(seconds);
        std::snprintf(buf, n, "%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    }

    const char *tyre_status_text()
    {
        if (!g_tyre_sent)
            return "preview only";
        switch (g_tyre.status)
        {
        case pitmod::game_tyre::Status::pending: return "setting it...";
        case pitmod::game_tyre::Status::ok:
            return "set in the game";
        case pitmod::game_tyre::Status::failed: return g_tyre.error;
        case pitmod::game_tyre::Status::idle: break;
        }
        return "-";
    }

    // Under "... set" in the tyre menu.
    const char *fuel_note()
    {
        static char text[48];
        switch (g_tyre.fuel_status)
        {
        case pitmod::game_tyre::Status::pending: return "Setting the fuel...";
        case pitmod::game_tyre::Status::ok:
            std::snprintf(text, sizeof(text), g_tyre.fuel_target > 0 ? "Fuel: +%d L at the stop" : "Fuel: enough, none added", g_tyre.fuel_target);
            return text;
        case pitmod::game_tyre::Status::failed: return "CHECK THE FUEL in the game's menu";
        case pitmod::game_tyre::Status::idle: break;
        }
        return "For the next pit stop";
    }

    bool g_tyre_names_bad = false;   // the game's tyre numbers don't match their names for this car (tyre_names.h)

    // The driver wants tyres set in the game, but this game version (or this car) does not allow it.
    bool tyre_unavailable()
    {
        namespace bg = pitmod::build_guard;
        return g_settings.set_tyre && ((bg::mode() != bg::Mode::checking && !bg::allows(bg::Feature::tyre_set)) || g_tyre_names_bad);
    }

    pitmod::tyre_menu_draw::Result tyre_result()
    {
        using R = pitmod::tyre_menu_draw::Result;
        if (tyre_unavailable())
            return R::unavailable;
        if (!g_tyre_sent)
            return R::preview;
        if (g_menu.fuel_picked() && g_tyre.status == pitmod::game_tyre::Status::ok)
            return g_tyre.fuel_status == pitmod::game_tyre::Status::ok ? R::ok : g_tyre.fuel_status == pitmod::game_tyre::Status::failed ? R::failed : R::pending;
        switch (g_tyre.status)
        {
        case pitmod::game_tyre::Status::ok: return R::ok;
        case pitmod::game_tyre::Status::failed: return R::failed;
        default: return R::pending;
        }
    }

#if PITMOD_DEV
    void draw_panel(const ams2::SharedMemory *sm)
    {
        const ImGuiIO &io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(16.0f, io.DisplaySize.y * 0.25f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.65f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (!ImGui::Begin("##ams2pitmod_debug", nullptr, flags))
        {
            ImGui::End();
            return;
        }

        ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "PitMod v%s debug", AMS2PITMOD_VERSION);
        ImGui::Text("Shared memory: %s  (ok %llu, torn %llu)", status_name(g_reader->last_status()),
            static_cast<unsigned long long>(g_reader->reads_ok()), static_cast<unsigned long long>(g_reader->reads_torn()));
        if (g_guard.active())
            ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "Guard: ACTIVE (%s)", g_guard.reason());
        else
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "Guard: passive (%s)", g_guard.reason());

        if (sm != nullptr)
        {
            ImGui::Separator();
            ImGui::Text("Game %s | Session %s | Race %s", pitmod::names::game_state(sm->mGameState),
                pitmod::names::session_state(sm->mSessionState), pitmod::names::race_state(sm->mRaceState));
            ImGui::Text("Pit mode: %s", pitmod::names::pit_mode(sm->mPitMode));
            ImGui::Text("Pit schedule: %s", pitmod::names::pit_schedule(sm->mPitSchedule));
            ImGui::Text("Fuel: %.2f L of %.1f L (%.1f%%)", fuel_litres(*sm), sm->mFuelCapacity, sm->mFuelLevel * 100.0f);

            const auto *p = viewed(*sm);
            ImGui::Text("Laps: completed %u, current %u, in event %u", p ? p->mLapsCompleted : 0u, p ? p->mCurrentLap : 0u,
                sm->mLapsInEvent);
            char left[32];
            format_time(left, sizeof(left), sm->mEventTimeRemaining);
            ImGui::Text("Time left: %s (raw %.1f) | session %.0f min +%d laps", left, sm->mEventTimeRemaining,
                sm->mSessionDuration, sm->mSessionAdditionalLaps);

            char c[4][ams2::TYRE_COMPOUND_NAME_LENGTH_MAX];
            for (int i = 0; i < 4; ++i)
                copy_str(c[i], sm->mTyreCompound[i]);
            if (std::strcmp(c[0], c[1]) == 0 && std::strcmp(c[0], c[2]) == 0 && std::strcmp(c[0], c[3]) == 0)
                ImGui::Text("Compound: %s", c[0]);
            else
                ImGui::Text("Compound: %s / %s / %s / %s", c[0], c[1], c[2], c[3]);
            ImGui::Text("mDPad 0x%04X | mJoyPad0 0x%08X", sm->mDPad, sm->mJoyPad0);
        }
        const auto fuel = g_fuel.outlook();
        ImGui::Text("Fuel use: %.2f L/lap (%s, %zu clean laps) | lasts %.1f laps", fuel.per_lap, pitmod::fuel_quality_name(fuel.quality), g_fuel.clean_laps(), fuel.laps);
        if (fuel.has_target)
            ImGui::Text("To the finish: %.1f laps, %.1f L, %s", fuel.target_laps, fuel.needed, pitmod::fuel_zone_name(fuel.zone));
        ImGui::Text("Tyre menu: %s | highlight %s | armed %s", pitmod::menu_state_name(g_menu.state()),
            pitmod::menu_option_name(g_menu.highlighted()), g_menu.armed() ? "yes" : "no");
        if (g_menu.has_confirmed())
            ImGui::Text("Last confirmed: %s (%s)", pitmod::compound_name(g_menu.confirmed()), tyre_status_text());
        if (g_tyre.mask_known)
            ImGui::Text("Game tyre: %s | car's tyre list 0x%X", pitmod::game_tyre::tyre_name(g_tyre.current), g_tyre.mask);
        else
            ImGui::TextDisabled("Game tyre: %s", pitmod::game_tyre::installed() ? "not read yet" : "not connected");

        ImGui::Separator();
        if (g_recorder.recording())
            ImGui::Text("Recording %s: %llu rec, %.1f MB", g_recorder.file_name().c_str(),
                static_cast<unsigned long long>(g_recorder.records()), static_cast<double>(g_recorder.bytes()) / (1024.0 * 1024.0));
        else
            ImGui::TextDisabled("Recorder: %s", g_settings.record ? "waiting for an active session" : "off");
        g_debug_panel_bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
        ImGui::End();
    }

    // Step 3 test panel: last direction, per-direction press counters and the raw mDPad value.
    void draw_dpad_panel()
    {
        const ImGuiIO &io = ImGui::GetIO();
        const float y = g_settings.show_panel && g_debug_panel_bottom > 0.0f ? g_debug_panel_bottom + 8.0f : io.DisplaySize.y * 0.25f;
        ImGui::SetNextWindowPos(ImVec2(16.0f, y), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.65f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (!ImGui::Begin("##ams2pitmod_dpad", nullptr, flags))
        {
            ImGui::End();
            return;
        }

        ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "D-pad test");
        if (g_dpad.has_last_press())
        {
            const double ago = static_cast<double>(GetTickCount64() - g_dpad_last_press_ms) / 1000.0;
            // Highlight the last direction for half a second after the press.
            const ImVec4 col = ago < 0.5 ? ImVec4(1.0f, 0.9f, 0.3f, 1.0f) : ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
            ImGui::TextColored(col, "Last: %s  (%.1f s ago)", pitmod::dpad_dir_name(g_dpad.last_press()), ago);
        }
        else
        {
            ImGui::TextDisabled("Last: none yet");
        }
        ImGui::Text("Up %llu | Down %llu | Left %llu | Right %llu",
            static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::up)),
            static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::down)),
            static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::left)),
            static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::right)));
        ImGui::Text("mDPad raw 0x%04X | bounces ignored %llu | debounce %llu ms", g_dpad.last_raw(),
            static_cast<unsigned long long>(g_dpad.bounces_ignored()), static_cast<unsigned long long>(g_dpad.debounce_ms()));
        ImGui::TextDisabled("Menu consuming: %s", g_dpad.consuming() ? "yes" : "no (the game sees the D-pad)");
        ImGui::End();
    }
#endif

    float rain_minute();

    // Sends the tyre (the game's number), with the fuel if litres >= 0, to the game.
    void send_to_game(int tyre, int litres)
    {
        g_restoring = false;   // a new change: the put-back (if one was in flight) is replaced
        g_tyre_sent = pitmod::game_tyre::installed() && !g_tyre_names_bad;
        if (!g_tyre_sent)
            return;
        pitmod::game_tyre::setter().request_set(tyre, GetTickCount64(), litres);
        g_pit_fuel_logged = litres >= 0 ? pitmod::game_tyre::Status::pending : pitmod::game_tyre::Status::idle;
        g_tyre.fuel_status = g_pit_fuel_logged;
        g_tyre_logged = pitmod::game_tyre::Status::pending;
        g_tyre.status = pitmod::game_tyre::Status::pending;   // not the previous result, until the next poll
    }

    pitmod::FuelRequest g_fuel_request;

    void send_pick(pitmod::Compound tyre, int litres)
    {
        if (!g_settings.set_tyre)      // dev: only a preview; the game may still be connected for the fuel
        {
            g_tyre_sent = false;
            return;
        }
        send_to_game(pitmod::game_tyre::to_game(tyre), litres);
        if (g_tyre_sent && litres >= 0)
            g_fuel_request.sent();
    }

    // The fuel that goes with a tyre, or with no tyre: to the finish, or -1 = leave it alone.
    int fuel_with_tyre() { return g_settings.set_fuel ? g_fuel.pit_litres() : -1; }
    void log_fuel_request(int litres)
    {
        if (!g_tyre_sent || litres < 0)
            return;
        const auto o = g_fuel.outlook();
        pitmod::log::line("Set fuel: asking for %d L, finish in %.1f laps at %.2f L/lap (%s) needs %.1f L, aiming for %.1f L in the tank", litres,
            o.target_laps, o.per_lap, pitmod::fuel_quality_name(o.quality), o.needed, g_fuel.pit_target());
    }

    // "Each pit request starts with no tyre change": done once per request, as soon as the game's pit menu is connected. Nobody
    // picked anything here, so it is only done if the driver's saved pit setups are protected.
    void update_no_tyre(const ams2::SharedMemory &sm)
    {
        namespace gt = pitmod::game_tyre;
        if (!g_no_tyre_due || !g_menu.consuming() || !gt::installed())
            return;
        g_no_tyre_due = false;
#if PITMOD_DEV
        if (!g_settings.no_tyre_default || !g_settings.set_tyre)
            return;
#endif
        const char *why = sm.mPitMode == ams2::PIT_MODE_IN_PIT ? "the car is already in the box" :
            !gt::saved_known() || !gt::setter().cleanup_works() ? "the saved pit setups can't be protected" : "";
        if (*why != '\0')
        {
            pitmod::log::line("No tyre change: NOT set: %s", why);
            return;
        }
        const int litres = fuel_with_tyre();
        send_to_game(gt::tyre_none, litres);
        log_fuel_request(litres);
        pitmod::log::line("No tyre change: new pit request, None sent to the game%s", litres >= 0 ? " with the fuel" : ", fuel left as it is");
    }

    // v1.1.15: "Stop fuelling automatically" on its own: with the tyre menu off (or nothing that sends "no tyre change" above) the litres
    // go to the game with the tyre that is already in its pit plan. A later tyre pick still replaces both.
    void update_fuel_request(const ams2::SharedMemory &sm)
    {
        namespace gt = pitmod::game_tyre;
        const bool with_none = g_settings.tyre_menu && g_settings.set_tyre && g_settings.no_tyre_default;
        pitmod::FuelRequest::Inputs in;
        in.active = g_settings.set_fuel && !with_none && g_guard.active();
        in.ready = gt::installed();
        in.playing = sm.mGameState == ams2::GAME_INGAME_PLAYING;
        in.requested = sm.mPitSchedule == ams2::PIT_SCHEDULE_PLAYER_REQUESTED;
        in.no_request = sm.mPitSchedule == ams2::PIT_SCHEDULE_NONE || sm.mGameState == ams2::GAME_INGAME_RESTARTING || !g_guard.active();
        in.in_box = sm.mPitMode == ams2::PIT_MODE_IN_PIT;
        in.leaving = sm.mPitMode == ams2::PIT_MODE_DRIVING_OUT_OF_PITS;
        in.litres = fuel_with_tyre();
        if (!g_fuel_request.update(in))
            return;
        const char *why = !gt::saved_known() || !gt::setter().cleanup_works() || !(g_settings.protect_setups || g_settings.no_tyre_default)
            ? "the saved pit setups can't be protected" : g_tyre_names_bad ? "the tyre numbers don't match their names for this car" : "";
        if (*why != '\0')
        {
            pitmod::log::line("Fuel only: NOT set: %s", why);
            return;
        }
        send_to_game(gt::tyre_keep, in.litres);
        log_fuel_request(in.litres);
        pitmod::log::line("Fuel only: new pit request, the fuel sent to the game, the tyre in its pit plan stays");
    }

    // v0.49.1 (after_stop.h): after every stop the tyre in the game's pit plan goes back to what it was before the mod's first
    // change since the last stop (usually "no tyre change"), so a later stop without a pit request (a drive-in after a crash) does
    // not fit the last pick again. The mod changed nothing: left alone. The saved pit setups are protected as for every change
    // (the call writes into the active saved setup, which is put back as it was), so the mod never leaves a setup of its own behind
    // and the player's own setups, with whatever tyre they hold, stay as they are.

    // From update_game_tyre, on every result of a change: remembers what to put back.
    void note_tyre_result(const pitmod::game_tyre::Snapshot &t)
    {
        namespace gt = pitmod::game_tyre;
        if (g_restoring)
        {
            g_restoring = false;
            if (t.status == gt::Status::ok)
                g_tyre_before_ours = g_tyre_ours = -1;
            return;
        }
        if (t.status != gt::Status::ok)
            return;
        if (g_tyre_before_ours < 0 && t.before >= 0)
            g_tyre_before_ours = t.before;
        g_tyre_ours = t.after;
    }

    void update_after_stop(const ams2::SharedMemory &sm, const pitmod::TyreMenu::Inputs &in)
    {
        namespace gt = pitmod::game_tyre;
        pitmod::AfterStop::Inputs a;
        a.active = in.guard_active && g_settings.set_tyre && g_settings.no_tyre_default && gt::installed();
        a.in_box = in.in_box;
        a.on_track = sm.mPitMode == ams2::PIT_MODE_NONE;
        a.no_request = sm.mPitSchedule == ams2::PIT_SCHEDULE_NONE;
        a.playing = in.playing;
        if (!a.active)
            g_tyre_before_ours = g_tyre_ours = -1, g_restoring = false;   // session over: the game starts the next one from its setup
        // Before putting anything back, look at the game's pit plan again: if the player changed the tyre in the game's own menu
        // after our change, it is theirs and stays.
        static ULONGLONG check_at = 0;
        const ULONGLONG now = GetTickCount64();
        if (g_after_stop.update(a))
        {
            if (g_tyre_before_ours < 0 || g_tyre_ours == g_tyre_before_ours)
            {
                pitmod::log::line("After the stop: the mod changed no tyre since the last stop, the game's pit plan left as it is");
                g_tyre_before_ours = g_tyre_ours = -1;
                return;
            }
            gt::setter().request_refresh();
            check_at = now + 700;
            return;
        }
        if (check_at == 0 || now < check_at)
            return;
        check_at = 0;
        if (!a.active || !a.on_track || !a.no_request)
            return;   // the session ended, or a new pit request came first: that one starts with no tyre change itself
        if (g_tyre.mask_known && g_tyre.current != g_tyre_ours)
        {
            pitmod::log::line("After the stop: the game's pit plan has %s, not the mod's %s: changed by the player, left as it is",
                gt::tyre_name(g_tyre.current), gt::tyre_name(g_tyre_ours));
            g_tyre_before_ours = g_tyre_ours = -1;
            return;
        }
        const char *why = g_tyre_names_bad ? "the tyre numbers don't match their names for this car" :
            !gt::saved_known() || !gt::setter().cleanup_works() ? "the saved pit setups can't be protected" : "";
        if (*why != '\0')
        {
            pitmod::log::line("After the stop: tyre NOT put back to %s: %s", gt::tyre_name(g_tyre_before_ours), why);
            g_tyre_before_ours = g_tyre_ours = -1;
            return;
        }
        pitmod::log::line("After the stop: tyre put back to %s, as before the mod's change (the stop had %s), fuel left as it is",
            gt::tyre_name(g_tyre_before_ours), gt::tyre_name(g_tyre_ours));
        send_to_game(g_tyre_before_ours, -1);
        g_restoring = g_tyre_sent;
    }

    // Top of the menu while nothing is picked: what the stop would fit now, as read from the game.
    const char *tyres_now()
    {
        namespace gt = pitmod::game_tyre;
        if (!g_settings.no_tyre_default || !g_settings.set_tyre || !gt::installed())
            return "";
        if (g_no_tyre_due || g_tyre.status == gt::Status::pending)
            return "...";
        return !g_tyre.mask_known ? "not known" : g_tyre.current == gt::tyre_none ? "no change" : gt::tyre_name(g_tyre.current);
    }

    // What was pressed, for the log: "Up", "Box 2", "Move right", "Move left", "Confirm".
    std::string menu_input(const pitmod::TyreMenu::Event &e)
    {
        using Input = pitmod::TyreMenu::Event::Input;
        switch (e.input)
        {
        case Input::box: return "Box " + std::to_string(e.box + 1);
        case Input::move_right: return "Move right";
        case Input::move_left: return "Move left";
        case Input::confirm: return "Confirm";
        case Input::dir: break;
        }
        return pitmod::dpad_dir_name(e.dir);
    }

    // One log line per tyre-menu event, so an in-game test can be checked from EasyPit.log alone.
    void log_menu_events(const pitmod::TyreMenu::Events &events, const ams2::SharedMemory *sm)
    {
        using Type = pitmod::TyreMenu::Event::Type;
        for (const auto &e : events)
        {
            switch (e.type)
            {
            case Type::opened:
                pitmod::log::line("Tyre menu: OPEN (%s)  available mask 0x%X", e.reason, g_menu.available_mask());
                pitmod::game_tyre::setter().request_refresh();   // the car's tyre list, for greying out
                pitmod::game_tyre::setter().menu_opened();
                g_no_tyre_due = g_no_tyre_due || (e.new_request && g_settings.no_tyre_default);
                break;
            case Type::highlight:
                PITMOD_DLOG("Tyre menu: highlight %s (%s)", pitmod::menu_option_name(e.option), menu_input(e).c_str());
                break;
            case Type::confirm:
            {
                const int litres = fuel_with_tyre();
                g_no_tyre_due = false;
                send_pick(e.compound, litres);
                log_fuel_request(litres);
                pitmod::log::line("Tyre menu: CONFIRM %s (%s%s) -> %s", pitmod::compound_name(e.compound), menu_input(e).c_str(), g_menu.double_press() ? "" : ", one press",
                    g_tyre_sent ? "sent to the game" : "preview only, nothing sent to the game");
                break;
            }
            case Type::fuel_open:
            {
#if PITMOD_DEV
                const auto &f = g_menu.fuel_options();
                pitmod::log::line("Fuel menu: OPEN  to the finish %d L, to the rain %d L (minute %.1f), tank holds %d L (-1 = not possible)", f.finish, f.rain, rain_minute(), f.capacity);
#endif
                break;
            }
            case Type::fuel_amount:
                PITMOD_DLOG("Fuel menu: own amount %d L", e.litres);
                break;
            case Type::fuel_back:
                PITMOD_DLOG("Fuel menu: BACK from the own amount");
                break;
            case Type::fuel:
#if PITMOD_DEV     // the fuel choice after the tyre is a dev option
                // The same tyre again: the game's pit setup gets both, in the order that is known to work.
                send_pick(g_menu.confirmed(), e.litres);
                pitmod::log::line("Fuel menu: CONFIRM %s, %d L -> %s", pitmod::fuel_choice_name(e.fuel), e.litres, g_tyre_sent ? "sent to the game" : "preview only, nothing sent to the game");
#endif
                break;
            case Type::wet_sub_open:
                PITMOD_DLOG("Tyre menu: wet sub-menu OPEN");
                break;
            case Type::wet_sub_back:
                PITMOD_DLOG("Tyre menu: wet sub-menu BACK to main");
                break;
            case Type::ignored:
                PITMOD_DLOG("Tyre menu: ignored %s (%s%s%s)", menu_input(e).c_str(),
                    e.option != pitmod::MenuOption::none ? pitmod::menu_option_name(e.option) : "", e.option != pitmod::MenuOption::none ? ": " : "",
                    e.reason);
                break;
            case Type::closed:
                pitmod::game_tyre::setter().menu_closed();
                pitmod::log::line("Tyre menu: CLOSE (%s)  game %s, pit schedule %s", e.reason,
                    sm != nullptr ? pitmod::names::game_state(sm->mGameState) : "-",
                    sm != nullptr ? pitmod::names::pit_schedule(sm->mPitSchedule) : "-");
                break;
            }
        }
    }

    // What the wheels, gamepads, button boxes and our keys say in this frame.
    struct WheelNow
    {
        uint32_t menu = 0;                   // dpad_input.h bits
        std::string pit;                     // not empty: a pit button was pressed, on this
        pitmod::dpad_hook::Masks masks;      // what moves our menu, for the game not to see
    };
    WheelNow g_wheel;
    ULONGLONG g_standing_since = 0;          // in the pit box, 0 = not

    // Which buttons do what: ReShade.ini Buttons_Up, ... = 346E:0005/5 PAD/Up (wheel_layout.h).
    pitmod::Binds g_binds = pitmod::Binds::starting();
    pitmod::BindPicker g_picker;
    std::string g_binds_done;                // what was saved last, for the tab
    std::string g_binds_warn;                // a button that moved from another box, in yellow below it
    int g_pick_slot = 0;                     // the place the picker fills
    int g_wizard = -1;                       // "Set up my buttons": the action asked for now, -1 = not running
    ULONGLONG g_step_at = 0;                 // when its step began: a double click on "Set up my buttons" must not skip it
    // v1.1.24: Buttons_Up, ... The Bind_ keys of v1.1 and older are read once and still written with what those versions can read, so that they
    // keep their buttons. If a Bind_ key is not what we wrote, an older version changed it, and it counts again.
    // v0.42.0: Move right / Move left were Next / Previous. The old keys are read when the new ones are not there yet, and still written
    // (the same buttons), so that an older version of the mod keeps them.
    constexpr const char *kBindKeys[pitmod::kActions] = {"Bind_Up", "Bind_Down", "Bind_Left", "Bind_Right", "Bind_Pit", "Bind_Confirm", "Bind_MoveRight",
        "Bind_MoveLeft", "Bind_Box1", "Bind_Box2", "Bind_Box3", "Bind_Box4", "Bind_Box5", "Bind_Box6", "Bind_AutoDamage"};
    constexpr const char *old_bind_key(int action)
    {
        return action == pitmod::kMoveRightAction ? "Bind_Next" : action == pitmod::kMoveLeftAction ? "Bind_Previous" : nullptr;
    }
    std::string bind_key(int action) { return std::string("Buttons_") + (kBindKeys[action] + 5); }
    static_assert(pitmod::kDamageAction == pitmod::kBoxAction + pitmod::kMaxBoxes && pitmod::kActions == pitmod::kDamageAction + 1, "a button for each box of the own tyre layout");
    std::array<uint32_t, pitmod::kActions> g_wheel_actions{};   // Confirm, Move right, Move left, box presses not yet given to the menu
    ULONGLONG g_layout_seen = 0;             // when the box editor of the own tyre layout was last drawn (it picks buttons too)

    // v0.43.0: "Set up my buttons" asks for the cross and the pit button (Buttons), or Move left, Move right, Confirm and the pit button (Rotary).
    int wizard_steps() { return g_settings.rotary ? 4 : pitmod::kWizardActions; }
    int wizard_action(int step)
    {
        static constexpr int kRotary[4] = {pitmod::kMoveLeftAction, pitmod::kMoveRightAction, pitmod::kConfirmAction, pitmod::kPitAction};
        return g_settings.rotary ? kRotary[std::clamp(step, 0, 3)] : step;
    }
    std::string g_binds_note;                // v0.43.0: "Double press is now off ...", in yellow under the buttons

    // v0.46.2: the last set with a pit button (ReShade.ini LastButtons), what "Reset buttons" brings back.
    pitmod::Binds g_last_binds;
    bool g_reset_ask = false, g_clear_ask = false;   // "Reset buttons" / "Clear all buttons" wait for a yes

    void remember_binds()
    {
        g_last_binds = pitmod::Binds{}.reset(g_binds);
        reshade::set_config_value(nullptr, kSection, "LastButtons", g_last_binds.summary().c_str());
    }

    void log_binds(const char *what)
    {
        std::string all;
        for (int a = 0; a < pitmod::kActions; ++a)
            if (a < pitmod::kWizardActions || g_binds.text(a) != "- -")    // the new ones only when they have a button
                all += std::string(a == 0 ? "" : ", ") + pitmod::kActionNames[a] + " " + g_binds.text(a);
        pitmod::log::line("Wheel: buttons %s: %s (ReShade.ini Buttons_)", what, all.c_str());
    }

    void load_binds()
    {
        const auto read = [](const std::string &key, std::string *out) {
            char text[128] = {};
            size_t size = sizeof(text) - 1;
            if (!reshade::get_config_value(nullptr, kSection, key.c_str(), text, &size) || text[0] == '\0')
                return false;
            *out = text;
            return true;
        };
        pitmod::Binds now, before;                           // before: what the older versions have
        std::array<bool, pitmod::kActions> is_new{}, is_old{};
        bool any = false;
        for (int a = 0; a < pitmod::kActions; ++a)
        {
            const auto i = static_cast<size_t>(a);
            std::string text;
            if (read(bind_key(a), &text) && !(is_new[i] = now.set_text(a, text)))
                pitmod::log::line("Wheel: ReShade.ini %s \"%s\" is not used, it should look like \"346E:0005/5 PAD/Up\"", bind_key(a).c_str(), text.c_str());
            if ((read(kBindKeys[a], &text) || (old_bind_key(a) != nullptr && read(old_bind_key(a), &text))) && !(is_old[i] = before.set_text(a, text)))
                pitmod::log::line("Wheel: ReShade.ini %s \"%s\" is not used, it should look like \"346E:0005/5 -\"", kBindKeys[a], text.c_str());
            any = any || is_new[i] || is_old[i];
        }
        g_binds = any ? pitmod::Binds::merged(now, is_new, before, is_old) : pitmod::Binds::starting();
        log_binds("are");
        // v0.46.2: the last set with a pit button, for "Reset buttons".
        char last[512] = {};
        size_t size = sizeof(last) - 1;
        if (reshade::get_config_value(nullptr, kSection, "LastButtons", last, &size) && last[0] != '\0')
            pitmod::Binds::from_summary(last, &g_last_binds);
        if (g_binds.has_pit() && !g_last_binds.has_pit())
            remember_binds();
    }

    // v0.46.2: no LastButtons yet (a version before 0.46.2 cleared them): the last set with a pit button the log wrote, in
    // EasyPit.log, or EasyPit.log.1 (the release keeps the log small).
    pitmod::Binds last_binds_from_log()
    {
        pitmod::Binds found;
        for (const wchar_t *name : {L"\\AMS2PitMod.log.1", L"\\AMS2PitMod.log", L"\\EasyPit.log.1", L"\\EasyPit.log"})   // v0.49.0: also the old name
        {
            std::ifstream in(pitmod::log::module_dir() + name, std::ios::binary);
            std::string line;
            while (std::getline(in, line))
            {
                if (line.find("Wheel: buttons ") == std::string::npos)
                    continue;
                pitmod::Binds b;
                if (pitmod::Binds::from_summary(line, &b) && b.has_pit())
                    found = b;
            }
        }
        return found;
    }

    void save_binds(const char *what)
    {
        if (g_binds.has_pit())
            remember_binds();
        for (int a = 0; a < pitmod::kActions; ++a)
        {
            reshade::set_config_value(nullptr, kSection, bind_key(a).c_str(), g_binds.text(a).c_str());
            reshade::set_config_value(nullptr, kSection, kBindKeys[a], g_binds.old_text(a).c_str());
            if (old_bind_key(a) != nullptr)
                reshade::set_config_value(nullptr, kSection, old_bind_key(a), g_binds.old_text(a).c_str());
        }
        log_binds(what);
    }

    std::string label_of(const pitmod::Bind &b)
    {
        return pitmod::button_label(b, pitmod::input_probe::view().names, b.device == pitmod::kKeyDevice ? pitmod::input_probe::key_letter(b.button) : 0);
    }

    std::string saved_line(int action, int slot)
    {
        const pitmod::Bind &b = g_binds.slot[static_cast<size_t>(action)][static_cast<size_t>(slot)];
        const bool plain = b.device != pitmod::kPadDevice && b.device != pitmod::kKeyDevice && b.button <= pitmod::kMaxButtons;
        return std::string(pitmod::kActionNames[action]) + (slot == 1 ? " (second)" : slot == 2 ? " (third)" : "") + " = " +
            (b.button == 0 ? std::string("none") : plain ? "Button " + std::to_string(b.button) : label_of(b));
    }

    void start_pick(int action, int slot, ULONGLONG now)
    {
        if (g_binds.slot[static_cast<size_t>(action)][0].button == 0)
            slot = 0;                                        // no second button before the first
        g_picker.start(action, slot, now);
        g_pick_slot = slot;
        g_step_at = now;
        PITMOD_DLOG("Wheel: waiting for a button for %s%s", pitmod::kActionNames[action], slot == 1 ? " (second)" : "");
    }

    // "Set up my buttons": on to the next action, or done.
    void wizard_next(ULONGLONG now)
    {
        if (g_wizard < 0)
            return;
        if (++g_wizard < wizard_steps())
        {
            start_pick(wizard_action(g_wizard), 0, now);
            return;
        }
        g_wizard = -1;
        g_binds_done = "Saved, all set:";
        for (int a = 0; a < wizard_steps(); ++a)
            g_binds_done += std::string(a == 0 ? " " : ", ") + saved_line(wizard_action(a), 0);
        PITMOD_DLOG("Wheel: \"Set up my buttons\" done");
    }

    // After a button, a key or nothing came for the box that waited. before, asked: the picker's state and message until then.
    void after_pick(pitmod::BindPicker::State before, const std::string &asked, bool changed, ULONGLONG now)
    {
        using State = pitmod::BindPicker::State;
        if (changed)
        {
            save_binds("changed to");
            if (g_picker.action() == pitmod::kConfirmAction && g_settings.double_press)
            {
                // v0.43.0: with a Confirm button, Confirm picks; a second press of the same button is not needed.
                g_settings.double_press = false;
                reshade::set_config_value(nullptr, kSection, "DoublePress", g_settings.double_press);
                g_binds_note = "Double press is now off, because you set a Confirm button: Confirm picks the lit tyre, a direction picks at once.";
                pitmod::log::line("Double press to confirm disabled: a Confirm button was set");
            }
        }
#if PITMOD_DEV
        if (g_picker.state() != before || g_picker.message() != asked)
            if (!g_picker.message().empty())
                pitmod::log::line("Wheel: %s", g_picker.message().c_str());
#else
        (void)asked;
#endif
        if (before == State::idle || g_picker.state() != State::idle)
            return;
        if (g_picker.message().empty())                      // a button was taken: saved at once, no question
        {
            if (changed)
            {
                int action = g_picker.action(), at = g_pick_slot;
                g_binds.find(g_picker.found(), &action, &at);
                g_binds_done = "Saved: " + saved_line(action, at) + ".";
                if (g_wizard < 0 || !g_picker.note().empty())   // in "Set up my buttons" the last move stays in view
                    g_binds_warn = g_picker.note();
            }
            else
                g_binds_done = g_picker.note();              // "Up already uses Button 5."
#if PITMOD_DEV
            const std::string moved = changed ? g_picker.note() : std::string();
            pitmod::log::line("Wheel: %s%s%s", g_binds_done.c_str(), moved.empty() ? "" : " ", moved.c_str());
#endif
            wizard_next(now);
        }
        else if (g_wizard >= 0)                              // nothing pressed in time
        {
            g_binds_done = std::string("Stopped at ") + pitmod::kActionNames[wizard_action(g_wizard)] + ": nothing was pressed. What you set before is saved.";
            PITMOD_DLOG("Wheel: \"Set up my buttons\" stopped at %s, nothing pressed in 5 s", pitmod::kActionNames[wizard_action(g_wizard)]);
            g_wizard = -1;
            g_picker.cancel();
        }
    }

    // The button the driver presses after a click on a box in the tab "Controls".
    void update_picker(ULONGLONG now, bool looking)
    {
        const pitmod::input_probe::View &view = pitmod::input_probe::view();
        if (!looking || g_guard.multiplayer_latched())
        {
            g_picker.cancel();                               // the tab was closed
            g_wizard = -1;
        }
        std::vector<pitmod::BindPicker::Device> devices;
        if (view.looked && now < view.at + 500)
        {
            for (const pitmod::input_probe::Pad &p : view.pads)
                if (p.ok && p.kind == pitmod::PadKind::other)
                    devices.push_back({pitmod::device_id(p.vid, p.pid), &p.track, p.pedals});
            if (view.gamepad.ok)
                devices.push_back({pitmod::kPadDevice, &view.gamepad.track});
        }
        const pitmod::BindPicker::State before = g_picker.state();
        const std::string asked = g_picker.message();
        const bool changed = g_picker.update(now, devices, &g_binds);
        after_pick(before, asked, changed, now);
    }

    // The same with a key. ReShade's own menu is open then and has the keyboard, so ReShade says what was pressed (nothing is kept or logged
    // but the key that was picked). Esc cancels.
    ULONGLONG g_key_at = 0;                  // a key was taken: Space or Enter must not also click the box
    void pick_key(reshade::api::effect_runtime *runtime)
    {
        if (runtime == nullptr || g_picker.state() != pitmod::BindPicker::State::waiting)
            return;
        const ULONGLONG now = GetTickCount64();
        if (runtime->is_key_pressed(VK_ESCAPE))
        {
            g_picker.cancel();
            g_wizard = -1;
            g_binds_done = "Nothing changed.";
            return;
        }
        for (int vk = 1; vk < 255; ++vk)
        {
            if (!pitmod::key_usable(vk) || !runtime->is_key_pressed(static_cast<uint32_t>(vk)))
                continue;
            const auto is_overlay_key = [vk](reshade::api::effect_runtime *from, int otherwise) {
                char text[64] = {};
                size_t size = sizeof(text) - 1;
                const int key = reshade::get_config_value(from, "INPUT", "KeyOverlay", text, &size) ? std::atoi(text) : otherwise;
                return key == vk;
            };
            const bool refused = is_overlay_key(nullptr, VK_HOME) || is_overlay_key(runtime, 0);
            const pitmod::BindPicker::State before = g_picker.state();
            const std::string asked = g_picker.message();
            const bool changed = g_picker.press_key(vk, refused ? "That key opens this menu. Press another one." : nullptr, &g_binds);
            g_key_at = now;
            after_pick(before, asked, changed, now);
            return;
        }
    }
    // The picked keys that are down while our tab is open (its boxes light up). ReShade has the keyboard then. No other key is asked for.
    std::vector<int> g_keys_down;
    void look_at_keys(reshade::api::effect_runtime *runtime)
    {
        g_keys_down.clear();
        if (runtime == nullptr)
            return;
        for (const auto &places : g_binds.slot)
            for (const pitmod::Bind &b : places)
                if (b.button != 0 && b.device == pitmod::kKeyDevice && runtime->is_key_down(static_cast<uint32_t>(b.button)))
                    g_keys_down.push_back(b.button);
    }
    bool key_just_taken(ULONGLONG now) { return g_key_at != 0 && now < g_key_at + 300; }

    // Which buttons of the game's own devices move our menu, or are the Repairs button (hidden while its own box is shown); never the pit
    // button. The box buttons only while the own layout is on.
    pitmod::dpad_hook::Masks masks_of(const pitmod::Binds &binds, const pitmod::input_probe::View &view)
    {
        using pitmod::PadKind;
        const auto each = [](const pitmod::DeviceButtons &b, auto &&use) {
            for (size_t a = 0; a < pitmod::kActions; ++a)
                if (a != pitmod::kPitAction && (a < pitmod::kBoxAction || a == pitmod::kDamageAction || g_settings.custom_layout))
                    for (const int n : b[a])
                        if (n != 0)
                            use(n, a == pitmod::kDamageAction);
        };
        pitmod::dpad_hook::Masks out;
        out.pad = out.other_hats = 0;
        const pitmod::DeviceButtons pad = binds.on(pitmod::kPadDevice);
        each(pad, [&](int n, bool damage) {
            (damage ? out.pad_damage : out.pad) |= pitmod::xinput_bit(n);
            if (n >= pitmod::kHatCode && !damage)
                out.other_hats |= 1u << (n - pitmod::kHatCode);
        });
        each(binds.on(pitmod::kKeyDevice), [&](int vk, bool damage) {
            for (const int k : pitmod::input_probe::game_key_numbers(vk))
                (damage ? out.keys_damage : out.keys)[static_cast<size_t>(k)] = true;
        });
        for (const pitmod::input_probe::Pad &p : view.pads)
        {
            const uint32_t id = pitmod::device_id(p.vid, p.pid);
            if (std::any_of(out.wheels.begin(), out.wheels.end(), [&](const auto &w) { return w.device == id; }))
                continue;
            pitmod::dpad_hook::WheelMask m{id};
            m.hats = 0;
            size_t k = 0;
            each(p.kind == PadKind::other ? binds.on(id) : pad, [&](int n, bool damage) {
                if (n >= pitmod::kHatCode)
                {
                    (damage ? m.hats_damage : m.hats) |= 1u << (n - pitmod::kHatCode);
                    return;
                }
                // What it is in DirectInput: an XInput controller has its first ten in our order.
                const int button = p.kind == PadKind::playstation ? pitmod::playstation_button(n) : p.kind == PadKind::xinput && n > pitmod::kPadRS ? 0 : n;
                if (button == 0 || button > pitmod::kMaxButtons || k >= m.buttons.size())     // a pedal stays the game's too
                    return;
                if (damage)
                    m.damage |= 1u << k;
                m.buttons[k++] = button;
            });
            out.wheels.push_back(m);
        }
        return out;
    }

    void update_wheel(ULONGLONG now)
    {
        namespace ip = pitmod::input_probe;
        static std::map<std::pair<uint32_t, int>, pitmod::WheelButtons> buttons;   // device and which of its kind
        static const pitmod::Binds only_dpad = pitmod::Binds::starting();
        g_wheel = {};
        if (!g_guard.active())
            return;
        const ip::View &view = ip::view();
        for (const ip::Pad &p : view.pads)
        {
            const uint32_t id = pitmod::device_id(p.vid, p.pid);
            g_last_binds.adopt(id, p.kind);
            if (g_binds.adopt(id, p.kind))
                save_binds("of a gamepad from an older version, now");
        }
        const pitmod::Binds &binds = g_settings.wheel_input ? g_binds : only_dpad;
        g_wheel.masks = masks_of(binds, view);
        if (!view.looked || now >= view.at + 500)
            return;
        using LetGo = std::array<uint64_t, pitmod::kAxisCodes>;
        const auto look = [&](uint32_t id, int nth, const pitmod::InputTrack &track, const std::string &name, const LetGo &let_go_at = {}) {
            const auto pedal = [id](int code) { return id != pitmod::kPadDevice && id != pitmod::kKeyDevice && pitmod::is_axis_code(code); };
            const pitmod::WheelButtons::Out o = buttons[{id, nth}].update(track, binds.on(id));
            if (g_picker.blocks())
                return;
            g_wheel.menu |= o.menu;
            if (o.pit && (!pedal(o.pit_code) || pitmod::pedal_counts(g_standing_since, let_go_at[static_cast<size_t>(o.pit_code - pitmod::kAxisCode)])))
                g_wheel.pit = pitmod::pressed_on(name);
            for (size_t a = pitmod::kConfirmAction; a < pitmod::kActions; ++a)
                g_wheel_actions[a] += o.count[a];
        };
        std::map<uint32_t, int> same;
        for (const ip::Pad &p : view.pads)
            if (const uint32_t id = pitmod::device_id(p.vid, p.pid); p.kind == pitmod::PadKind::other)
                if (const int nth = same[id]++; p.ok)
                    look(id, nth, p.track, p.name, p.let_go_at);
        if (view.gamepad.ok)
            look(pitmod::kPadDevice, 0, view.gamepad.track, "gamepad");
        look(pitmod::kKeyDevice, 0, view.keys, "keyboard");
    }

    // ReShade's own menu has the keyboard while it is open: our keys rest then. Also counted as open while our tab is drawn.
    std::mutex g_overlay_lock;
    std::vector<const void *> g_overlays;    // the runtimes with an open menu, under g_overlay_lock
    ULONGLONG g_tab_seen = 0;

    void update_keys(ULONGLONG now)
    {
        bool open = g_tab_seen != 0 && now < g_tab_seen + 500;
        {
            const std::lock_guard<std::mutex> lock(g_overlay_lock);
            open = open || !g_overlays.empty();
        }
        std::vector<int> keys;
        if (g_settings.wheel_input && g_guard.active())
            for (const auto &places : g_binds.slot)
                for (const pitmod::Bind &b : places)
                    if (b.button != 0 && b.device == pitmod::kKeyDevice)
                        keys.push_back(b.button);
        pitmod::input_probe::set_keys(keys, !open);

        // The picked pedals; all of them only while one is being picked for the pit button.
        std::vector<std::pair<uint32_t, int>> pedals;
        if (g_settings.wheel_input)
            for (const pitmod::Bind &b : g_binds.slot[pitmod::kPitAction])
                if (b.device != pitmod::kPadDevice && b.device != pitmod::kKeyDevice && pitmod::is_axis_code(b.button))
                    pedals.push_back({b.device, b.button});
        pitmod::input_probe::set_pedals(pedals, g_picker.state() == pitmod::BindPicker::State::waiting && g_picker.action() == pitmod::kPitAction);
    }

    // The tab "Controls": which devices there are and what is pressed on them. Read only.
    ULONGLONG g_controls_seen = 0;           // when the tab was last drawn

    void update_input()
    {
        namespace ip = pitmod::input_probe;
        const ULONGLONG now = GetTickCount64();
        const bool looking = (g_controls_seen != 0 && now < g_controls_seen + 500) || (g_layout_seen != 0 && now < g_layout_seen + 500);
        if (g_guard.multiplayer_latched())
            ip::stop(0);
        else if (g_guard.active() || g_settings.log_presses || looking)
            ip::want(now, g_settings.log_presses);
        update_keys(now);
        update_picker(now, looking);
        update_wheel(now);
    }

    // What "Your buttons" says: which buttons, which device they are on, and which boxes are lit.
    pitmod::binds_draw::View binds_view(ULONGLONG now)
    {
        namespace ip = pitmod::input_probe;
        static std::array<std::array<ULONGLONG, pitmod::kSlots>, pitmod::kActions> lit_at{};   // a short press stays visible for a moment
        static std::string pressed;
        static ULONGLONG pressed_at = 0;
        const ip::View &view = ip::view();
        const bool fresh = view.looked && now < view.at + 500;
        std::vector<uint32_t> devices;
        for (const ip::Pad &p : view.pads)
            devices.push_back(pitmod::device_id(p.vid, p.pid));
        pitmod::binds_draw::View out;
        const auto look = [&](uint32_t id, const pitmod::InputTrack &track, uint32_t pedals) {
            const pitmod::InputState &s = track.state();
            const pitmod::DeviceButtons mine = g_binds.on(id);
            for (size_t a = 0; a < pitmod::kActions; ++a)
                for (size_t i = 0; i < pitmod::kSlots; ++i)
                    if (mine[a][i] != 0 && s.down(mine[a][i]))
                        lit_at[a][i] = now;
            for (int b = 1; b <= pitmod::kMaxCodes; ++b)
                if (s.down(b) && (!pitmod::is_axis_code(b) || (pedals >> (b - pitmod::kAxisCode) & 1) != 0))
                {
                    const bool dpad = b >= pitmod::kHatCode && b < pitmod::kHatCode + 4;
                    pressed = label_of({dpad ? pitmod::kPadDevice : id, b});
                    pressed_at = now;
                    break;
                }
        };
        for (const ip::Pad &p : view.pads)
            if (fresh && p.ok && p.kind == pitmod::PadKind::other)
                look(pitmod::device_id(p.vid, p.pid), p.track, p.pedals);
        if (fresh && view.gamepad.ok)
            look(pitmod::kPadDevice, view.gamepad.track, 0);
        for (const int vk : g_keys_down)
        {
            for (size_t a = 0; a < pitmod::kActions; ++a)
                for (size_t i = 0; i < pitmod::kSlots; ++i)
                    if (g_binds.slot[a][i] == pitmod::Bind{pitmod::kKeyDevice, vk})
                        lit_at[a][i] = now;
            pressed = label_of({pitmod::kKeyDevice, vk});
            pressed_at = now;
        }
        if (pressed_at != 0 && now < pressed_at + 250)
            out.pressed = pressed;
        for (int a = 0; a < pitmod::kActions; ++a)
        {
            pitmod::binds_draw::Box &box = out.box[static_cast<size_t>(a)];
            for (size_t i = 0; i < pitmod::kSlots; ++i)
                box.lit[i] = lit_at[static_cast<size_t>(a)][i] != 0 && now < lit_at[static_cast<size_t>(a)][i] + 250;
            if (g_picker.state() == pitmod::BindPicker::State::waiting)
                for (int i = 0; i < pitmod::kSlots; ++i)
                    if (g_picker.is(a, i))
                        box.waiting = i;
            if (a == pitmod::kConfirmAction)
                box.also = "picks the lit one";
            else if (a == pitmod::kMoveRightAction)
                box.also = "light one box on";
            else if (a == pitmod::kMoveLeftAction)
                box.also = "light one box back";
            else if (a == pitmod::kPitAction)
                box.also = "leave early";
            else if (a == pitmod::kDamageAction)
                box.also = g_settings.repair.on ? "repairs: ON" : "repairs: OFF";
            for (int i = 0; i < pitmod::kSlots; ++i)
            {
                const pitmod::Bind &b = g_binds.slot[static_cast<size_t>(a)][static_cast<size_t>(i)];
                box.button[static_cast<size_t>(i)] = label_of(b);
                box.gone[static_cast<size_t>(i)] = view.looked && pitmod::bind_gone(b, view.gamepad.ok, devices);
            }
            if (box.gone[0] || box.gone[1] || box.gone[2])
                box.note = "not connected";
            else if (const pitmod::Bind &b = g_binds.slot[static_cast<size_t>(a)][0]; b.button != 0 && view.pads.size() > 1)
                for (const ip::Pad &p : view.pads)
                    if (pitmod::device_id(p.vid, p.pid) == b.device)
                        box.note = p.name;
        }
        out.seconds = g_picker.seconds_left(now);
        out.warning = g_binds_warn;
        return out;
    }

    void reset_buttons_row();               // below: "Reset buttons", the first button of Your buttons
    void draw_binds(float width)
    {
        using State = pitmod::BindPicker::State;
        const ULONGLONG now = GetTickCount64();
        pitmod::binds_draw::View view = binds_view(now);
        if (!g_picker.message().empty())
        {
            view.message = g_picker.message();
            view.tone = pitmod::binds_draw::Tone::ask;
        }
        else if (g_picker.state() == State::waiting)
        {
            char line[128];
            if (g_wizard >= 0)
                std::snprintf(line, sizeof(line), "Step %d of %d: press the button for %s (%d s).", g_wizard + 1, wizard_steps(),
                    pitmod::kActionNames[wizard_action(g_wizard)], g_picker.seconds_left(now));
            else
                std::snprintf(line, sizeof(line), g_picker.action() == pitmod::kPitAction ? "Feet off the pedals, then press the button or pedal for %s%s (%d s)."
                    : "Press the button for %s%s now (%d s). A pedal works for the pit button only.", pitmod::kActionNames[g_picker.action()],
                    g_pick_slot == 1 ? " (second)" : "", g_picker.seconds_left(now));
            view.message = line;
            view.tone = pitmod::binds_draw::Tone::ask;
        }
        else
        {
            view.message = g_binds_done;
            view.tone = pitmod::binds_draw::Tone::good;
        }
        view.rotary = g_settings.rotary;
        view.repairs_always = g_settings.repair_box_always;
        view.hides_buttons = g_settings.hide_wheel_buttons;
        const pitmod::binds_draw::Out out = pitmod::binds_draw::draw(view, width);
        if (key_just_taken(now))
            ;                                                // Space or Enter was picked, not a click
        else if (out.clear >= 0)
        {
            g_picker.cancel();
            g_wizard = -1;
            const bool moved = out.clear_slot == 0 && g_binds.slot[static_cast<size_t>(out.clear)][1].button != 0;
            g_binds.clear(out.clear, out.clear_slot);
            save_binds("changed to");
            g_binds_done = moved ? "Saved: " + saved_line(out.clear, 0) + ", the second one moved up." : std::string("Saved: that button is gone from ") + pitmod::kActionNames[out.clear] + ".";
            g_binds_warn.clear();
        }
        else if (out.pick >= 0)
        {
            const bool again = view.box[static_cast<size_t>(out.pick)].waiting == out.pick_slot;
            g_picker.cancel();
            g_wizard = -1;
            g_binds_done.clear();
            g_binds_warn.clear();
            if (again)
                g_binds_done = "Nothing changed.";
            else
                start_pick(out.pick, out.pick_slot, now);
        }

        // v0.48.2: "Reset buttons" belongs to Your buttons: the first of its buttons at the bottom, big and orange.
        ImGui::Spacing();
        reset_buttons_row();
        ImGui::Spacing();
        if (g_wizard < 0)
        {
            if (ImGui::Button("Set up my buttons"))
            {
                g_picker.cancel();
                g_binds_done.clear();
                g_wizard = 0;
                g_binds_warn.clear();
                start_pick(wizard_action(0), 0, now);
                PITMOD_DLOG("Wheel: \"Set up my buttons\" started");
            }
            if (ImGui::IsItemHovered(0))
                ImGui::SetTooltip(g_settings.rotary ? "Asks for Move left, Move right, Confirm and the pit button in turn: press (or turn) each one when it asks."
                                                    : "Asks for Up, Down, Left, Right and the pit button in turn: press each one when it asks.");
        }
        else
        {
            if (ImGui::Button("Skip this one") && now >= g_step_at + 600)
            {
                PITMOD_DLOG("Wheel: \"Set up my buttons\": %s skipped", pitmod::kActionNames[wizard_action(g_wizard)]);
                g_picker.cancel();
                g_binds_done = std::string("Nothing changed for ") + pitmod::kActionNames[wizard_action(g_wizard)] + ".";
                wizard_next(now);
            }
            ImGui::SameLine();
            if (ImGui::Button("Stop"))
            {
                PITMOD_DLOG("Wheel: \"Set up my buttons\" stopped");
                g_picker.cancel();
                g_wizard = -1;
                g_binds_done = "Stopped. What you set before is saved.";
            }
        }
        ImGui::SameLine();
        if (!g_clear_ask)
        {
            if (ImGui::Button("Clear all buttons"))
            {
                g_clear_ask = true;
                g_reset_ask = false;
            }
            if (ImGui::IsItemHovered(0))
                ImGui::SetTooltip("Takes every button away, the D-pad and the pit button too. It asks first.\nTo get working buttons back, use \"Reset buttons\" above.");
        }
        else
        {
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "Clear every button, the D-pad and the pit button too?");
            ImGui::SameLine();
            if (ImGui::Button("Yes, clear all"))
            {
                g_clear_ask = false;
                g_picker.cancel();
                g_wizard = -1;
                g_binds = pitmod::Binds{};
                save_binds("cleared to");
                g_binds_done = "Saved: all buttons cleared. Click a box to set one, or \"Reset buttons\" for the last ones.";
                g_binds_warn.clear();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel##clear"))
                g_clear_ask = false;
        }
    }

    // v0.46.2: what "Reset buttons" will give, in words for the question.
    std::string reset_text(const pitmod::Binds &to)
    {
        std::string cross;
        for (int a = 0; a < 4; ++a)
            for (const pitmod::Bind &b : to.slot[static_cast<size_t>(a)])
                if (b.button != 0 && b != pitmod::Bind{pitmod::kPadDevice, pitmod::kHatCode + a})
                {
                    cross += std::string(cross.empty() ? "" : ", ") + pitmod::kActionNames[a] + " " + label_of(b);
                    break;
                }
        std::string pit;
        for (const pitmod::Bind &b : to.slot[pitmod::kPitAction])
            if (b.button != 0 && pit.empty())
                pit = label_of(b);
        std::string out = cross.empty() ? "Up, Down, Left, Right: the D-pad." : "Up, Down, Left, Right: " + cross + ", and the D-pad.";
        out += pit.empty() ? " Pit button: none, click its box to set it." : " Pit button: " + pit + ".";
        return out + " Confirm, Move left / right and the box buttons are cleared. Repairs keeps its button.";
    }

    // v0.46.2 (a reset was hard to find): asks first. v0.48.2: in Your buttons, the first of the buttons under the boxes. Brings back the last buttons with a pit
    // button (LastButtons, or the log for a set from before 0.46.2); without one the cross goes back to the D-pad and the pit button stays.
    void reset_buttons_row()
    {
        static pitmod::Binds to;
        static bool from_log = false;
        if (!g_reset_ask)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.05f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.95f, 0.55f, 0.10f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.75f, 0.38f, 0.02f, 1.0f));
            // v0.48.2: as wide as the panel and taller than the other buttons, so it is easy to find.
            const bool clicked = ImGui::Button("Reset buttons", ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() * 1.7f));
            ImGui::PopStyleColor(3);
            if (ImGui::IsItemHovered(0))
                ImGui::SetTooltip("Buttons not working? This brings back the last buttons that worked (with your pit button),\n"
                                  "or else the D-pad for Up / Down / Left / Right. It asks first.");
            if (clicked)
            {
                pitmod::Binds last = g_last_binds;
                from_log = false;
                if (!last.has_pit())
                {
                    last = last_binds_from_log();
                    from_log = last.has_pit();
                }
                to = g_binds.reset(last);
                g_reset_ask = true;
                g_clear_ask = false;
            }
            return;
        }
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "Reset your buttons to this?");
        ImGui::TextWrapped("%s", reset_text(to).c_str());
        if (ImGui::Button("Yes, reset"))
        {
            g_reset_ask = false;
            g_picker.cancel();
            g_wizard = -1;
            g_binds = to;
            save_binds(from_log ? "reset to (the last ones with a pit button in the log)" : "reset to");
            g_binds_warn.clear();
            g_binds_done = to.has_pit() ? "Saved: your buttons are back. The D-pad works too." : "Saved: the D-pad moves the menu. Click the box \"Pit button\" to set it.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##reset"))
            g_reset_ask = false;
    }

    void draw_controls_details();
    void double_press_setting();             // below, with the box editor

    // v1.1.24: the top of the Controls tab: two steps, what was found, and if a device with a button of ours is gone.
    void draw_controls_top()
    {
        namespace ip = pitmod::input_probe;
        pitmod::binds_draw::steps();
        const ip::View &view = ip::view();
        std::string found;
        for (const ip::Pad &p : view.pads)
            found += (found.empty() ? "" : ",  ") + p.name;
        if (g_guard.multiplayer_latched())
            found = "off in multiplayer";
        else if (!view.looked)
            found = "looking...";
        else if (found.empty())
            found = view.gamepad.ok ? "gamepad" : "no wheel, gamepad or button box";
        ImGui::TextDisabled("Found: %s", found.c_str());
        bool gone = false;
        if (view.looked && g_settings.wheel_input && !g_guard.multiplayer_latched())
            for (const auto &places : g_binds.slot)
                for (const pitmod::Bind &b : places)
                    gone = gone || (b.button != 0 && b.device != pitmod::kPadDevice && b.device != pitmod::kKeyDevice &&
                        std::none_of(view.pads.begin(), view.pads.end(), [&](const ip::Pad &p) { return pitmod::device_id(p.vid, p.pid) == b.device; }));
        if (gone)
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "A device with one of your buttons isn't connected. Is it on? (\"Devices and more\" looks again.)");
        if (g_settings.custom_layout && !g_menu.layout().any_dir())
            ImGui::TextDisabled("Own tyre layout: Left / Right light a tyre, Up picks it, or its box button.");
    }

    // The right half: the buttons (the cross, the pit button, Move left / Move right / Confirm).
    void controls_buttons_panel()
    {
        if (!g_settings.wheel_input)
        {
            ImGui::TextWrapped("Your buttons are off: only the D-pad moves the menu.");
            if (ImGui::Button("Use my buttons"))
            {
                g_settings.wheel_input = true;
                reshade::set_config_value(nullptr, kSection, "WheelInput", g_settings.wheel_input);
                pitmod::log::line("Wheel: use for our menu and the pit button enabled in the Add-ons tab");
            }
            return;
        }
        if (g_guard.multiplayer_latched())
        {
            ImGui::TextUnformatted("Off in multiplayer.");
            return;
        }
        draw_binds(ImGui::GetContentRegionAvail().x);
    }

    // A grey (?) after the last item; its text on hover. v0.43.0: short labels, the explanation here.
    void help(const char *text)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", text);
    }

    // v0.43.0: Buttons or Rotary, double press, the buttons; the rest closed at the bottom.
    void draw_controls_tab()
    {
        const ULONGLONG now = GetTickCount64();
        g_controls_seen = now;
        draw_controls_top();
        ImGui::Spacing();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Move the menu with:");
        ImGui::SameLine();
        bool mode_changed = false;
        if (ImGui::RadioButton("Buttons", !g_settings.rotary) && g_settings.rotary)
            g_settings.rotary = false, mode_changed = true;
        ImGui::SameLine();
        if (ImGui::RadioButton("Rotary", g_settings.rotary) && !g_settings.rotary)
            g_settings.rotary = true, mode_changed = true;
        help("Buttons: Up / Down / Left / Right, a press lights a tyre, the same press again picks it.\n"
             "Rotary: a knob or two buttons move the light left and right, Confirm picks.\nAll buttons you have set work in both.");
        if (mode_changed)
        {
            reshade::set_config_value(nullptr, kSection, "InputMode", g_settings.rotary ? 1 : 0);
            g_picker.cancel();
            g_wizard = -1;
            g_binds_done.clear();
            pitmod::log::line("Controls: move the menu with %s", g_settings.rotary ? "Rotary (Move left / Move right / Confirm)" : "Buttons");
        }
        double_press_setting();
        if (!g_binds_note.empty())
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "%s", g_binds_note.c_str());
        ImGui::Spacing();
        controls_buttons_panel();
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Devices and more"))
            draw_controls_details();
    }

    void draw_controls_details()
    {
        namespace ip = pitmod::input_probe;
        if (ImGui::Checkbox("Use my buttons (off: only the D-pad, and no pit button)", &g_settings.wheel_input))
        {
            reshade::set_config_value(nullptr, kSection, "WheelInput", g_settings.wheel_input);
            pitmod::log::line("Wheel: use for our menu and the pit button %s in the Add-ons tab", g_settings.wheel_input ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Hide menu buttons and keys from the game while our menu is open", &g_settings.hide_wheel_buttons))
        {
            reshade::set_config_value(nullptr, kSection, "HideWheelButtons", g_settings.hide_wheel_buttons);
            pitmod::log::line("Wheel: hide menu buttons from the game %s in the Add-ons tab", g_settings.hide_wheel_buttons ? "enabled" : "disabled");
        }
        if (g_guard.multiplayer_latched())
            ImGui::TextUnformatted("Off in multiplayer.");
        else
        {
            if (ip::failed())
                ImGui::TextUnformatted("Wheels and button boxes can't be read: DirectInput could not be used (see the log).");
            const ip::View &view = ip::view();
            if (const char *what = ip::stuck(GetTickCount64()); what != nullptr)
                ImGui::Text("DirectInput does not answer (%s).", what);
            else if (!view.looked)
                ImGui::TextUnformatted("Looking for devices...");
            else if (view.pads.empty() && !view.gamepad.ok)
                ImGui::TextUnformatted("No wheel, gamepad or button box found.");
            for (const ip::Pad &p : view.pads)
            {
                ImGui::SeparatorText(p.name.c_str());
                ImGui::Text("%04X:%04X, %d buttons, %d hats", p.vid, p.pid, p.buttons, p.hats);
                if (!p.ok)
                {
                    ImGui::TextUnformatted("It does not answer.");
                    continue;
                }
                if (p.kind != pitmod::PadKind::other)
                {
                    ImGui::TextUnformatted("See Gamepad below.");
                    continue;
                }
                pitmod::InputState buttons = p.track.state();
                buttons.hats = {};
                ImGui::Text("Pressed: %s", pitmod::held_text(buttons).c_str());
                for (int i = 0; i < std::min(p.hats, pitmod::kMaxHats); ++i)
                    ImGui::Text("Hat %d: %s", i + 1, pitmod::hat_text(p.track.state().hats[static_cast<size_t>(i)]).c_str());
            }
        }
        if (const ip::View &view = ip::view(); view.gamepad.ok)
        {
            ImGui::SeparatorText("Gamepad");
            std::string down;
            for (int b = 1; b <= pitmod::kMaxCodes; ++b)
                if (view.gamepad.track.state().down(b))
                    down += (down.empty() ? "" : ", ") + label_of({pitmod::kPadDevice, b});
            ImGui::Text("Pressed: %s", down.empty() ? "nothing" : down.c_str());
        }
        ImGui::Separator();
        if (ImGui::Button("Look for devices again"))
            ip::rescan();
#if PITMOD_DEV
        if (ImGui::Checkbox("Log presses, and what is held at a pit request (no keyboard)", &g_settings.log_presses))
        {
            reshade::set_config_value(nullptr, kSection, "LogPresses", g_settings.log_presses);
            pitmod::log::line("Input: logging presses %s in the Add-ons tab", g_settings.log_presses ? "enabled" : "disabled");
        }
#endif
    }

    // The place, size and background of one element in ReShade.ini: <name>X, <name>Y, <name>Scale, <name>Alpha. X and Y are -1 until
    // the element is moved; then the older <name>BottomPx counts.
    void load_layout(const char *name, pitmod::layout::Element &e)
    {
        const float alpha = e.alpha;
        const std::string n = name;
        reshade::get_config_value(nullptr, kSection, (n + "X").c_str(), e.x);
        reshade::get_config_value(nullptr, kSection, (n + "Y").c_str(), e.y);
        reshade::get_config_value(nullptr, kSection, (n + "Scale").c_str(), e.scale);
        reshade::get_config_value(nullptr, kSection, (n + "Alpha").c_str(), e.alpha);
        e = pitmod::layout::checked(e, alpha);
    }
    void save_layout(const char *name, const pitmod::layout::Element &e)
    {
        const std::string n = name;
        reshade::set_config_value(nullptr, kSection, (n + "X").c_str(), e.x);
        reshade::set_config_value(nullptr, kSection, (n + "Y").c_str(), e.y);
        reshade::set_config_value(nullptr, kSection, (n + "Scale").c_str(), e.scale);
        reshade::set_config_value(nullptr, kSection, (n + "Alpha").c_str(), e.alpha);
    }

    // v1.1.11, the headset: VRFuelBarRight, ...Up, ...Depth (metres), ...Size, the same for VRTyreMenu and VRDamage; VRGrid, VRGridCm.
    constexpr const char *kVrKeys[pitmod::vr_layout::kBoxes] = {"VRFuelBar", "VRTyreMenu", "VRDamage"};
    void save_vr();
    void load_vr()
    {
        namespace vl = pitmod::vr_layout;
        float known = 0;
        const bool first = !reshade::get_config_value(nullptr, kSection, "VRTyreMenuDepth", known);
        if (first)
        {
            // An update from before v1.1.11: whoever used EasyPit in VR finds the menu and the bar where they were. The old values are
            // only read. Everybody else gets the new defaults.
            int x = vl::kOldMenuCm[0], y = vl::kOldMenuCm[1], z = vl::kOldMenuCm[2];
            const bool moved_x = reshade::get_config_value(nullptr, kSection, "VRMenuXCm", x), moved_y = reshade::get_config_value(nullptr, kSection, "VRMenuYCm", y),
                moved_z = reshade::get_config_value(nullptr, kSection, "VRMenuZCm", z);
            if (g_settings.vr_panel || moved_x || moved_y || moved_z)
            {
                g_settings.vr.layout.at[vl::menu] = vl::from_old_menu(x, y, z);
                g_settings.vr.layout.at[vl::bar] = vl::old_bar();
                pitmod::log::line("VR: the places from the version before are kept (menu %d, %d, %d cm)", x, y, z);
            }
        }
        for (int i = 0; i < vl::kBoxes; ++i)
        {
            vl::Place &p = g_settings.vr.layout.at[i];
            const std::string n = kVrKeys[i];
            reshade::get_config_value(nullptr, kSection, (n + "Right").c_str(), p.right);
            reshade::get_config_value(nullptr, kSection, (n + "Up").c_str(), p.up);
            reshade::get_config_value(nullptr, kSection, (n + "Depth").c_str(), p.depth);
            reshade::get_config_value(nullptr, kSection, (n + "Size").c_str(), p.size);
            p = vl::checked(p, i);
        }
        reshade::get_config_value(nullptr, kSection, "VRGrid", g_settings.vr.grid);
        reshade::get_config_value(nullptr, kSection, "VRGridCm", g_settings.vr.grid_cm);
        g_settings.vr.grid_cm = std::clamp(g_settings.vr.grid_cm, pitmod::vr_draw::kMinGrid, pitmod::vr_draw::kMaxGrid);
        if (first)
            save_vr();                          // so that this is done only once
    }
    void save_vr()
    {
        for (int i = 0; i < pitmod::vr_layout::kBoxes; ++i)
        {
            const pitmod::vr_layout::Place &p = g_settings.vr.layout.at[i];
            const std::string n = kVrKeys[i];
            reshade::set_config_value(nullptr, kSection, (n + "Right").c_str(), p.right);
            reshade::set_config_value(nullptr, kSection, (n + "Up").c_str(), p.up);
            reshade::set_config_value(nullptr, kSection, (n + "Depth").c_str(), p.depth);
            reshade::set_config_value(nullptr, kSection, (n + "Size").c_str(), p.size);
            PITMOD_DLOG("VR place: %s %.0f cm right, %.0f cm up, %.0f cm away, size %.0f%%", pitmod::vr_layout::kNames[i], p.right * 100.0f, p.up * 100.0f,
                p.depth * 100.0f, p.size * 100.0f);
        }
        reshade::set_config_value(nullptr, kSection, "VRGrid", g_settings.vr.grid);
        reshade::set_config_value(nullptr, kSection, "VRGridCm", g_settings.vr.grid_cm);
    }
#if PITMOD_DEV
    void log_layout(const char *what, const char *name, const pitmod::layout::Element &e)
    {
        if (e.moved())
            pitmod::log::line("Layout: %s %s at %.3f / %.3f of the free space, size %.0f%%, background %.0f%%", name, what, e.x, e.y, e.scale * 100.0f, e.alpha * 100.0f);
        else
            pitmod::log::line("Layout: %s %s at its default place, size %.0f%%, background %.0f%%", name, what, e.scale * 100.0f, e.alpha * 100.0f);
    }
#endif

    void set_editing(bool on, bool damage_only = false)
    {
        if (on)
            g_edit_damage_only = damage_only;                // also while it is on: the other tab's button takes over
        if (on == g_editing)
            return;
        g_editing = on;
        PITMOD_DLOG("Layout: editing %s", on ? "started" : "done");
        if (!on)
        {
            save_layout("FuelBar", g_settings.fuel_bar_at);   // also if the overlay was closed in the middle of a drag
            save_layout("Menu", g_settings.menu_at);
            save_layout("Damage", g_settings.damage_at);
#if PITMOD_DEV
            log_layout("is", "repair box", g_settings.damage_at);
            log_layout("is", "fuel bar", g_settings.fuel_bar_at);
            log_layout("is", "tyre menu", g_settings.menu_at);
#endif
        }
    }

    // v1.1.14: one switch for both places that move boxes, off by default.
    void grid_setting()
    {
        if (!pitmod::layout_edit::grid_settings(g_settings.grid))
            return;
        reshade::set_config_value(nullptr, kSection, "ScreenGrid", g_settings.grid.on);
        reshade::set_config_value(nullptr, kSection, "ScreenGridPx", g_settings.grid.px);
    }

    // v0.43.0: the Layout tab's one big button (called Screen until v1.1.15): the tyre menu and the fuel bar on the screen, to drag.
    void layout_settings()
    {
        namespace le = pitmod::layout_edit;
        const float fs = ImGui::GetFontSize();
        const bool editing = g_editing && !g_edit_damage_only;
        ImGui::PushStyleColor(ImGuiCol_Button, editing ? ImVec4(0.20f, 0.55f, 0.25f, 1.0f) : ImVec4(0.85f, 0.42f, 0.10f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, editing ? ImVec4(0.25f, 0.65f, 0.30f, 1.0f) : ImVec4(0.95f, 0.52f, 0.18f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.65f, 0.32f, 0.08f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        const float grid_room = ImGui::GetFrameHeight() + ImGui::CalcTextSize("Grid").x + fs * 2.0f;
        if (ImGui::Button(editing ? "Done" : "Move the menu, the fuel bar and the repair box", ImVec2(std::clamp(ImGui::GetContentRegionAvail().x - grid_room, fs * 6.0f, fs * 26.0f), fs * 2.6f)))
            set_editing(!editing);
        ImGui::PopStyleColor(4);
        ImGui::SameLine();
        grid_setting();
        if (!editing)
        {
            ImGui::TextDisabled("Shows them on the screen, to drag them where you want.");
            return;
        }
        ImGui::TextWrapped("Drag them with the mouse. Move this window away if it is in front of them.");
        bool reset = false;
        if (le::settings("fuelbar", "Fuel bar", g_settings.fuel_bar_at, &reset))
            save_layout("FuelBar", g_settings.fuel_bar_at);
        if (reset)
        {
            g_settings.fuel_bar_at = {.alpha = pitmod::fuel_bar_draw::kAlpha};
            g_settings.fuel_bar_bottom_px = pitmod::fuel_bar_draw::kBottomPx;
            reshade::set_config_value(nullptr, kSection, "FuelBarBottomPx", g_settings.fuel_bar_bottom_px);
            save_layout("FuelBar", g_settings.fuel_bar_at);
        }
        if (le::settings("menu", "Tyre menu", g_settings.menu_at, &reset))
            save_layout("Menu", g_settings.menu_at);
        if (reset)
        {
            g_settings.menu_at = {.alpha = pitmod::tyre_menu_draw::kAlpha};
            g_settings.menu_bottom_px = pitmod::tyre_menu_draw::kBottomPx;
            reshade::set_config_value(nullptr, kSection, "TyreMenuBottomPx", g_settings.menu_bottom_px);
            save_layout("Menu", g_settings.menu_at);
        }
    }

    // v1.1.12: the same for the repair box alone, in the Damage tab.
    void damage_layout_settings()
    {
        const bool editing = g_editing && g_edit_damage_only;
        if (ImGui::Button(editing ? "Done##movedamage" : "Move the repair box##movedamage"))
            set_editing(!editing, true);
        if (!editing)
            return;
        ImGui::SameLine();
        grid_setting();
        ImGui::TextWrapped("Drag it with the mouse. Move this window away if it is in front of it.");
        bool reset = false;
        if (pitmod::layout_edit::settings("damage", "Repair box", g_settings.damage_at, &reset))
            save_layout("Damage", g_settings.damage_at);
        if (reset)
        {
            g_settings.damage_at = {.alpha = pitmod::damage_draw::kBoxAlpha};
            save_layout("Damage", g_settings.damage_at);
        }
    }

    bool repair_box_possible();
    pitmod::damage_draw::Switch damage_switch();     // below: what the repair box shows now
    void toggle_repair(const char *where);

    // What the elements show while they are being placed (on the screen or in the headset) and the real one is not there.
    pitmod::TyreMenu sample_tyre_menu()
    {
        static const pitmod::TyreMenu base = pitmod::layout_edit::sample_menu();
        pitmod::TyreMenu m = base;
        m.set_available(g_menu.available_mask());
        m.set_layout(g_settings.custom_layout, g_settings.tyre_layout);
        m.set_double_press(g_settings.double_press);
        return m;
    }
    const pitmod::FuelBar::View &sample_fuel_bar()
    {
        static const pitmod::FuelBar::View v = pitmod::layout_edit::sample_fuel();
        return v;
    }

    // The tyre menu and the fuel bar. While the layout is edited: both, with sample content unless the real one is on the screen.
    void draw_elements()
    {
        namespace le = pitmod::layout_edit;
        const bool edit_all = g_editing && !g_edit_damage_only;
        const pitmod::TyreMenu sample_menu = sample_tyre_menu();
        const pitmod::layout::Rect menu = pitmod::tyre_menu_draw::draw(edit_all && !g_menu.open() ? sample_menu : g_menu, g_settings.menu_at,
            static_cast<float>(g_settings.menu_bottom_px), tyre_result(), fuel_note(), tyres_now());
        pitmod::layout::Rect bar;
        if (g_settings.fuel_bar || edit_all)
            bar = pitmod::fuel_bar_draw::draw(edit_all && !g_fuel_bar.view().visible ? sample_fuel_bar() : g_fuel_bar.view(), g_settings.fuel_bar_at,
                static_cast<float>(g_settings.fuel_bar_bottom_px));
        pitmod::damage_draw::Switch damage = damage_switch();
        if (g_editing && !damage.visible)
            damage = {.visible = true, .on = g_settings.repair.on, .damaged = true};
        if (g_editing)
            damage.level = 1.0f;
        const pitmod::layout::Rect damage_rect = pitmod::damage_draw::box(damage, g_settings.damage_at, static_cast<double>(GetTickCount64() % 3600000) / 1000.0);
        if (!g_editing)
            return;
        const pitmod::layout::Rect shown[3] = {damage_rect, edit_all ? bar : pitmod::layout::Rect{}, edit_all ? menu : pitmod::layout::Rect{}};
        le::draw_grid(g_settings.grid, shown, 3);
        bool dropped = false;
        le::handle("##ams2pitmod_edit_damage", "Repair box", g_settings.damage_at, damage_rect, g_settings.grid, &dropped);
        if (dropped)
            save_layout("Damage", g_settings.damage_at);
        if (!edit_all)
            return;
        le::handle("##ams2pitmod_edit_fuelbar", "Fuel bar", g_settings.fuel_bar_at, bar, g_settings.grid, &dropped);
        if (dropped)
            save_layout("FuelBar", g_settings.fuel_bar_at);
        le::handle("##ams2pitmod_edit_menu", "Tyre menu", g_settings.menu_at, menu, g_settings.grid, &dropped);
        if (dropped)
            save_layout("Menu", g_settings.menu_at);
    }

    bool g_repair_box = false;    // the repair box is on the screen and has its button (repair::box_shown); with Always it may have faded out
    pitmod::repair::BoxFade g_repair_fade;

    bool menu_eligible(const ams2::SharedMemory &sm) { return sm.mGameState == ams2::GAME_INGAME_PLAYING && g_guard.active(); }

    void poll_dpad(const ams2::SharedMemory &sm)
    {
        const ULONGLONG now = GetTickCount64();
        // v1.1.24: only our own reading. The game's mDPad would also move the menu after the driver took the D-pad off its boxes.
        const pitmod::DPadInput::Presses p = g_dpad.update(g_wheel.menu, now);
        // Presses only reach the menu while it is open and the game is playing in a guarded session. A press in the
        // same poll as a pause, or before the menu opened, goes nowhere (the game still sees it as always).
        const bool forward = g_settings.tyre_menu && g_menu.consuming() && menu_eligible(sm);
        for (int i = 0; i < p.count; ++i)
        {
            g_dpad_last_press_ms = now;
            PITMOD_DLOG("D-pad press: %s  (#%llu, mDPad 0x%X, ours 0x%X, game %s)%s", pitmod::dpad_dir_name(p.dir[i]),
                static_cast<unsigned long long>(g_dpad.press_count(p.dir[i])), sm.mDPad, g_wheel.menu, pitmod::names::game_state(sm.mGameState),
                forward ? " -> tyre menu" : "");
            if (forward)
            {
                pitmod::TyreMenu::Events ev;
                g_menu.press(p.dir[i], now, &ev);
                log_menu_events(ev, &sm);
            }
        }
        // Confirm, Move right / Move left (a knob: each click counts) and the box buttons of the own layout.
        const std::array<uint32_t, pitmod::kActions> actions = g_wheel_actions;
        g_wheel_actions = {};
        for (size_t a = pitmod::kConfirmAction; a < pitmod::kActions; ++a)
            for (uint32_t n = 0; n < std::min<uint32_t>(actions[a], 8); ++n)
            {
                if (a == pitmod::kDamageAction)              // only while its box is shown; else the press is the game's alone
                {
                    static pitmod::repair::Toggle button;
                    if (g_repair_box && repair_box_possible() && menu_eligible(sm) && button.press(now))
                        toggle_repair("by its button");
                    continue;
                }
                PITMOD_DLOG("Wheel press: %s%s", pitmod::kActionNames[a], forward ? " -> tyre menu" : "");
                if (!forward)
                    continue;
                pitmod::TyreMenu::Events ev;
                if (a == pitmod::kConfirmAction)
                    g_menu.confirm(now, &ev);
                else if (a == pitmod::kMoveRightAction || a == pitmod::kMoveLeftAction)
                    g_menu.step(a == pitmod::kMoveRightAction ? 1 : -1, now, &ev);
                else
                    g_menu.press_box(static_cast<int>(a) - pitmod::kBoxAction, now, &ev);
                log_menu_events(ev, &sm);
            }
    }

    // Hides the D-pad and the wheel's menu buttons from the game while our menu takes the presses. Hooked only with an option on and in a guarded single-player session.
    void update_dpad_filter(const ams2::SharedMemory *sm, bool stable)
    {
        namespace dh = pitmod::dpad_hook;
        static bool failed = false, was_on = false;
#if PITMOD_DEV
        static dh::Stats at_open;
#endif
        const ULONGLONG now = GetTickCount64();
        const bool buttons = g_settings.hide_wheel_buttons && g_settings.wheel_input;
        const auto &damage_binds = g_binds.slot[pitmod::kDamageAction];
        const bool damage_button = buttons && damage_binds != std::array<pitmod::Bind, pitmod::kSlots>{};   // also with the tyre menu off
        const bool option = ((g_settings.dpad_filter || buttons) && g_settings.tyre_menu) || damage_button;
        const bool want = option && g_guard.active() && pitmod::build_guard::allows(pitmod::build_guard::Feature::input_hooks);
        if (want && stable && !dh::installed() && !failed)
        {
            const auto quiet = pitmod::input_probe::try_quiet();    // it calls DirectInput, and we are drawing
            if (!quiet.owns_lock())
                return;                                             // next frame
            const char *why = "";
            failed = !dh::install(&why);   // until the game is started again
            pitmod::log::line("D-pad filter: %s%s%s", failed ? "NOT connected" : "connected to the game's wheel and gamepad input", *why != '\0' ? ": " : "", why);
            if (!failed)
                pitmod::log::line("D-pad filter: %d DirectInput function table(s), XInput %s", dh::stats().tables, dh::stats().xinput ? "yes" : "no");
        }
        const bool remove = !want && dh::installed() && (stable || g_guard.multiplayer_latched() || !option);
        const bool ready = want && dh::installed() && sm != nullptr && menu_eligible(*sm);
        const bool on = ready && g_settings.tyre_menu && g_menu.consuming();
        const bool damage_on = ready && damage_button && g_repair_box && repair_box_possible();
        dh::set_masks(g_wheel.masks);
        dh::set_filtering(on && g_settings.dpad_filter, now, on && buttons, damage_on);
#if PITMOD_DEV
        static bool damage_was_on = false;
        if (damage_on != damage_was_on)
        {
            damage_was_on = damage_on;
            pitmod::log::line("Repairs button: %s", damage_on ? "ours, hidden from the game" : "the game's again");
        }
#endif
        if (on != was_on)
        {
            was_on = on;
#if PITMOD_DEV
            const dh::Stats s = dh::stats();
            if (on)
                pitmod::log::line("D-pad filter: ON, hidden from the game: D-pad %s (%d device(s) with a hat, XInput %s), menu buttons %s (%d device(s), keyboard %s)",
                    g_settings.dpad_filter ? "yes" : "no", s.hats, s.xinput ? "yes" : "no", buttons ? "yes" : "no", s.wheels, s.keyboard ? "seen" : "not seen");
            else
                pitmod::log::line("D-pad filter: OFF, %u presses kept from the game (%u reads changed)", s.presses_hidden - at_open.presses_hidden, s.reads_changed - at_open.reads_changed);
            at_open = s;
#endif
        }
        if (remove)
        {
            dh::uninstall();
            pitmod::log::line("D-pad filter: disconnected");
        }
    }

    // On the way into the pits (v1.1.6, v1.1.7): from the turn onto the pit road, long before the line where mPitMode changes, until the car
    // stops in its box or is out of the pit lane. Only reads. Where the game's path of the car can't be read, the pit lane between its two
    // lines is all there is.
    // Where the game keeps the car on the main track's path until the line (Fontana), its place on the track map tells (v1.1.8).
    pitmod::pit_signals::PitRoad g_pit_road;
    pitmod::pit_signals::RoadMap g_road_map;
    pitmod::pit_signals::RoadMap::Near g_near_road;
    bool on_pit_road(const ams2::SharedMemory &sm)
    {
        static bool map_read = false;
        if (!g_guard.active() || sm.mGameState == ams2::GAME_INGAME_RESTARTING)
        {
            g_pit_road.reset();
            g_road_map.set({});
            g_near_road = {};
            map_read = false;
        }
        else if (sm.mGameState == ams2::GAME_INGAME_PLAYING)
        {
            const pitmod::pit_signals::Values v = pitmod::pit_signals::live();
            if (v.ok && !map_read)
            {
                map_read = true;
                const pitmod::pit_signals::Road r = pitmod::pit_signals::live_road();
                g_pit_road.set_line(r.ok ? r.steps : -1);
                pitmod::log::line("Pit road: the pit line is at segment %d (%s)", r.ok ? r.steps : -1, r.ok ? "track map" : "not in the track map: learned at the first pit entry");
                const pitmod::pit_signals::Map map = pitmod::pit_signals::live_map();
                g_road_map.set(map);
                if (const char *fault = pitmod::pit_signals::map_fault(map))
                    pitmod::log::line("Pit road: this track's map looks wrong (%s): not used in this session, the game's path and the pit line still open the box", fault);
                else
                    pitmod::log::line("Pit road: on the track map it is apart from the track from %.0f m before the line (0: not usable, only the game's path counts)", g_road_map.length());
            }
            const auto *p = viewed(sm);
            if (p != nullptr && g_road_map.wrong_at_entry(GetTickCount64(), sm.mPitMode, p->mWorldPosition[0], p->mWorldPosition[2]))
                pitmod::log::line("Pit road: this track's map looks wrong (the car crossed the pit line over %.0f m from where the map has it): not used any more in this session, the game's path and the pit line still open the box",
                    pitmod::pit_signals::RoadMap::kLineOffM);
            const pitmod::pit_signals::RoadMap::Near before = g_near_road;
            g_near_road = p != nullptr ? g_road_map.look(p->mWorldPosition[0], p->mWorldPosition[2]) : pitmod::pit_signals::RoadMap::Near{};
#if PITMOD_DEV
            static int changes = 0;                         // for test PL4; a car on the edge must not fill the log
            if (g_settings.pit_signals && g_near_road.on != before.on && p != nullptr && ++changes <= 500)
            {
                const auto &n = g_near_road.on ? g_near_road : before;
                pitmod::log::line("Pit signals: map: the car is %s the pit road, %.0f m before the line (%.1f m from the road's middle, %.1f m from the track's), lap distance %.0f m, %.0f km/h, pit mode %u",
                    g_near_road.on ? "ON" : "off", n.to_line, n.road, n.track, p->mCurrentLapDistance, sm.mSpeed * 3.6f, sm.mPitMode);
            }
#else
            (void)before;
#endif
            return g_pit_road.update(GetTickCount64(), v, sm.mPitMode, g_near_road.on);
        }
        return false;                                       // paused: the box is away, the road is kept
    }

    void update_menu(const ams2::SharedMemory &sm)
    {
        pitmod::TyreMenu::Inputs in;
        in.pit_requested = sm.mPitSchedule == ams2::PIT_SCHEDULE_PLAYER_REQUESTED;
        in.playing = sm.mGameState == ams2::GAME_INGAME_PLAYING;
        in.guard_active = g_settings.tyre_menu && g_guard.active();
        in.no_request = sm.mPitSchedule == ams2::PIT_SCHEDULE_NONE || sm.mGameState == ams2::GAME_INGAME_RESTARTING || !g_guard.active();
        in.in_box = sm.mPitMode == ams2::PIT_MODE_IN_PIT;
        in.leaving = sm.mPitMode == ams2::PIT_MODE_DRIVING_OUT_OF_PITS;
        if (in.no_request)
            g_no_tyre_due = false;
        log_menu_events(g_menu.update(in, GetTickCount64()), &sm);
        update_no_tyre(sm);
        update_fuel_request(sm);
        update_after_stop(sm, in);
        in.guard_active = g_guard.active();                  // on the way into the pits the box also comes with the tyre menu off
        const bool was_open = g_repair_box, road = on_pit_road(sm);
        // v1.1.10: due, but only on the screen (and the button only ours) while the car has damage the box can switch.
        static bool was_due = false;
        const bool due = pitmod::repair::box_open(in, g_menu.open(), road), damaged = pitmod::repair::damaged(sm.mAeroDamage, sm.mSuspensionDamage);
        const bool just_due = due && !was_due, always = g_settings.repair_box_always;
        was_due = due;
        g_repair_box = pitmod::repair::box_shown(always, in, sm.mPitMode == ams2::PIT_MODE_IN_GARAGE, g_menu.open(), road, damaged);
        g_repair_fade.update(GetTickCount64(), always && g_repair_box, due && damaged, damaged);
        if (just_due && !damaged && !always)
            pitmod::log::line("Repair box: not shown (no damage)");
        if (g_repair_box != was_open)
        {
            const char *why = !was_open && always ? "OPEN (always on screen)" : !was_open && !just_due ? "OPEN (the car is damaged now)" : !was_open ? (g_pit_road.early_by_map() && road ? "OPEN (pit road, map)" : g_pit_road.early() && road ? "OPEN (pit road)" : g_menu.open() ? "OPEN (tyre menu)" : "OPEN (pit line fallback)")
                : due ? "CLOSE (no damage any more)" : !in.playing ? "CLOSE (paused)" : in.in_box ? "CLOSE (in the box)" : "CLOSE";
            pitmod::log::line("Repair box: %s, repairs %s", why, g_settings.repair.on ? "ON" : "OFF");
        }
    }

    pitmod::FuelModel::Sample fuel_sample(const ams2::SharedMemory &sm)
    {
        pitmod::FuelModel::Sample s;
        s.ms = GetTickCount64();
        s.playing = sm.mGameState == ams2::GAME_INGAME_PLAYING;
        s.session = sm.mSessionState;
        s.race_state = sm.mRaceState;
        s.pit_mode = sm.mPitMode;
        s.flag = sm.mHighestFlagColour;
        s.yellow_state = sm.mYellowFlagState;
        s.track_len = sm.mTrackLength;
        s.fuel = fuel_litres(sm);
        s.capacity = sm.mFuelCapacity;
        s.time_left = sm.mEventTimeRemaining;
        s.duration = sm.mSessionDuration;
        s.add_laps = sm.mSessionAdditionalLaps;
        s.laps_in_event = sm.mLapsInEvent;
        if (const auto *p = viewed(sm))
        {
            s.laps = p->mLapsCompleted;
            s.lap_dist = p->mCurrentLapDistance;
        }
        const int n = std::min(sm.mNumParticipants, static_cast<int>(ams2::STORED_PARTICIPANTS_MAX));
        for (int i = 0; i < n; ++i)
            if (sm.mParticipantInfo[i].mRacePosition == 1)
            {
                s.leader_laps = sm.mParticipantInfo[i].mLapsCompleted;
                s.leader_dist = sm.mParticipantInfo[i].mCurrentLapDistance;
                s.leader_last_lap = sm.mLastLapTimes[i];
                break;
            }
        return s;
    }

    // Race minute of the next rain, 0 = none. The forecast knows best; the typed minute is for when it can't be read.
    void apply_fuel_settings()     // CooldownLaps and FuelMargin, to the one model that the fuel bar and the litres come from
    {
        float &laps = g_settings.cooldown_laps;
        laps = laps >= 0.0f && laps <= 3.0f ? std::round(laps * 10.0f) / 10.0f : 1.0f;
        pitmod::FuelModel::Settings m = g_fuel.settings();
        m.cooldown_laps = laps;
        m.safety_margin = g_settings.fuel_margin;
        g_fuel.set_settings(m);
    }

    float rain_minute()
    {
        if (g_settings.rain_forecast && g_rain.state() != pitmod::RainForecast::State::unknown)
            return std::max(0.0f, g_rain.rain_minute());
        return g_settings.rain_minute;
    }

    const char *rain_state_name()
    {
        switch (g_rain.state())
        {
        case pitmod::RainForecast::State::unknown: return "not known";
        case pitmod::RainForecast::State::dry: return "no more rain";
        case pitmod::RainForecast::State::coming: return "rain coming";
        case pitmod::RainForecast::State::raining: return "raining";
        }
        return "?";
    }

    // Once a second while racing.
    void update_rain(const pitmod::FuelModel::Sample &s)
    {
        if (!g_settings.rain_forecast || s.race_state != ams2::RACESTATE_RACING || s.session != ams2::SESSION_RACE)
        {
            g_rain.reset();
            return;
        }
        if (!s.playing || s.ms < g_rain_at)
            return;
        g_rain_at = s.ms + 1000;
        const pitmod::game_probe::Forecast f = pitmod::game_probe::live_forecast();
        pitmod::RainForecast::Input in;
        if (f.ok && f.count <= pitmod::RainForecast::kMaxPoints)
        {
            in.count = f.count;
            for (int i = 0; i < f.count; ++i)
                in.points[i] = {f.slots[i].hour, pitmod::RainForecast::is_wet(f.slots[i].name)};
            in.clock = f.clock;
            in.race_seconds = g_fuel.race_seconds();
        }
        const auto before = g_rain.state();
        const float minute = g_rain.rain_minute();
        g_rain.update(in);
        if (g_rain.state() != before || std::fabs(g_rain.rain_minute() - minute) > 0.5f)
            PITMOD_DLOG("Rain: %s, minute %.1f (now %.1f, weather clock x%.1f)", rain_state_name(), g_rain.rain_minute(), in.race_seconds / 60.0f, g_rain.speed());
    }

    void log_fuel(const char *what, const pitmod::FuelModel::Sample &s)
    {
        const auto o = g_fuel.outlook(-1, g_fuel_bar.view().target_is_rain ? g_fuel_bar.view().rain_minute : -1.0f);
        pitmod::log::line("Fuel: %s  lap %u, tank %.2f L, %.2f L/lap (%s, %zu clean laps), lasts %.1f laps to minute %.1f | %s %.1f laps, needs %.1f L: %s",
            what, s.laps, s.fuel, o.per_lap, pitmod::fuel_quality_name(o.quality), g_fuel.clean_laps(), o.laps, o.race_minutes,
            !o.has_target ? "no target" : g_fuel_bar.view().target_is_rain ? "rain in" : "finish in", o.target_laps, o.needed, pitmod::fuel_zone_name(o.zone));
    }

    // Steps 7 and 8: only in a guarded single-player session. Read-only, nothing goes to the game.
    void update_fuel(const ams2::SharedMemory &sm)
    {
        if (!g_guard.active())
        {
            g_rain.reset();
            g_fuel_bar.hide();
            return;
        }
        char car[sizeof(g_fuel_car)];
        copy_str(car, sm.mCarName);
        if (std::strcmp(car, g_fuel_car) != 0)
        {
            std::memcpy(g_fuel_car, car, sizeof(car));
            g_fuel.reset();
            g_fuel_bar.hide();
        }
        const pitmod::FuelModel::Sample s = fuel_sample(sm);
        g_fuel.update(s);
        update_rain(s);
        // v1.1.21: where the fuel stops by itself: what the crew was told, only if those are the litres the mod asked for. Else the game's
        // own amount goes in, and the bar shows what the driver should wait for.
        const float told = s.pit_mode == ams2::PIT_MODE_IN_PIT && pitmod::crew_log::installed() ? pitmod::crew_log::stop_facts().fuel_told : -1.0f;
        const bool ours = g_settings.set_fuel && g_tyre.fuel_status == pitmod::game_tyre::Status::ok && std::fabs(told - static_cast<float>(g_tyre.fuel_target)) < 0.6f;
        g_fuel_bar.set_crew_litres(ours ? told : -1.0f);
        const auto e = g_fuel_bar.update(g_fuel, s, rain_minute(), g_settings.aim_for_rain || (g_menu.fuel_picked() && g_menu.fuel_choice() == pitmod::FuelChoice::rain),
            g_settings.rain_forecast && g_rain.state() == pitmod::RainForecast::State::raining);
        if (e.type == pitmod::FuelBar::Event::Type::stopped)
            log_fuel("in the box", s);
        else if (e.type == pitmod::FuelBar::Event::Type::left)
        {
            log_fuel("left the box", s);
            const auto &v = g_fuel_bar.view();
            if (v.finish_box_to >= 0.0f)
                pitmod::log::line("Fuel bar: flag at %.1f L, margin to %.1f L, box to %.1f L, arrived with %.1f L, left with %.1f L", v.flag_at, v.finish_box_from, v.finish_box_to, v.arrived, v.fuel);
        }
#if PITMOD_DEV
        else if (s.laps != g_fuel_lap && s.race_state == ams2::RACESTATE_RACING)
            log_fuel("lap done", s);
#endif
        g_fuel_lap = s.laps;
    }

    // Step 10: the pit button stops the refuelling. Every press in the box and every result goes to the log.
    void update_release(const ams2::SharedMemory &sm)
    {
        namespace cl = pitmod::crew_log;
        static bool was_released = false, was_pressed = false;
        static const char *was_holding = "";
        static ULONGLONG pressed_at = 0;
        const ULONGLONG now = GetTickCount64();
        static_assert(ams2::SESSION_PRACTICE == pitmod::kPractice && ams2::SESSION_RACE == pitmod::kRace);
        const char *not_here = !pitmod::build_guard::allows(pitmod::build_guard::Feature::pit_button) ? "not available on this game version" :
            !cl::installed() ? "not connected to the pit crew" :
            pitmod::button_not_here(sm.mSessionState, g_settings.leave_early_race, g_guard.active(), cl::game_mode());
        // Unverified game version: while driving, the game's offline/online value must be 1 or 2 (10 s of anything else: pit button RED).
        static ULONGLONG odd_since = 0;
        if (cl::installed() && cl::button_known() && sm.mGameState == ams2::GAME_INGAME_PLAYING)
        {
            const int gm = cl::game_mode();
            const bool sane = gm == pitmod::kOffline || gm == pitmod::kOnline;
            odd_since = sane ? 0 : odd_since != 0 ? odd_since : now;
            char what[64];
            std::snprintf(what, sizeof(what), "the game's offline/online value is %d", gm);
            if (sane || now >= odd_since + 10000)
                pitmod::build_guard::live(pitmod::build_guard::Feature::pit_button, sane, what);
        }
        else
            odd_since = 0;
        static const char *was_not_here = nullptr;
        if (g_settings.leave_early && cl::installed() && not_here != was_not_here)
        {
            was_not_here = not_here;
            pitmod::log::line("Pit button: %s%s (%s, game mode %d)", *not_here == '\0' ? "works here" : "does not work here: ", not_here,
                pitmod::names::session_state(sm.mSessionState), cl::game_mode());
        }
        const bool in_box = sm.mGameState == ams2::GAME_INGAME_PLAYING && sm.mPitMode == ams2::PIT_MODE_IN_PIT;
        g_standing_since = !in_box ? 0 : g_standing_since != 0 ? g_standing_since : now;
        const bool on = g_settings.leave_early && *not_here == '\0';
        cl::set_button(on);
        cl::set_wait_for_go(g_settings.wait_for_crew);
        cl::set_crew_finish(g_settings.crew_finish);
        cl::set_playing(now, on && in_box);
        pitmod::game_tyre::set_after_update(&cl::tick);

        if (!g_wheel.pit.empty() && in_box && g_settings.leave_early && g_guard.active())
        {
            pitmod::log::line("Pit button: pressed on the %s", g_wheel.pit.c_str());
            cl::repair_tick(now, sm.mGameState == ams2::GAME_INGAME_PLAYING);
            const char *why = *not_here == '\0' ? cl::press(now) : not_here;
            if (*why != '\0')
                pitmod::log::line("Pit button: press NOT used: %s%s", why, *not_here == '\0' && cl::button_state(now).repair_pressed ? " (a repair: REPAIRING blinks, the crew finishes)" : "");
            else
            {
                pressed_at = now;
                pitmod::log::line("Pit button: PRESSED, tank %.2f L, %.2f L went in; from now on the crew puts in 0 L", fuel_litres(sm), cl::button_state(now).added);
            }
        }

        cl::repair_tick(now, sm.mGameState == ams2::GAME_INGAME_PLAYING);
        const cl::ButtonState b = cl::button_state(now);
        // v0.48.0: the repair phase (fuel and tyres done, the stop waits for the repair), in the log once when it begins and ends.
        static float was_repair_s = -1.0f;
        if (b.repair_s >= 0.0f && was_repair_s < 0.0f)
            pitmod::log::line("Pit button: fuel and tyres done, the stop waits for a repair (REPAIRING on the fuel bar)%s", b.pressed ? ", pressed before" : "");
        else if (b.repair_s < 0.0f && was_repair_s >= 0.0f)
            pitmod::log::line("Pit button: repair phase over after %.1f s", static_cast<double>(was_repair_s));
        was_repair_s = b.repair_s;
        if (b.pressed && b.holding != was_holding)
            pitmod::log::line("Pit button: %s%s", *b.holding != '\0' ? "the car waits for: " : "all jobs are done, letting the car go", b.holding);
        was_holding = b.pressed ? b.holding : "";
        static const char *was_problem = "";
        if (b.pressed && *b.rear_problem != '\0' && b.rear_problem != was_problem)
            pitmod::log::line("Pit button: the crew has to fit the rear tyres itself: %s", b.rear_problem);
        was_problem = b.pressed ? b.rear_problem : "";
        const bool gone = b.released || b.crew_ended;      // the mod let the car go, or the crew did after a press (v0.37.0)
        if (b.released && !was_released)
            pitmod::log::line("Pit button: the car may go %.1f s after the press, tank %.2f L", static_cast<double>(now - pressed_at) / 1000.0, fuel_litres(sm));
        was_released = b.released;
        static bool was_in_box = false;
        const bool box = sm.mPitMode == ams2::PIT_MODE_IN_PIT;
        if (was_in_box && !box && was_pressed)
            pitmod::log::line("Pit button: left the box %.1f s after the press, tank %.2f L, %s", static_cast<double>(now - pressed_at) / 1000.0, fuel_litres(sm),
                b.released ? "let go by the mod" : b.crew_ended ? "let go by the crew, its own ending" : "let go by the crew");
        // Back in the box: the text of the last stop stays away until the crew begins.
        static bool old_text = false;
        old_text = b.pressed && (old_text || (box && !was_in_box));
        was_in_box = box;
        was_pressed = b.pressed;

        // "GO!" stays while the bar is still there after the stop: the car leaves the box right away.
        static ULONGLONG released_at = 0;
        if (gone && in_box)
            released_at = now;
        const bool going = gone && now < released_at + pitmod::FuelBar::kLingerMs;
        const std::string text = on && !old_text && (in_box || going) ? cl::button_text(b) : "";
        g_fuel_bar.set_hint(text.c_str(), on && in_box && b.can_press);
        g_fuel_bar.set_repair(cl::installed() && in_box && b.repair_box, b.repair_s, b.repair_pressed, b.repair_message);
        // The pit stop time in the corner of the bar: from the jacks (or the first fuel) to the release. Only reads what the crew asked for.
        static pitmod::PitTimer timer;
        bool work = false;
        if (cl::installed() && box)
        {
            const cl::StopFacts f = cl::stop_facts();
            work = f.lift > 0.0f || f.fuel_calls > 0;
        }
        timer.update(now, box, cl::installed(), work, gone);
        g_fuel_bar.set_stop_time(g_fuel_bar.view().visible ? timer.seconds(now) : -1.0f);
#if PITMOD_DEV
        // In the log without the seconds, only when it changes.
        static std::string was_text;
        const std::string plain = text.substr(0, text.rfind(", ") != std::string::npos && text.ends_with(" s left") ? text.rfind(", ") : text.size());
        if (plain != was_text && !plain.empty())
            pitmod::log::line("Pit button: our fuel bar says \"%s\"%s", text.c_str(), g_fuel_bar.view().visible ? "" : " (but it is not shown)");
        was_text = plain;
#endif
    }

#if PITMOD_DEV
    // The numbers of a car's pit crew, as in its pitcontroller.bin, for the log.
    std::string crew_numbers(const uint32_t (&crew)[32])
    {
        std::string all;
        char t[32];
        for (int i = 0; i < 32; ++i)
        {
            float f;
            std::memcpy(&f, &crew[i], 4);
            if (i == 2 || i == 15)
                std::snprintf(t, sizeof(t), " %u", crew[i]);
            else
                std::snprintf(t, sizeof(t), " %.4g", f);
            all += t;
        }
        return all;
    }
#endif

#if PITMOD_DEV
    // Crews tab (dev build only, v0.32.0): which kinds of pit crew still need a stop to measure their wait, and what was measured in this
    // game run. A kind is known by its crew file's numbers (tyre times, +0x18, all at once), as in CrewStop::wait_s. Nothing is saved: the
    // numbers go to the log, and into CrewStop's table after a test round.
    struct CrewKey
    {
        float front = 0, rear = 0, v18 = 0;
        bool all = false;
    };
    bool same_kind(const CrewKey &a, const CrewKey &b)
    {
        using C = pitmod::CrewStop;
        return C::is(a.front, b.front) && C::is(a.rear, b.rear) && C::is(a.v18, b.v18) && a.all == b.all;
    }
    float kind_wait(const CrewKey &k) { return pitmod::CrewStop::wait_s(k.front, k.rear, k.v18, k.all); }
    const char *kind_name(const CrewKey &k) { return pitmod::CrewStop::crew_kind(k.front, k.rear, k.v18, k.all); }
    bool kind_unknown(const CrewKey &k) { return std::strcmp(kind_name(k), "unknown") == 0; }

    // From crew notes: kinds whose driver's crew was never measured, or that only share the numbers of a measured kind.
    struct ToTest
    {
        const char *name, *cars;
        CrewKey key;
    };
    const ToTest kToTest[] = {
        {"GT4 (and older mod cars)", "Camaro GT4.R, Audi R8 LMS GT4, Mercedes AMG GT4, Aston Martin Vantage GT4, Ginetta G55; Sierra RS500, F40 LM, 787B", {11.8f, 12.0f, 3.0f, false}},
        {"Copa Truck", "Iveco, Mercedes, MAN, VW", {20.0f, 22.5f, 3.0f, false}},
        {"Audi R8 LMP", "Audi R8 LMP", {7.7f, 8.4f, 4.0f, false}},
        {"DTM and Group A (GT1's numbers)", "Mercedes Evo2 DTM, BMW M3 E30 Group A, Alfa 155 DTM", {8.2f, 8.9f, 4.0f, false}},
        {"Stock Car (GTE's numbers)", "Stock Cruze, Corolla 2023", {6.2f, 6.5f, 3.0f, false}},
        {"Formula Classic Gen3 (Gen2's numbers)", "Formula Classic Gen3 models 1, 2, 4", {5.4f, 5.6f, 4.0f, true}},
        {"Formula Edge (Formula V8's numbers)", "Formula Edge Gen1 models 2 and 3", {3.2f, 3.3f, 2.5f, true}},
        {"Formula Retro", "Retro Gen1, Retro V12, Lotus 72E, McLaren M23", {35.0f, 35.0f, 8.0f, true}},
        {"Corvette C3", "C3 RC, C3 RCC", {25.0f, 25.0f, 2.0f, true}},
        {"Porsche 911 RSR 1974", "Porsche 911 RSR 74", {12.3f, 12.3f, 2.0f, true}},
        {"Road car (Maserati)", "Maserati GT2 Stradale", {7.2f, 7.5f, 5.0f, false}},
        {"Road car (Audi)", "Audi R8 V10 GT", {12.8f, 13.0f, 5.0f, false}},
        {"Road car (Viper)", "Viper ACR", {14.3f, 14.5f, 5.0f, false}},
    };

    struct CrewMeasure
    {
        std::string car;
        CrewKey key;
        float wait = 0, gap = 0, used = 0;
        int tyres = 0;
    };
    struct CrewOnTrack
    {
        CrewKey key;
        std::string cars;      // up to three folder names
        int count = 0;
    };
    std::vector<CrewMeasure> g_crew_measured;            // this game run only
    std::vector<CrewOnTrack> g_crews_on_track;           // kinds seen on the track this game run
    std::string g_crew_car;
    CrewKey g_crew_now;
    bool g_crew_now_known = false;

    const CrewMeasure *measured(const CrewKey &k)
    {
        const CrewMeasure *longest = nullptr;
        for (const CrewMeasure &m : g_crew_measured)
            if (same_kind(m.key, k) && (longest == nullptr || m.wait > longest->wait))
                longest = &m;
        return longest;
    }

    void note_measured(const pitmod::CrewStop::Measured &m)
    {
        if (!g_crew_now_known)
        {
            pitmod::log::line("Crew wait measured: %s, %.2f s after the last tyre (until #29 %.2f s), but the crew's numbers were not read: not used", g_crew_car.c_str(), m.wait_s, m.gap_s);
            return;
        }
        CrewMeasure x{g_crew_car, g_crew_now, m.wait_s, m.gap_s, kind_wait(g_crew_now), m.tyres};
        g_crew_measured.push_back(x);
        pitmod::log::line("Crew wait measured: %s, crew %.2f/%.2f/%.2f%s (kind %s), %.2f s from the last tyre to the jacks going down, %.2f s to #29, tyres %d; "
            "the mod uses %.2f s%s", x.car.c_str(), x.key.front, x.key.rear, x.key.v18, x.key.all ? " all" : "", kind_name(x.key), x.wait, x.gap, x.tyres, x.used,
            x.wait > x.used + 0.05f ? ": LONGER than the mod's wait, put it in the table" : kind_unknown(x.key) ? " (not measured before: put it in the table)" : "");
    }

    // Every 5 s in a session: the crews of all cars on the track (read only, game_reads).
    void update_crews_on_track(ULONGLONG now, bool stable)
    {
        namespace gp = pitmod::game_probe;
        static ULONGLONG next = 0;
        if (!stable || !g_guard.active() || now < next || !pitmod::build_guard::allows(pitmod::build_guard::Feature::game_reads))
            return;
        next = now + 5000;
        static gp::CrewCar cars[gp::kMaxCars];
        static std::vector<std::string> seen;
        const int n = gp::live_crews(cars);
        for (int i = 0; i < n && seen.size() < 1000; ++i)
        {
            if (std::find(seen.begin(), seen.end(), cars[i].folder) != seen.end())
                continue;
            seen.emplace_back(cars[i].folder);
            const CrewKey k{cars[i].f(3), cars[i].f(4), cars[i].f(6), cars[i].crew[2] == 1};
            if (!std::isfinite(k.front) || k.front <= 0.0f || k.front > 100.0f)
                continue;
            auto it = std::find_if(g_crews_on_track.begin(), g_crews_on_track.end(), [&](const CrewOnTrack &c) { return same_kind(c.key, k); });
            if (it == g_crews_on_track.end())
            {
                g_crews_on_track.push_back({k, "", 0});
                it = g_crews_on_track.end() - 1;
                pitmod::log::line("Crews: new kind on the track: %.2f/%.2f/%.2f%s (%s, wait %.2f s), first car %s", k.front, k.rear, k.v18, k.all ? " all" : "",
                    kind_name(k), kind_wait(k), cars[i].folder);
            }
            if (++it->count <= 3)
            {
                std::string folder = cars[i].folder;
                const size_t slash = folder.find_last_of("\\/");
                it->cars += (it->cars.empty() ? "" : ", ") + (slash != std::string::npos ? folder.substr(slash + 1) : folder);
            }
        }
    }

    void draw_crews_tab()
    {
        ImGui::TextWrapped("The pit button never lets a car go before its crew would. For a kind of crew nobody has measured, the mod waits %.1f s after the "
            "last tyre (the longest of any crew): there the button only saves the fuel. To measure a kind: a normal stop with new tyres, WITHOUT the "
            "pit button, and no repairs. Nothing is saved: the numbers go to EasyPit.log and into the mod's table after a test round.",
            pitmod::CrewStop::kUnknownWaitS);
        ImGui::Separator();
        if (g_crew_now_known)
        {
            const CrewMeasure *m = measured(g_crew_now);
            ImGui::Text("This car: %s", g_crew_car.c_str());
            ImGui::TextColored(kind_unknown(g_crew_now) ? ImVec4(1.0f, 0.75f, 0.3f, 1.0f) : ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "Crew kind: %s (%.2f / %.2f s, %.2f%s), the mod waits %.2f s%s",
                kind_name(g_crew_now), g_crew_now.front, g_crew_now.rear, g_crew_now.v18, g_crew_now.all ? ", all at once" : "", kind_wait(g_crew_now),
                m != nullptr ? "" : kind_unknown(g_crew_now) ? "  - NOT measured: please do a stop with tyres, no pit button" : "");
            if (m != nullptr)
                ImGui::Text("Measured now: %.2f s", m->wait);
        }
        else
            ImGui::TextDisabled("This car: %s - its crew is read when it stands in the box (pit stop or garage exit)", g_crew_car.empty() ? "-" : g_crew_car.c_str());

        ImGui::Separator();
        ImGui::Text("To test");
        const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
        if (ImGui::BeginTable("##ams2pitmod_crews_totest", 4, flags))
        {
            ImGui::TableSetupColumn("Class");
            ImGui::TableSetupColumn("Cars");
            ImGui::TableSetupColumn("Mod waits");
            ImGui::TableSetupColumn("Measured (this game run)");
            ImGui::TableHeadersRow();
            for (const ToTest &t : kToTest)
            {
                const CrewMeasure *m = measured(t.key);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", t.name);
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", t.cars);
                ImGui::TableNextColumn();
                ImGui::Text("%.2f s%s", kind_wait(t.key), kind_unknown(t.key) ? " (longest)" : "");
                ImGui::TableNextColumn();
                if (m != nullptr)
                    ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "done: %.2f s", m->wait);
                else
                    ImGui::TextDisabled("not yet");
            }
            ImGui::EndTable();
        }

        ImGui::Separator();
        ImGui::Text("Crews on the track this game run, not measured yet");
        int shown = 0;
        for (const CrewOnTrack &c : g_crews_on_track)
        {
            if (!kind_unknown(c.key) || measured(c.key) != nullptr)
                continue;
            ++shown;
            ImGui::BulletText("%.2f / %.2f s, %.2f%s: %s%s (%d car(s))", c.key.front, c.key.rear, c.key.v18, c.key.all ? ", all at once" : "", c.cars.c_str(),
                c.count > 3 ? ", ..." : "", c.count);
        }
        if (shown == 0)
            ImGui::TextDisabled(g_crews_on_track.empty() ? "none read yet (in a session, every 5 s)" : "none: every crew on the track is a measured kind");

        ImGui::Separator();
        ImGui::Text("Measured in this game run");
        if (g_crew_measured.empty())
            ImGui::TextDisabled("nothing yet");
        for (const CrewMeasure &m : g_crew_measured)
            ImGui::BulletText("%s: %.2f s (to #29 %.2f s), kind %s, the mod waits %.2f s%s", m.car.c_str(), m.wait, m.gap, kind_name(m.key), m.used,
                m.wait > m.used + 0.05f ? "  - LONGER" : "");
    }
#endif

    // What the pit button needs to fit the rear tyres: the game's tyre times of this car, the pressures in its pit setup, and the ones the
    // crew gave such tyres before, in case the setup does not help. New ones are kept until the car changes, never on disk.
    void update_car(const ams2::SharedMemory &sm)
    {
        namespace cl = pitmod::crew_log;
        static pitmod::RearTyres known;
        static std::string car;
        static pitmod::CrewStop::Car now;
        bool changed = false;
        const std::string name(sm.mCarName, strnlen(sm.mCarName, sizeof(sm.mCarName)));
        if (name.empty())
            return;
        if (name != car)
        {
            car = name;
#if PITMOD_DEV
            g_crew_car = car;
            g_crew_now_known = false;
#endif
            known = {};
            now = {};
            now.wait = pitmod::CrewStop::wait_s(0, 0, 0);   // not known until the crew's data is read in the box
            changed = true;
        }
        pitmod::RearShare s;
        if (cl::take_learned(&s) && known.learn(car, s))
        {
            changed = true;
            PITMOD_DLOG("Pit button: the crew fits rear tyres like this: %s, compound %d, front %.3f, rear %.3f (kept until the car changes, not saved)", car.c_str(), s.compound, s.front, s.rear);
        }
        if (sm.mPitMode == ams2::PIT_MODE_IN_PIT)
        {
            const pitmod::game_probe::Pit p = pitmod::game_probe::live_pit();
            if (p.ok && std::memcmp(p.share, now.setup, sizeof(now.setup)) != 0)
            {
                std::memcpy(now.setup, p.share, sizeof(now.setup));
                changed = true;
                PITMOD_DLOG("Pit button: the pit setup gives new tyres %.3f %.3f front and %.3f %.3f rear of the full pressure", p.share[0], p.share[1], p.share[2], p.share[3]);
            }
            if (p.ok && p.active && (p.values[0] != now.front_s || p.values[1] != now.rear_s))
            {
                now.front_s = p.values[0];
                now.rear_s = p.values[1];
                now.jack = p.crew_ok ? pitmod::CrewStop::jack_s(p.values[3], p.crew_f(1), p.crew_f(14)) : pitmod::CrewStop::jack_s(p.values[3]);
                const bool all = p.crew_ok && p.crew[2] == 1;
                now.together = pitmod::CrewStop::Car::all_at_once(p.values[3], p.values[4], all);
                now.together_ms = pitmod::CrewStop::Car::together_after(p.values[3], all, now.jack);
                now.wait = pitmod::CrewStop::wait_s(now.front_s, now.rear_s, p.values[3], all);
                now.fuel_wait = pitmod::CrewStop::fuel_wait_s(p.values[3]);
                changed = true;
#if PITMOD_DEV
                g_crew_now = {now.front_s, now.rear_s, p.values[3], all};
                g_crew_now_known = now.front_s > 0;
#endif
                pitmod::log::line("Pit button: tyre times of %s: front %.2f s, rear %.2f s (%.2f %.2f), crew kind %s, wait %.2f s", car.c_str(), now.front_s, now.rear_s,
                    p.values[3], p.values[4], pitmod::CrewStop::crew_kind(now.front_s, now.rear_s, p.values[3], all), now.wait);
#if PITMOD_DEV
                if (p.crew_ok)
                    pitmod::log::line("Pit button: crew data of %s: fuel %.2f L/s, jack %.2f s, all:%s", car.c_str(), p.crew_f(0), now.jack, crew_numbers(p.crew).c_str());
#endif
            }
        }
        if (!changed)
            return;
        now.rear = known.of(car);
        cl::set_car(now);
    }

#if PITMOD_DEV
    // The crew data of every car on the track goes into the log once, also of cars nobody drives: that shows which cars share a kind of
    // crew (crew notes). Reads only, every 5 s, with the test logger on and only in a single-player session.
    void update_crew_list(ULONGLONG now, bool stable)
    {
        namespace gp = pitmod::game_probe;
        static ULONGLONG next = 0;
        static std::vector<std::string> seen;
        if (!g_settings.probe || !stable || !g_guard.active() || now < next)
            return;
        next = now + 5000;
        static gp::CrewCar cars[gp::kMaxCars];
        const int n = gp::live_crews(cars);
        int fresh = 0;
        for (int i = 0; i < n && seen.size() < 1000; ++i)
        {
            if (std::find(seen.begin(), seen.end(), cars[i].folder) != seen.end())
                continue;
            seen.emplace_back(cars[i].folder);
            ++fresh;
            pitmod::log::line("Crew list: %s:%s", cars[i].folder, crew_numbers(cars[i].crew).c_str());
        }
        if (fresh != 0)
            pitmod::log::line("Crew list: %d new, %d cars on the track", fresh, n);
    }
#endif

    const char *repair_not_here()
    {
        namespace cl = pitmod::crew_log;
        return pitmod::repair::not_here(pitmod::build_guard::mode() == pitmod::build_guard::Mode::full, g_guard.active() && cl::installed(), cl::game_mode());
    }

    // The car's damage as last read, for the Damage tab; at = 0: not in the car.
    struct LiveDamage
    {
        ULONGLONG at = 0;
        bool playing = false;               // not in a menu or paused: the repair box may show
        float aero = 0, engine = 0, suspension[4] = {}, brake[4] = {};
    } g_live_damage;

    // v1.1.0: gives the crew listener the driver's repair limits, only while they may be used here, and says after a stop what became of them.
    void update_repair(const ams2::SharedMemory *sm)
    {
        namespace cl = pitmod::crew_log;
        const char *why = repair_not_here();
        cl::set_repair_control(GetTickCount64(), g_settings.repair, sm != nullptr && *why == '\0');
        g_live_damage.at = 0;
        if (sm != nullptr && g_guard.active())
        {
            g_live_damage.at = GetTickCount64();
            g_live_damage.playing = sm->mGameState == ams2::GAME_INGAME_PLAYING;
            g_live_damage.aero = sm->mAeroDamage;
            g_live_damage.engine = sm->mEngineDamage;
            for (int i = 0; i < 4; ++i)
            {
                g_live_damage.suspension[i] = sm->mSuspensionDamage[i];
                g_live_damage.brake[i] = sm->mBrakeDamage[i];
            }
        }
        static const char *was_why = nullptr;
        if (!g_settings.repair.changes_answers() || !g_guard.active())
            was_why = nullptr;
        else if (why != was_why)
        {
            was_why = why;
            pitmod::log::line("Repair control: %s%s", *why == '\0' ? "works here" : "does not work here: ", why);
        }
        static bool was_in_box = false;
        const bool in_box = sm != nullptr && sm->mPitMode == ams2::PIT_MODE_IN_PIT;
        pitmod::repair::Stop stop;
        static pitmod::repair::Stop left_alone;             // ON without limits: the crew is not asked anything, so what was damaged comes from here
        if (in_box && !was_in_box)
        {
            left_alone = {};
            if (g_settings.repair.on && !g_settings.repair.custom && g_guard.active())
            {
                left_alone.aero = sm->mAeroDamage;
                left_alone.aero_asked = sm->mAeroDamage > 0;
                for (int i = 0; i < 4; ++i)
                {
                    left_alone.suspension[i] = sm->mSuspensionDamage[i];
                    left_alone.wheels_asked |= sm->mSuspensionDamage[i] > 0 ? 1u << i : 0u;
                }
            }
        }
        const bool over = was_in_box && !in_box;
        if (over && !cl::take_repair_stop(&stop))
            stop = left_alone;
        if (over && stop.any() && sm != nullptr && g_guard.active() && sm->mGameState == ams2::GAME_INGAME_PLAYING)
        {
            const float now[4] = {sm->mSuspensionDamage[0], sm->mSuspensionDamage[1], sm->mSuspensionDamage[2], sm->mSuspensionDamage[3]};
            pitmod::log::line("%s", pitmod::repair::result(stop, sm->mAeroDamage, now).c_str());
        }
        was_in_box = in_box;
    }

    // Repairs ON / OFF (the repair box and its button), also in the Damage tab; saved, so it stays as the driver left it.
    std::string repair_text();
    void toggle_repair(const char *where)
    {
        g_settings.repair.on = !g_settings.repair.on;
        g_repair_fade.wake(GetTickCount64());
        reshade::set_config_value(nullptr, kSection, "Repairs", g_settings.repair.on ? 1 : 0);
        pitmod::log::line("Repair control %s: %s", where, repair_text().c_str());
    }

    bool repair_box_possible()
    {
        namespace bg = pitmod::build_guard;
        return bg::mode() == bg::Mode::full && bg::allows(bg::Feature::crew);
    }

    // Shown with the tyre menu and on the way into the pits, only on a damaged car (v1.1.10); or always while driving (v1.1.18): repair::box_shown.
    // The headset shows the same.
    pitmod::damage_draw::Switch damage_switch()
    {
        pitmod::damage_draw::Switch out;
        if (!g_repair_box || g_live_damage.at == 0 || !g_live_damage.playing || GetTickCount64() >= g_live_damage.at + 1000 || !repair_box_possible())
            return out;
        const float level = g_settings.repair_box_always ? g_repair_fade.level(GetTickCount64(), pitmod::repair::show_ms(g_settings.repair_box_show)) : 1.0f;
        if (level <= 0.0f)
            return out;                                     // faded out; its button still works
        const pitmod::repair::BoxView v = pitmod::repair::box_view(g_settings.repair, g_live_damage.aero, g_live_damage.suspension);
        out = {.visible = true, .on = v.on, .damaged = v.damaged, .alert = v.alert, .level = level};
        // The crew can't be told: never promise that damage stays.
        if (g_settings.repair.changes_answers() && *repair_not_here() != '\0')
            out.works = out.alert = false;
        return out;
    }

    // The part of the Damage tab with a setting of its own; nullptr = the game decides (engine, brakes).
    pitmod::repair::Part *repair_part(int part)
    {
        namespace dd = pitmod::damage_draw;
        return part == dd::kAero ? &g_settings.repair.aero : part >= dd::kSuspension && part < dd::kSuspension + 4 ? &g_settings.repair.suspension[part - dd::kSuspension] : nullptr;
    }
    // ReShade.ini: Repairs = 0 / 1, CustomDamageLimits = 0 / 1 (v1.1.0 had RepairControl, with another meaning: not read), and per part RepairAero = 0 auto / 1 always / 2 never with RepairAeroLimit in %.
    constexpr const char *kRepairKeys[5] = {"RepairAero", "RepairSuspensionFL", "RepairSuspensionFR", "RepairSuspensionRL", "RepairSuspensionRR"};
    static_assert(pitmod::damage_draw::kAero == 0 && pitmod::damage_draw::kSuspension == 1);

    void save_repair(int part)
    {
        const pitmod::repair::Part *p = repair_part(part);
        if (p == nullptr)
            return;
        reshade::set_config_value(nullptr, kSection, kRepairKeys[part], static_cast<int>(p->mode));
        reshade::set_config_value(nullptr, kSection, (std::string(kRepairKeys[part]) + "Limit").c_str(), static_cast<int>(p->limit * 100.0f + 0.5f));
    }

    void load_repair()
    {
        int on = 0, custom = 0;
        reshade::get_config_value(nullptr, kSection, "Repairs", on);
        reshade::get_config_value(nullptr, kSection, "CustomDamageLimits", custom);
        g_settings.repair.on = on == 1;
        g_settings.repair.custom = custom == 1;
        int always = 0;                                     // anything unknown: Dynamic
        reshade::get_config_value(nullptr, kSection, "RepairBoxAlways", always);
        g_settings.repair_box_always = always == 1;
        float show = 0;
        reshade::get_config_value(nullptr, kSection, "RepairBoxShowFor", show);
        g_settings.repair_box_show = pitmod::repair::show_step(show);
        for (int i = 0; i < 5; ++i)
        {
            pitmod::repair::Part *p = repair_part(i);
            int mode = static_cast<int>(p->mode), limit = static_cast<int>(p->limit * 100.0f + 0.5f);
            reshade::get_config_value(nullptr, kSection, kRepairKeys[i], mode);
            reshade::get_config_value(nullptr, kSection, (std::string(kRepairKeys[i]) + "Limit").c_str(), limit);
            *p = {pitmod::repair::mode_from(mode), static_cast<float>(std::clamp(limit, 0, 100)) / 100.0f};
        }
    }

    std::string repair_text()
    {
        std::string out = g_settings.repair.on ? "repairs ON" : "repairs OFF";
        if (!g_settings.repair.custom)
            return out + (g_settings.repair.on ? " (the crew repairs as the game wants)" : " (aero and suspension damage stays)");
        out += ", custom limits:";
        for (int i = 0; i < 5; ++i)
        {
            const pitmod::repair::Part *p = repair_part(i);
            char t[64];
            std::snprintf(t, sizeof(t), p->mode == pitmod::repair::Mode::automatic ? "%s %s from %.0f%%" : p->mode == pitmod::repair::Mode::always ? "%s %s always" : "%s %s never",
                i == 0 ? "" : ",", pitmod::damage_draw::name(i), p->limit * 100.0);
            out += t;
        }
        return out;
    }

    // Step 10: listens to the pit crew, only in a guarded single-player session and only if the driver turned it or the pit button on.
    void update_crew_log(const ams2::SharedMemory *sm, bool stable)
    {
        namespace cl = pitmod::crew_log;
        static bool failed = false;
        const bool repair_on = g_settings.repair.changes_answers();
        const bool want = (g_settings.crew_log || g_settings.leave_early || g_settings.all_crews || repair_on) && g_guard.active() &&
            pitmod::build_guard::allows(pitmod::build_guard::Feature::crew);
        if (want && stable && !cl::installed() && !failed)
        {
            const char *why = "";
            failed = !cl::install(&why);
            pitmod::log::line(failed ? "Crew: NOT listening: %s" : "Crew: listening to the pit crew%s", why);
            if (!failed)
                pitmod::log::line("Pit button: %s", !cl::button_known() ? "not possible with this game version" : g_settings.leave_early ? g_settings.leave_early_race ? "on (practice and single-player races)" : "on (practice only)" : "off, nothing is changed");
        }
        else if (!want && cl::installed() && (stable || g_guard.multiplayer_latched() || (!g_settings.crew_log && !g_settings.leave_early && !g_settings.all_crews && !repair_on)))
        {
            cl::update(GetTickCount64(), false);
            cl::uninstall();
            pitmod::log::line("Crew: stopped listening");
        }
        // In a stop without new tyres the crew does not say so; the game's own pit request has to confirm it. Looked up again in the
        // pit lane (its own menu may have changed it), and left as it is once the car is in the box.
        if (sm != nullptr && sm->mPitMode != ams2::PIT_MODE_IN_PIT)
        {
            namespace gt = pitmod::game_tyre;
            static ULONGLONG looked_at = 0;
            const ULONGLONG now = GetTickCount64();
            if (cl::installed() && gt::installed() && sm->mPitMode == ams2::PIT_MODE_DRIVING_INTO_PITS && now >= looked_at + 500)
            {
                looked_at = now;
                gt::setter().request_refresh();
            }
            cl::request_without_tyres(gt::installed() && g_tyre.mask_known && g_tyre.status != gt::Status::pending && g_tyre.current == gt::tyre_none);
        }
#if PITMOD_DEV
        cl::listen_to_others(g_settings.all_crews && cl::installed() && g_guard.active() && pitmod::build_guard::allows(pitmod::build_guard::Feature::other_crews));
        if (cl::installed())
            for (const auto &stop : cl::take_other_stops())
            {
                namespace gp = pitmod::game_probe;
                static gp::CrewCar cars[gp::kMaxCars];
                const int n = gp::live_crews(cars);
                const auto *car = std::find_if(cars, cars + n, [&](const gp::CrewCar &c) { return c.number == stop.crew; });
                pitmod::log::line("Other crew: %s (%d): %s", car != cars + n ? car->folder : "unknown car", stop.crew, stop.text.c_str());
            }
#endif
        if (sm != nullptr && cl::installed())
            update_car(*sm);
#if PITMOD_DEV
        pitmod::CrewStop::Measured measured_stop;
        if (cl::installed() && cl::take_measured(&measured_stop))
            note_measured(measured_stop);
#endif
        if (sm != nullptr)
            cl::update(GetTickCount64(), sm->mPitMode == ams2::PIT_MODE_IN_PIT);
        update_repair(sm);
    }

#if PITMOD_DEV
    // v0.47.0, test D0b: the car's damage around a pit stop (damage_log.h). Only reads the shared memory, as often as the monitor ticks.
    void update_damage(const ams2::SharedMemory *sm, bool fresh)
    {
        static pitmod::damage::DamageLog damage_log;
        static bool was_on = false;
        const bool on = g_settings.damage_log && g_guard.active();
        if (!on)
        {
            if (was_on)
            {
                damage_log.reset();
                pitmod::crew_log::set_damage({}, false);
            }
            was_on = false;
            return;
        }
        was_on = true;
        if (!fresh || sm == nullptr)
            return;
        pitmod::damage::Values v;
        v.crash = sm->mCrashState;
        v.aero = sm->mAeroDamage;
        v.engine = sm->mEngineDamage;
        for (int i = 0; i < 4; ++i)
        {
            v.suspension[i] = sm->mSuspensionDamage[i];
            v.brake[i] = sm->mBrakeDamage[i];
        }
        // The same moment and clock as the crew's "Crew: N s" lines: update_crew_log has just seen the same mPitMode.
        for (const std::string &line : damage_log.update(GetTickCount64(), sm->mPitMode, sm->mPitSchedule, v))
            pitmod::log::line("%s", line.c_str());
        static pitmod::damage::Values sent;
        static bool sent_once = false;
        if (!sent_once || !pitmod::damage::same(sent, v))
        {
            sent_once = true;
            sent = v;
            pitmod::crew_log::set_damage(v, true);
        }
    }

    // The whole track map next to the recordings, one file per track (v1.1.8): with it a recording can be driven again offline
    // (test_pit_signals --replay).
    void write_track_map(const ams2::SharedMemory &sm)
    {
        const pitmod::pit_signals::Map map = pitmod::pit_signals::live_map();
        if (!map.ok)
            return;
        std::wstring name;
        for (const char *c = sm.mTrackVariation; c < sm.mTrackVariation + sizeof(sm.mTrackVariation) && *c != 0; ++c)
            name += (*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') ? static_cast<wchar_t>(*c) : L'_';
        const std::wstring folder = pitmod::log::module_dir() + L"\\EasyPit_recordings";
        CreateDirectoryW(folder.c_str(), nullptr);
        const std::string text = pitmod::pit_signals::csv(map);
        const HANDLE f = CreateFileW((folder + L"\\map_" + name + L".csv").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        const bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
        pitmod::log::line("Pit signals: track map %s, %d nodes", ok ? "written next to the recordings" : "NOT written", static_cast<int>(map.nodes.size()));
    }

    // v1.1.5, test PL1: when the game knows the car is on the way into the pits (pit_signals.h). Only reads, 10 times a second.
    void update_pit_signals(const ams2::SharedMemory *sm, bool fresh, bool stable)
    {
        static pitmod::pit_signals::SignalLog signals;
        static bool was_on = false;
        if (!g_settings.pit_signals || (!g_guard.active() && stable))
        {
            if (was_on)
                signals.reset();
            was_on = false;
            return;
        }
        if (!fresh || !stable || sm == nullptr || !signals.due(GetTickCount64(), sm->mPitMode))
            return;
        const pitmod::pit_signals::Values v = pitmod::pit_signals::live();
        if (!v.ok)
            return;
        if (!was_on)
            pitmod::log::line("%s", pitmod::pit_signals::text(pitmod::pit_signals::live_road()).c_str());
        if (!was_on)
            pitmod::log::line("Pit signals: paths in the track map, nodes and ends: %s", pitmod::pit_signals::live_paths().c_str());
        if (!was_on)
            write_track_map(*sm);
        was_on = true;
        pitmod::pit_signals::Moment m;
        m.ms = GetTickCount64();
        m.pit_mode = sm->mPitMode;
        m.pit_schedule = sm->mPitSchedule;
        m.speed = sm->mSpeed;
        if (const auto *p = viewed(*sm))
        {
            m.lap_distance = p->mCurrentLapDistance;
            m.x = p->mWorldPosition[0];
            m.z = p->mWorldPosition[2];
        }
        for (const std::string &line : signals.update(m, v))
            pitmod::log::line("%s", line.c_str());
    }

    // Pictures of a pit stop for checking a test. Only looks.
    void update_shots(const ams2::SharedMemory *sm)
    {
        static pitmod::ShotPlan plan;
        static int stops = 0;
        if (sm == nullptr)
            return;
        namespace cl = pitmod::crew_log;
        pitmod::ShotPlan::Facts f;
        f.now_ms = GetTickCount64();
        f.on = g_settings.shots && g_guard.active();
        f.in_box = sm->mPitMode == ams2::PIT_MODE_IN_PIT;
        if (f.on && cl::installed())
        {
            const cl::StopFacts s = cl::stop_facts();
            const cl::ButtonState b = cl::button_state(f.now_ms);
            f.pressed = b.pressed;
            f.released = b.released;
            f.crew_tyres = s.tyres;
            f.mod_tyres = s.mod_tyres;
            f.fuel_calls = s.fuel_calls;
            f.fuel_ms = s.fuel_ms;
            f.lift = s.lift;
            f.done = s.done;
        }
        const bool was = plan.running();
        const std::string what = plan.update(f);
        if (!what.empty())
        {
            if (plan.just_started())
            {
                if (was)
                    pitmod::shot_camera::end();
                SYSTEMTIME t;
                GetLocalTime(&t);
                char time[40];
                std::snprintf(time, sizeof(time), "%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
                pitmod::shot_camera::begin(pitmod::shot_folder(time, std::string(sm->mCarName, strnlen(sm->mCarName, sizeof(sm->mCarName))), ++stops));
            }
            pitmod::shot_camera::take(pitmod::shot_file(plan.seconds(), what));
        }
        if (was && !plan.running())
            pitmod::shot_camera::end();
    }
#endif

    // U5: once per car, the game's tyre numbers against their names in the game's tyre table. A mismatch switches the tyre pick off for this car.
    void check_tyre_names(const ams2::SharedMemory *sm)
    {
        namespace tn = pitmod::tyre_names;
        static std::string car;
        static uint32_t mask = 0;
        static bool done = false;
        if (!g_tyre.mask_known || sm == nullptr || !pitmod::game_tyre::installed())
        {
            if (!pitmod::game_tyre::installed())
                done = g_tyre_names_bad = false;
            return;
        }
        const std::string name(sm->mCarName, strnlen(sm->mCarName, sizeof(sm->mCarName)));
        if (done && name == car && g_tyre.mask == mask)
            return;
        car = name;
        mask = g_tyre.mask;
        done = true;
        uint32_t names = 0;
        char family[64] = "";
        const tn::Result r = tn::live_check(mask, &names, family, sizeof(family));
        g_tyre_names_bad = r == tn::Result::mismatch;
        // Unverified game version: the tyre numbers are trusted only if the game's tyre names can be read (match: the car's compounds).
        namespace bg = pitmod::build_guard;
        bg::live(bg::Feature::tyre_names, r != tn::Result::unreadable, r == tn::Result::unreadable ? "the tyre names could not be read" : "tyre names readable");
        bg::live(bg::Feature::tyre_set, r != tn::Result::unreadable, r == tn::Result::unreadable ? "the tyre names could not be read, so the tyre numbers can't be confirmed" :
            r == tn::Result::match ? "tyre names match the car's compounds" : "tyre names readable (no match for this car: tyre pick off for it)");
        pitmod::log::line("Tyre names: %s, tyre family '%s', game 0x%X, by name 0x%X: %s%s", car.c_str(), family, mask & 0x3Fu, names, tn::result_name(r),
            r == tn::Result::mismatch ? ", tyre pick OFF for this car" : r == tn::Result::unreadable ? ", the numbers of this known build are used" : "");
    }

    // Step 6: connects to the game's pit menu only in a guarded single-player session, and logs every result.
    void update_game_tyre(const ams2::SharedMemory *sm, bool stable)
    {
        namespace gt = pitmod::game_tyre;
        const ULONGLONG now = GetTickCount64();
        const bool option = (g_settings.set_tyre && g_settings.tyre_menu) || g_settings.set_fuel;   // v1.1.15: the fuel also without our menu
        const bool want = option && g_guard.active() && pitmod::build_guard::allows(pitmod::build_guard::Feature::tyre_set);
        if (want && stable && !gt::installed() && !g_tyre_install_failed)
        {
            const char *why = "";
            if (gt::install(&why))
            {
                pitmod::log::line("Set tyre: connected to the game's pit menu");
                pitmod::log::line("Pit setups: clean-up %s", !gt::saved_known() ? "not possible with this game version" : g_settings.protect_setups || g_settings.no_tyre_default ? "on, saved setups are kept as they are" : g_settings.clean_setups ? "on" : "off");
                gt::setter().request_refresh();
            }
            else
            {
                g_tyre_install_failed = true;   // until the game is started again
                pitmod::log::line("Set tyre: NOT connected: %s. The menu stays a preview, and no fuel is set.", why);
            }
        }
        else if (!want && gt::installed() && (stable || g_guard.multiplayer_latched() || !option ||
                 !pitmod::build_guard::allows(pitmod::build_guard::Feature::tyre_set)))
        {
            gt::uninstall();
            pitmod::log::line("Set tyre: disconnected from the game's pit menu");
        }

        gt::setter().set_cleanup(g_settings.protect_setups || g_settings.no_tyre_default ? gt::Cleanup::protect : g_settings.clean_setups ? gt::Cleanup::remove : g_settings.probe ? gt::Cleanup::watch : gt::Cleanup::off);
        if (want && sm != nullptr && sm->mGameState == ams2::GAME_INGAME_PLAYING)
            gt::setter().allow(now);
        else if (!want)
            gt::setter().disallow();

        // The top of the menu shows the tyre in the pit request: look again now and then, the game's own menu can change it.
        static ULONGLONG looked_at = 0;
        if (g_settings.no_tyre_default && g_menu.consuming() && now >= looked_at + 1000)
        {
            looked_at = now;
            gt::setter().request_refresh();
        }

        const gt::Snapshot prev = g_tyre;
        static uint32_t logged_revision = 0;
        g_tyre = gt::setter().poll(now);
        check_tyre_names(sm);
        pitmod::TyreMenu::FuelOptions fuel;
        fuel.ask = g_settings.set_fuel && g_settings.fuel_choice;
        if (sm != nullptr && g_guard.active())
        {
            fuel.finish = g_fuel.pit_litres();
            fuel.rain = g_fuel.pit_litres_rain(rain_minute());
            fuel.capacity = sm->mFuelCapacity > 0.0f && sm->mFuelCapacity < 1000.0f ? static_cast<int>(sm->mFuelCapacity) : 0;
        }
        g_menu.set_fuel_options(fuel);
        g_menu.set_available(g_tyre.mask_known ? gt::mask_to_menu(g_tyre.mask) : pitmod::kUsualCompounds, g_tyre.mask_known);
        g_menu.set_compound_layout(g_settings.compound_layout);
        g_menu.set_layout(g_settings.custom_layout, g_settings.tyre_layout);
        g_menu.set_double_press(g_settings.double_press);
        if (g_tyre.revision == logged_revision)
            return;
        logged_revision = g_tyre.revision;
        if (g_tyre.saved.calls != g_saved_logged)
        {
            const gt::Saved &v = g_tyre.saved;
            g_saved_logged = v.calls;
            static std::string list;
            if (v.list[0] != '\0' && list != v.list)
                pitmod::log::line("Pit setups: the saved ones are %s", (list = v.list).c_str());
            if (v.earlier)
                pitmod::log::line("Pit setups: the game's own pit menu had changed them while our menu was open");
            if (v.before < 0)
                pitmod::log::line("Pit setups: %s", v.error);
            else if (v.changed[0] != '\0')
                pitmod::log::line("Pit setups: %d saved, our change wrote into \"%s\", %s%s%s", v.after, v.changed, v.restored ? "put it back as it was" : "left it changed",
                    *v.error ? ": " : "", v.error);
            else if (v.added[0] == '\0')
                pitmod::log::line("Pit setups: %d saved, our change added none%s%s", v.after, *v.error ? ": " : "", v.error);
            else
                pitmod::log::line("Pit setups: %d saved, our change made it %d (\"%s\"), %s, now %d%s%s", v.before, v.after, v.added,
                    v.removed ? "removed it again" : "left it there", v.now, *v.error ? ": " : "", v.error);
        }
        if (g_tyre.mask_known && (!prev.mask_known || prev.mask != g_tyre.mask))
            PITMOD_DLOG("Set tyre: car's tyre list 0x%X (Hard %d Medium %d Soft %d Intermediate %d Wet %d), pit request %s, game thread %u, overlay thread %lu",
                g_tyre.mask, gt::allowed(g_tyre.mask, 1), gt::allowed(g_tyre.mask, 2), gt::allowed(g_tyre.mask, 3), gt::allowed(g_tyre.mask, 4),
                gt::allowed(g_tyre.mask, 5), gt::tyre_name(g_tyre.current), g_tyre.thread_id, GetCurrentThreadId());
        if (g_tyre.fuel_status != g_pit_fuel_logged && g_tyre.fuel_status != gt::Status::pending)
        {
            if (g_tyre.fuel_status == gt::Status::ok)
                pitmod::log::line("Set fuel: OK  %.1f -> %.1f L to add, via the game's own pit menu function", g_tyre.fuel_before, g_tyre.fuel_after);
            else if (g_tyre.fuel_status == gt::Status::failed)
                pitmod::log::line("Set fuel: FAILED  wanted %d L, was %.1f, is %.1f: %s", g_tyre.fuel_target, g_tyre.fuel_before, g_tyre.fuel_after, g_tyre.fuel_error);
            g_pit_fuel_logged = g_tyre.fuel_status;
        }
        const bool new_result = g_tyre.status != g_tyre_logged;   // a new request always passes through "pending"
        g_tyre_logged = g_tyre.status;
        if (!new_result)
            return;
        note_tyre_result(g_tyre);
        if (g_tyre.status == gt::Status::ok)
            pitmod::log::line("Set tyre: OK  %s -> %s, via the game's own pit menu function (reapplied %d)", gt::tyre_name(g_tyre.before),
                gt::tyre_name(g_tyre.after), g_tyre.reapplied);
        else if (g_tyre.status == gt::Status::failed)
            pitmod::log::line("Set tyre: FAILED  wanted %s, was %s, is %s: %s", gt::tyre_name(g_tyre.target), gt::tyre_name(g_tyre.before),
                gt::tyre_name(g_tyre.after), g_tyre.error);
    }
}

// v0.23.0, VR: in VR (QVFR/OpenVR) ReShade's overlay event does not fire, so the logic used to stop dead. The logic now runs
// from a tick that either the overlay frame drives or, when no frame was shown for kFrameGoneMs, our own timer thread.
// One mutex: never two ticks at once, and drawing (overlay thread) sees the state of a finished tick.
// Game functions are never called from here: game_tyre and crew_log only queue work that the game's own thread runs in its hook.
namespace pitmod::monitor
{
    namespace
    {
    constexpr ULONGLONG kFrameGoneMs = 100;  // no overlay frame for this long: the timer drives the logic
    constexpr DWORD kTimerMs = 12;           // about 80 ticks a second

    std::mutex g_tick_lock;
    std::atomic<ULONGLONG> g_last_frame_ms{0};
    std::atomic<bool> g_timer_stop{false};
    std::atomic<bool> g_timer_done{true};
    std::thread g_timer;
    int g_runtimes = 0;                      // effect runtimes we were told about (overlay thread)

    enum class TickSource { none, present, timer };
    TickSource g_tick_source = TickSource::none;   // under g_tick_lock: what was logged
    unsigned long long g_timer_ticks = 0;          // under g_tick_lock

    // Logged on a change only. While the game loads, frames come seconds apart: the timer is only named after 1 s without a frame.
    void note_source(TickSource s)
    {
        if (s == g_tick_source)
            return;
        if (s == TickSource::timer && GetTickCount64() - g_last_frame_ms.load() < 1000)
            return;
        g_tick_source = s;
        PITMOD_DLOG(s == TickSource::present ? "tick: present" : "tick: timer (no frames shown, VR?)");
    }

    const ams2::SharedMemory *logic_tick();

#if PITMOD_DEV
    // v0.23.1, VR diagnosis: every 5 s while the timer drives, one line: alive, ticks, shared memory, game state.
    void timer_heartbeat(ULONGLONG now)
    {
        static ULONGLONG last = 0;
        if (now < last + 5000)
            return;
        last = now;
        char shm[64] = "";
        if (g_reader != nullptr && g_reader->last_status() == pitmod::ShmReader::Status::no_map)
        {
            HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, ams2::kMapName);
            const DWORD err = map == nullptr ? GetLastError() : 0;
            if (map != nullptr)
                CloseHandle(map);
            std::snprintf(shm, sizeof(shm), ", open now: %s (error %lu)", map != nullptr ? "yes" : "no", err);
        }
        const ams2::SharedMemory *sm = g_reader != nullptr && g_reader->has_snapshot() ? &g_reader->snapshot() : nullptr;
        pitmod::log::line("tick: timer alive, %llu ticks, shared memory %s%s, game %s, guard %s", g_timer_ticks,
            g_reader != nullptr ? status_name(g_reader->last_status()) : "-", shm, sm != nullptr ? pitmod::names::game_state(sm->mGameState) : "-",
            g_guard.active() ? "ACTIVE" : "passive");
    }
#endif

    // The headset panel (VR plan A). Only from our timer thread, under the tick lock, never on the game's thread.
    // Only when openvr_api.dll is in the game (VR mode). About 45 per second.
    HMODULE g_vr_dll = nullptr;
    pitmod::vr_panel::FrameFn g_vr_frame = nullptr;
    pitmod::vr_panel::HideFn g_vr_hide = nullptr;
    pitmod::vr_panel::SubmitFn g_vr_submit = nullptr;
    bool g_vr_pending = false;          // laid out under the lock, to be submitted after it
    bool g_vr_hide_pending = false;     // to be hidden after the lock
    ULONGLONG g_vr_needed_ms = 0;       // the last time there was something to show
    bool g_vr_load_failed = false, g_vr_shown = false;
    int g_vr_last = -1;
    ULONGLONG g_vr_last_ms = 0;
    ULONGLONG g_vr_page_ms = 0;         // the last time the VR tab was drawn: while it is open, all three boxes are in the headset
    constexpr ULONGLONG kVrPageMs = 500;

    void vr_log(int r);

    void vr_panel_tick(ULONGLONG now)
    {
        // Only while there is something to show (the tyre menu, the repair box or the bar in the box, plus 1 s for sliding out) or the
        // VR tab is open. The rest of the time SteamVR is not called at all.
        const bool placing = g_vr_page_ms != 0 && now - g_vr_page_ms < kVrPageMs;
        const pitmod::damage_draw::Switch damage = damage_switch();
        if (placing || g_menu.open() || damage.visible || (g_settings.fuel_bar && g_fuel_bar.view().visible))
            g_vr_needed_ms = now;
        if (!g_settings.vr_panel || now - g_vr_needed_ms > 1000)
        {
            g_vr_hide_pending = g_vr_shown;
            g_vr_last_ms = 0;
            return;
        }
        if (now - g_vr_last_ms < 22)
            return;
        const ULONGLONG dt = g_vr_last_ms == 0 ? 22 : now - g_vr_last_ms;
        g_vr_last_ms = now;
        if (GetModuleHandleW(L"openvr_api.dll") == nullptr)
            return;                          // no SteamVR in the game: nothing to do, and never load it
        if (g_vr_dll == nullptr && !g_vr_load_failed)
        {
            const std::wstring file = pitmod::vr_setup::unpack_vr_dll();
            g_vr_dll = file.empty() ? nullptr : LoadLibraryW(file.c_str());
            if (g_vr_dll != nullptr)
            {
                g_vr_frame = reinterpret_cast<pitmod::vr_panel::FrameFn>(GetProcAddress(g_vr_dll, "pitmod_vr_frame"));
                g_vr_hide = reinterpret_cast<pitmod::vr_panel::HideFn>(GetProcAddress(g_vr_dll, "pitmod_vr_hide"));
                g_vr_submit = reinterpret_cast<pitmod::vr_panel::SubmitFn>(GetProcAddress(g_vr_dll, "pitmod_vr_submit"));
            }
            if (g_vr_frame == nullptr || g_vr_hide == nullptr || g_vr_submit == nullptr)
            {
                g_vr_load_failed = true;
                log::line("VR panel: EasyPitVR.dll not found or not usable next to the add-on (error %lu)", GetLastError());
                return;
            }
            log::line("VR panel: EasyPitVR.dll loaded");
        }
        if (g_vr_frame == nullptr)
            return;
        pitmod::vr_panel::Frame f;
        f.bar = g_settings.fuel_bar ? &g_fuel_bar.view() : nullptr;
        f.menu = &g_menu;
        f.damage = damage;
        pitmod::TyreMenu sample;
        if (placing)                         // the VR tab: what is not there now is shown with sample content
        {
            if (!g_fuel_bar.view().visible)
                f.bar = &sample_fuel_bar();
            if (!g_menu.open())
            {
                sample = sample_tyre_menu();
                f.menu = &sample;
            }
            if (!damage.visible)
                f.damage = {.visible = true, .on = g_settings.repair.on, .damaged = true};
            f.damage.level = 1.0f;
            f.marked = g_settings.vr.selected;
        }
        f.result = tyre_result();
        f.ok_note = fuel_note();
        f.tyres_now = tyres_now();
        f.alpha_bar = g_settings.fuel_bar_at.alpha;
        f.alpha_menu = g_settings.menu_at.alpha;
        f.dt = static_cast<float>(dt) / 1000.0f;
        f.alpha_damage = g_settings.damage_at.alpha;
        f.time = static_cast<double>(now % 3600000) / 1000.0;
        f.places = g_settings.vr.layout;
        const int r = g_vr_frame(&f);
        g_vr_pending = r == pitmod::vr_panel::shown;
        vr_log(r);
    }

    // After the tick lock is released, on the timer thread.
    void vr_panel_submit()
    {
        if (g_vr_hide_pending && g_vr_hide != nullptr)
        {
            g_vr_hide();
            g_vr_shown = g_vr_hide_pending = false;
            log::line("VR panel: hidden, nothing to show");
        }
        if (!g_vr_pending || g_vr_submit == nullptr)
            return;
        g_vr_pending = false;
        const int r = g_vr_submit();
        g_vr_shown = g_vr_shown || r == pitmod::vr_panel::shown;
        vr_log(r);
    }

    void vr_log(int r)
    {
        if (r != g_vr_last)
        {
            static const char *const kNames[] = {"shown", "SteamVR not loaded", "no SteamVR overlay interface yet", "SteamVR refused the overlay",
                "no Direct3D 11 device", "texture failed"};
            if (r >= 100)
                log::line("VR panel: SteamVR refused the picture, error %d", r - 100);
            else
                log::line("VR panel: %s", r >= 0 && r <= 5 ? kNames[r] : "?");
            g_vr_last = r;
        }
    }

    void timer_loop()
    {
        while (!g_timer_stop.load())
        {
            Sleep(kTimerMs);
            if (g_timer_stop.load())
                break;
            if (GetTickCount64() - g_last_frame_ms.load() < kFrameGoneMs)
            {
                // The game shows frames (in VR also while driving): only the headset panel, here and never on the game's thread.
                {
                    std::unique_lock vr_lock(g_tick_lock, std::try_to_lock);
                    if (vr_lock.owns_lock())
                        vr_panel_tick(GetTickCount64());
                }
                vr_panel_submit();
                continue;
            }
            std::unique_lock lock(g_tick_lock, std::try_to_lock);
            if (!lock.owns_lock())
                continue;                    // a frame is ticking right now
            if (GetTickCount64() - g_last_frame_ms.load() < kFrameGoneMs)
                continue;
            note_source(TickSource::timer);
            const ULONGLONG t0 = GetTickCount64();
            ++g_timer_ticks;
            logic_tick();
            vr_panel_tick(GetTickCount64());
#if PITMOD_DEV
            const ULONGLONG t1 = GetTickCount64();
            if (t1 - t0 > 500)
                pitmod::log::line("tick: a timer tick took %llu ms", t1 - t0);
            timer_heartbeat(t1);
#else
            (void)t0;
#endif
            lock.unlock();
            vr_panel_submit();
        }
        PITMOD_DLOG("tick: timer thread ended");
        g_timer_done = true;
    }

    void timer_start()
    {
        if (g_timer.joinable())
        {
            if (!g_timer_done.load())
                return;                      // still running
            g_timer.join();
        }
        g_timer_stop = false;
        g_timer_done = false;
        g_timer = std::thread(timer_loop);
        PITMOD_DLOG("tick: timer thread started");
    }

    // Wait up to wait_ms for the thread to end; under the loader lock (DllMain) only a short wait, then let it go.
    void timer_stop(DWORD wait_ms, bool may_join)
    {
        if (!g_timer.joinable())
            return;
        g_timer_stop = true;
        const ULONGLONG until = GetTickCount64() + wait_ms;
        while (!g_timer_done.load() && GetTickCount64() < until)
            Sleep(5);
        if (g_timer_done.load() && may_join)
            g_timer.join();
        else
        {
            if (!g_timer_done.load())
                pitmod::log::line("tick: our timer thread is still busy, not waiting for it");
            g_timer.detach();
        }
    }

}
}

void pitmod::monitor::init()
{
    g_reader = new ShmReader();
    // The player's options (release and dev).
    migrate_old_section();
    reshade::get_config_value(nullptr, kSection, "TyreMenu", g_settings.tyre_menu);
    reshade::get_config_value(nullptr, kSection, "SetFuel", g_settings.set_fuel);
    reshade::get_config_value(nullptr, kSection, "FuelBar", g_settings.fuel_bar);
    reshade::get_config_value(nullptr, kSection, "FuelBarBottomPx", g_settings.fuel_bar_bottom_px);
    reshade::get_config_value(nullptr, kSection, "RainMinute", g_settings.rain_minute);
    reshade::get_config_value(nullptr, kSection, "RainForecast", g_settings.rain_forecast);
    reshade::get_config_value(nullptr, kSection, "AimForRain", g_settings.aim_for_rain);
    reshade::get_config_value(nullptr, kSection, "CooldownLaps", g_settings.cooldown_laps);
    reshade::get_config_value(nullptr, kSection, "FuelMargin", g_settings.fuel_margin);
    load_repair();
    reshade::get_config_value(nullptr, kSection, "WheelInput", g_settings.wheel_input);
    reshade::get_config_value(nullptr, kSection, "HideWheelButtons", g_settings.hide_wheel_buttons);
    reshade::get_config_value(nullptr, kSection, "TyreMenuBottomPx", g_settings.menu_bottom_px);
    reshade::get_config_value(nullptr, kSection, "CustomTyreLayout", g_settings.custom_layout);
    reshade::get_config_value(nullptr, kSection, "DoublePress", g_settings.double_press);
    {
        int mode = 0;
        reshade::get_config_value(nullptr, kSection, "InputMode", mode);
        g_settings.rotary = mode == 1;
    }
    load_tyre_layout();
    reshade::get_config_value(nullptr, kSection, "VRPanel", g_settings.vr_panel);
    load_vr();
#if PITMOD_DEV
    // Testing options: only the dev build has them.
    reshade::get_config_value(nullptr, kSection, "SetTyre", g_settings.set_tyre);
    reshade::get_config_value(nullptr, kSection, "WaitForCrew", g_settings.wait_for_crew);
    reshade::get_config_value(nullptr, kSection, "CrewFinish", g_settings.crew_finish);
    reshade::get_config_value(nullptr, kSection, "ShowDebugPanel", g_settings.show_panel);
    reshade::get_config_value(nullptr, kSection, "Recorder", g_settings.record);
    reshade::get_config_value(nullptr, kSection, "ShowDPadPanel", g_settings.show_dpad_panel);
    reshade::get_config_value(nullptr, kSection, "DPadDebounceMs", g_settings.dpad_debounce_ms);
    reshade::get_config_value(nullptr, kSection, "FuelChoice", g_settings.fuel_choice);
    reshade::get_config_value(nullptr, kSection, "CrewLog", g_settings.crew_log);
    reshade::get_config_value(nullptr, kSection, "CleanSetups", g_settings.clean_setups);
    reshade::get_config_value(nullptr, kSection, "ProtectSetups", g_settings.protect_setups);
    reshade::get_config_value(nullptr, kSection, "Probe", g_settings.probe);
    reshade::get_config_value(nullptr, kSection, "PretendUnknownGame", g_settings.pretend_unknown);
    reshade::get_config_value(nullptr, kSection, "ForceRedGame", g_settings.force_red);
    reshade::get_config_value(nullptr, kSection, "LeaveEarly", g_settings.leave_early);
    reshade::get_config_value(nullptr, kSection, "LeaveEarlyRace", g_settings.leave_early_race);
    reshade::get_config_value(nullptr, kSection, "DPadFilter", g_settings.dpad_filter);
    reshade::get_config_value(nullptr, kSection, "NoTyreDefault", g_settings.no_tyre_default);
    reshade::get_config_value(nullptr, kSection, "CompoundLayout", g_settings.compound_layout);
    reshade::get_config_value(nullptr, kSection, "PitShots", g_settings.shots);
    reshade::get_config_value(nullptr, kSection, "AllCrews", g_settings.all_crews);
    reshade::get_config_value(nullptr, kSection, "LogPresses", g_settings.log_presses);
    reshade::get_config_value(nullptr, kSection, "TestDamageLog", g_settings.damage_log);
    reshade::get_config_value(nullptr, kSection, "TestPitSignals", g_settings.pit_signals);
    if (g_settings.dpad_debounce_ms > 500)
        g_settings.dpad_debounce_ms = 500;
#endif
    build_guard::begin();
#if PITMOD_DEV
    build_guard::set_pretend_unknown(g_settings.pretend_unknown);
    build_guard::set_force_red(g_settings.force_red);
#endif
    load_binds();
    apply_fuel_settings();
    g_settings.fuel_bar_bottom_px = std::min(g_settings.fuel_bar_bottom_px, 2000u);
    load_layout("FuelBar", g_settings.fuel_bar_at);
    load_layout("Menu", g_settings.menu_at);
    load_layout("Damage", g_settings.damage_at);
    reshade::get_config_value(nullptr, kSection, "ScreenGrid", g_settings.grid.on);
    reshade::get_config_value(nullptr, kSection, "ScreenGridPx", g_settings.grid.px);
    g_settings.grid.px = std::clamp(g_settings.grid.px, layout::kMinGrid, layout::kMaxGrid);
    if (g_settings.menu_bottom_px > 1000)
        g_settings.menu_bottom_px = 1000;
    g_dpad.set_debounce_ms(g_settings.dpad_debounce_ms);
    log::line("Settings: tyre menu %s, set tyre %s, set fuel %s, fuel bar %s, rain marker %s, own buttons %s, hide them from the game %s",
        g_settings.tyre_menu ? "on" : "off", g_settings.set_tyre ? "on" : "off", g_settings.set_fuel ? "on" : "off", g_settings.fuel_bar ? "on" : "off",
        g_settings.rain_forecast ? "on" : "off", g_settings.wheel_input ? "on" : "off", g_settings.hide_wheel_buttons ? "on" : "off");
    log::line("Settings: pit button waits for the crew's go %s", g_settings.wait_for_crew ? "on" : "off");
    log::line("Settings: pit button lets the crew finish the stop %s", g_settings.crew_finish ? "on" : "off");
    log::line("Settings: fuel safety margin %s (ReShade.ini FuelMargin), %.1f laps extra after the finish", g_settings.fuel_margin ? "on" : "off", g_settings.cooldown_laps);
    log::line("Settings: %s", repair_text().c_str());
    log::line("Settings: repair box %s, with Always show for: %s (ReShade.ini RepairBoxAlways, RepairBoxShowFor)", g_settings.repair_box_always ? "Always" : "Dynamic",
        repair::show_text(g_settings.repair_box_show).c_str());
    log::line("Settings: own tyre layout %s: %s, %s (ReShade.ini CustomTyreLayout / TyreLayoutPreset / TyreLayoutBoxes)", g_settings.custom_layout ? "on" : "off",
        pitmod::layout_preset_key(g_settings.tyre_layout.preset), g_settings.tyre_layout.text().c_str());
    log::line("Settings: double press to confirm %s (ReShade.ini DoublePress)", g_settings.double_press ? "on" : "off");
    log::line("Settings: VR headset panel (experimental) %s (ReShade.ini VRPanel)", g_settings.vr_panel ? "on" : "off");
#if PITMOD_DEV
    log::line("Monitor: remove the pit setup our change adds %s (ReShade.ini CleanSetups)", g_settings.clean_setups ? "on" : "off");
    log::line("Monitor: keep saved pit setups as they are %s (ReShade.ini ProtectSetups)", g_settings.protect_setups ? "on" : "off");
    log::line("Monitor: ask for the fuel after the tyre %s, listen to the pit crew %s (ReShade.ini FuelChoice / CrewLog)", g_settings.fuel_choice ? "on" : "off", g_settings.crew_log ? "on" : "off");
    log::line("Monitor: fuel bar bottom %u px, rain expected at minute %.1f, aim for the rain %s (ReShade.ini FuelBarBottomPx / RainMinute / AimForRain)",
        g_settings.fuel_bar_bottom_px, g_settings.rain_minute, g_settings.aim_for_rain ? "on" : "off");
    log_layout("starts", "fuel bar", g_settings.fuel_bar_at);
    log_layout("starts", "tyre menu", g_settings.menu_at);
    log::line("Monitor: pit button stops the fuel and lets the car go %s, in races %s (ReShade.ini LeaveEarly / LeaveEarlyRace)", g_settings.leave_early ? "on" : "off",
        g_settings.leave_early && g_settings.leave_early_race ? "on" : "off");
    log::line("Monitor: hide the D-pad from the game while our menu is open %s (ReShade.ini DPadFilter)", g_settings.dpad_filter ? "on" : "off");
    log::line("Monitor: each pit request starts with no tyre change %s (ReShade.ini NoTyreDefault)", g_settings.no_tyre_default ? "on" : "off");
    log::line("Monitor: menu layout follows the car's tyres %s (ReShade.ini CompoundLayout)", g_settings.compound_layout ? "on" : "off");
    log::line("Monitor: rain and refuelling test logger %s (ReShade.ini Probe)", g_settings.probe ? "on" : "off");
    log::line("Monitor: pretend this game version is unknown %s (ReShade.ini PretendUnknownGame), force red %s (ForceRedGame)",
        g_settings.pretend_unknown ? "ON (the self-check decides)" : "off", g_settings.force_red ? "ON" : "off");
    log::line("Monitor: pictures during pit stops %s (ReShade.ini PitShots)", g_settings.shots ? "on" : "off");
    log::line("Monitor: listening to all cars' pit crews %s (ReShade.ini AllCrews)", g_settings.all_crews ? "on" : "off");
    log::line("Monitor: log presses on wheels and gamepads %s (ReShade.ini LogPresses)", g_settings.log_presses ? "on" : "off");
    log::line("Monitor: test: log damage in pit stops %s (ReShade.ini TestDamageLog, read only)", g_settings.damage_log ? "on" : "off");
    log::line("Monitor: test: log pit-lane signals %s (ReShade.ini TestPitSignals, read only)", g_settings.pit_signals ? "on" : "off");
    hunt::init(log::module_dir() + L"\\EasyPit_hunt");
    {
        wchar_t exe[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const wchar_t *name = std::wcsrchr(exe, L'\\') != nullptr ? std::wcsrchr(exe, L'\\') + 1 : exe;
        log::line("VR check: process %ls, openvr_api.dll %s, vrclient_x64.dll %s", name, GetModuleHandleW(L"openvr_api.dll") ? "loaded" : "not loaded",
            GetModuleHandleW(L"vrclient_x64.dll") ? "loaded" : "not loaded");
    }
    log::line("Monitor: debug panel %s, D-pad panel %s, recorder %s, D-pad debounce %u ms, VR panel %s, tyre menu bottom %u px "
        "(ReShade.ini [%s] ShowDebugPanel / ShowDPadPanel / Recorder / DPadDebounceMs / VRPanel / TyreMenuBottomPx)",
        g_settings.show_panel ? "on" : "off", g_settings.show_dpad_panel ? "on" : "off", g_settings.record ? "on" : "off",
        g_settings.dpad_debounce_ms, g_settings.vr_panel ? "on" : "off", g_settings.menu_bottom_px, kSection);
#endif
    timer_start();   // also if no runtime ever tells us it started; it waits until DllMain is done
}

void pitmod::monitor::shutdown(bool process_exit)
{
    if (process_exit && g_timer.joinable())
        g_timer.detach();     // the game is closing: Windows ended the thread already, nothing to wait for
    timer_stop(200, false);   // an unload: DllMain, so no join under the loader lock
    // A tick still running ends first. At process exit Windows has already ended our thread, maybe while it held the lock: then go on without it.
    std::unique_lock lock(g_tick_lock, std::defer_lock);
    for (int i = 0; i < 40 && !lock.try_lock(); ++i)
        Sleep(5);
    dpad_hook::uninstall();
    crew_log::uninstall();
    game_tyre::uninstall();
#if PITMOD_DEV
    hunt::shutdown();
    g_recorder.stop();
#endif
    build_guard::end();
    delete g_reader;
    g_reader = nullptr;
}

namespace pitmod::monitor
{
    namespace
    {
    const ams2::SharedMemory *logic_tick()
    {
    if (g_reader == nullptr)
        return nullptr;

    const ShmReader::Status status = g_reader->read();
    if (status != ShmReader::Status::torn && status != g_prev_status)
    {
        log::line("Shared memory status: %s -> %s", status_name(g_prev_status), status_name(status));
        g_prev_status = status;
    }

    if (status != ShmReader::Status::torn)
        g_shm_note.update(status == ShmReader::Status::ok ? pitmod::ShmNote::Look::readable :
            status == ShmReader::Status::version_mismatch || g_reader->too_small() ? pitmod::ShmNote::Look::wrong : pitmod::ShmNote::Look::missing, GetTickCount64());

    const bool fresh = status == ShmReader::Status::ok;
    const ams2::SharedMemory *sm = g_reader->has_snapshot() ? &g_reader->snapshot() : nullptr;
    if (status != ShmReader::Status::torn)
        build_guard::set_shared_memory_off(status == ShmReader::Status::version_mismatch || g_reader->too_small());
    build_guard::step();

    update_input();
    [[maybe_unused]] bool changed = false;
    if (fresh)
    {
        changed = log_changes(*sm);
        poll_dpad(*sm);
    }
    else if (status == ShmReader::Status::no_map || status == ShmReader::Status::version_mismatch)
    {
        g_dpad.reset();
    }

    // A torn read keeps the last snapshot and the guard's last decision.
    if (status != ShmReader::Status::torn)
    {
        static const ams2::SharedMemory empty = {};
        if (g_guard.update(fresh, sm != nullptr ? *sm : empty))
        {
            log::line("Guard: %s (%s)%s%s", g_guard.active() ? "ACTIVE" : "passive", g_guard.reason(),
                g_guard.multiplayer_latched() ? ", multiplayer evidence: " : "", g_guard.multiplayer_evidence());
            if (g_guard.active())                       // one line per feature, each time a session on track begins
                build_guard::log_features("session start");
            changed = true;
        }
    }

    if (fresh)
    {
        update_fuel(*sm);
        update_release(*sm);
    }
    else if (status == ShmReader::Status::no_map || status == ShmReader::Status::version_mismatch)
        g_fuel_bar.hide();

    // Step 4 tyre menu: open/close from the pit schedule and game state (after the guard decided), message timer.
    if (fresh)
        update_menu(*sm);
    else if (status == ShmReader::Status::no_map || status == ShmReader::Status::version_mismatch)
    {
        log_menu_events(g_menu.update(TyreMenu::Inputs{}, GetTickCount64()), nullptr);
        g_repair_box = false;
    }
    log_menu_events(g_menu.tick(GetTickCount64()), sm);
    g_dpad.set_consuming(g_settings.tyre_menu && g_menu.consuming());

    // Record only while the mod would be active (single-player session on track), debounced:
    // a guard flip shorter than kGuardStableMs neither starts nor stops a file, and sampling
    // continues through such a blip.
    const ULONGLONG now = GetTickCount64();
    if (g_guard.active() != g_guard_last_active)
    {
        g_guard_last_active = g_guard.active();
        g_guard_since_ms = now;
    }
    const bool stable = now - g_guard_since_ms >= kGuardStableMs;
    update_dpad_filter(sm, stable);
    update_game_tyre(sm, stable);
    update_crew_log(sm, stable);
#if PITMOD_DEV
    update_damage(sm, fresh && stable);
    update_pit_signals(sm, fresh, stable);
    update_shots(sm);
    update_crew_list(now, stable);
    update_crews_on_track(now, stable);
    if (g_settings.probe && fresh && stable && g_guard.active())
        game_probe::update(now, sm->mPitMode == ams2::PIT_MODE_IN_PIT);
    else if (!g_guard.active())
        game_probe::session_over();
    if (g_settings.record && g_guard.active() && stable && !g_recorder.recording())
        g_recorder.start(log::module_dir() + L"\\EasyPit_recordings");
    else if ((!g_settings.record || (!g_guard.active() && stable)) && g_recorder.recording())
        g_recorder.stop();
    if (fresh && g_recorder.recording())
        g_recorder.sample(*sm, changed);
#endif
    return sm;
    }
    }
}

void pitmod::monitor::runtime_started()
{
    ++g_runtimes;
    timer_start();
}

// While other runtimes are still there (VR has more than one) the timer keeps going.
void pitmod::monitor::runtime_destroyed()
{
    if (--g_runtimes > 0)
        return;
    g_runtimes = 0;
    timer_stop(1000, true);   // ReShade may unload us next: the thread has to be gone by then
}

void pitmod::monitor::on_frame()
{
    std::lock_guard lock(g_tick_lock);
    g_last_frame_ms = GetTickCount64();
    note_source(TickSource::present);
    [[maybe_unused]] const ams2::SharedMemory *sm = logic_tick();
    if (g_reader == nullptr)
        return;

#if PITMOD_DEV
    // Panel only while driving: menus, pause and results screens stay clean.
    const bool playing = sm != nullptr && sm->mGameState == ams2::GAME_INGAME_PLAYING;
    if (g_settings.show_panel && playing)
        draw_panel(sm);
    if (g_settings.show_dpad_panel && playing)
        draw_dpad_panel();
#endif
    // Drawn every frame so it can slide out after closing; nothing shows while the menu is closed and slid out.
    draw_elements();
#if PITMOD_DEV
    // Step 5: read-only tyre value hunt, guided by its own panel; only in a guarded single-player session.
    char ctx[192] = "-";
    if (sm != nullptr)
    {
        char compound[ams2::TYRE_COMPOUND_NAME_LENGTH_MAX];
        copy_str(compound, sm->mTyreCompound[0]);
        std::snprintf(ctx, sizeof(ctx), "game %s, pit mode %s, schedule %s, fitted '%s', speed %.1f m/s, session %s",
            names::game_state(sm->mGameState), names::pit_mode(sm->mPitMode), names::pit_schedule(sm->mPitSchedule), compound, sm->mSpeed,
            names::session_state(sm->mSessionState));
    }
    if (build_guard::allows(build_guard::Feature::memory_hunt))   // a memory scan never runs on an unknown game version
        hunt::on_frame(sm != nullptr && g_guard.active(), ctx);
#endif
}

void pitmod::monitor::overlay_open(const void *runtime, bool open)
{
    const std::lock_guard<std::mutex> lock(g_overlay_lock);
    std::erase(g_overlays, runtime);
    if (open)
        g_overlays.push_back(runtime);
}

void pitmod::monitor::overlay_closed()
{
    std::lock_guard lock(g_tick_lock);
    set_editing(false);
}

namespace
{
    // Top of the Settings tab: which game build, the mode, and every feature that needs the game's memory.
    void draw_build_status()
    {
        namespace bg = pitmod::build_guard;
        const bg::Mode m = bg::mode();
        const bg::Identity &id = bg::identity();
        const ImVec4 green(0.4f, 1.0f, 0.4f, 1.0f), orange(1.0f, 0.65f, 0.2f, 1.0f), red(1.0f, 0.4f, 0.35f, 1.0f), grey(0.8f, 0.8f, 0.8f, 1.0f);
        const ImVec4 colour = m == bg::Mode::full ? green : m == bg::Mode::checking ? grey : m == bg::Mode::unverified ? orange : red;
        if (g_shm_note.show())                               // no green "on" while nothing can work
        {
            ImGui::TextDisabled("Game build: %s %s  |  off until the game can be read, see the top of this page", *id.exe != '\0' ? id.exe : "?", *id.version != '\0' ? id.version : "?");
            ImGui::Separator();
            return;
        }
        ImGui::TextColored(colour, "Game build: %s %s  |  Mode: %s (%s)", *id.exe != '\0' ? id.exe : "?", *id.version != '\0' ? id.version : "?",
            bg::mode_name(m), bg::mode_why());
        if (m == bg::Mode::unverified)
            ImGui::TextColored(orange, "New game version: the mod checked the game code it uses. Orange = unchanged, works; red = off for now.");
        else if (m == bg::Mode::safe)
            ImGui::TextColored(red, "New game version: the game code the mod needs has changed. Fuel bar, laps and the menu still work.");
        if (ImGui::TreeNodeEx("What the mod may do on this game version", m == bg::Mode::unverified || m == bg::Mode::safe ? ImGuiTreeNodeFlags_DefaultOpen : 0))
        {
            for (int i = 0; i < bg::kFeatures; ++i)
            {
#if !PITMOD_DEV
                if (static_cast<bg::Feature>(i) == bg::Feature::memory_hunt || static_cast<bg::Feature>(i) == bg::Feature::other_crews)
                    continue;                // testing only, not in this build
#endif
                bool on = false;
                const std::string state = bg::feature_state(static_cast<bg::Feature>(i), &on);
                const bg::Light l = bg::light(static_cast<bg::Feature>(i));
                const ImVec4 c = l == bg::Light::green ? green : l == bg::Light::orange ? orange : l == bg::Light::red ? red : grey;
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(c, "%s: %s", bg::feature_name(static_cast<bg::Feature>(i)), state.c_str());
                ImGui::PopTextWrapPos();
            }
#if PITMOD_DEV
            ImGui::TextDisabled("Always on: fuel bar, laps, our menu and its buttons, the headset panel (shared memory only).");
#else
            ImGui::TextDisabled("Always on: fuel bar, laps, our menu and its buttons, the headset panel if ticked (shared memory only).");
#endif
            ImGui::TreePop();
        }
        ImGui::Separator();
    }
}

namespace
{
    // The first button of an action, "Press its button" and "Clear": a box of the own tyre layout, and the Damage tab (v1.1.12).
    void button_row(int action, const char *what, ULONGLONG now)
    {
        const pitmod::Bind &bound = g_binds.slot[static_cast<size_t>(action)][0];
        ImGui::TextUnformatted("Button:");
        ImGui::SameLine();
        const std::string name = bound.button == 0 ? "none" : label_of(bound);
        const float name_w = pitmod::binds_draw::draw_name(nullptr, ImVec2(), 0, name);
        pitmod::binds_draw::draw_name(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), ImGui::GetColorU32(ImGuiCol_Text), name);
        ImGui::Dummy(ImVec2(name_w, ImGui::GetTextLineHeight()));
        ImGui::SameLine();
        const bool waiting = g_picker.state() == pitmod::BindPicker::State::waiting && g_picker.is(action, 0);
        if (!g_settings.wheel_input)
            ImGui::TextDisabled("(turn on \"Use my buttons\" in the Controls tab)");
        else if (ImGui::Button(waiting ? "Cancel##boxbtn" : "Press its button##boxbtn") && !key_just_taken(now))
        {
            g_picker.cancel();
            g_wizard = -1;
            g_binds_done.clear();
            g_binds_warn.clear();
            if (!waiting)
                start_pick(action, 0, now);
        }
        if (bound.button != 0)
        {
            ImGui::SameLine();
            if (ImGui::Button("Clear##boxbtn"))
            {
                g_picker.cancel();
                g_binds.clear(action, 0);
                save_binds("changed to");
                g_binds_done = "Saved: " + saved_line(action, 0) + ".";
                g_binds_warn.clear();
            }
        }
        if (waiting)
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "Press the button for %s now (%d s).", what, g_picker.seconds_left(now));
        else if (!g_picker.message().empty())
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "%s", g_picker.message().c_str());
        else if (!g_binds_done.empty())
            ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.40f, 1.0f), "%s", g_binds_done.c_str());
        if (!g_binds_warn.empty())
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "%s", g_binds_warn.c_str());
    }

    // v0.38.0/v0.39.0, work in progress: the driver's own tyre layout. Presets A to D, and "Edit boxes": drag a box (the layout becomes
    // Custom), click one to give it a tyre, a D-pad direction and its own button (the same press-to-bind as the Controls tab).
    bool g_box_edit = false;
    int g_box_selected = 0;

    // The layout as it is shown now, so that an edit of the row starts from the boxes the driver sees. With the own layout off: the usual cross.
    pitmod::TyreLayout shown_layout()
    {
        const pitmod::TyreLayout l = g_settings.custom_layout ? g_settings.tyre_layout : pitmod::TyreLayout::make(pitmod::LayoutPreset::cross);
        return l.for_car(g_menu.available_mask());
    }

    // v0.42.0: always drawn in the Controls tab, as wide as its column. editable: a click picks a box (its tyre and button below),
    // with "Edit boxes" also a drag. Not editable (the own layout off): only a picture of the usual menu, dimmed.
    void box_editor(ULONGLONG now, bool editable)
    {
        using pitmod::MenuOption;
        using pitmod::TyreMenu;
        static const char *const kDirNames[pitmod::kDPadDirCount + 1] = {"None", "Up", "Down", "Left", "Right"};
        g_layout_seen = now;
        pitmod::TyreLayout l = shown_layout();
        bool changed = false;
        const char *what = "changed to";

        // The boxes, dragged with the mouse: one box and its gap is one unit.
        const float fs = ImGui::GetFontSize(), gap = fs * 0.4f, unit_h = fs * 3.2f;
        const float unit_w = std::clamp(ImGui::GetContentRegionAvail().x / (pitmod::TyreLayout::kMaxX + 1.0f), fs * 4.5f, fs * 8.0f);
        const ImVec2 area((pitmod::TyreLayout::kMaxX + 1.0f) * unit_w, (pitmod::TyreLayout::kMaxY + 1.0f) * unit_h);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, ImVec2(p0.x + area.x, p0.y + area.y), ImGui::ColorConvertFloat4ToU32(ImVec4(0.06f, 0.065f, 0.075f, 0.95f)), fs * 0.5f);
        for (float gx = 0; gx <= pitmod::TyreLayout::kMaxX + 1.0f; gx += 1.0f)
            dl->AddLine(ImVec2(p0.x + gx * unit_w, p0.y), ImVec2(p0.x + gx * unit_w, p0.y + area.y), IM_COL32(255, 255, 255, 14));
        for (float gy = 0; gy <= pitmod::TyreLayout::kMaxY + 1.0f; gy += 1.0f)
            dl->AddLine(ImVec2(p0.x, p0.y + gy * unit_h), ImVec2(p0.x + area.x, p0.y + gy * unit_h), IM_COL32(255, 255, 255, 14));
        static int dragging = -1;
        static ImVec2 grabbed;
        for (int i = 0; i < l.count; ++i)
        {
            const pitmod::LayoutBox &bx = l.box[i];
            ImVec2 a(p0.x + bx.x * unit_w + gap * 0.5f, p0.y + bx.y * unit_h + gap * 0.5f);
            ImGui::PushID(i);
            ImGui::SetCursorScreenPos(a);
            ImGui::BeginDisabled(!editable);
            ImGui::InvisibleButton("box", ImVec2(unit_w - gap, unit_h - gap));
            ImGui::EndDisabled();
            if (editable && ImGui::IsItemActivated())
            {
                dragging = g_box_edit ? i : -1;
                grabbed = ImGui::GetIO().MousePos;
                g_box_selected = i;
            }
            const bool held = dragging == i && ImGui::IsItemActive();
            const ImVec2 d = held ? ImVec2(ImGui::GetIO().MousePos.x - grabbed.x, ImGui::GetIO().MousePos.y - grabbed.y) : ImVec2(0, 0);
            if (dragging == i && ImGui::IsItemDeactivated())
            {
                const ImVec2 m = ImGui::GetIO().MousePos;
                if (std::fabs(m.x - grabbed.x) > 3.0f || std::fabs(m.y - grabbed.y) > 3.0f)
                {
                    if (l.move(i, bx.x + (m.x - grabbed.x) / unit_w, bx.y + (m.y - grabbed.y) / unit_h))
                    {
                        changed = true;
                        what = "moved, now";
                    }
                }
                dragging = -1;
            }
            if (editable && ImGui::IsItemHovered())
                ImGui::SetTooltip(g_box_edit ? "Drag to move it (the layout becomes Custom). Click to set its tyre and its button below."
                                             : "Click to set its tyre and its button below. Tick \"Edit boxes\" to drag it.");
            ImGui::PopID();
            a.x += d.x;
            a.y += d.y;
            const ImVec2 b(a.x + unit_w - gap, a.y + unit_h - gap);
            const bool sel = editable && i == g_box_selected;
            dl->AddRectFilled(a, b, sel ? IM_COL32(72, 76, 86, 245) : IM_COL32(41, 43, 48, editable ? 240 : 150), fs * 0.35f);
            dl->AddRect(a, b, sel ? IM_COL32(255, 209, 26, 255) : IM_COL32(255, 255, 255, 40), fs * 0.35f, 0, sel ? 2.0f : 1.0f);
            dl->PushClipRect(a, b, true);
            char top[48];
            std::snprintf(top, sizeof(top), "Box %d%s%s", i + 1, bx.dir >= 0 ? "  " : "", bx.dir >= 0 ? kDirNames[bx.dir + 1] : "");
            dl->AddText(ImVec2(a.x + fs * 0.3f, a.y + fs * 0.15f), IM_COL32(255, 255, 255, 140), top);
            const bool has = bx.option == MenuOption::none || g_menu.option_available(bx.option);
            dl->AddText(ImVec2(a.x + fs * 0.3f, a.y + fs * 1.15f), has ? IM_COL32(255, 255, 255, 245) : IM_COL32(255, 255, 255, 90), TyreMenu::custom_label(bx.option));
            const std::string button = editable ? label_of(g_binds.slot[static_cast<size_t>(pitmod::kBoxAction + i)][0]) : std::string();
            if (!button.empty())
                pitmod::binds_draw::draw_name(dl, ImVec2(a.x + fs * 0.3f, b.y - fs * 1.15f), IM_COL32(255, 140, 40, 230), button, b.x - a.x - fs * 0.6f);
            dl->PopClipRect();
        }
        ImGui::SetCursorScreenPos(p0);
        ImGui::Dummy(area);
        if (!editable)
            return;

        // The box that was clicked: its tyre, its D-pad direction and its button.
        g_box_selected = std::clamp(g_box_selected, 0, std::max(0, l.count - 1));
        if (l.count > 0)
        {
            const int i = g_box_selected;
            ImGui::Text("Box %d", i + 1);
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::BeginCombo("Tyre##box", TyreMenu::custom_label(l.box[i].option)))
            {
                for (const MenuOption c : TyreMenu::kCustomChoices)
                    if (ImGui::Selectable(TyreMenu::custom_label(c), c == l.box[i].option) && c != l.box[i].option)
                    {
                        l.set_option(i, c);
                        changed = true;
                    }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("A tyre that is already in another box swaps with this one.");
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::BeginCombo("Direction##box", kDirNames[l.box[i].dir + 1]))
            {
                for (int d = -1; d < pitmod::kDPadDirCount; ++d)
                    if (ImGui::Selectable(kDirNames[d + 1], d == l.box[i].dir) && d != l.box[i].dir)
                    {
                        l.set_dir(i, d);
                        changed = true;
                    }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("The direction (your Up / Down / Left / Right buttons) that also picks this box.\n"
                    "With no direction on any box: Left / Right move the light, Up picks it.");
            const int action = pitmod::kBoxAction + i;
            char box_name[16];
            std::snprintf(box_name, sizeof(box_name), "Box %d", i + 1);
            button_row(action, box_name, now);
        }
        ImGui::TextWrapped("Move left, Move right and Confirm (buttons or a knob) are with the other buttons, under the cross. The wet sub-menu and the fuel question stay the cross.");
        if (changed)
        {
            g_settings.tyre_layout = l;
            save_tyre_layout(what);
        }
    }

    void double_press_setting()
    {
        if (ImGui::Checkbox("Double press to confirm", &g_settings.double_press))
        {
            reshade::set_config_value(nullptr, kSection, "DoublePress", g_settings.double_press);
            pitmod::log::line("Double press to confirm %s in the Add-ons tab", g_settings.double_press ? "enabled" : "disabled");
            g_binds_note.clear();
        }
        help("On: the first press lights a tyre, the same button again picks it (or Confirm).\nOff: one press picks it at once.");
    }

    // v0.42.0: the left half of the Controls tab (was Settings > Work in progress): the layout's picture, its presets and its boxes.
    void own_layout_panel(ULONGLONG now)
    {
        ImGui::SeparatorText("My own tyre layout");
        if (ImGui::Checkbox("My own tyre layout", &g_settings.custom_layout))
        {
            reshade::set_config_value(nullptr, kSection, "CustomTyreLayout", g_settings.custom_layout);
            pitmod::log::line("Own tyre layout %s in the Add-ons tab", g_settings.custom_layout ? "enabled" : "disabled");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Choose how the tyre menu looks: the cross, one row, 2 + 2, all six tyres, or your own. Off: the usual menu.\n"
                "Tyres the car has not got are shown dimmed. The Layout tab shows the menu in the game with your choice.");
        if (!g_settings.custom_layout)
        {
            g_box_edit = false;
            ImGui::TextDisabled("Off: the usual menu (below).");
            box_editor(now, false);
            return;
        }
        const pitmod::LayoutPreset now_preset = g_settings.tyre_layout.preset;
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        for (int p = 0; p < pitmod::kLayoutPresets - 1; ++p)
        {
            const auto preset = static_cast<pitmod::LayoutPreset>(p);
            const float w = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(pitmod::layout_preset_name(preset)).x;
            if (p > 0 && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w <= right)   // a narrow column: on the next line
                ImGui::SameLine();
            if (ImGui::RadioButton(pitmod::layout_preset_name(preset), now_preset == preset) && now_preset != preset)
            {
                g_settings.tyre_layout = pitmod::TyreLayout::make(preset);
                save_tyre_layout("set to");
            }
        }
        if (now_preset == pitmod::LayoutPreset::custom)
        {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "Custom");
        }
        if (now_preset == pitmod::LayoutPreset::row)
            ImGui::TextDisabled("One row: a box for each tyre the car has, up to six.");
        ImGui::Checkbox("Edit boxes", &g_box_edit);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Drag boxes, and give each one a tyre and its own button.");
        ImGui::SameLine();
        if (ImGui::Button("Back to the usual layout"))
        {
            g_settings.tyre_layout = pitmod::TyreLayout::make(pitmod::LayoutPreset::cross);
            save_tyre_layout("reset to");
        }
        box_editor(now, true);
    }
}

namespace
{
    // v0.43.0: easier on the eyes: tabs that stand apart (grey, the open one orange), more room between the lines.
    // v0.46.1: ReShade's own text size again (the 15% bigger text and taller boxes were too big); the extra spacing stays.
    struct CalmStyle
    {
        CalmStyle()
        {
            const ImGuiStyle &st = ImGui::GetStyle();
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(st.ItemSpacing.x * 1.2f, st.ItemSpacing.y * 1.6f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(st.FramePadding.x * 1.6f, st.FramePadding.y));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(std::max(st.ItemInnerSpacing.x, 6.0f) * 1.5f, st.ItemInnerSpacing.y));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.97f, 0.97f, 0.97f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(0.22f, 0.23f, 0.25f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(0.40f, 0.41f, 0.44f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(0.85f, 0.42f, 0.10f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, ImVec4(1.0f, 0.62f, 0.25f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4(0.22f, 0.23f, 0.25f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, ImVec4(0.60f, 0.32f, 0.10f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.24f, 0.25f, 0.28f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.36f, 0.37f, 0.40f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.45f, 0.46f, 0.50f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(1.0f, 0.62f, 0.25f, 1.0f));
        }
        ~CalmStyle()
        {
            ImGui::PopStyleColor(11);
            ImGui::PopStyleVar(3);
        }
    };

    // v0.43.0: what the mod does in a stop. Short labels, the rest behind (?). v1.1.15: with the fuel bar's settings; the pit button's are in Testing.
    void draw_settings_page()
    {
        draw_build_status();
        namespace td = pitmod::tab_draw;
        td::section("Tyre menu", tab_icons::tyre);
        if (ImGui::Checkbox("Tyre menu when I ask for a stop", &g_settings.tyre_menu))
        {
            reshade::set_config_value(nullptr, kSection, "TyreMenu", g_settings.tyre_menu);
            pitmod::log::line("Tyre menu %s in the Add-ons tab", g_settings.tyre_menu ? "enabled" : "disabled");
        }
        help("When you ask for a pit stop, our tyre menu opens. Pick a tyre with the D-pad or your buttons (Controls tab).");
        td::section("Fuel", tab_icons::fuel_pump);
        if (ImGui::Checkbox("Fuel bar in the pit box", &g_settings.fuel_bar))
            reshade::set_config_value(nullptr, kSection, "FuelBar", g_settings.fuel_bar);
        help("The minutes over the bar are your driving time. 0:00 is where the race clock runs out; the dashed part after it is the lap you still drive to the flag.\nLeave at the flag = you run out of fuel right at the finish line.\nThe dark orange part right after the flag is the safety margin.\nLeave at the end of the white box = you can also drive back to the pits.\nDotted line \"Min\" (the finish takes more than one tank): the least fuel for this stop, without needing an extra stop later.");
        if (ImGui::Checkbox("Stop fuelling automatically", &g_settings.set_fuel))
        {
            reshade::set_config_value(nullptr, kSection, "SetFuel", g_settings.set_fuel);
            pitmod::log::line("Set fuel %s in the Add-ons tab", g_settings.set_fuel ? "enabled" : "disabled");
        }
        help("In a race, when you ask for a stop: the crew fills up to the finish, plus the extra fuel and the safety margin below.\n"
             "Also works with the tyre menu off or without picking a tyre. Single player only.");
        // v1.1.14: "1 lap", "1.5 laps". In tenths, so that the slider still stops at every 0.1; the value and its ini key are as before.
        // It moves the white box of the fuel bar as well as the litres: grey only when neither is on.
        int tenths = static_cast<int>(std::lround(g_settings.cooldown_laps * 10.0f));
        ImGui::BeginDisabled(!g_settings.set_fuel && !g_settings.fuel_bar);
        if (td::extra_fuel("Extra fuel after the finish", &tenths, pitmod::laps_text(tenths).c_str()))
        {
            g_settings.cooldown_laps = static_cast<float>(tenths) / 10.0f;
            apply_fuel_settings();
            reshade::set_config_value(nullptr, kSection, "CooldownLaps", g_settings.cooldown_laps);
        }
        ImGui::EndDisabled();
        help("Fuel for this many laps after the finish, to drive back to the pits: the white box on the fuel bar.\n"
             "Checkered flag: Just enough to finish. Slow down after the flag, you might not make it back to the pits.\n"
             "The safety margin is separate: the dark orange part right after the finish flag on the bar. It is only on the fuel to the finish,\n"
             "not on these laps.\n"
             "Used by the fuel bar and by \"Stop fuelling automatically\".");
        ImGui::BeginDisabled(!g_settings.set_fuel && !g_settings.fuel_bar);
        if (ImGui::Checkbox("Safety margin", &g_settings.fuel_margin))
        {
            apply_fuel_settings();
            reshade::set_config_value(nullptr, kSection, "FuelMargin", g_settings.fuel_margin);
            pitmod::log::line("Fuel safety margin %s in the Add-ons tab", g_settings.fuel_margin ? "enabled" : "disabled");
        }
        ImGui::EndDisabled();
        help("On: a little more fuel to the finish than the calculation says: the small part right after the finish flag on the bar.\n"
             "2% after a clean lap, 20% while the fuel use is only estimated after a full lap, 50% before the first full lap.\n"
             "Off: exactly the finish and the extra laps, on the fuel bar and in the automatic stop (from your next pit request).\n"
             "You can run out of fuel, most of all before your first clean lap.");
        td::section("Rain", tab_icons::rain);
        if (ImGui::Checkbox("Rain marker from the forecast", &g_settings.rain_forecast))
            reshade::set_config_value(nullptr, kSection, "RainForecast", g_settings.rain_forecast);
        help("Shows on the fuel bar when the game's forecast says rain will come.");
        if (g_settings.rain_forecast)
            ImGui::TextDisabled("Forecast: %s%s", rain_state_name(), g_rain.state() == pitmod::RainForecast::State::coming ? (" at minute " + std::to_string(static_cast<int>(g_rain.rain_minute() + 0.5f))).c_str() : "");
        if (ImGui::Checkbox("Fuel bar aims for the rain", &g_settings.aim_for_rain))
            reshade::set_config_value(nullptr, kSection, "AimForRain", g_settings.aim_for_rain);
        help("The colours and texts of the fuel bar are for reaching the rain, not the finish.");
        if (ImGui::SliderFloat("Rain at minute", &g_settings.rain_minute, 0.0f, 240.0f, "%.0f"))
            reshade::set_config_value(nullptr, kSection, "RainMinute", g_settings.rain_minute);
        help("Only if there is no forecast. 0 = off.");
#if PITMOD_DEV
        if (ImGui::CollapsingHeader("Developer"))
        {
            if (ImGui::Checkbox("Show debug panel", &g_settings.show_panel))
                reshade::set_config_value(nullptr, kSection, "ShowDebugPanel", g_settings.show_panel);
            if (ImGui::Checkbox("Show D-pad test panel", &g_settings.show_dpad_panel))
                reshade::set_config_value(nullptr, kSection, "ShowDPadPanel", g_settings.show_dpad_panel);
            int debounce = static_cast<int>(g_settings.dpad_debounce_ms);
            if (ImGui::SliderInt("D-pad debounce (ms)", &debounce, 0, 500))
            {
                g_settings.dpad_debounce_ms = static_cast<unsigned int>(debounce);
                g_dpad.set_debounce_ms(g_settings.dpad_debounce_ms);
                reshade::set_config_value(nullptr, kSection, "DPadDebounceMs", g_settings.dpad_debounce_ms);
            }
            ImGui::Text("D-pad presses: Up %llu, Down %llu, Left %llu, Right %llu (raw 0x%X)",
                static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::up)),
                static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::down)),
                static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::left)),
                static_cast<unsigned long long>(g_dpad.press_count(pitmod::DPadDir::right)), g_dpad.last_raw());
            ImGui::Text("Tyre menu: %s, highlight %s", pitmod::menu_state_name(g_menu.state()), pitmod::menu_option_name(g_menu.highlighted()));
            if (ImGui::Checkbox("Record shared memory (single-player sessions)", &g_settings.record))
                reshade::set_config_value(nullptr, kSection, "Recorder", g_settings.record);
            pitmod::hunt::draw_settings_tab();
            ImGui::Text("Guard: %s (%s)", g_guard.active() ? "ACTIVE" : "passive", g_guard.reason());
            if (g_recorder.recording())
                ImGui::Text("Recording %s", g_recorder.file_name().c_str());
        }
#endif
    }

#if PITMOD_DEV
    // v1.1.15: how the mod does its work in a stop: always on for players.
    void draw_pit_button_tests()
    {
        pitmod::tab_draw::section("Pit button", tab_icons::pit_button);
        if (ImGui::Checkbox("Wait for the crew's go", &g_settings.wait_for_crew))
        {
            reshade::set_config_value(nullptr, kSection, "WaitForCrew", g_settings.wait_for_crew);
            pitmod::log::line("Pit button waits for the crew's go %s in the Add-ons tab", g_settings.wait_for_crew ? "enabled" : "disabled");
        }
        help("On: after you press the pit button the car stays on the jacks as long as the crew would keep it there, then goes.\n"
             "Never faster than the crew alone. Off: the crew may let the car down at once after its last tyre.");
        if (ImGui::Checkbox("Let the crew finish the stop", &g_settings.crew_finish))
        {
            reshade::set_config_value(nullptr, kSection, "CrewFinish", g_settings.crew_finish);
            pitmod::log::line("Let the crew finish the stop %s in the Add-ons tab", g_settings.crew_finish ? "enabled" : "disabled");
        }
        help("On: after a press the crew takes the hose off and shows the go sign itself.\n"
             "Off: the mod lets the car go as soon as the crew alone would (the crew on the screen may still be fuelling).");
        if (ImGui::Checkbox("Set the tyre in the game", &g_settings.set_tyre))
        {
            reshade::set_config_value(nullptr, kSection, "SetTyre", g_settings.set_tyre);
            pitmod::log::line("Set tyre %s in the Add-ons tab", g_settings.set_tyre ? "enabled" : "disabled");
        }
        help("The tyre you pick goes into the game's pit setup (single player).");
    }
#endif

    // v1.1.18: when the repair box is on the screen, and so when its button is ours (update_dpad_filter hides it from the game all that time).
    void repair_box_setting()
    {
        int always = g_settings.repair_box_always ? 1 : 0;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Repair box:");
        ImGui::SameLine();
        bool changed = ImGui::RadioButton("Dynamic##repairbox", &always, 0);
        ImGui::SameLine();
        changed = ImGui::RadioButton("Always##repairbox", &always, 1) || changed;
        if (changed && g_settings.repair_box_always != (always == 1))
        {
            g_settings.repair_box_always = always == 1;
            reshade::set_config_value(nullptr, kSection, "RepairBoxAlways", always);
            pitmod::log::line("Repair box in the Add-ons tab: %s", always == 1 ? "Always" : "Dynamic");
        }
        const bool fades = g_settings.repair_box_show < pitmod::repair::kShowAlways;
        if (g_settings.repair_box_always)
        {
            const std::string text = pitmod::repair::show_text(g_settings.repair_box_show);
            if (ImGui::SliderInt("Show for", &g_settings.repair_box_show, 1, pitmod::repair::kShowAlways, text.c_str(), ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput))
            {
                g_repair_fade.wake(GetTickCount64());
                reshade::set_config_value(nullptr, kSection, "RepairBoxShowFor", static_cast<float>(pitmod::repair::show_ms(g_settings.repair_box_show)) / 1000.0f);
            }
            help("How long the box stays before it fades out. All the way right it never does.\n"
                 "Your button still works when the box is gone: it switches repairs and brings the box back.\n"
                 "The box also comes back when the car gets damaged. With damage it stays up while you ask for a stop and drive into the pits.");
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (!g_settings.repair_box_always)
            ImGui::TextWrapped("%s", g_settings.tyre_menu ? "Pops up when you ask for a stop or drive into the pits, if the car is damaged."
                                                          : "Pops up when you drive into the pits, if the car is damaged.");
        else
            ImGui::TextWrapped("%s%s", fades ? "Fades out while you drive." : "Always on screen while you drive.", !g_settings.wheel_input ? ""
                : g_settings.hide_wheel_buttons ? " Your button always switches repairs, so the game won't get that button." : " Your button always switches repairs, and the game gets it too.");
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    // v1.1.12: a tab of its own: the repair box (repairs, button, place), and the unfinished "Custom damage limits": the car from above
    // (damage_draw.h), click a part, set below when the crew repairs it.
    void draw_damage_page()
    {
        namespace rp = pitmod::repair;
        namespace dd = pitmod::damage_draw;
        const ULONGLONG now = GetTickCount64();
        g_controls_seen = now;                               // the button can be set here: look at the devices, and don't cancel the wait
        pitmod::tab_draw::work_in_progress("Work in progress");
        help("Repairs ON / OFF is new and may not work in every case yet.");
        bool on = g_settings.repair.on;
        if (ImGui::Checkbox("Repairs", &on))
            toggle_repair("in the Add-ons tab");
        help("Repairs also need to be on in your pit setup in the game. EasyPit can skip repairs, but it can't turn them on for you.\n"
             "OFF skips bodywork and suspension. The game still decides about the engine and brakes, and the crew may still fix the body if a part has come off.\n"
             "Single player only.");
        const bool idle = g_settings.repair.changes_answers() && *repair_not_here() != '\0';
        if (idle)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("not active now: %s", repair_not_here());
        }
        pitmod::tab_draw::repairs_note();
        ImGui::Spacing();
        button_row(pitmod::kDamageAction, "Repairs", now);
        repair_box_setting();
        damage_layout_settings();
        ImGui::Separator();
        if (pitmod::tab_draw::warning_checkbox("Custom damage limits", &g_settings.repair.custom))
        {
            reshade::set_config_value(nullptr, kSection, "CustomDamageLimits", g_settings.repair.custom ? 1 : 0);
            pitmod::log::line("Repair control in the Add-ons tab: %s", repair_text().c_str());
        }
        help("Not finished yet: only turn it on if you know what it does.\nChoose for each part from how much damage on the crew repairs it when repairs are ON.");
        if (!g_settings.repair.custom)
            return;

        static int selected = dd::kAero;
        const bool live = g_live_damage.at != 0 && GetTickCount64() < g_live_damage.at + 1000;
        dd::View v;
        v.on = g_settings.repair.on && g_settings.repair.custom;
        v.selected = selected;
        for (int i = 0; i < dd::kParts; ++i)
        {
            const int w = i >= dd::kBrake ? i - dd::kBrake : i - dd::kSuspension;
            v.part[i].damage = !live ? -1.0f : i == dd::kAero ? g_live_damage.aero : i == dd::kEngine ? g_live_damage.engine : i >= dd::kBrake ? g_live_damage.brake[w] : g_live_damage.suspension[w];
            if (const rp::Part *p = repair_part(i))
                v.part[i].setting = p->mode == rp::Mode::automatic ? "Auto, from " + std::to_string(static_cast<int>(p->limit * 100.0f + 0.5f)) + "%" : p->mode == rp::Mode::always ? "Always repair" : "Never repair";
        }
        if (const int pick = dd::draw(v); pick >= 0)
            selected = pick;

        ImGui::SeparatorText(dd::name(selected));
        rp::Part *p = repair_part(selected);
        if (p == nullptr)
        {
            ImGui::TextDisabled("The game decides (not controllable yet).");
            return;
        }
        int mode = static_cast<int>(p->mode);
        bool changed = ImGui::RadioButton("Auto", &mode, 0);
        ImGui::SameLine();
        changed = ImGui::RadioButton("Always repair", &mode, 1) || changed;
        ImGui::SameLine();
        changed = ImGui::RadioButton("Never repair", &mode, 2) || changed;
        p->mode = rp::mode_from(mode);
        if (p->mode == rp::Mode::automatic)
        {
            int percent = static_cast<int>(p->limit * 100.0f + 0.5f);
            if (ImGui::SliderInt("Repair from", &percent, 0, 100, "%d%% damage", ImGuiSliderFlags_AlwaysClamp))
            {
                p->limit = static_cast<float>(percent) / 100.0f;
                changed = true;
            }
            help("Less damage than this stays on the car and costs no time. From this on the crew repairs it.");
        }
        if (changed)
            save_repair(selected);
    }

    // v1.1.11: the VR tab. The set-up, then the pictures to place the boxes (vr_draw.h). While it is open, the headset shows all three.
    void draw_vr_page()
    {
        namespace vs = pitmod::vr_setup;
        const ULONGLONG now = GetTickCount64();
        pitmod::monitor::g_vr_page_ms = now;
        pitmod::tab_draw::work_in_progress("Work in progress");
        help("VR is new and may not work for everybody yet.\nTested with SteamVR (OpenVR) only. OpenXR (for example OpenComposite) is not tested yet.");
        // v0.49.1 (vr_setup.h): in VR ReShade has to be dinput8.dll. One click renames it; nothing is deleted.
        static std::string setup_text;
        static vs::State state;
        static ULONGLONG state_ms = 0;
        static bool restart = false;                     // renamed: the loaded ReShade keeps its old name until the game restarts
        if (state_ms == 0 || now - state_ms > 3000)      // looks at files: not every frame
        {
            state = vs::read_state();
            state_ms = now;
        }
        const bool ready = state.host_found && state.host_in_game_folder && _wcsicmp(state.host_name.c_str(), L"dinput8.dll") == 0;
        if (restart)
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "Restart the game to finish.");
        else if (ready)
            ImGui::TextColored(ImVec4(0.49f, 0.88f, 0.55f, 1.0f), "ReShade is ready for VR.");
        else
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "ReShade is not set up for VR yet.");
        ImGui::SameLine();
        if (ImGui::Button(ready ? "Undo##vrsetup" : "Set up ReShade for VR##vrsetup"))
        {
            setup_text = vs::run(ready);
            state_ms = 0;
            const bool done = setup_text.rfind("Done", 0) == 0;
            restart = restart || done;
            // v0.49.3: the set-up also turns the headset panel on (the player wants VR: no second box to find).
            if (!ready && done && !g_settings.vr_panel)
            {
                g_settings.vr_panel = true;
                reshade::set_config_value(nullptr, kSection, "VRPanel", true);
                pitmod::log::line("VR panel enabled by \"Set up ReShade for VR\"");
            }
        }
        help("In VR, SteamVR loads Windows' own dxgi.dll first, so ReShade must be dinput8.dll.\nThis renames ReShade's dxgi.dll in the game folder to dinput8.dll (Undo: back). Then restart the game.\nIf you run ReShade's setup again later, it puts a dxgi.dll back: delete that one, or the game won't start.");
        if (!setup_text.empty())
            ImGui::TextWrapped("%s", setup_text.c_str());
        // The set-up ticks this by itself. Before it, the headset can't show anything, so there is nothing to tick.
        if (ready || restart || g_settings.vr_panel)
        {
            if (ImGui::Checkbox("Show EasyPit in the VR headset", &g_settings.vr_panel))
            {
                reshade::set_config_value(nullptr, kSection, "VRPanel", g_settings.vr_panel);
                pitmod::log::line("VR panel %s in the Add-ons tab", g_settings.vr_panel ? "enabled" : "disabled");
            }
            help("The fuel bar, the tyre menu and the repair box, where you put them below.");
        }

        ImGui::SeparatorText("Where they are");
        if (!g_settings.vr_panel)
            ImGui::TextDisabled(ready || restart ? "Tick the box above to see them in the headset." : "Set up ReShade for VR first to see them in the headset.");
        else if (pitmod::monitor::g_vr_shown && pitmod::monitor::g_vr_last == pitmod::vr_panel::shown)
            ImGui::TextColored(ImVec4(0.49f, 0.88f, 0.55f, 1.0f), "In your headset now: drag a box and see it move.");
        else
            ImGui::TextDisabled("In VR they show in the headset while this tab is open.");
        help("Drag a box in the upper picture to put it left, right, up or down, and in the lower one to put it closer or further away.\nToo high, too low or to the side? Look straight ahead and reset the seated position in SteamVR.");
        if (pitmod::vr_draw::draw(g_settings.vr))
            save_vr();
    }

    // v0.43.0: everything new in one place. Marked "these features might not work".
    void draw_wip_page()
    {
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.10f, 1.0f), "These features are new and may not work yet.");
        own_layout_panel(GetTickCount64());
    }
}

void pitmod::monitor::draw_settings_tab(reshade::api::effect_runtime *runtime)
{
    std::lock_guard lock(g_tick_lock);
    g_tab_seen = GetTickCount64();
    pick_key(runtime);
    look_at_keys(runtime);
    const CalmStyle calm;
    ImGui::TextDisabled("EasyPit v%s", AMS2PITMOD_VERSION);
    pitmod::tab_draw::top_note(pitmod::top_note(g_shm_note.show(), g_settings.leave_early, g_binds.has_pit()));
    if (!ImGui::BeginTabBar("##ams2pitmod_tabs", ImGuiTabBarFlags_None))
        return;
    namespace td = pitmod::tab_draw;
    if (td::tab("Controls", tab_icons::wheel_round))
    {
        pitmod::binds_draw::begin_page();
        draw_controls_tab();
        pitmod::binds_draw::end_page();
        ImGui::EndTabItem();
    }
    if (td::tab("Layout", tab_icons::move_box))
    {
        layout_settings();
        ImGui::EndTabItem();
    }
    if (td::tab("VR", tab_icons::vr_outline))
    {
        draw_vr_page();
        ImGui::EndTabItem();
    }
    if (td::tab("Damage", tab_icons::car_wrench))
    {
        draw_damage_page();
        ImGui::EndTabItem();
    }
    if (td::tab("Settings", tab_icons::gear_eight))
    {
        draw_settings_page();
        ImGui::EndTabItem();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, td::kWorkInProgress);   // stands out: it is not like the others
    const bool wip = td::tab("Work in progress", tab_icons::cone);
    ImGui::PopStyleColor();
    if (wip)
    {
        ImGui::SeparatorText("Tyre layout");
        draw_wip_page();
        ImGui::EndTabItem();
    }
#if PITMOD_DEV
    if (ImGui::BeginTabItem("Crews"))
    {
        draw_crews_tab();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Testing"))
    {
        draw_pit_button_tests();
        ImGui::Separator();
        if (ImGui::Checkbox("Leave no extra pit setup behind after a tyre pick", &g_settings.clean_setups))
        {
            reshade::set_config_value(nullptr, kSection, "CleanSetups", g_settings.clean_setups);
            log::line("Clean-up of pit setups %s in the Add-ons tab", g_settings.clean_setups ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Our menu never changes a saved pit setup (includes the box above)", &g_settings.protect_setups))
        {
            reshade::set_config_value(nullptr, kSection, "ProtectSetups", g_settings.protect_setups);
            log::line("Keeping saved pit setups as they are %s in the Add-ons tab", g_settings.protect_setups ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Pit button stops the fuel and lets the car go", &g_settings.leave_early))
        {
            reshade::set_config_value(nullptr, kSection, "LeaveEarly", g_settings.leave_early);
            log::line("Pit button %s in the Add-ons tab", g_settings.leave_early ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Pit button also in single-player races (needs the box above)", &g_settings.leave_early_race))
        {
            reshade::set_config_value(nullptr, kSection, "LeaveEarlyRace", g_settings.leave_early_race);
            log::line("Pit button in races %s in the Add-ons tab", g_settings.leave_early_race ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Listen to the pit crew (only writes a log)", &g_settings.crew_log))
        {
            reshade::set_config_value(nullptr, kSection, "CrewLog", g_settings.crew_log);
            log::line("Listening to the pit crew %s in the Add-ons tab", g_settings.crew_log ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Listen to all cars' pit crews (read only)", &g_settings.all_crews))
        {
            reshade::set_config_value(nullptr, kSection, "AllCrews", g_settings.all_crews);
            log::line("Listening to all cars' pit crews %s in the Add-ons tab", g_settings.all_crews ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Take screenshots during pit stops (for checking)", &g_settings.shots))
        {
            reshade::set_config_value(nullptr, kSection, "PitShots", g_settings.shots);
            log::line("Pictures during pit stops %s in the Add-ons tab", g_settings.shots ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Test: log damage in pit stops", &g_settings.damage_log))
        {
            reshade::set_config_value(nullptr, kSection, "TestDamageLog", g_settings.damage_log);
            log::line("Test: damage log in pit stops %s in the Add-ons tab", g_settings.damage_log ? "enabled" : "disabled");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Read only. Writes the car's damage (shared memory) to the log around a pit stop, and next to the crew's\nrepair requests when \"Listen to the pit crew\" is on. For crash tests (test D0b).");
        if (ImGui::Checkbox("Test: log pit-lane signals", &g_settings.pit_signals))
        {
            reshade::set_config_value(nullptr, kSection, "TestPitSignals", g_settings.pit_signals);
            log::line("Test: pit-lane signals %s in the Add-ons tab", g_settings.pit_signals ? "enabled" : "disabled");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Read only. Writes to the log when the game's own values say the car is on the pit lane's path, next to the\nshared memory's pit mode, and a summary at each pit entry (test PL1).");
        if (ImGui::Checkbox("Log rain forecast and refuelling (read only)", &g_settings.probe))
        {
            reshade::set_config_value(nullptr, kSection, "Probe", g_settings.probe);
            log::line("Probe %s in the Add-ons tab", g_settings.probe ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Ask how much fuel after the tyre (finish, rain or own amount)", &g_settings.fuel_choice))
        {
            reshade::set_config_value(nullptr, kSection, "FuelChoice", g_settings.fuel_choice);
            log::line("Fuel choice %s in the Add-ons tab", g_settings.fuel_choice ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Hide the wheel D-pad from the game's pit menu while our menu is open", &g_settings.dpad_filter))
        {
            reshade::set_config_value(nullptr, kSection, "DPadFilter", g_settings.dpad_filter);
            log::line("D-pad filter %s in the Add-ons tab", g_settings.dpad_filter ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Each pit request starts with no tyre change (saved pit setups stay as they are)", &g_settings.no_tyre_default))
        {
            reshade::set_config_value(nullptr, kSection, "NoTyreDefault", g_settings.no_tyre_default);
            log::line("No tyre change by default %s in the Add-ons tab", g_settings.no_tyre_default ? "enabled" : "disabled");
        }
        if (ImGui::Checkbox("Menu layout follows the car's tyres", &g_settings.compound_layout))
        {
            reshade::set_config_value(nullptr, kSection, "CompoundLayout", g_settings.compound_layout);
            log::line("Menu layout by the car's tyres %s in the Add-ons tab", g_settings.compound_layout ? "enabled" : "disabled");
        }
        ImGui::Separator();
        if (ImGui::Checkbox("Pretend this game version is unknown (the self-check decides: orange or red)", &g_settings.pretend_unknown))
        {
            reshade::set_config_value(nullptr, kSection, "PretendUnknownGame", g_settings.pretend_unknown);
            build_guard::set_pretend_unknown(g_settings.pretend_unknown);
            log::line("Pretend this game version is unknown %s in the Add-ons tab", g_settings.pretend_unknown ? "ON" : "off");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("For testing what the mod does after a small game patch: each feature runs only if its code checks pass (orange).\nTakes effect at once; restart the game to see a clean start.");
        if (ImGui::Checkbox("Force red (every feature fails the self-check, as on a big game update)", &g_settings.force_red))
        {
            reshade::set_config_value(nullptr, kSection, "ForceRedGame", g_settings.force_red);
            build_guard::set_force_red(g_settings.force_red);
            log::line("Force red %s in the Add-ons tab", g_settings.force_red ? "ON" : "off");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("For testing: only the fuel bar, laps and our menu work (no game memory, no hooks). Takes effect at once.");
        ImGui::EndTabItem();
    }
#endif
    ImGui::EndTabBar();
}
