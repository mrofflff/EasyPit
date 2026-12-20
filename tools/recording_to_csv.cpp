// Extracts the fields the fuel model needs from a recording (EasyPit_recordings\shm_*.bin) as CSV on stdout.
// Run: recording_to_csv.exe <file.bin>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

#include "ams2_shm.h"

int main(int argc, char **argv)
{
    FILE *f = argc == 2 ? std::fopen(argv[1], "rb") : nullptr;
    if (f == nullptr)
    {
        std::fprintf(stderr, "usage: recording_to_csv <file.bin>\n");
        return 2;
    }
    char magic[8];
    uint32_t h[4];   // format, struct size, shared memory version, period
    if (std::fread(magic, 8, 1, f) != 1 || std::fread(h, sizeof(h), 1, f) != 1 || std::memcmp(magic, "AMS2SHM1", 8) != 0 || h[1] != sizeof(ams2::SharedMemory))
    {
        std::fprintf(stderr, "not a recording this build can read\n");
        std::fclose(f);
        return 1;
    }
    auto sm = std::make_unique<ams2::SharedMemory>();
    std::puts("ms,game,session,race,pit,laps,lap_dist,track_len,fuel,capacity,last_lap,time_left,duration,add_laps,laps_in_event,flag,yellow,leader_laps,leader_dist,leader_last,position,speed");
    uint64_t ms;
    uint32_t r[2];
    while (std::fread(&ms, 8, 1, f) == 1 && std::fread(r, sizeof(r), 1, f) == 1 && std::fread(sm.get(), sizeof(*sm), 1, f) == 1)
    {
        const int i = sm->mViewedParticipantIndex;
        if (i < 0 || i >= static_cast<int>(ams2::STORED_PARTICIPANTS_MAX))
            continue;
        const auto &p = sm->mParticipantInfo[i];
        int lead = -1;   // the car in first place
        for (int k = 0; k < sm->mNumParticipants && k < static_cast<int>(ams2::STORED_PARTICIPANTS_MAX); ++k)
            if (sm->mParticipantInfo[k].mRacePosition == 1)
                lead = k;
        std::printf("%llu,%u,%u,%u,%u,%u,%.1f,%.1f,%.4f,%.1f,%.3f,%.2f,%.2f,%d,%u,%u,%d,%u,%.1f,%.3f,%u,%.1f\n", static_cast<unsigned long long>(ms), sm->mGameState,
            sm->mSessionState, sm->mRaceState, sm->mPitMode, p.mLapsCompleted, p.mCurrentLapDistance, sm->mTrackLength, sm->mFuelLevel * sm->mFuelCapacity,
            sm->mFuelCapacity, sm->mLastLapTime, sm->mEventTimeRemaining, sm->mSessionDuration, sm->mSessionAdditionalLaps, sm->mLapsInEvent,
            sm->mHighestFlagColour, sm->mYellowFlagState, lead < 0 ? 0u : sm->mParticipantInfo[lead].mLapsCompleted,
            lead < 0 ? 0.0f : sm->mParticipantInfo[lead].mCurrentLapDistance, lead < 0 ? -1.0f : sm->mLastLapTimes[lead], p.mRacePosition, sm->mSpeed);
    }
    std::fclose(f);
    return 0;
}
