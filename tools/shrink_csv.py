"""Makes test data from recording_to_csv output: about two rows per second plus every row where a state changes.

Run:  py -3.12 -I tools\\shrink_csv.py <in.csv> <out.csv>
"""
import csv
import sys

with open(sys.argv[1], newline="") as src, open(sys.argv[2], "w", newline="") as dst:
    rows = csv.DictReader(src)
    out = csv.DictWriter(dst, rows.fieldnames, lineterminator="\n")
    out.writeheader()
    prev, last = None, -10**9
    for r in rows:
        key = tuple(r[k] for k in ("game", "session", "race", "pit", "laps", "flag", "yellow", "leader_laps")) + (float(r["time_left"]) < 0,)
        if key != prev or int(r["ms"]) - last >= 500:
            out.writerow(r)
            last = int(r["ms"])
        prev = key
