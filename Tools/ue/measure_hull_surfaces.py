r"""Measure each big ship's real hull surface from its model, for placing things ON the model - hangar bays, guns.

For every non-small ship with a mesh it writes, in the exact ship-local metre frame the sim uses - X bow, Y starboard,
Z up. Same yaw correction + auto-fit as gen_collision_proxies.py:
  - "bottom" / "top": the lowest / highest hull height in each CELL x CELL metre column, null where there is no hull,
  - "sections": each material section's name and bounding box, a model's hangar lights are usually their own section.
Output: Saved/hull_surfaces.json. Read by Tools/place_hangar_bays.py.

Run headless, editor closed:  .\Tools\run_editor_python.ps1 Tools\ue\measure_hull_surfaces.py
"""
import json
import math
import os
import unreal

DATA = r"E:\Unreal\SUIGame\Content\SUI\Data"
OUT = r"E:\Unreal\SUIGame\Saved\hull_surfaces.json"
CELL = 5.0
SMALL = ("ship.fighter.", "ship.bomber.", "ship.interceptor.", "ship.transport.")
PML = unreal.ProceduralMeshLibrary


def load_json(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def measure(sm, yaw_deg, length_m, manual_scale):
    try:
        nsec = sm.get_num_sections(0)
    except Exception:
        nsec = len(sm.get_editor_property("static_materials"))
    mats = sm.get_editor_property("static_materials")
    yaw = math.radians(yaw_deg)
    c, s = math.cos(yaw), math.sin(yaw)
    rot = lambda v: (v.x * c - v.y * s, v.x * s + v.y * c, v.z)
    secs = []
    allpts = []
    for si in range(nsec):
        try:
            verts, tris, _n, _uv, _t = PML.get_section_from_static_mesh(sm, 0, si)
        except Exception as e:
            unreal.log_warning("SUI: section %d read failed: %s" % (si, e))
            continue
        pts = [rot(v) for v in verts]
        name = ""
        try:
            name = str(mats[si].get_editor_property("material_slot_name")) if si < len(mats) else ""
            mi = mats[si].get_editor_property("material_interface") if si < len(mats) else None
            if mi:
                name = name + "|" + mi.get_name()
        except Exception:
            pass
        secs.append((name, pts, list(tris)))
        allpts.extend(pts)
    if not allpts:
        return None
    xs = [p[0] for p in allpts]
    minx, maxx = min(xs), max(xs)
    cx = (minx + maxx) * 0.5
    cy = (min(p[1] for p in allpts) + max(p[1] for p in allpts)) * 0.5
    cz = (min(p[2] for p in allpts) + max(p[2] for p in allpts)) * 0.5
    scale = (length_m / (maxx - minx)) * manual_scale
    fit = lambda p: ((p[0] - cx) * scale, (p[1] - cy) * scale, (p[2] - cz) * scale)

    half_len = length_m * 0.5
    half_w = max(abs((p[1] - cy) * scale) for p in allpts)
    nx = int(math.ceil(length_m / CELL))
    ny = int(math.ceil(2 * half_w / CELL))
    bottom = [[None] * ny for _ in range(nx)]
    top = [[None] * ny for _ in range(nx)]

    def splat(p):
        ix = min(nx - 1, max(0, int((p[0] + half_len) / CELL)))
        iy = min(ny - 1, max(0, int((p[1] + half_w) / CELL)))
        b = bottom[ix][iy]
        if b is None or p[2] < b:
            bottom[ix][iy] = round(p[2], 1)
        t = top[ix][iy]
        if t is None or p[2] > t:
            top[ix][iy] = round(p[2], 1)

    out_secs = []
    for (name, pts, tris) in secs:
        fp = [fit(p) for p in pts]
        if not fp:
            continue
        out_secs.append({
            "name": name, "tris": len(tris) // 3,
            "min": [round(min(p[k] for p in fp), 1) for k in range(3)],
            "max": [round(max(p[k] for p in fp), 1) for k in range(3)],
        })
        # Sample every triangle densely enough that no cell it covers is missed.
        for i in range(0, len(tris) - 2, 3):
            a, b, d = fp[tris[i]], fp[tris[i + 1]], fp[tris[i + 2]]
            span = max(abs(a[0] - b[0]), abs(a[1] - b[1]), abs(a[0] - d[0]), abs(a[1] - d[1]), abs(b[0] - d[0]), abs(b[1] - d[1]))
            n = max(1, int(span / (CELL * 0.5)) + 1)
            for u in range(n + 1):
                for v in range(n + 1 - u):
                    fu, fv = u / n, v / n
                    fw = 1.0 - fu - fv
                    splat((a[0] * fw + b[0] * fu + d[0] * fv, a[1] * fw + b[1] * fu + d[1] * fv, a[2] * fw + b[2] * fu + d[2] * fv))
    return {"cell": CELL, "halfLength": half_len, "halfWidth": round(half_w, 2), "bottom": bottom, "top": top, "sections": out_secs}


def main():
    swhero = load_json(os.path.join(DATA, "visualsets", "visualset.swhero.json"))
    by_key = {e["visualKey"]: e for e in swhero["entries"]}
    result = {}
    ships_dir = os.path.join(DATA, "ships")
    for fn in sorted(os.listdir(ships_dir)):
        if not fn.endswith(".json"):
            continue
        ship = load_json(os.path.join(ships_dir, fn))
        sid = ship.get("id", "")
        if any(sid.startswith(p) for p in SMALL):
            continue
        entry = by_key.get(ship.get("visualKey", ""))
        if not entry or not entry.get("mesh"):
            continue
        mesh_path = entry["mesh"].split(".")[0]
        if not unreal.EditorAssetLibrary.does_asset_exist(mesh_path):
            continue
        sm = unreal.load_asset(mesh_path)
        m = measure(sm, float(entry.get("rotationCorrection", {}).get("yaw", 0.0)), float(ship.get("lengthMeters", 100.0)),
                    float(entry.get("manualScaleMultiplier", 1) or 1))
        if m:
            result[sid] = m
            unreal.log("SUI: measured %-30s %d sections" % (sid, len(m["sections"])))
    with open(OUT, "w", encoding="utf-8") as f:
        json.dump(result, f)
    unreal.log("SUI: wrote %d hull surfaces to %s" % (len(result), OUT))


main()
