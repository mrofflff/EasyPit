"""Whole-function code hashes for the self-check (game_build::FnHashes), read from an exe on disk (read only).

  py -3 tools/fn_hashes.py <exe> crew=0x49E8C0 drivers=0x67FE70 ...

For each rva: the .pdata entry that starts there, its length, FNV-1a of [begin, end) and whether any base relocation falls inside (the
loader would change those bytes in memory, so such a function could never match; none is expected in x64 game code). Prints the C++
initializer in the order given.
"""
import struct, sys, os
sys.path.insert(0, os.path.dirname(__file__))
from port_diff import Exe

def fnv(b):
    h = 0xCBF29CE484222325
    for x in b:
        h = ((h ^ x) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h

def relocs(exe):
    d = exe.d; o = struct.unpack_from("<I", d, 0x3C)[0]
    rva, size = struct.unpack_from("<II", d, o + 24 + 112 + 5 * 8)
    out = []; p = 0
    raw = exe.read(rva, size)
    while p + 8 <= len(raw):
        page, block = struct.unpack_from("<II", raw, p)
        if block < 8: break
        for i in range(8, block, 2):
            e = struct.unpack_from("<H", raw, p + i)[0]
            if e >> 12: out.append(page + (e & 0xFFF))
        p += block
    return out

if __name__ == "__main__":
    exe = Exe(sys.argv[1]); rel = relocs(exe); vals = []
    for arg in sys.argv[2:]:
        name, rva = arg.split("="); rva = int(rva, 16)
        f = exe.func(rva)
        if f is None or f[0] != rva:
            print(f"{name}: {rva:#x} is not the start of a .pdata entry ({f})"); vals.append("0"); continue
        inside = [r for r in rel if f[0] <= r < f[1]]
        h = fnv(exe.read(f[0], f[1] - f[0]))
        print(f"{name}: {f[0]:#x}..{f[1]:#x} ({f[1]-f[0]} bytes) hash {h:#018x} relocations inside: {len(inside)}")
        vals.append(f"0x{h:016X}ull")
    print("{" + ", ".join(vals) + "}")
