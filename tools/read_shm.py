"""Read a few fields from AMS2's shared memory ("$pcars2$"), read only.

Layout mirrors Support/SharedMemory/AMS2_SharedMemoryExampleApp/SharedMemory.h
(SHARED_MEMORY_VERSION 14, default MSVC x64 alignment, no #pragma pack) up to
mSequenceNumber. Offsets come from ctypes, not hand-counted.

Uses OpenFileMappingW rather than Python's mmap: mmap(-1, n, tagname=...) would
create the mapping when the game is not running instead of reporting it missing.

Run:  py -3.12 tools\\read_shm.py        (add --offsets to print the offsets)
"""
import ctypes
import sys
from ctypes import wintypes as wt

STRING_LENGTH_MAX = 64
STORED_PARTICIPANTS_MAX = 64
VEC_MAX = 3
TYRE_MAX = 4
SHARED_MEMORY_VERSION = 14

f32, u32, i32, b8, ch = ctypes.c_float, ctypes.c_uint, ctypes.c_int, ctypes.c_bool, ctypes.c_char


class ParticipantInfo(ctypes.Structure):
    _fields_ = [
        ("mIsActive", b8),
        ("mName", ch * STRING_LENGTH_MAX),
        ("mWorldPosition", f32 * VEC_MAX),
        ("mCurrentLapDistance", f32),
        ("mRacePosition", u32),
        ("mLapsCompleted", u32),
        ("mCurrentLap", u32),
        ("mCurrentSector", i32),
    ]


_F = [
    ("mVersion", u32), ("mBuildVersionNumber", u32),
    ("mGameState", u32), ("mSessionState", u32), ("mRaceState", u32),
    ("mViewedParticipantIndex", i32), ("mNumParticipants", i32),
    ("mParticipantInfo", ParticipantInfo * STORED_PARTICIPANTS_MAX),
    ("mUnfilteredThrottle", f32), ("mUnfilteredBrake", f32), ("mUnfilteredSteering", f32), ("mUnfilteredClutch", f32),
    ("mCarName", ch * STRING_LENGTH_MAX), ("mCarClassName", ch * STRING_LENGTH_MAX),
    ("mLapsInEvent", u32),
    ("mTrackLocation", ch * STRING_LENGTH_MAX), ("mTrackVariation", ch * STRING_LENGTH_MAX),
    ("mTrackLength", f32),
    ("mNumSectors", i32), ("mLapInvalidated", b8),
]
_F += [(n, f32) for n in (
    "mBestLapTime", "mLastLapTime", "mCurrentTime", "mSplitTimeAhead", "mSplitTimeBehind", "mSplitTime",
    "mEventTimeRemaining", "mPersonalFastestLapTime", "mWorldFastestLapTime",
    "mCurrentSector1Time", "mCurrentSector2Time", "mCurrentSector3Time",
    "mFastestSector1Time", "mFastestSector2Time", "mFastestSector3Time",
    "mPersonalFastestSector1Time", "mPersonalFastestSector2Time", "mPersonalFastestSector3Time",
    "mWorldFastestSector1Time", "mWorldFastestSector2Time", "mWorldFastestSector3Time")]
_F += [
    ("mHighestFlagColour", u32), ("mHighestFlagReason", u32),
    ("mPitMode", u32), ("mPitSchedule", u32),
    ("mCarFlags", u32),
    ("mOilTempCelsius", f32), ("mOilPressureKPa", f32), ("mWaterTempCelsius", f32), ("mWaterPressureKPa", f32),
    ("mFuelPressureKPa", f32), ("mFuelLevel", f32), ("mFuelCapacity", f32), ("mSpeed", f32), ("mRpm", f32),
    ("mMaxRPM", f32), ("mBrake", f32), ("mThrottle", f32), ("mClutch", f32), ("mSteering", f32),
    ("mGear", i32), ("mNumGears", i32), ("mOdometerKM", f32), ("mAntiLockActive", b8),
    ("mLastOpponentCollisionIndex", i32), ("mLastOpponentCollisionMagnitude", f32),
    ("mBoostActive", b8), ("mBoostAmount", f32),
]
_F += [(n, f32 * VEC_MAX) for n in (
    "mOrientation", "mLocalVelocity", "mWorldVelocity", "mAngularVelocity",
    "mLocalAcceleration", "mWorldAcceleration", "mExtentsCentre")]
_F += [("mTyreFlags", u32 * TYRE_MAX), ("mTerrain", u32 * TYRE_MAX)]
_F += [(n, f32 * TYRE_MAX) for n in (
    "mTyreY", "mTyreRPS", "mTyreSlipSpeed", "mTyreTemp", "mTyreGrip", "mTyreHeightAboveGround",
    "mTyreLateralStiffness", "mTyreWear", "mBrakeDamage", "mSuspensionDamage", "mBrakeTempCelsius",
    "mTyreTreadTemp", "mTyreLayerTemp", "mTyreCarcassTemp", "mTyreRimTemp", "mTyreInternalAirTemp")]
_F += [("mCrashState", u32), ("mAeroDamage", f32), ("mEngineDamage", f32)]
_F += [(n, f32) for n in (
    "mAmbientTemperature", "mTrackTemperature", "mRainDensity", "mWindSpeed",
    "mWindDirectionX", "mWindDirectionY", "mCloudBrightness")]
_F += [("mSequenceNumber", u32)]


class SharedMemoryHead(ctypes.Structure):
    """SharedMemory up to and including mSequenceNumber."""
    _fields_ = _F


FIELDS = ["mVersion", "mGameState", "mSessionState", "mRaceState", "mPitMode", "mPitSchedule",
          "mFuelLevel", "mFuelCapacity", "mLapsCompleted", "mSequenceNumber"]

ENUMS = {
    "mGameState": ["EXITED", "FRONT_END", "INGAME_PLAYING", "INGAME_PAUSED", "INGAME_INMENU_TIME_TICKING",
                   "INGAME_RESTARTING", "INGAME_REPLAY", "FRONT_END_REPLAY"],
    "mSessionState": ["INVALID", "PRACTICE", "TEST", "QUALIFY", "FORMATION_LAP", "RACE", "TIME_ATTACK"],
    "mRaceState": ["INVALID", "NOT_STARTED", "RACING", "FINISHED", "DISQUALIFIED", "RETIRED", "DNF"],
    "mPitMode": ["NONE", "DRIVING_INTO_PITS", "IN_PIT", "DRIVING_OUT_OF_PITS", "IN_GARAGE", "DRIVING_OUT_OF_GARAGE"],
    "mPitSchedule": ["NONE", "PLAYER_REQUESTED", "ENGINEER_REQUESTED", "DAMAGE_REQUESTED", "MANDATORY",
                     "DRIVE_THROUGH", "STOP_GO", "PITSPOT_OCCUPIED"],
}

FILE_MAP_READ = 0x0004
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenFileMappingW.restype = wt.HANDLE
k32.OpenFileMappingW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
k32.MapViewOfFile.restype = ctypes.c_void_p
k32.MapViewOfFile.argtypes = [wt.HANDLE, wt.DWORD, wt.DWORD, wt.DWORD, ctypes.c_size_t]
k32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
k32.CloseHandle.argtypes = [wt.HANDLE]


def read_consistent(base):
    """Copy the struct, retrying while the game is mid-write (odd or changed sequence number)."""
    seq_off = SharedMemoryHead.mSequenceNumber.offset
    for _ in range(50):
        s1 = ctypes.c_uint.from_address(base + seq_off).value
        if s1 % 2:
            continue
        snap = SharedMemoryHead.from_buffer_copy(ctypes.string_at(base, ctypes.sizeof(SharedMemoryHead)))
        if ctypes.c_uint.from_address(base + seq_off).value == s1:
            return snap, True
    return snap, False


def main():
    if "--offsets" in sys.argv:
        for name, _ in SharedMemoryHead._fields_:
            print(f"{getattr(SharedMemoryHead, name).offset:6d}  {name}")
        print(f"{ctypes.sizeof(SharedMemoryHead):6d}  sizeof(head)")
        return 0

    h = k32.OpenFileMappingW(FILE_MAP_READ, False, "$pcars2$")
    if not h:
        print(f"shared memory not available (OpenFileMappingW error {ctypes.get_last_error()})")
        return 1
    try:
        base = k32.MapViewOfFile(h, FILE_MAP_READ, 0, 0, ctypes.sizeof(SharedMemoryHead))
        if not base:
            print(f"shared memory not available (MapViewOfFile error {ctypes.get_last_error()})")
            return 1
        try:
            sm, ok = read_consistent(base)
        finally:
            k32.UnmapViewOfFile(base)
    finally:
        k32.CloseHandle(h)

    if not ok:
        print("warning: game kept writing; values may be torn")
    if sm.mVersion != SHARED_MEMORY_VERSION:
        print(f"warning: mVersion {sm.mVersion} != header version {SHARED_MEMORY_VERSION}")
    idx = sm.mViewedParticipantIndex
    for name in FIELDS:
        if name == "mLapsCompleted":
            val = sm.mParticipantInfo[idx].mLapsCompleted if 0 <= idx < STORED_PARTICIPANTS_MAX else "n/a"
            print(f"{name:16} {val}   (mParticipantInfo[{idx}], viewed participant)")
            continue
        val = getattr(sm, name)
        extra = ""
        if name in ENUMS:
            names = ENUMS[name]
            extra = f"   ({names[val] if val < len(names) else '?'})"
        elif name == "mFuelLevel":
            extra = f"   (fraction; {val * sm.mFuelCapacity:.1f} L)"
        elif name == "mFuelCapacity":
            extra = "   (litres)"
        print(f"{name:16} {val:.3f}{extra}" if isinstance(val, float) else f"{name:16} {val}{extra}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
