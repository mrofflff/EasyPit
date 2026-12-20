"""Per-lap fuel use, lap time and race clock from shared-memory recordings (Step 7).

Run:  py -3.12 tools\\fuel_laps.py <file.bin> [...]
"""
import struct
import sys
from pathlib import Path

from read_recording import GAME, PIT_MODE, SESSION, name, records

RACE = ["INVALID", "NOT_STARTED", "RACING", "FINISHED", "DISQUALIFIED", "RETIRED", "DNF"]


def fields(data, meta):
    o = meta["offsets"]
    i = lambda k: struct.unpack_from("<i", data, o[k])[0]
    f = lambda k: struct.unpack_from("<f", data, o[k])[0]
    s = lambda off: data[off:off + 64].split(b"\0")[0].decode("latin-1")
    idx = max(0, i("mViewedParticipantIndex"))
    base = o["mParticipantInfo"] + idx * meta["participant_info_size"]
    dist, pos, laps, cur = struct.unpack_from("<fIII", data, base + 80)
    lead = struct.unpack_from("<III", data, o["mParticipantInfo"] + 84)
    for n in range(min(64, max(0, i("mNumParticipants")))):
        p = struct.unpack_from("<III", data, o["mParticipantInfo"] + n * meta["participant_info_size"] + 84)
        if p[0] == 1:
            lead = p
    return {
        "game": name(GAME, i("mGameState")), "session": name(SESSION, i("mSessionState")),
        "race": name(RACE, i("mRaceState")), "pit": name(PIT_MODE, i("mPitMode")),
        "fuel": f("mFuelLevel") * f("mFuelCapacity"), "cap": f("mFuelCapacity"), "dist": dist, "pos": pos,
        "laps": laps, "cur": cur, "lead_laps": lead[1], "last": f("mLastLapTime"), "t": f("mCurrentTime"),
        "left": f("mEventTimeRemaining"), "dur": f("mSessionDuration"), "add": i("mSessionAdditionalLaps"),
        "event_laps": i("mLapsInEvent"), "speed": f("mSpeed"), "car": s(o["mCarName"]),
        "track": s(o["mTrackLocation"]), "len": struct.unpack_from("<f", data, o["mTrackLocation"] + 128)[0],
        "rain": f("mRainDensity"),
    }


def main():
    for arg in sys.argv[1:]:
        path = Path(arg)
        it = records(path)
        next(it)
        print(f"\n== {path.name}")
        p = start = None
        used = added = 0.0
        pits = set()
        head = state = None
        n = 0
        for (ms, _, data), meta in it:
            d = fields(data, meta)
            n += 1
            h = (d["session"], d["car"], d["track"], round(d["len"]), round(d["cap"], 1), d["event_laps"], d["dur"], d["add"])
            if h != head:
                print(f"{ms / 1000:8.1f}s session={h[0]} car={h[1]} track={h[2]} len={h[3]}m tank={h[4]}L "
                      f"event_laps={h[5]} duration={h[6]} additional={h[7]}")
                head = h
            st = (d["game"], d["race"])
            if st != state:
                print(f"{ms / 1000:8.1f}s {st[0]} {st[1]} left={d['left']:.1f} fuel={d['fuel']:.2f} laps={d['laps']} cur={d['cur']}")
                state = st
            if p is not None:
                step = p["fuel"] - d["fuel"]
                if step > 0:
                    used += step
                else:
                    added -= step
            if d["pit"] != "NONE":
                pits.add(d["pit"])
            if p is not None and (d["laps"] != p["laps"] or d["cur"] != p["cur"]):
                print(f"{ms / 1000:8.1f}s laps {p['laps']}->{d['laps']} cur {p['cur']}->{d['cur']} P{d['pos']} "
                      f"lead={d['lead_laps']} last={d['last']:.2f} used={used:.3f} added={added:.2f} fuel={d['fuel']:.2f} "
                      f"left={d['left']:.1f} rain={d['rain']:.2f} {','.join(sorted(pits))}")
                used = added = 0.0
                pits = set()
            p = d
        print(f"   {n} records, end: {p['game']} {p['race']} left={p['left']:.1f} fuel={p['fuel']:.2f}")


if __name__ == "__main__":
    main()
