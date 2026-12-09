r"""Extract a ship's real turret mount positions + hull-surface normals from its .alo, in the ship-local metre
frame the game uses.

Frame: this must match ASuiUnitActor::BindVisual exactly. BindVisual places the hull mesh by its MODEL ORIGIN
- rotate by rotationCorrection, scale by lengthMeters/orientedLength - and does NOT centre on bounds. So here we
apply the same yaw and scale and do NOT subtract the bounds centre. Subtracting it was the "guns float outside
the ISD" bug: the ISD's bounds centre sits ~68 m above its origin because of the tall command tower.

Mounts come from the model's weapon-hardpoint bones, in all the EaW/TR conventions: <side>_NN+_FP [ISD], hp_turret_NN
[Venator], FP_<side>_NN [Dreadnought], HP_<loc>_Bone [Acclamator], HP01.. [MC90], Muzzle/Turbo/Ion [CR90/MC80b].
Each mount also gets the hull SURFACE NORMAL at that point, closest face on the real mesh, so the turret can be
tilted flush to the hull instead of all standing upright. Ships whose model exposes no weapon bones fall back to
sampling the real dorsal surface - so those turrets sit on the hull too, not floating.

Runs inside Blender:
  blender --background --factory-startup --python extract_turret_mounts.py -- <in.alo> <addon_parent> <lengthM> <yawDeg>
"""
import bpy, sys, os, re, json, math, traceback
from mathutils import Vector
from mathutils.bvhtree import BVHTree

def log(m): print("SUI_TUR: " + m, flush=True)

MARKER = re.compile(r"^(hp|fp)_turret_\d+$", re.I)
SKIP = re.compile(r"(damage|target|attach|engine|hangar|booster|sensor|shield|stealth|_mesh$|emit|spawn|smoke|^pptw|dummy|^root$)", re.I)

def is_skip(n): return bool(SKIP.search(n))

def norm_tok(n):
    n = re.sub(r"_bone$", "", n, flags=re.I)
    n = re.sub(r"_FP_?\d+$", "", n, flags=re.I)
    n = re.sub(r"^(HP|FP)[_\-]?", "", n, flags=re.I)
    n = re.sub(r"_\d+$", "", n)
    return re.sub(r"[^a-z0-9]", "", n.lower())

def main():
    a = sys.argv[sys.argv.index("--")+1:]
    alo, addon, lengthM, yawDeg = a[0], a[1], float(a[2]), float(a[3])
    if addon not in sys.path: sys.path.insert(0, addon)
    import io_alamo_tools; io_alamo_tools.register()
    bpy.ops.object.select_all(action='SELECT'); bpy.ops.object.delete()
    getattr(bpy.ops, "import").alo(filepath=alo, importAnimations=False)

    yaw = math.radians(yawDeg); c, s = math.cos(yaw), math.sin(yaw)
    def orient(x, y, z): return Vector((x*c - y*s, x*s + y*c, z))  # yaw about Z to X = length, Y = width, Z = height

    # Oriented mesh, verts and faces, for bounds, scale, and surface-normal queries. Same visible-mesh set the FBX
    # export used, use_visible=True.
    verts = []; faces = []
    for o in bpy.data.objects:
        if o.type == 'MESH' and o.visible_get() and o.data:
            base = len(verts)
            mw = o.matrix_world
            for v in o.data.vertices:
                w = mw @ v.co
                verts.append(orient(w.x, w.y, w.z))
            for p in o.data.polygons:
                faces.append(tuple(base + i for i in p.vertices))
    if not verts:
        log("FAIL no visible mesh verts"); return
    xs = [v.x for v in verts]
    minx, maxx = min(xs), max(xs); sizex = maxx - minx
    if sizex < 1e-3: log("FAIL zero length"); return
    scale = lengthM / sizex
    bvh = BVHTree.FromPolygons(verts, faces)

    _top = max(v.z for v in verts) + 50.0

    def up_norm(n):
        n = n.normalized()
        if n.z < 0: n = -n
        return n if n.z >= 0.35 else Vector((0, 0, 1))   # avoid side-wall normals toppling the turret

    def snap_to_hull(x, y):
        """Snap a mount at horizontal - x,y - DOWN onto the top hull surface, returning - pos_metres, normal.
        The weapon bones sit above the hull, EaW puts them at firing height. This plants the turret on the deck.
        """
        hit = bvh.ray_cast(Vector((x, y, _top)), Vector((0, 0, -1)))
        if hit[0] is not None and hit[1] is not None:
            return hit[0] * scale, up_norm(hit[1])
        loc, nrm, idx, dist = bvh.find_nearest(Vector((x, y, 0.0)))   # XY off the hull footprint
        if loc is not None:
            return loc * scale, up_norm(nrm)
        return None

    def gpos(h):                       # world bone head to oriented, scaled to metres, NO centering
        return orient(h.x, h.y, h.z) * scale

    heads = {}
    for o in bpy.data.objects:
        if o.type != 'ARMATURE': continue
        for b in o.data.bones:
            heads[b.name] = o.matrix_world @ b.head_local
    names = list(heads)

    def is_fp(n):
        if is_skip(n): return False
        return bool(re.match(r"^FP[_\-]", n, re.I) or re.search(r"_FP_?\d+$", n, re.I))

    def is_marker(n):
        if is_skip(n): return False
        if re.match(r"^HP_E($|[_\-])", n, re.I): return False
        if MARKER.match(n): return True
        if re.match(r"^HP\d+$", n, re.I): return True
        if re.match(r"^HP[_\-].+", n, re.I): return True
        if re.match(r"^(muzzle|turbo|ion|laser|quad|flak)\w*", n, re.I): return True
        return False

    fp_names = [n for n in names if is_fp(n)]
    markers = [n for n in names if is_marker(n)]
    if markers:
        mount_names, style = markers, "marker"
    else:
        bases = [n for n in names if not is_skip(n)
                 and any(re.match(r"^" + re.escape(n) + r"_FP_?\d+$", o, re.I) for o in names)]
        mount_names, style = (bases, "suffixbase") if bases else (fp_names, "firepoints")

    raw = []   # - pos_metres Vector, normal Vector
    if mount_names:
        for m in mount_names:
            oriented_head = orient(heads[m].x, heads[m].y, heads[m].z)   # unscaled
            snapped = snap_to_hull(oriented_head.x, oriented_head.y)      # drop onto the deck below the gun
            if snapped is not None:
                raw.append(snapped)
    else:
        # No weapon bones - for example MC40a, Carrack: sample the real dorsal surface along the hull length.
        ys = [v.y for v in verts]; halfw = (max(ys) - min(ys)) * 0.5
        for i in range(9):
            x = minx + sizex * (i + 0.5) / 9.0
            for sy in (0.0, 0.45, -0.45):
                snapped = snap_to_hull(x, halfw * 2 * sy)
                if snapped is not None:
                    raw.append(snapped)
        style = "dorsal-mesh"

    # dedupe near-identical positions
    uniq = []
    for pos, nrm in raw:
        if not any((pos - u[0]).length < 1.5 for u in uniq):
            uniq.append((pos, nrm))
    uniq.sort(key=lambda pn: (pn[0].x, pn[0].y))

    out = []
    for pos, nrm in uniq:
        out.append({"x": round(pos.x, 2), "y": round(pos.y, 2), "z": round(pos.z, 2),
                    "nx": round(nrm.x, 3), "ny": round(nrm.y, 3), "nz": round(nrm.z, 3)})
    log("count=%d style=%s (len=%.0f yaw=%.0f scale=%.3f)" % (len(out), style, lengthM, yawDeg, scale))
    print("MOUNTS_JSON:" + json.dumps(out), flush=True)

try: main()
except Exception: log("FAIL\n"+traceback.format_exc())
