"""Compare two builds of AMS2AVX.exe as a whole (read only, files on disk): which function became which, where data moved, what really changed.

  py -3 tools/build_map.py <old.exe> <new.exe> <out.pickle>

1. The functions (.pdata entries) of both exes are paired in order: first by their bytes with the likely addresses masked (only those that
   occur once in both), then by their place between two such pairs.
2. Pairs of the same length are compared byte by byte. A difference that is a rip-relative or call address on both sides says "old address ->
   new address"; those are counted (votes). Anything else is a real change (an instruction, a constant, a struct offset).
The pickle holds: pairs {old: new}, votes {old address: {new address: count}}, real [(old, new, [(offset, old bytes, new bytes)])],
resized [(old, new, old length, new length)], gone [old], added [new]. tools/port_diff.py shows one function in detail.
"""
import bisect, collections, os, pickle, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from port_diff import Exe

MASK = re.compile(rb"([\xE8\xE9\x05\x0D\x15\x1D\x25\x2D\x35\x3D]).{4}", re.S)


def entries(exe):
    out = []
    for b, e in sorted(set(exe.funcs)):
        o = exe.off(b)
        out.append((b, e - b, exe.d[o:o + e - b]))
    return out


def pair_up(A, B):
    sa, sb = [hash((n, MASK.sub(rb"\1", d))) for _, n, d in A], [hash((n, MASK.sub(rb"\1", d))) for _, n, d in B]
    ca, cb = collections.Counter(sa), collections.Counter(sb)
    at = {s: j for j, s in enumerate(sb) if cb[s] == 1}
    anchors = [(i, at[s]) for i, s in enumerate(sa) if ca[s] == 1 and s in at]
    # longest run of anchors in the same order
    tails, back, idx = [], [None] * len(anchors), []
    for k, (_, j) in enumerate(anchors):
        p = bisect.bisect_left(tails, j)
        if p == len(tails):
            tails.append(j); idx.append(k)
        else:
            tails[p] = j; idx[p] = k
        back[k] = idx[p - 1] if p else None
    chain, k = [], idx[-1] if idx else None
    while k is not None:
        chain.append(anchors[k]); k = back[k]
    chain.reverse()
    pairs = {i: j for i, j in chain}
    pi = pj = -1
    for i, j in chain + [(len(A), len(B))]:
        a, b = list(range(pi + 1, i)), list(range(pj + 1, j))
        while a and b and (sa[a[0]] == sb[b[0]] or A[a[0]][1] == B[b[0]][1]):
            pairs[a.pop(0)] = b.pop(0)
        while a and b and (sa[a[-1]] == sb[b[-1]] or A[a[-1]][1] == B[b[-1]][1]):
            pairs[a.pop()] = b.pop()
        if len(a) == len(b):
            pairs.update(zip(a, b))
        pi, pj = i, j
    # functions that moved elsewhere (another order): the same bytes, once on both sides
    used = set(pairs.values())
    for i, j in anchors:
        if i not in pairs and j not in used:
            pairs[i] = j; used.add(j)
    return pairs


def compare(old, new, a, b, end):
    """Same length: (moved addresses, real changes)."""
    ra, n, da = a
    rb, _, db = b
    moved, real, i = [], [], 0
    while i < n:
        if da[i] == db[i]:
            i += 1; continue
        hit = None
        for s in range(i, max(-1, i - 4), -1):               # the changed byte is byte 0..3 of an address
            if s + 4 > n or s < 1:
                continue
            x, y = struct.unpack_from("<i", da, s)[0], struct.unpack_from("<i", db, s)[0]
            op = da[s - 1]
            if op != db[s - 1] or not (op in (0xE8, 0xE9) or 0x80 <= op <= 0x8F or op & 0xC7 == 5):
                continue
            tail = 0                                         # an immediate behind the address moves the base by 1, 2 or 4: the vote keeps both equal
            tx, ty = ra + s + 4 + x + tail, rb + s + 4 + y + tail
            if 0x1000 <= tx < end[0] and 0x1000 <= ty < end[1] and not (0 <= x < 0x30000 and 0 <= y < 0x30000 and op & 0xC7 != 5 and op not in (0xE8, 0xE9)):
                hit = (s, tx, ty); break
        if hit is None and i >= 0:                           # a jump table's address (image base + rva), or an entry of the table itself
            for s in range(i, max(-1, i - 4), -1):
                if s + 4 <= n:
                    x, y = struct.unpack_from("<I", da, s)[0], struct.unpack_from("<I", db, s)[0]
                    if 0x30000 <= x < end[0] and 0x30000 <= y < end[1] and abs(x - y) < 0x100000:
                        hit = (s, x, y); break
        if hit:
            moved.append((hit[1], hit[2])); i = hit[0] + 4
        else:
            j = i
            while j < n and da[j] != db[j]:
                j += 1
            real.append((i, da[max(0, i - 4):j + 3], db[max(0, i - 4):j + 3])); i = j
    return moved, real


if __name__ == "__main__":
    old, new = Exe(sys.argv[1]), Exe(sys.argv[2])
    A, B = entries(old), entries(new)
    pairs = pair_up(A, B)
    end = tuple(max(s[1] + s[2] for s in e.secs) for e in (old, new))
    votes, real, resized = collections.defaultdict(collections.Counter), [], []
    for i, j in sorted(pairs.items()):
        if A[i][1] != B[j][1]:
            resized.append((A[i][0], B[j][0], A[i][1], B[j][1])); continue
        if A[i][2] == B[j][2]:
            continue
        moved, r = compare(old, new, A[i], B[j], end)
        for x, y in moved:
            votes[x][y] += 1
        if r:
            real.append((A[i][0], B[j][0], r))
    used = set(pairs.values())
    out = {"pairs": {A[i][0]: B[j][0] for i, j in pairs.items()}, "votes": {k: dict(v) for k, v in votes.items()}, "real": real, "resized": resized,
           "gone": [a[0] for i, a in enumerate(A) if i not in pairs], "added": [b[0] for j, b in enumerate(B) if j not in used]}
    pickle.dump(out, open(sys.argv[3], "wb"))
    print(f"functions {len(A)} -> {len(B)}; paired {len(pairs)}, really changed (same length) {len(real)}, other length {len(resized)}, "
          f"gone {len(out['gone'])}, added {len(out['added'])}; addresses {len(votes)}, of them not one answer {sum(len(v) > 1 for v in votes.values())}")
