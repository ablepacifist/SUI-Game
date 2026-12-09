"""Rename the imported Blaster mesh to SM_Blaster, assign M_Blaster, report size. Editor CLOSED."""
import unreal

DEST = "/Game/ThirdParty/SW/Weapons"
NEW = DEST + "/SM_Blaster"

mesh = None
src = None
if not unreal.EditorAssetLibrary.does_asset_exist(NEW):
    for a in unreal.EditorAssetLibrary.list_assets(DEST, recursive=False, include_folder=False):
        base = a.split(".")[0]
        short = base.rsplit("/", 1)[-1]
        if "aster" in short.lower() and not short.startswith("SM_") and not short.startswith("M_"):
            o = unreal.load_asset(base)
            if isinstance(o, unreal.StaticMesh):
                src = base
                print("found imported mesh:", base)
                break
    if src:
        unreal.EditorAssetLibrary.rename_asset(src, NEW)

mesh = unreal.load_object(None, NEW + ".SM_Blaster")
mat = unreal.load_object(None, DEST + "/M_Blaster.M_Blaster")
if mesh and mat:
    mesh.set_material(0, mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mesh)
    bb = mesh.get_bounding_box()
    sz = unreal.Vector(bb.max.x - bb.min.x, bb.max.y - bb.min.y, bb.max.z - bb.min.z)
    print("MESH SM_Blaster size cm = (%.2f, %.2f, %.2f)  longest=%s" % (
        sz.x, sz.y, sz.z, max([('X', sz.x), ('Y', sz.y), ('Z', sz.z)], key=lambda t: t[1])[0]))
    print("OK material assigned")
else:
    print("FAIL mesh=%s mat=%s" % (mesh, mat))
print("DONE")
