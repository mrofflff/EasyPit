"""The car's drive from a shared-memory recording, as a CSV for the offline replay on a track map (v1.1.8).

Run:  py -3.12 tools\\recording_to_drive.py <shm_*.bin> <drive.csv>
then: build-dev\\Release\\test_pit_signals.exe --replay <map_<track>.csv> <drive.csv>
The dev build writes map_<track>.csv next to the recordings while TestPitSignals=1.
"""
import struct
import sys
from pathlib import Path

from read_recording import records


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    it = records(Path(sys.argv[1]))
    _, meta = next(it)
    o = meta["offsets"]
    with open(sys.argv[2], "w", encoding="ascii") as out:
        out.write("ms,game,pit,sched,speed,x,y,z,lap\n")
        for (ms, _, data), _ in it:
            i = struct.unpack_from("<i", data, o["mViewedParticipantIndex"])[0]
            if not 0 <= i < 64:
                continue
            x, y, z, lap = struct.unpack_from("<4f", data, o["mParticipantInfo"] + i * meta["participant_info_size"] + 68)
            game, pit, schedule = (struct.unpack_from("<I", data, o[k])[0] for k in ("mGameState", "mPitMode", "mPitSchedule"))
            speed = struct.unpack_from("<f", data, o["mSpeed"])[0]
            out.write(f"{ms},{game},{pit},{schedule},{speed:.2f},{x:.2f},{y:.2f},{z:.2f},{lap:.1f}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
