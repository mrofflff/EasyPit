"""Write the address table (game_build.cpp) and the pit road's code bytes (pit_signals.cpp) of a new game build from the one before it.

  py -3 tools/make_table.py <old.exe> <new.exe> <map.pickle from build_map.py> <old table, e.g. k1710> <old version> <new table> <new version>

Everything is read from the two exes. It stops if an address has no single answer, if the old table does not fit the old exe, or if code the
mod uses changed in more than addresses. Struct offsets are copied: check them by hand first (build_map's real changes, dev notes ports).
"""
import os, pickle, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from port_diff import Exe, slot
from check_table import fnv, table
from fn_hashes import relocs

old, new = Exe(sys.argv[1]), Exe(sys.argv[2])
m = pickle.load(open(sys.argv[3], "rb"))
src, oldv, dst, newv = sys.argv[4:8]
pairs, votes = m["pairs"], m["votes"]
changed = {a for a, _, _ in m["real"]} | {a for a, *_ in m["resized"]}
h = lambda x: f"0x{x:X}"


def code(a):
    """New address of code. Outside the .pdata entries (small functions, jump tables): both neighbours must have moved alike."""
    f = old.func(a)
    if f:
        return pairs[f[0]] + a - f[0]
    import bisect
    i = bisect.bisect_right(old.starts, a)
    d = {pairs[s] - s for s in (old.starts[i - 1], old.starts[i])}
    assert len(d) == 1, f"{a:#x}: neighbours moved by {d}"
    return a + d.pop()


def data(a):
    """New address of data: what every function that uses it says; unchanged if they all stayed the same."""
    v = votes.get(a)
    if v:
        assert len(v) == 1, f"{a:#x}: {v}"
        return next(iter(v))
    return a


def check(rva, size, body):
    was = old.read(rva, size)
    assert was == bytes(int(x, 16) for x in body.split(",")), f"{rva:#x}: not the old exe's bytes"
    f = old.func(rva)
    if f and f[0] in changed:
        print(f"LOOK: the function of check {rva:#x} is in the list of real changes")
    return "{%s, %d, {%s}}" % (h(code(rva)), size, ", ".join(f"0x{b:02X}" for b in new.read(code(rva), size)))


CHECK = re.compile(r"\{(0x[0-9A-F]+), (\d+), \{([^}]*)\}\}")
RANGE = re.compile(r"\{(0x[0-9A-F]+), (0x[0-9A-F]+), (0x[0-9A-F]+)ull\}")
checks = lambda t: CHECK.sub(lambda q: check(int(q[1], 16), int(q[2]), q[3]), t)


def span(q):
    a, b = int(q[1], 16), int(q[2], 16)
    assert fnv(old.read(a, b - a)) == int(q[3], 16), f"{a:#x}: not the old exe's code"
    return "{%s, %s, 0x%016Xull}" % (h(code(a)), h(code(a) + b - a), fnv(new.read(code(a), b - a)))


L = [x.strip() for x in table(src).split("\n") if x.strip()]
nums = lambda s: [int(x, 16) for x in re.findall(r"0x[0-9A-F]+", s)]
crew_slot, crew, drivers = nums(L[1])
session, mode = nums(L[4])
upd_slot, *tyre = nums(L[5])
*saved, saved_list = nums(L[7])
objects = nums(L[9])
update, step, mask, fuel_step, strategy, entry = tyre
fns = [crew, drivers, update, step, fuel_step, mask, strategy, entry, *saved]      # the order of FnHashes
hashes = re.findall(r"0x[0-9A-F]{16}ull", " ".join(L[13:15]))
rel = relocs(new)


def whole(exe, a):
    f = exe.func(a)
    assert f[0] == a
    return fnv(exe.read(a, f[1] - a))


assert [f"0x{whole(old, a):016X}ull" for a in fns] == hashes, "the old table's function hashes"
for a in fns:
    f = new.func(code(a))
    assert not any(f[0] <= r < f[1] for r in rel)
slots = []
for s, f in ((crew_slot, crew), (upd_slot, update)):
    assert slot(old, f) == [s]
    s2, = slot(new, code(f))
    slots.append(s2)
H = [f"0x{whole(new, code(a)):016X}ull" for a in fns]
out = [f"const Addresses pitmod::game_build::{dst} = {{", f'    "{newv}",', f"    {h(slots[0])}, {h(code(crew))}, {h(code(drivers))},", "    " + checks(L[2]),
       "    " + RANGE.sub(span, L[3]), f"    {h(data(session))} + {h(mode)},", "    " + ", ".join([h(slots[1])] + [h(code(a)) for a in tyre]) + ",", "    " + checks(L[6]),
       "    " + ", ".join([h(code(a)) for a in saved] + [h(saved_list)]) + ",", "    " + checks(L[8]),
       "    " + ", ".join([h(data(a)) for a in objects[:3]] + [h(code(a)) for a in objects[3:]]) + ",", "    " + checks(L[10]), "    " + L[11],
       "    " + ", ".join(h(data(a)) for a in nums(L[12])) + ",", "    {" + ", ".join(H[:6]) + ",", "     " + ", ".join(H[6:]) + "},", *["    " + x for x in L[15:]], "};"]
print("\n".join(out))
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")
ps = open(os.path.join(root, "pit_signals.cpp")).read()
q = re.search(r'        \{"%s", (0x[0-9A-F]+), \{\n(.*?)\n        \}\},' % re.escape(oldv), ps, re.S)
print("// pit_signals.cpp")
print('        {"%s", %s, {\n%s\n        }},' % (newv, h(data(int(q[1], 16))), checks(q[2])))
