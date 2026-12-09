r"""Import the trooper blaster FBX files as static meshes and print their bounds and the pilot hand bone.

Run headless:  .\Tools\run_editor_python.ps1 Tools\ue\import_weapons.py

Rebel x_wing pilot to DC-17; Imperial TIE pilot to E-11. Source FBX in E:\installs\more weapons.
Prints each mesh's bounding box, so we know the barrel = long axis, and the pilots' right-hand bone name,
so the weapon can be attached to the hand with the barrel pointing forward.
"""
import os, unreal

EAL = unreal.EditorAssetLibrary
AT = unreal.AssetToolsHelpers.get_asset_tools()
SRC = r"E:\installs\more weapons"
DST = "/Game/ThirdParty/SW/Weapons"

WEAPONS = {"SM_E11": "E-11.fbx", "SM_DC17": "DC-17.fbx"}

tasks = []
for name, fn in WEAPONS.items():
    t = unreal.AssetImportTask()
    t.filename = os.path.join(SRC, fn)
    t.destination_path = DST
    t.destination_name = name
    t.automated = True
    t.replace_existing = True
    t.save = True
    opt = unreal.FbxImportUI()
    opt.import_mesh = True
    opt.import_as_skeletal = False
    opt.import_materials = True
    opt.import_textures = True
    opt.static_mesh_import_data.set_editor_property("combine_meshes", True)
    t.options = opt
    tasks.append(t)
AT.import_asset_tasks(tasks)

for name in WEAPONS:
    p = "%s/%s" % (DST, name)
    a = unreal.load_asset(p)
    if not a:
        unreal.log_error("SUI WEAP missing %s" % p); continue
    bb = a.get_bounding_box()  # FBox in local cm
    mn, mx = bb.min, bb.max
    size = mx - mn
    mats = a.get_editor_property("static_materials")
    unreal.log("SUI WEAP %s size(cm)=(%.1f,%.1f,%.1f) min=(%.1f,%.1f,%.1f) max=(%.1f,%.1f,%.1f) mats=%d" % (
        name, size.x, size.y, size.z, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z, len(mats)))
unreal.log("SUI WEAP import done")
