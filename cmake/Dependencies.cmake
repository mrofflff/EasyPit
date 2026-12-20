# Third-party headers, fetched at configure time into the build folder (never committed).
#
# ReShade is pinned to the v6.6.2 tag (commit 7d13ead8f630d045b9e7e2ac2ce18b2e7e5b25c3), the version
# already running in AMS2. Its deps/imgui submodule pins Dear ImGui to commit
# 1f7f1f54af38b0350d8c0008b096a9af6de299c7 (IMGUI_VERSION_NUM 19222, docking branch), which is the exact
# version reshade_overlay.hpp checks for. Fetching that submodule keeps both pins in step automatically.
#
# Add-ons use ReShade's own ImGui through a function table, so only imgui.h/imconfig.h are needed,
# no ImGui .cpp files are compiled.

include(FetchContent)

FetchContent_Declare(reshade
    GIT_REPOSITORY https://github.com/crosire/reshade.git
    GIT_TAG        7d13ead8f630d045b9e7e2ac2ce18b2e7e5b25c3   # v6.6.2
    GIT_SUBMODULES deps/imgui                                  # only ImGui, not the other 9 submodules
    GIT_PROGRESS   ON
)
# ReShade has no CMakeLists.txt, so MakeAvailable only downloads it.
FetchContent_MakeAvailable(reshade)

set(RESHADE_INCLUDE_DIR "${reshade_SOURCE_DIR}/include")
set(IMGUI_INCLUDE_DIR   "${reshade_SOURCE_DIR}/deps/imgui")

if(NOT EXISTS "${RESHADE_INCLUDE_DIR}/reshade.hpp")
    message(FATAL_ERROR "ReShade headers missing at ${RESHADE_INCLUDE_DIR}")
endif()
if(NOT EXISTS "${IMGUI_INCLUDE_DIR}/imgui.h")
    message(FATAL_ERROR "ImGui submodule missing at ${IMGUI_INCLUDE_DIR} (submodule fetch failed?)")
endif()

add_library(reshade_headers INTERFACE)
add_library(reshade::headers ALIAS reshade_headers)
target_include_directories(reshade_headers SYSTEM INTERFACE "${RESHADE_INCLUDE_DIR}")

add_library(imgui_headers INTERFACE)
add_library(imgui::headers ALIAS imgui_headers)
target_include_directories(imgui_headers SYSTEM INTERFACE "${IMGUI_INCLUDE_DIR}")
# Required by reshade_overlay.hpp: ImTextureID must match reshade::api::resource_view (8 bytes).
target_compile_definitions(imgui_headers INTERFACE ImTextureID=ImU64)

message(STATUS "ReShade headers: ${RESHADE_INCLUDE_DIR}")
message(STATUS "ImGui headers:   ${IMGUI_INCLUDE_DIR}")

# The game's official shared-memory header (SharedMemory.h, version 14). It ships with AMS2 and is not
# committed here; point AMS2_SHARED_MEMORY_DIR elsewhere if the game is installed in another place.
set(AMS2_SHARED_MEMORY_DIR
    "C:/Program Files (x86)/Steam/steamapps/common/Automobilista 2/Support/SharedMemory/AMS2_SharedMemoryExampleApp"
    CACHE PATH "Folder containing AMS2's SharedMemory.h")
if(NOT EXISTS "${AMS2_SHARED_MEMORY_DIR}/SharedMemory.h")
    message(FATAL_ERROR "SharedMemory.h not found in AMS2_SHARED_MEMORY_DIR=${AMS2_SHARED_MEMORY_DIR}")
endif()
add_library(ams2_shared_memory INTERFACE)
add_library(ams2::shared_memory ALIAS ams2_shared_memory)
target_include_directories(ams2_shared_memory SYSTEM INTERFACE "${AMS2_SHARED_MEMORY_DIR}")
message(STATUS "AMS2 SharedMemory.h: ${AMS2_SHARED_MEMORY_DIR}")

# OpenVR's header only (v2.5.1), for the headset panel (EasyPitVR.dll). No library: the DLL uses the openvr_api.dll the game has loaded.
set(OPENVR_INCLUDE_DIR "${CMAKE_BINARY_DIR}/_deps/openvr")
file(DOWNLOAD https://raw.githubusercontent.com/ValveSoftware/openvr/v2.5.1/headers/openvr.h "${OPENVR_INCLUDE_DIR}/openvr.h"
    EXPECTED_HASH SHA256=94e5545370159c85f87cd6e15dd3739f7c919fc7a6e869f5e4ed463533a07ed0)
