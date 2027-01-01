# EasyPit

ReShade add-on (needs ReShade with full add-on support) for Automobilista 2 (builds 1.7.1.1, 1.7.1.0, 1.7.0.25, 1.7.0.24 and 1.6.9.96), single player only.

What it does: a tyre menu on the D-pad or any buttons you pick when you request a pit stop, a fuel bar in the pit box that shows how much fuel
reaches the flag, and a pit button that ends the stop early once the tyres are done. To install it, use the release zip and its
`README.txt` (from `release/`); this file is about building it.

The mod reads the game's shared memory and, for the tyre and fuel choice and the early release, reads and calls code inside the
running game (only in single-player sessions, only on game builds it knows or has checked). No game files or game code are in
this repository, only addresses, byte checks and hashes. Not affiliated with Reiza Studios or ReShade.

New in 1.2.1: works with Automobilista 2 1.7.1.1.

New in 1.2: any button can be set, on a controller, wheel, button box or keyboard (controllers could only use B to leave the pit box early). See `CHANGELOG.md`.

AI-assisted.

Licence: MIT (see `LICENSE`). ReShade (BSD 3-clause) and Dear ImGui (MIT) are fetched at build time and not part of this repository.

## Build (Windows, VS 2022 Build Tools + CMake 3.24+, git on PATH)

    cmake --preset vs2022-x64
    cmake --build --preset release          (players' build: no testing features)
    cmake --preset vs2022-x64-dev
    cmake --build --preset dev              (dev build: Testing tab, debug panels, recorder, loggers)

Output: `build\Release\EasyPit.addon64` (release) and `build-dev\Release\EasyPit_dev.addon64` (dev, version "-dev").
Tests: `ctest --preset release` and `ctest --preset dev`. Players' zip: `py -3 tools\make_release_zip.py <version> <out.zip>`
(files in `release\`). Check the release for testing texts: `py -3 tools\release_grep.py build\Release\EasyPit.addon64`.
The first configure clones ReShade v6.6.2 and its pinned Dear ImGui into `build\_deps` (needs internet once).
The game's own `SharedMemory.h` (v14) is not committed: CMake finds it through the cache variable
`AMS2_SHARED_MEMORY_DIR` (default `<AMS2>\Support\SharedMemory\AMS2_SharedMemoryExampleApp`).
Pass `-DAMS2_SHARED_MEMORY_DIR=<folder>` if the game is installed elsewhere.

## Layout

- `CMakeLists.txt`: the add-on target (`EasyPit`, a DLL renamed to `.addon64`).
- `cmake/Dependencies.cmake`: ReShade + ImGui header pins (`reshade::headers`, `imgui::headers`).
- `src/addon_main.cpp`: add-on entry point (`DllMain`, `NAME`, `DESCRIPTION`).
- `src/ams2_shm.h`, `src/shm_reader.*`: read-only view of the game's shared memory (Project CARS 2 format, v14).
- `src/session_guard.*`: active only in single-player sessions; passive in menus, replays and multiplayer.
- `src/monitor.*`, `src/names.*`: change log, debug panel (on track only), ReShade Add-ons tab settings.
- `src/tyre_menu.*`: tyre menu state machine (pure C++, unit-tested); `src/tyre_menu_draw.*`: its ImGui panel.
- `src/dpad_input.*`: presses of the four directions (edge detection, debounce).
- `src/dpad_filter.*`, `src/dpad_hook.*`: hide the D-pad (`DPadFilter`) and the buttons and keys that move our menu (`HideWheelButtons`, on by default) from the game while our menu is open.
- `src/input_probe.*`, `src/input_state.*`: reads wheels, gamepads (XInput and PlayStation), button boxes and the picked keys (read only).
- `src/pad_map.*`: one set of names for the buttons of all gamepads, and the names of keys.
- `src/binds_draw.*`: "Your buttons" in the tab Controls, drawn like our menu in the game.
- `src/wheel_layout.*`: which buttons move our menu and are the pit button, and picking them by pressing them (ReShade.ini `Buttons_Up`, ..., `Buttons_Pit`; the `Bind_` keys are for v1.1 and older).
- `src/mem_hunt.*`: Step 5 read-only memory hunt for the pit-menu tyre value (in-process, guided panel).
- `src/game_tyre.*`: Step 6, sets the confirmed tyre in the game, and the fuel to reach the finish if `SetFuel` is on (the only part that changes the game).
- `src/fuel_model.*`: Step 7, fuel per lap, laps left and race length.
- `src/fuel_bar.*`: Step 8, numbers and texts of the fuel bar in the pit box; `src/fuel_bar_draw.*`: draws it.
- `tools/preview.cpp`: draws the fuel bar from a recording into PNG files, without the game.
- `src/game_probe.*`: read-only test logger for Steps 9 and 10, off by default (ReShade.ini `Probe`).
- `tests/`: offline unit tests (`ctest --preset release`).
- `src/recorder.*`: records shared memory at 5 Hz to `EasyPit_recordings\shm_*.bin` (+ `.json` offsets).
- `tools/read_recording.py`: summarises a recording (`py -3.12 tools\read_recording.py <file.bin>`).

In the game options, Shared Memory must be set to Project CARS 2.

## Deploy

Not automated yet. Step 1: copy `EasyPit.addon64` next to `AMS2AVX.exe` in the game folder
(or the add-on search path set in `ReShade.ini`).
