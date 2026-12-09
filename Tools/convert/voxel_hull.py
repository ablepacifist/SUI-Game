r"""Fit a hull-hugging set of axis-aligned boxes to a ship's real .alo mesh, in the game's ship-local metre frame.

Frame: orient like extract_turret_mounts.py: yaw about Z,
scale to lengthM, NO bounds centring, then MIRROR X, game_x = -x. The FBX->UE import flips handedness, which after
the -90/+90 yaw lands on the length axis.

Method: voxelise the mesh surface at `res` metres, every voxel a triangle passes through is solid, seal small holes
with a morphological close, flood-fill the outside from the grid border, and call everything not outside SOLID. Then
greedily merge solid voxels into boxes. Every point of the model is inside a box, no holes to fly through, and no box
reaches more than `res` past the model, no invisible walls bigger than that.

  blender --background --factory-startup --python Tools\convertoxel_hull.py -- <in.alo> <addon_parent> <lengthM> <yawDeg> <res> <out.json> [close=2] [--tol 1]
Writes <out.json>, the boxes in the game frame, and <out.json>.npz - the solid grid, used by Tools/plan_bays.py.
Ship to model file, length and yaw: Tools/convert/ship_models.txt, res = length/300.
"""
import bpy, sys, os, json, math, traceback, time
import numpy as np
from mathutils import Vector

def log(m): print("SUI_VOX: " + m, flush=True)

def shift(a, axis, d):
    """a shifted by d cells along axis, zero-filled, no wrap."""
    out = np.zeros_like(a)
    sl_src = [slice(None)] * 3; sl_dst = [slice(None)] * 3
    if d > 0:
        sl_src[axis] = slice(0, -d); sl_dst[axis] = slice(d, None)
    else:
        sl_src[axis] = slice(-d, None); sl_dst[axis] = slice(0, d)
    out[tuple(sl_dst)] = a[tuple(sl_src)]
    return out

def dilate(a, n=1):
    for _ in range(n):
        b = a.copy()
        for ax in range(3):
            b |= shift(a, ax, 1); b |= shift(a, ax, -1)
        a = b
    return a

def flood_outside(free):
    """Cells of `free` connected to the grid border 6-connectivity."""
    ext = np.zeros_like(free)
    ext[0, :, :] = free[0, :, :]; ext[-1, :, :] = free[-1, :, :]
    ext[:, 0, :] |= free[:, 0, :]; ext[:, -1, :] |= free[:, -1, :]
    ext[:, :, 0] |= free[:, :, 0]; ext[:, :, -1] |= free[:, :, -1]
    while True:
        grown = dilate(ext, 1) & free
        if grown.sum() == ext.sum(): return ext
        ext = grown

def greedy_boxes(solid, order):
    """Merge solid cells into boxes. order = axis priority, for example (0,1,2) grows along X first."""
    left = solid.copy()
    boxes = []
    idx = np.argwhere(left)
    for (i, j, k) in idx:
        if not left[i, j, k]: continue
        lo = [i, j, k]; hi = [i, j, k]
        for ax in order:
            while True:
                nxt = hi[ax] + 1
                if nxt >= left.shape[ax]: break
                sl = [slice(lo[0], hi[0] + 1), slice(lo[1], hi[1] + 1), slice(lo[2], hi[2] + 1)]
                sl[ax] = slice(nxt, nxt + 1)
                if not left[tuple(sl)].all(): break
                hi[ax] = nxt
        left[lo[0]:hi[0] + 1, lo[1]:hi[1] + 1, lo[2]:hi[2] + 1] = False
        boxes.append((tuple(lo), tuple(hi)))
    return boxes

def main():
    a = sys.argv[sys.argv.index("--") + 1:]
    alo, addon, lengthM, yawDeg, res, out = a[0], a[1], float(a[2]), float(a[3]), float(a[4]), a[5]
    close_n = int(a[6]) if len(a) > 6 else 6
    if addon not in sys.path: sys.path.insert(0, addon)
    import io_alamo_tools; io_alamo_tools.register()
    bpy.ops.object.select_all(action='SELECT'); bpy.ops.object.delete()
    getattr(bpy.ops, "import").alo(filepath=alo, importAnimations=False)
    yaw = math.radians(yawDeg); c, s = math.cos(yaw), math.sin(yaw)

    V = []; T = []
    for o in bpy.data.objects:
        if o.type == 'MESH' and o.visible_get() and o.data:
            mw = o.matrix_world; base = len(V)
            for v in o.data.vertices:
                w = mw @ v.co
                V.append((w.x * c - w.y * s, w.x * s + w.y * c, w.z))
            for p in o.data.polygons:
                ids = list(p.vertices)
                for t in range(1, len(ids) - 1): T.append((base + ids[0], base + ids[t], base + ids[t + 1]))
    V = np.array(V, dtype=np.float64); T = np.array(T, dtype=np.int64)
    scale = lengthM / (V[:, 0].max() - V[:, 0].min())
    V *= scale
    V[:, 0] *= -1.0  # game frame: mirror X
    mn = V.min(axis=0) - 2 * res; mx = V.max(axis=0) + 2 * res
    dims = np.ceil((mx - mn) / res).astype(int) + 1
    log("%s: %d verts %d tris, scale %.4f, grid %s at %.2f m" % (alo.split('/')[-1], len(V), len(T), scale, dims.tolist(), res))
    t0 = time.time()

    surf = np.zeros(dims, dtype=bool)
    A = V[T[:, 0]]; B = V[T[:, 1]]; C = V[T[:, 2]]
    edge = np.maximum(np.maximum(np.linalg.norm(B - A, axis=1), np.linalg.norm(C - B, axis=1)), np.linalg.norm(A - C, axis=1))
    steps = np.maximum(1, np.ceil(edge / (res * 0.4)).astype(int))
    for n in np.unique(steps):
        sel = np.where(steps == n)[0]
        # barycentric lattice with n subdivisions
        uu, vv = np.meshgrid(np.arange(n + 1), np.arange(n + 1), indexing='ij')
        m = (uu + vv) <= n
        u = (uu[m] / n)[None, :, None]; v = (vv[m] / n)[None, :, None]
        P = A[sel][:, None, :] * (1 - u - v) + B[sel][:, None, :] * u + C[sel][:, None, :] * v
        cell = np.floor((P.reshape(-1, 3) - mn) / res).astype(int)
        surf[cell[:, 0], cell[:, 1], cell[:, 2]] = True
    log("surface cells %d (%.1fs)" % (surf.sum(), time.time() - t0))

    sealed = dilate(surf, close_n)
    outside = flood_outside(~sealed)
    for _ in range(close_n):  # grow the outside back to the real surface. Closing seals only holes under about 2*close_n cells
        outside = dilate(outside, 1) & ~surf
    solid = ~outside
    log("solid cells %d (%.1fs)" % (solid.sum(), time.time() - t0))

    np.savez_compressed(out + ".npz", solid=solid, surf=surf, mn=mn, res=np.array([res]))
    if "--gridonly" in a: log("grid only"); return
    tol = int(a[a.index("--tol") + 1]) if "--tol" in a else 1
    import importlib.util
    spec = importlib.util.spec_from_file_location("hull_cover", os.path.join(os.path.dirname(os.path.abspath(__file__)), "hull_cover.py"))
    me = importlib.util.module_from_spec(spec); spec.loader.exec_module(me)
    allowed = me.dilate(solid, tol) if tol > 0 else solid
    best = me.cover(solid, allowed)
    log("cover tol %d -> %d boxes" % (tol, len(best)))
    res_boxes = []
    for lo, hi in best:
        lo_m = mn + np.array(lo) * res; hi_m = mn + (np.array(hi) + 1) * res
        cen = (lo_m + hi_m) * 0.5; half = (hi_m - lo_m) * 0.5
        res_boxes.append({"center": {"x": round(float(cen[0]), 3), "y": round(float(cen[1]), 3), "z": round(float(cen[2]), 3)},
                          "halfExtent": {"x": round(float(half[0]), 3), "y": round(float(half[1]), 3), "z": round(float(half[2]), 3)}})
    json.dump({"alo": alo, "res": res, "scale": scale, "bounds": [V.min(axis=0).tolist(), V.max(axis=0).tolist()],
               "solidCells": int(solid.sum()), "boxes": res_boxes}, open(out, "w"))
    log("wrote %s: %d boxes (%.1fs)" % (out, len(res_boxes), time.time() - t0))

try: main()
except Exception: log("FAIL\n" + traceback.format_exc())
