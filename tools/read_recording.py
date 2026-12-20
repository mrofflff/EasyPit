"""Summarise a shared-memory recording made by the add-on (EasyPit_recordings\\shm_*.bin).

Prints the header, then one line per change of game/session/pit state, D-pad, laps or compound,
with time, fuel and laps. Offsets come from the .json sidecar the add-on writes next to the .bin.

Run:  py -3.12 tools\\read_recording.py <file.bin> [--every N]   (--every also prints every Nth record)
"""
import json
import struct
import sys
from pathlib import Path

GAME = ["EXITED", "FRONT_END", "INGAME_PLAYING", "INGAME_PAUSED", "INGAME_INMENU_TIME_TICKING",
        "INGAME_RESTARTING", "INGAME_REPLAY", "FRONT_END_REPLAY"]
SESSION = ["INVALID", "PRACTICE", "TEST", "QUALIFY", "FORMATION_LAP", "RACE", "TIME_ATTACK"]
PIT_MODE = ["NONE", "DRIVING_INTO_PITS", "IN_PIT", "DRIVING_OUT_OF_PITS", "IN_GARAGE", "DRIVING_OUT_OF_GARAGE"]
PIT_SCHED = ["NONE", "PLAYER_REQUESTED", "ENGINEER_REQUESTED", "DAMAGE_REQUESTED", "MANDATORY",
             "DRIVE_THROUGH", "STOP_GO", "PITSPOT_OCCUPIED"]


def name(table, v):
    return table[v] if 0 <= v < len(table) else f"?{v}"


def records(path):
    meta = json.loads(path.with_suffix(".json").read_text())
    with path.open("rb") as f:
        magic, fmt, size, ver, period = struct.unpack("<8sIIII", f.read(24))
        if magic != b"AMS2SHM1" or fmt != 1:
            raise SystemExit(f"not a recording: {magic!r} format {fmt}")
        if size != meta["struct_size"]:
            raise SystemExit("sidecar does not match the recording")
        yield {"struct_size": size, "shm_version": ver, "period_ms": period}, meta
        while True:
            rh = f.read(16)
            if len(rh) < 16:
                return
            ms, reason, _ = struct.unpack("<QII", rh)
            data = f.read(size)
            if len(data) < size:
                return  # last record cut off (game closed mid-write)
            yield (ms, reason, data), meta


def decode(data, meta):
    o = meta["offsets"]
    u32 = lambda k: struct.unpack_from("<I", data, o[k])[0]
    i32 = lambda k: struct.unpack_from("<i", data, o[k])[0]
    f32 = lambda k: struct.unpack_from("<f", data, o[k])[0]
    idx = i32("mViewedParticipantIndex")
    laps = cur = 0
    if 0 <= idx < 64:
        base = o["mParticipantInfo"] + idx * meta["participant_info_size"]
        laps = struct.unpack_from("<I", data, base + meta["participant_laps_completed"])[0]
        cur = struct.unpack_from("<I", data, base + meta["participant_current_lap"])[0]
    comp = data[o["mTyreCompound"]:o["mTyreCompound"] + 40].split(b"\0")[0].decode("latin-1")
    return {
        "game": name(GAME, u32("mGameState")), "session": name(SESSION, u32("mSessionState")),
        "pit_mode": name(PIT_MODE, u32("mPitMode")), "pit_schedule": name(PIT_SCHED, u32("mPitSchedule")),
        "fuel_l": f32("mFuelLevel") * f32("mFuelCapacity"), "laps": laps, "lap": cur,
        "time_left": f32("mEventTimeRemaining"), "dpad": u32("mDPad"), "joypad0": u32("mJoyPad0"),
        "compound": comp, "speed": f32("mSpeed"),
    }


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = Path(sys.argv[1])
    every = int(sys.argv[sys.argv.index("--every") + 1]) if "--every" in sys.argv else 0
    it = records(path)
    header, _ = next(it)
    print(f"{path.name}: {header}")
    keys = ("game", "session", "pit_mode", "pit_schedule", "laps", "dpad", "joypad0", "compound")
    prev = None
    n = 0
    last_ms = 0
    for (ms, reason, data), meta in it:
        d = decode(data, meta)
        n += 1
        last_ms = ms
        changed = prev is None or any(d[k] != prev[k] for k in keys)
        if changed or (every and n % every == 0):
            diff = ", ".join(f"{k}={d[k]}" for k in keys if prev is None or d[k] != prev[k])
            print(f"{ms / 1000:9.1f}s  fuel {d['fuel_l']:7.2f} L  lap {d['lap']:3}  {d['speed'] * 3.6:5.0f} km/h"
                  f"  left {d['time_left']:9.1f}  {diff if changed else '(periodic)'}")
        prev = d
    print(f"{n} records, {last_ms / 1000:.1f} s")
    return 0


if __name__ == "__main__":
    sys.exit(main())
