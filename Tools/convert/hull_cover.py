"""Used by voxel_hull.py: cover a solid voxel grid with as few axis-aligned boxes as possible, allowing boxes to extend up to k cells
into empty space next to the solid, k = tolerance. Usage: python merge_exp.py grid.npz k [coarsen]"""
import sys, time
import numpy as np

def shift(a, axis, d):
    out = np.zeros_like(a)
    src = [slice(None)] * 3; dst = [slice(None)] * 3
    if d > 0: src[axis] = slice(0, -d); dst[axis] = slice(d, None)
    else: src[axis] = slice(-d, None); dst[axis] = slice(0, d)
    out[tuple(dst)] = a[tuple(src)]
    return out

def dilate(a, n):
    for _ in range(n):
        b = a.copy()
        for ax in range(3): b |= shift(a, ax, 1); b |= shift(a, ax, -1)
        a = b
    return a

def cover(S, A):
    """Round-robin face growth inside A from seeds in S. Returns list of - lo, hi - inclusive."""
    need = S.copy()
    boxes = []
    # seed from the most 'interior' cells first: cells whose neighbourhood is fully allowed grow biggest
    # depth of each allowed cell, chessboard erosion count: seed the deepest first so big interior boxes come first
    depth = np.zeros(A.shape, dtype=np.int32); cur = A.copy(); d = 0
    while cur.any():
        d += 1; depth[cur] = d
        nxt = cur.copy()
        for ax in range(3): nxt &= shift(cur, ax, 1); nxt &= shift(cur, ax, -1)
        cur = nxt
    seeds = np.argwhere(need)
    order = np.argsort(-depth[need], kind="stable")
    seeds = seeds[order]
    for (i, j, k) in seeds:
        if not need[i, j, k]: continue
        lo = [i, j, k]; hi = [i, j, k]
        grew = True
        while grew:
            grew = False
            for ax in (0, 1, 2):
                for side in (1, -1):
                    if side > 0:
                        n = hi[ax] + 1
                        if n >= A.shape[ax]: continue
                    else:
                        n = lo[ax] - 1
                        if n < 0: continue
                    sl = [slice(lo[0], hi[0] + 1), slice(lo[1], hi[1] + 1), slice(lo[2], hi[2] + 1)]
                    sl[ax] = slice(n, n + 1)
                    if A[tuple(sl)].all():
                        if side > 0: hi[ax] = n
                        else: lo[ax] = n
                        grew = True
        need[lo[0]:hi[0] + 1, lo[1]:hi[1] + 1, lo[2]:hi[2] + 1] = False
        boxes.append((tuple(lo), tuple(hi)))
    return boxes

if __name__ == "__main__":
    g = np.load(sys.argv[1]); S = g["solid"]; res = float(g["res"][0])
    k = int(sys.argv[2])
    t = time.time()
    A = dilate(S, k) if k > 0 else S
    b = cover(S, A)
    print("res %.1f k %d -> %d boxes (max excess %.1f m) %.1fs" % (res, k, len(b), (k + 1) * res, time.time() - t))
