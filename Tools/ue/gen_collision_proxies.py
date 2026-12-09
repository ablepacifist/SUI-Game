r"""Generate collision hulls for the big ships from their meshes.

For each ship with a real mesh: read the triangles in the sim's ship-local metre frame, the visual set's yaw and
length fit, slice the surface along X into slabs, fit a box per slab and merge similar neighbours. Writes
Saved/proxies.json = { shipId: [ {center, halfExtent}... ] }; inject_proxies.py puts them into the ship JSONs.

Run headless, editor closed:  .\Tools\run_editor_python.ps1 Tools\ue\gen_collision_proxies.py
"""
import json
import math
import os
import unreal

DATA = r"E:\Unreal\SUIGame\Content\SUI\Data"
OUT = r"E:\Unreal\SUIGame\Saved\proxies.json"
SLABS = 24               # slices along the hull length
LAYERS = 12              # height layers tried when deciding how to stack boxes in a slab
MAX_STACK = 3            # at most this many stacked boxes per slab, keel / hull / tower
SPLIT_GAIN = 0.25        # split a stack only if that removes at least this fraction of its volume
MERGE_WASTE = 0.12       # merge neighbouring boxes when the joined box wastes no more than this fraction of the smaller one
MIN_HALF = 0.5           # metres. Never emit a zero-thickness box
SMALL = ("ship.fighter.", "ship.bomber.", "ship.interceptor.", "ship.transport.")   # small craft keep the single box
# Ships kept on the single HitVolumeSize box, none at the moment.
EXCLUDE = set()

PML = unreal.ProceduralMeshLibrary


def load_json(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def mesh_tris(sm):
    """All LOD0 triangles across the mesh's sections, as three x, y, z corners each, in mesh-local cm."""
    out = []
    try:
        nsec = sm.get_num_sections(0)
    except Exception:
        nsec = len(sm.get_editor_property("static_materials"))
    for s in range(nsec):
        try:
            verts, tris, _n, _uv, _t = PML.get_section_from_static_mesh(sm, 0, s)
        except Exception as e:
            unreal.log_warning("SUI: section %d read failed: %s" % (s, e))
            continue
        vs = [(v.x, v.y, v.z) for v in verts]
        idx = list(tris)
        for i in range(0, len(idx) - 2, 3):
            out.append((vs[idx[i]], vs[idx[i + 1]], vs[idx[i + 2]]))
    return out


def clip_axis(poly, axis, plane, keep_above):
    """Sutherland-Hodgman: the part of a convex polygon on one side of an axis-aligned plane."""
    out = []
    n = len(poly)
    for i in range(n):
        a, b = poly[i], poly[(i + 1) % n]
        ina = (a[axis] >= plane) if keep_above else (a[axis] <= plane)
        inb = (b[axis] >= plane) if keep_above else (b[axis] <= plane)
        if ina:
            out.append(a)
        if ina != inb:
            t = (plane - a[axis]) / (b[axis] - a[axis])
            out.append(tuple(plane if k == axis else a[k] + (b[k] - a[k]) * t for k in range(3)))
    return out


def grow(m, poly):
    for (x, y, z) in poly:
        if x < m[0]: m[0] = x
        if x > m[1]: m[1] = x
        if y < m[2]: m[2] = y
        if y > m[3]: m[3] = y
        if z < m[4]: m[4] = z
        if z > m[5]: m[5] = z


def union(a, b):
    return [min(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), max(a[3], b[3]), min(a[4], b[4]), max(a[5], b[5])]


def volume(m):
    return max(0.0, m[1] - m[0]) * max(0.0, m[3] - m[2]) * max(0.0, m[5] - m[4])


def stack(layers, a, b, budget):
    """Boxes for layers[a:b] of one slab: one box, or -- where it hugs the hull much better -- that range split at
    the best height into a lower and an upper part, each split again the same way while the budget lasts. So a slab
    can be a narrow keel under a wide hull under a narrow tower, three boxes, not one box as wide as the hull and
    as tall as keel-to-tower."""
    whole = None
    for m in layers[a:b]:
        if m is not None:
            whole = m[:] if whole is None else union(whole, m)
    if whole is None:
        return []
    if budget <= 1 or b - a < 2:
        return [whole]
    best = None
    for k in range(a + 1, b):
        lower = None
        for m in layers[a:k]:
            if m is not None:
                lower = m[:] if lower is None else union(lower, m)
        upper = None
        for m in layers[k:b]:
            if m is not None:
                upper = m[:] if upper is None else union(upper, m)
        if lower is None or upper is None:
            continue
        v = volume(lower) + volume(upper)
        if best is None or v < best[0]:
            best = (v, k)
    if best is None or best[0] >= volume(whole) * (1.0 - SPLIT_GAIN):
        return [whole]
    k = best[1]
    low = stack(layers, a, k, budget - 1)
    high = stack(layers, k, b, budget - len(low))
    return low + high


def gen_boxes(sm, yaw_deg, length_m, manual_scale):
    tris = mesh_tris(sm)
    if not tris:
        return None
    yaw = math.radians(yaw_deg)
    c, s = math.cos(yaw), math.sin(yaw)
    # Apply the yaw correction, our ships use yaw-only corrections, so X = length, Y = width, Z = height.
    rot = lambda v: (v[0] * c - v[1] * s, v[0] * s + v[1] * c, v[2])
    tris = [(rot(a), rot(b), rot(d)) for (a, b, d) in tris]
    pts = [p for t in tris for p in t]
    xs = [p[0] for p in pts]
    minx, maxx = min(xs), max(xs)
    sizex = maxx - minx
    if sizex < 1e-3:
        return None
    cx = (minx + maxx) * 0.5
    cy = (min(p[1] for p in pts) + max(p[1] for p in pts)) * 0.5
    cz = (min(p[2] for p in pts) + max(p[2] for p in pts)) * 0.5
    scale = (length_m / sizex) * manual_scale   # cm to metres, matching the sim's auto-fit
    # centre at the oriented bbox centre, HitVolumeSize is symmetric about the ship origin, and scale to metres
    fit = lambda p: ((p[0] - cx) * scale, (p[1] - cy) * scale, (p[2] - cz) * scale)
    half_len = length_m * 0.5
    step = (half_len * 2.0) / SLABS

    # Slice the SURFACE - triangles, not just vertices - into slabs along X: each triangle is clipped to every slab
    #    it crosses, so a slab's boxes bound all the hull that is really there. Bucketing vertices alone left holes:
    #    a long straight stretch of hull has vertices only at its two ends, so the slabs in between came out empty
    #    or short and a fighter could fly through visible hull.
    slab_polys = [[] for _ in range(SLABS)]
    for (a, b, d) in tris:
        tri = [fit(a), fit(b), fit(d)]
        txmin = min(p[0] for p in tri)
        txmax = max(p[0] for p in tri)
        b0 = min(SLABS - 1, max(0, int((txmin + half_len) / step)))
        b1 = min(SLABS - 1, max(0, int((txmax + half_len) / step)))
        for bi in range(b0, b1 + 1):
            x0 = -half_len + bi * step
            x1 = x0 + step
            poly = tri
            if txmin < x0:
                poly = clip_axis(poly, 0, x0, True)
            if txmax > x1 and poly:
                poly = clip_axis(poly, 0, x1, False)
            if poly:
                slab_polys[bi].append(poly)

    # One box per slab -- or up to MAX_STACK, stacked, where that hugs the hull much better. A narrow bridge tower
    #    on a wide flat hull, or a narrow keel under it, would otherwise make one box as wide as the hull AND as tall
    #    as keel-to-tower: big invisible walls over and under the wings. The slab is cut into LAYERS thin layers by
    #    height and stack() picks the heights to split at.
    per_slab = []
    for polys in slab_polys:
        if not polys:
            per_slab.append([])
            continue
        whole = [1e30, -1e30, 1e30, -1e30, 1e30, -1e30]
        for poly in polys:
            grow(whole, poly)
        zmin, zmax = whole[4], whole[5]
        boxes = [whole]
        if zmax - zmin > 2.0 * MIN_HALF * LAYERS:
            lstep = (zmax - zmin) / LAYERS
            layers = [None] * LAYERS
            for poly in polys:
                pzmin = min(p[2] for p in poly)
                pzmax = max(p[2] for p in poly)
                l0 = min(LAYERS - 1, max(0, int((pzmin - zmin) / lstep)))
                l1 = min(LAYERS - 1, max(0, int((pzmax - zmin) / lstep)))
                for li in range(l0, l1 + 1):
                    z0 = zmin + li * lstep
                    z1 = z0 + lstep
                    part = poly
                    if pzmin < z0:
                        part = clip_axis(part, 2, z0, True)
                    if pzmax > z1 and part:
                        part = clip_axis(part, 2, z1, False)
                    if not part:
                        continue
                    if layers[li] is None:
                        layers[li] = [1e30, -1e30, 1e30, -1e30, 1e30, -1e30]
                    grow(layers[li], part)
            boxes = stack(layers, 0, LAYERS, MAX_STACK)
        per_slab.append(boxes)
    if not any(per_slab):
        return None

    # Merge a slab's box into the box before it when the two together waste little space, so a uniform stretch of
    #    hull becomes one long box while a tapering bow stays stepped. Never across a real gap in the hull.
    done = []
    open_boxes = []
    for boxes in per_slab:
        next_open = []
        for bx in boxes:
            pick = None
            for ob in open_boxes:
                if bx[0] - ob[1] > 0.5:
                    continue
                u = union(ob, bx)
                waste = volume(u) - volume(ob) - volume(bx)
                if waste <= MERGE_WASTE * min(volume(ob), volume(bx)) and (pick is None or waste < pick[0]):
                    pick = (waste, ob, u)
            if pick is not None:
                open_boxes.remove(pick[1])
                next_open.append(pick[2])
            else:
                next_open.append(bx)
        done.extend(open_boxes)      # boxes nothing continued
        open_boxes = next_open
    done.extend(open_boxes)
    done.sort(key=lambda m: (m[0], m[4]))

    out = []
    for (xmin, xmax, ymin, ymax, zmin, zmax) in done:
        hx = max(MIN_HALF, (xmax - xmin) * 0.5)
        hy = max(MIN_HALF, (ymax - ymin) * 0.5)
        hz = max(MIN_HALF, (zmax - zmin) * 0.5)
        out.append({
            "center": {"x": round((xmin + xmax) * 0.5, 2), "y": round((ymin + ymax) * 0.5, 2), "z": round((zmin + zmax) * 0.5, 2)},
            "halfExtent": {"x": round(hx, 2), "y": round(hy, 2), "z": round(hz, 2)},
        })
    return out


def main():
    swhero = load_json(os.path.join(DATA, "visualsets", "visualset.swhero.json"))
    by_key = {}
    for e in swhero["entries"]:
        by_key[e["visualKey"]] = e

    ships_dir = os.path.join(DATA, "ships")
    result = {}
    for fn in sorted(os.listdir(ships_dir)):
        if not fn.endswith(".json"):
            continue
        ship = load_json(os.path.join(ships_dir, fn))
        sid = ship.get("id", "")
        if any(sid.startswith(p) for p in SMALL) or sid in EXCLUDE:
            continue
        vk = ship.get("visualKey", "")
        entry = by_key.get(vk)
        if not entry or not entry.get("mesh"):
            continue
        mesh_path = entry["mesh"].split(".")[0]  # package path
        if not unreal.EditorAssetLibrary.does_asset_exist(mesh_path):
            unreal.log_warning("SUI: no mesh for %s (%s)" % (sid, mesh_path))
            continue
        sm = unreal.load_asset(mesh_path)
        yaw = float(entry.get("rotationCorrection", {}).get("yaw", 0.0))
        scale = float(entry.get("manualScaleMultiplier", 1) or 1)
        length = float(ship.get("lengthMeters", 100.0))
        boxes = gen_boxes(sm, yaw, length, scale)
        if boxes:
            result[sid] = boxes
            unreal.log("SUI: %-32s -> %d boxes (len=%.0f yaw=%.0f)" % (sid, len(boxes), length, yaw))
        else:
            unreal.log_warning("SUI: %s produced no boxes" % sid)

    with open(OUT, "w", encoding="utf-8") as f:
        json.dump(result, f, indent="\t")
    unreal.log("SUI: wrote %d proxies to %s" % (len(result), OUT))


main()
