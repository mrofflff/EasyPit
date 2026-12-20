// EasyPit: the game's official shared-memory layout ("$pcars2$", Project CARS 2 mode).
//
// The header itself is NOT in this repo (it belongs to the game). CMake points AMS2_SHARED_MEMORY_DIR at
// <AMS2>\Support\SharedMemory\AMS2_SharedMemoryExampleApp, and we wrap it in a namespace so its anonymous
// enums (TYRE_MAX, VEC_MAX, ...) don't leak into the global namespace. It includes nothing, so that is safe.
#pragma once

#include <cstddef>

namespace ams2
{
#include <SharedMemory.h>
}

namespace ams2
{
    inline constexpr const wchar_t *kMapName = L"$pcars2$";

    // Layout guard: the same offsets tools\read_shm.py was checked against (MSVC offsetof, dev notes Step 1).
    static_assert(SHARED_MEMORY_VERSION == 14, "Built against an unexpected SharedMemory.h version");
    static_assert(offsetof(SharedMemory, mVersion) == 0);
    static_assert(offsetof(SharedMemory, mGameState) == 8);
    static_assert(sizeof(ParticipantInfo) == 100);
    static_assert(offsetof(SharedMemory, mPitMode) == 6808);
    static_assert(offsetof(SharedMemory, mFuelLevel) == 6840);
    static_assert(offsetof(SharedMemory, mSequenceNumber) == 7320);
}
