"""Check one address table of src/game_build.cpp against an exe on disk (read only): every Check's bytes and every Range's FNV-1a.

  py -3 tools/check_table.py <exe> <table name, e.g. k17024>
"""
import re, sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from port_diff import Exe

def fnv(b):
    h = 0xCBF29CE484222325
    for x in b:
        h = ((h ^ x) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h

def table(name):
    src = open(__import__("os").path.join(__import__("os").path.dirname(__file__), "..", "src", "game_build.cpp")).read()
    m = re.search(r"Addresses pitmod::game_build::%s = \{(.*?)\n\};" % name, src, re.S)
    return m.group(1)

if __name__ == "__main__":
    exe = Exe(sys.argv[1]); t = table(sys.argv[2]); bad = 0
    for rva, size, body in re.findall(r"\{(0x[0-9A-F]+), (\d+), \{([^}]*)\}\}", t):
        want = bytes(int(x, 16) for x in body.split(","))
        got = exe.read(int(rva, 16), int(size))
        ok = got == want; bad += not ok
        print(f"check {rva} {size}: {'ok' if ok else 'DIFF ' + got.hex()}")
    for a, b, h in re.findall(r"\{(0x[0-9A-F]+), (0x[0-9A-F]+), (0x[0-9A-F]+)ull\}", t):
        got = fnv(exe.read(int(a, 16), int(b, 16) - int(a, 16)))
        ok = got == int(h, 16); bad += not ok
        print(f"range {a}-{b}: {'ok' if ok else 'DIFF %#018x' % got}")
    print("all ok" if not bad else f"{bad} differ")
