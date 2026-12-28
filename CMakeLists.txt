# EasyPit: ReShade 6.6.2 add-on (EasyPit.addon64)
# Release (for players):   cmake --preset vs2022-x64      &&  cmake --build --preset release  ->  build\Release\EasyPit.addon64
# Dev (testing features):  cmake --preset vs2022-x64-dev  &&  cmake --build --preset dev      ->  build-dev\Release\EasyPit_dev.addon64
cmake_minimum_required(VERSION 3.24)

project(EasyPit VERSION 1.2.0 LANGUAGES CXX RC)

# OFF: the release for players, without any testing feature (no Testing tab, debug panels, recorder, crew loggers, pictures, memory hunt).
# ON: the dev build with all of them; it shows "-dev" in its version. Every target of the build folder gets PITMOD_DEV=0 or 1.
option(PITMOD_DEV_BUILD "Build the dev add-on with all testing features (EasyPit_dev.addon64)" OFF)
if(PITMOD_DEV_BUILD)
    set(PITMOD_DEV 1)
    set(PITMOD_VERSION_TEXT "${PROJECT_VERSION}-dev")
    set(PITMOD_OUTPUT_NAME "EasyPit_dev")
else()
    set(PITMOD_DEV 0)
    set(PITMOD_VERSION_TEXT "${PROJECT_VERSION}")
    set(PITMOD_OUTPUT_NAME "EasyPit")
endif()
add_compile_definitions(PITMOD_DEV=${PITMOD_DEV})
message(STATUS "EasyPit ${PITMOD_VERSION_TEXT}: ${PITMOD_OUTPUT_NAME}.addon64")

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "EasyPit builds as a 64-bit Windows DLL only (AMS2 is x64). Use the vs2022-x64 preset.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT so the add-on has no runtime DLL dependency inside the game process.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(cmake/Dependencies.cmake)   # defines reshade::headers, imgui::headers and ams2::shared_memory (interface targets)

configure_file(src/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/version.rc" @ONLY)

add_library(EasyPit SHARED
    src/addon_main.cpp
    src/build_guard.cpp src/self_check.cpp
    src/game_build.cpp
    src/crew_log.cpp
    src/other_crews.cpp
    src/dpad_filter.cpp
    src/dpad_hook.cpp
    src/dpad_input.cpp
    src/crew_stop.cpp
    src/fuel_count.cpp
    src/rear_tyres.cpp
    src/repair_control.cpp
    src/pit_signals.cpp
    src/damage_draw.cpp
    src/button_widget.cpp
    src/fuel_bar.cpp
    src/fuel_bar_draw.cpp
    src/fuel_model.cpp
    src/game_probe.cpp
    src/rain_forecast.cpp
    src/game_tyre.cpp
    src/input_probe.cpp
    src/input_state.cpp
    src/binds_draw.cpp
    src/layout.cpp
    src/layout_edit.cpp
    src/log.cpp
    src/monitor.cpp
    src/names.cpp
    src/pad_map.cpp
    src/session_guard.cpp
    src/shm_reader.cpp
    src/tyre_menu.cpp
    src/tyre_menu_draw.cpp
    src/tyre_names.cpp
    src/vr_draw.cpp
    src/vr_layout.cpp
    src/vr_setup.cpp
    src/wheel_layout.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/version.rc"
)

# Testing only: memory hunt, recorder, pit stop pictures, damage log (v0.48.1), the log of the pit entry signals (v1.1.5). Not in the release at all.
if(PITMOD_DEV_BUILD)
    target_sources(EasyPit PRIVATE src/mem_hunt.cpp src/recorder.cpp src/pit_shots.cpp src/shot_camera.cpp src/damage_log.cpp src/pit_signal_log.cpp)
endif()

target_link_libraries(EasyPit PRIVATE reshade::headers imgui::headers ams2::shared_memory windowscodecs ole32 dinput8 dxguid bcrypt version)

target_compile_definitions(EasyPit PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    AMS2PITMOD_VERSION="${PITMOD_VERSION_TEXT}"
)

target_compile_options(EasyPit PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /permissive- /utf-8 /EHsc>)

# ReShade loads add-ons by the .addon64 extension (a renamed DLL).
set_target_properties(EasyPit PROPERTIES
    OUTPUT_NAME "${PITMOD_OUTPUT_NAME}"
    SUFFIX ".addon64"
    PREFIX ""
)

# Offline unit tests (pure C++, no game or ReShade): ctest --preset release
enable_testing()
# Copies of older game builds for the read-only file checks, one path per line (not in git; tests/game_files.h).
add_compile_definitions(TEST_LOCAL_GAME_FILES="${CMAKE_CURRENT_SOURCE_DIR}/tests/local_game_files.txt")
add_executable(test_dpad_input tests/test_dpad_input.cpp src/dpad_input.cpp)
target_include_directories(test_dpad_input PRIVATE src)
target_compile_options(test_dpad_input PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME dpad_input COMMAND test_dpad_input)

# The D-pad filter: what the game may see, and the hooks with a made-up wheel and the DirectInput of this PC.
add_executable(test_dpad_filter tests/test_dpad_filter.cpp src/dpad_filter.cpp)
target_include_directories(test_dpad_filter PRIVATE src)
target_compile_options(test_dpad_filter PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME dpad_filter COMMAND test_dpad_filter)

add_executable(test_dpad_hook tests/test_dpad_hook.cpp src/dpad_hook.cpp src/dpad_filter.cpp src/game_tyre.cpp src/tyre_menu.cpp src/dpad_input.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp src/log.cpp)
target_include_directories(test_dpad_hook PRIVATE src)
target_link_libraries(test_dpad_hook PRIVATE bcrypt version)
target_compile_definitions(test_dpad_hook PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_dpad_hook PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME dpad_hook COMMAND test_dpad_hook)

# The "Controls" tab: what changed on a wheel, the texts, and a read-only look at the devices of this PC.
add_executable(test_input_probe tests/test_input_probe.cpp src/input_probe.cpp src/input_state.cpp src/pad_map.cpp src/dpad_hook.cpp src/dpad_filter.cpp src/game_tyre.cpp src/tyre_menu.cpp src/dpad_input.cpp src/log.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp)
target_include_directories(test_input_probe PRIVATE src)
target_link_libraries(test_input_probe PRIVATE dinput8 dxguid bcrypt version)
target_compile_definitions(test_input_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_input_probe PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME input_probe COMMAND test_input_probe)

# The buttons of a known wheel for our menu, and the pit button.
add_executable(test_wheel_layout tests/test_wheel_layout.cpp src/wheel_layout.cpp src/pad_map.cpp src/input_state.cpp src/dpad_filter.cpp src/dpad_input.cpp)
target_include_directories(test_wheel_layout PRIVATE src)
target_compile_options(test_wheel_layout PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME wheel_layout COMMAND test_wheel_layout)

add_executable(test_tyre_menu tests/test_tyre_menu.cpp src/tyre_menu.cpp src/dpad_input.cpp)
target_include_directories(test_tyre_menu PRIVATE src)
target_compile_options(test_tyre_menu PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME tyre_menu COMMAND test_tyre_menu)

# v0.49.1: which cases of "Set up ReShade for VR" rename and which refuse.
add_executable(test_vr_setup tests/test_vr_setup.cpp src/vr_setup.cpp src/log.cpp)
target_include_directories(test_vr_setup PRIVATE src)
target_compile_definitions(test_vr_setup PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_vr_setup PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME vr_setup COMMAND test_vr_setup)

# Step 6 tyre setter against a fake pit menu, plus a read-only check of the installed game file.
add_executable(test_game_tyre tests/test_game_tyre.cpp src/game_tyre.cpp src/tyre_menu.cpp src/dpad_input.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp src/log.cpp)
target_include_directories(test_game_tyre PRIVATE src)
target_link_libraries(test_game_tyre PRIVATE bcrypt version)
target_compile_definitions(test_game_tyre PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_game_tyre PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME game_tyre COMMAND test_game_tyre)

# Deploying to the game folder stays manual (see README).

# Step 5 hunt scan core, without ReShade/ImGui: plants a value in the test process and runs the guided steps.
add_executable(test_mem_hunt tests/test_mem_hunt.cpp src/mem_hunt.cpp src/log.cpp)
target_include_directories(test_mem_hunt PRIVATE src)
target_compile_definitions(test_mem_hunt PRIVATE PITMOD_HUNT_TEST WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_mem_hunt PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME mem_hunt COMMAND test_mem_hunt)

# Step 7 fuel model: made-up races plus fuel data from real recordings (tests/data). With --print it shows the numbers.
add_executable(test_fuel_model tests/test_fuel_model.cpp src/fuel_model.cpp)
target_include_directories(test_fuel_model PRIVATE src)
target_compile_definitions(test_fuel_model PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data" _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_fuel_model PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME fuel_model COMMAND test_fuel_model)

# Step 8 fuel bar numbers and texts.
add_executable(test_fuel_bar tests/test_fuel_bar.cpp src/fuel_bar.cpp src/fuel_model.cpp)
target_include_directories(test_fuel_bar PRIVATE src)
target_compile_definitions(test_fuel_bar PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data" _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_fuel_bar PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME fuel_bar COMMAND test_fuel_bar)

# Where the fuel bar and the tyre menu are on the screen.
add_executable(test_layout tests/test_layout.cpp src/layout.cpp)
target_include_directories(test_layout PRIVATE src)
target_compile_options(test_layout PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME layout COMMAND test_layout)

# v1.1.11: where the boxes are in the headset.
add_executable(test_vr_layout tests/test_vr_layout.cpp src/vr_layout.cpp)
target_include_directories(test_vr_layout PRIVATE src)
target_compile_options(test_vr_layout PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME vr_layout COMMAND test_vr_layout)

# Step 9: the race minute of the next rain.
add_executable(test_rain_forecast tests/test_rain_forecast.cpp src/rain_forecast.cpp)
target_include_directories(test_rain_forecast PRIVATE src)
target_compile_options(test_rain_forecast PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME rain_forecast COMMAND test_rain_forecast)

# Step 10: when the pit button may stop the refuelling.
add_executable(test_crew_stop tests/test_crew_stop.cpp src/crew_stop.cpp src/fuel_count.cpp src/rear_tyres.cpp)
target_include_directories(test_crew_stop PRIVATE src)
target_compile_definitions(test_crew_stop PRIVATE _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_crew_stop PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME crew_stop COMMAND test_crew_stop)

# v0.47.0, test D0b: the read-only damage log around pit stops.
add_executable(test_damage_log tests/test_damage_log.cpp src/damage_log.cpp)
target_include_directories(test_damage_log PRIVATE src)
target_compile_options(test_damage_log PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME damage_log COMMAND test_damage_log)

# v1.1.27: when the page says that the game can't be read.
add_executable(test_shm_note tests/test_shm_note.cpp)
target_include_directories(test_shm_note PRIVATE src)
target_compile_options(test_shm_note PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME shm_note COMMAND test_shm_note)

# v1.1.5, test PL1: the read-only log of what the game knows on the way into the pits.
add_executable(test_pit_signals tests/test_pit_signals.cpp src/pit_signals.cpp src/pit_signal_log.cpp src/log.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp)
target_include_directories(test_pit_signals PRIVATE src)
target_link_libraries(test_pit_signals PRIVATE bcrypt version)
target_compile_definitions(test_pit_signals PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_pit_signals PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME pit_signals COMMAND test_pit_signals)

# Which moments of a pit stop get a picture.
add_executable(test_pit_shots tests/test_pit_shots.cpp src/pit_shots.cpp)
target_include_directories(test_pit_shots PRIVATE src)
target_compile_options(test_pit_shots PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME pit_shots COMMAND test_pit_shots)

# The rear tyre pressures the mod learns from the crew.
add_executable(test_rear_tyres tests/test_rear_tyres.cpp src/rear_tyres.cpp)
target_include_directories(test_rear_tyres PRIVATE src)
target_compile_options(test_rear_tyres PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME rear_tyres COMMAND test_rear_tyres)

# v1.1.0: which repairs the driver wants, and where that may work.
add_executable(test_repair_control tests/test_repair_control.cpp src/repair_control.cpp src/tyre_menu.cpp src/dpad_input.cpp)
target_include_directories(test_repair_control PRIVATE src)
target_compile_options(test_repair_control PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME repair_control COMMAND test_repair_control)

# Step 10: the pit crew listener, with a fake crew and the installed game file.
add_executable(test_crew_log tests/test_crew_log.cpp src/crew_log.cpp src/repair_control.cpp src/damage_log.cpp src/other_crews.cpp src/crew_stop.cpp src/fuel_count.cpp src/rear_tyres.cpp src/game_tyre.cpp src/tyre_menu.cpp src/dpad_input.cpp src/log.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp)
target_include_directories(test_crew_log PRIVATE src)
target_link_libraries(test_crew_log PRIVATE bcrypt version)
target_compile_definitions(test_crew_log PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_crew_log PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME crew_log COMMAND test_crew_log)

# Read-only test logger for Steps 9 and 10, against a fake game image and the installed game file.
add_executable(test_game_probe tests/test_game_probe.cpp src/game_probe.cpp src/log.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp)
target_include_directories(test_game_probe PRIVATE src)
target_link_libraries(test_game_probe PRIVATE bcrypt version)
target_compile_definitions(test_game_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_game_probe PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME game_probe COMMAND test_game_probe)

# Draws the fuel bar from a recording into PNG files, without the game: preview.exe <recording.csv> <folder>
add_executable(preview tools/preview.cpp src/layout.cpp src/layout_edit.cpp src/fuel_bar.cpp src/fuel_bar_draw.cpp src/fuel_model.cpp src/tyre_menu.cpp src/tyre_menu_draw.cpp src/dpad_input.cpp src/binds_draw.cpp src/damage_draw.cpp src/button_widget.cpp src/vr_draw.cpp src/vr_layout.cpp src/wheel_layout.cpp src/pad_map.cpp src/input_state.cpp src/dpad_filter.cpp
    ${IMGUI_INCLUDE_DIR}/imgui.cpp ${IMGUI_INCLUDE_DIR}/imgui_draw.cpp ${IMGUI_INCLUDE_DIR}/imgui_tables.cpp
    ${IMGUI_INCLUDE_DIR}/imgui_widgets.cpp ${IMGUI_INCLUDE_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(preview PRIVATE src tests)
target_link_libraries(preview PRIVATE imgui::headers d3d11 d3dcompiler windowscodecs ole32)
target_compile_definitions(preview PRIVATE PITMOD_PREVIEW _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_compile_options(preview PRIVATE /utf-8 /EHsc)

# Recording -> CSV, for the fuel model's test data.
add_executable(recording_to_csv tools/recording_to_csv.cpp)
target_include_directories(recording_to_csv PRIVATE src)
target_link_libraries(recording_to_csv PRIVATE ams2::shared_memory)
target_compile_definitions(recording_to_csv PRIVATE _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(recording_to_csv PRIVATE /W4 /permissive- /utf-8 /EHsc)

# The headset panel (VR plan A): its own DLL with its own ImGui, see src/vr_panel.h. Installed next to the add-on.
add_library(EasyPitVR SHARED src/vr_panel.cpp src/vr_layout.cpp src/damage_draw.cpp src/button_widget.cpp src/layout.cpp src/fuel_bar.cpp src/fuel_bar_draw.cpp src/fuel_model.cpp src/tyre_menu.cpp
    src/tyre_menu_draw.cpp src/dpad_input.cpp
    ${IMGUI_INCLUDE_DIR}/imgui.cpp ${IMGUI_INCLUDE_DIR}/imgui_draw.cpp ${IMGUI_INCLUDE_DIR}/imgui_tables.cpp
    ${IMGUI_INCLUDE_DIR}/imgui_widgets.cpp ${IMGUI_INCLUDE_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(EasyPitVR PRIVATE src)
target_include_directories(EasyPitVR SYSTEM PRIVATE "${OPENVR_INCLUDE_DIR}")
target_link_libraries(EasyPitVR PRIVATE imgui::headers d3d11 d3dcompiler)
target_compile_definitions(EasyPitVR PRIVATE PITMOD_PREVIEW WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(EasyPitVR PRIVATE /utf-8 /EHsc)

# v0.49.1 (branch vr-embed): EasyPitVR.dll rides inside the add-on as resource 101 (RCDATA). The add-on writes it next to itself the
# first time the headset panel needs it (monitor.cpp, vr_dll_ready), so players get one file.
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vr_embed_$<CONFIG>.rc" CONTENT "101 RCDATA \"$<TARGET_FILE:EasyPitVR>\"\n")
target_sources(EasyPit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/vr_embed_$<CONFIG>.rc")
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/vr_embed_$<CONFIG>.rc" PROPERTIES OBJECT_DEPENDS "$<TARGET_FILE:EasyPitVR>")
add_dependencies(EasyPit EasyPitVR)
# U1/U2/U4: the build guard (known game builds, modes, faults) and the installed game files.
add_executable(test_build_guard tests/test_build_guard.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp src/log.cpp)
target_include_directories(test_build_guard PRIVATE src)
target_link_libraries(test_build_guard PRIVATE bcrypt version)
target_compile_definitions(test_build_guard PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_build_guard PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME build_guard COMMAND test_build_guard)

# v0.46.0: the self-check for game builds that are not in the table, on the game files of this PC.
add_executable(test_self_check tests/test_self_check.cpp src/self_check.cpp src/build_guard.cpp src/game_build.cpp src/log.cpp)
target_include_directories(test_self_check PRIVATE src)
target_link_libraries(test_self_check PRIVATE bcrypt version)
target_compile_definitions(test_self_check PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_self_check PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME self_check COMMAND test_self_check)

# U5: the game's tyre numbers checked by their names.
add_executable(test_tyre_names tests/test_tyre_names.cpp src/tyre_names.cpp src/build_guard.cpp src/self_check.cpp src/game_build.cpp src/log.cpp)
target_include_directories(test_tyre_names PRIVATE src)
target_link_libraries(test_tyre_names PRIVATE bcrypt version)
target_compile_definitions(test_tyre_names PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(test_tyre_names PRIVATE /W4 /permissive- /utf-8 /EHsc)
add_test(NAME tyre_names COMMAND test_tyre_names)
