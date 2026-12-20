"""Compare game functions between two builds of AMS2AVX.exe (read only, files on disk). Used to port the mod to a new game build.

  py -3 tools/port_diff.py <old.exe> <new.exe> pair <old_rva> <new_rva> [len]  diff of one function, and the addresses it maps
  py -3 tools/port_diff.py <old.exe> <new.exe> find <old_rva>               the new function by its first bytes (exact, then masked)
  py -3 tools/port_diff.py <old.exe> <new.exe> slot <new_rva>               where the new exe holds a pointer to this function
  py -3 tools/port_diff.py <exe> - callers <rva>                            direct calls and jumps to this function
  py -3 tools/port_diff.py <exe> - refs <rva>                               code that reads or writes this address (rip-relative)

Needs dumpbin (Visual Studio Build Tools). Addresses are RVAs; image base 0x140000000.
"""
import difflib, glob, re, struct, subprocess, sys

BASE = 0x140000000
DUMPBIN = (glob.glob(r"C:/Program Files*/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/bin/Hostx64/x64/dumpbin.exe") or ["dumpbin"])[0]


class Exe:
    def __init__(self, path):
        self.path = path
        self.d = d = open(path, "rb").read()
        o = struct.unpack_from("<I", d, 0x3C)[0]
        n = struct.unpack_from("<H", d, o + 6)[0]
        opt = struct.unpack_from("<H", d, o + 20)[0]
        self.secs = []
        for i in range(n):
            s = o + 24 + opt + i * 40
            name = d[s:s + 8].rstrip(b"\0").decode()
            vs, va, rs, ra = struct.unpack_from("<IIII", d, s + 8)
            self.secs.append((name, va, vs, ra, rs))
        pd = next(s for s in self.secs if s[0] == ".pdata")
        raw = d[pd[3]:pd[3] + pd[2]]
        self.funcs = [struct.unpack_from("<III", raw, i)[:2] for i in range(0, len(raw) - 11, 12)]
        self.funcs = [f for f in self.funcs if f[0]]
        self.starts = sorted(f[0] for f in self.funcs)
        self.ends = dict(self.funcs)

    def off(self, rva):
        for name, va, vs, ra, rs in self.secs:
            if va <= rva < va + rs:
                return ra + rva - va
        return None

    def rva(self, off):
        for name, va, vs, ra, rs in self.secs:
            if ra <= off < ra + rs:
                return va + off - ra
        return None

    def read(self, rva, n):
        o = self.off(rva)
        return self.d[o:o + n] if o is not None else b""

    def func(self, rva):
        """The .pdata entry that holds rva (one chunk of a function)."""
        import bisect
        i = bisect.bisect_right(self.starts, rva) - 1
        if i >= 0 and self.ends[self.starts[i]] > rva:
            return self.starts[i], self.ends[self.starts[i]]
        return None

    def dis(self, begin, end):
        out = subprocess.run([DUMPBIN, "/NOLOGO", "/DISASM:NOBYTES", f"/RANGE:{BASE + begin:#x},{BASE + end:#x}", self.path],
                             capture_output=True, text=True).stdout
        lines = []
        for ln in out.splitlines():
            m = re.match(r"\s+([0-9A-F]{16}): (\S+)\s*(.*)$", ln)
            if m and int(m.group(1), 16) - BASE < end:
                lines.append((int(m.group(1), 16) - BASE, m.group(2), m.group(3).strip()))
        return lines


ADDR = re.compile(r"\b0*(14[0-9A-F]{7})h?\b")


def norm(ins):
    """The instruction with every address in the image replaced by A, and the addresses."""
    rva, mn, ops = ins
    addrs = [int(a, 16) - BASE for a in ADDR.findall(ops)]
    return mn + " " + ADDR.sub("A", ops), addrs


def pair(old, new, ob, nb, show=True, length=0):
    """length: compare this many bytes from ob and nb (a function in several chunks, or one without .pdata)."""
    of, nf = (ob, ob + length), (nb, nb + length)
    if not length:
        of, nf = old.func(ob), new.func(nb)
    a, b = old.dis(*of), new.dis(*nf)
    na, nb_ = [norm(x) for x in a], [norm(x) for x in b]
    sm = difflib.SequenceMatcher(None, [x[0] for x in na], [x[0] for x in nb_], autojunk=False)
    mapping, diffs = {}, []
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == "equal":
            for i, j in zip(range(i1, i2), range(j1, j2)):
                for x, y in zip(na[i][1], nb_[j][1]):
                    # jumps inside the function move with it; keep only addresses outside the function
                    if not (of[0] <= x < of[1]):
                        mapping.setdefault(x, set()).add(y)
        else:
            diffs.append((tag, a[i1:i2], b[j1:j2]))
    if show:
        print(f"old {of[0]:#x}-{of[1]:#x} ({len(a)} ins)  new {nf[0]:#x}-{nf[1]:#x} ({len(b)} ins)  ratio {sm.ratio():.3f}")
        for tag, x, y in diffs:
            print(f"  -- {tag}")
            for r, m, o in x:
                print(f"     old {r:#x}: {m} {o}")
            for r, m, o in y:
                print(f"     new {r:#x}: {m} {o}")
        for k in sorted(mapping):
            v = mapping[k]
            print(f"  map {k:#x} -> {', '.join(hex(x) for x in sorted(v))}{'  (NOT ONE)' if len(v) > 1 else ''}")
    return sm.ratio(), mapping, diffs


def find(old, new, ob, n=32):
    of = old.func(ob)
    pat = old.read(of[0], min(n, of[1] - of[0]))
    hits = [new.rva(m.start()) for m in re.finditer(re.escape(pat), new.d)]
    return [h for h in hits if new.func(h) and new.func(h)[0] == h]


def slot(new, fn):
    q = struct.pack("<Q", BASE + fn)
    return [new.rva(m.start()) for m in re.finditer(re.escape(q), new.d)]


def refs(exe, target):
    """Rip-relative references: disp32 at i with i+4+disp == target, give or take an immediate after it (0, 1, 2 or 4 bytes)."""
    text = next(s for s in exe.secs if s[0] == ".text")
    d = exe.d[text[3]:text[3] + text[4]]
    out = []
    # vectorised: scan all int32 values
    import array
    for shift in range(4):
        arr = array.array("i", d[shift:len(d) - ((len(d) - shift) % 4)])
        for idx, disp in enumerate(arr):
            i = shift + idx * 4
            for extra in (0, 1, 4):
                if text[1] + i + 4 + extra + disp == target:
                    out.append(text[1] + i)
    return sorted(set(out))


def callers(exe, target):
    """Direct calls (E8 rel32) and jumps (E9 rel32) to target."""
    text = next(s for s in exe.secs if s[0] == ".text")
    d = exe.d[text[3]:text[3] + text[4]]
    out = []
    for op in (b"\xE8", b"\xE9"):
        i = d.find(op)
        while i >= 0:
            if i + 5 <= len(d) and text[1] + i + 5 + struct.unpack_from("<i", d, i + 1)[0] == target:
                out.append(text[1] + i)
            i = d.find(op, i + 1)
    return sorted(out)


if __name__ == "__main__":
    old = Exe(sys.argv[1])
    new = Exe(sys.argv[2]) if sys.argv[2] != "-" else None
    cmd = sys.argv[3]
    args = [int(x, 16) for x in sys.argv[4:]]
    if cmd == "pair":
        pair(old, new, args[0], args[1], length=args[2] if len(args) > 2 else 0)
    elif cmd == "find":
        print([hex(x) for x in find(old, new, args[0])])
    elif cmd == "slot":
        print([hex(x) for x in slot(new, args[0])])
    elif cmd == "callers":
        for r in callers(old, args[0]):
            f = old.func(r)
            print(f"{r:#x} in function {f[0]:#x}" if f else f"{r:#x}")
    elif cmd == "refs":
        for r in refs(old, args[0]):
            f = old.func(r)
            print(f"{r:#x} in function {f[0]:#x}" if f else f"{r:#x}")
