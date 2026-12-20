"""Counts testing words in a built add-on (ASCII and UTF-16 strings). Usage: py -3 tools/release_grep.py <file.addon64> [...]"""
import re, sys

WORDS = ["Testing", "testing", "recording", "Recorder", "Pretend", "pretend", "scanner", "scan", "hunt", "Hunt", "listener",
         "Listen", "Other crew", "Crew list", "Crew: ", "debug", "Probe", "PitShots", "screenshot", "picture", "D-pad test",
         "LogPresses", "CrewLog", "AllCrews", "FuelChoice", "ShowDebugPanel", "EasyPit_shots",
         "EasyPit_recordings", "EasyPit_hunt", "tick: ", "Fuel menu", "highlight"]

def strings(data):
    out = [m.group().decode("ascii") for m in re.finditer(rb"[\x20-\x7e]{4,}", data)]
    out += [m.group().decode("utf-16le") for m in re.finditer(rb"(?:[\x20-\x7e]\x00){4,}", data)]
    return out

# v0.38.0: the headset panel is in the release as "Experimental" (ReShade.ini VRPanel, "VR panel: ..." log lines): not counted.
for path in sys.argv[1:]:
    s = strings(open(path, "rb").read())
    print(f"== {path}")
    for w in WORDS:
        hits = [x for x in s if w in x]
        print(f"  {w!r:24} {len(hits):3}  {hits[0][:90] if hits else ''}")
