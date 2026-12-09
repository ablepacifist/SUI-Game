r"""Dump every bone of an .alo in the game's ship-local metre frame, the same as extract_turret_mounts.py: yaw about Z,
scale to lengthM, NO bounds centring, plus the oriented mesh bounds in metres.
  blender --background --factory-startup --python dump_bones.py -- <in.alo> <addon_parent> <lengthM> <yawDeg> <out.json>
"""
import bpy, sys, json, math, traceback
from mathutils import Vector

def main():
    a = sys.argv[sys.argv.index("--") + 1:]
    alo, addon, lengthM, yawDeg, out = a[0], a[1], float(a[2]), float(a[3]), a[4]
    if addon not in sys.path: sys.path.insert(0, addon)
    import io_alamo_tools; io_alamo_tools.register()
    bpy.ops.object.select_all(action='SELECT'); bpy.ops.object.delete()
    getattr(bpy.ops, "import").alo(filepath=alo, importAnimations=False)
    yaw = math.radians(yawDeg); c, s = math.cos(yaw), math.sin(yaw)
    def orient(v): return Vector((v.x * c - v.y * s, v.x * s + v.y * c, v.z))
    verts = []
    for o in bpy.data.objects:
        if o.type == 'MESH' and o.visible_get() and o.data:
            mw = o.matrix_world
            for v in o.data.vertices: verts.append(orient(mw @ v.co))
    xs = [v.x for v in verts]; ys = [v.y for v in verts]; zs = [v.z for v in verts]
    scale = lengthM / (max(xs) - min(xs))
    bones = []
    for o in bpy.data.objects:
        if o.type != 'ARMATURE': continue
        for b in o.data.bones:
            h = orient(o.matrix_world @ b.head_local) * scale
            # bone's local Y axis is its "direction" in Alamo. Also give the bone's matrix axes, oriented
            m = (o.matrix_world.to_3x3() @ b.matrix_local.to_3x3())
            ax = [orient(Vector((m[0][i], m[1][i], m[2][i]))) for i in range(3)]
            bones.append({"name": b.name, "x": round(h.x, 2), "y": round(h.y, 2), "z": round(h.z, 2),
                          "ax": [[round(v.x, 3), round(v.y, 3), round(v.z, 3)] for v in ax],
                          "parent": b.parent.name if b.parent else ""})
    meshes = sorted({o.name for o in bpy.data.objects if o.type == 'MESH'})
    res = {"alo": alo, "scale": scale,
           "bounds": [[min(xs) * scale, min(ys) * scale, min(zs) * scale], [max(xs) * scale, max(ys) * scale, max(zs) * scale]],
           "bones": bones, "meshes": meshes}
    json.dump(res, open(out, "w"), indent=1)
    print("SUI_BONES: wrote %s (%d bones)" % (out, len(bones)), flush=True)

try: main()
except Exception: print("SUI_BONES: FAIL\n" + traceback.format_exc(), flush=True)
