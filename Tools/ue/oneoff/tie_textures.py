import unreal
BASE = "/Game/ThirdParty/SW/Pilots/TIEPilot"
SRC = r"E:\installs\character_models\SWS_TIEPilotClassic\Assets\Textures"
EAL = unreal.EditorAssetLibrary
AT = unreal.AssetToolsHelpers.get_asset_tools()
MEL = unreal.MaterialEditingLibrary

# slot name to source texture file, the _C colour maps
PARTS = {
    "Torso":    "Cha_Emp_Torso_Classic_C.png",
    "Helmet":   "Cha_Emp_Helmet_Classic_T01_C.png",
    "Legs":     "Cha_Emp_Legs_Classic_C.png",
    "Gloves":   "Cha_Emp_Gloves_Classic_C.png",
    "Breather": "Cha_Emp_Breather_Classic_C.png",
}

# Import the textures
import os
tasks = []
for slot, fn in PARTS.items():
    t = unreal.AssetImportTask()
    t.filename = os.path.join(SRC, fn)
    t.destination_path = BASE
    t.automated = True
    t.replace_existing = True
    t.save = True
    tasks.append(t)
AT.import_asset_tasks(tasks)

tex_for = {}
for slot, fn in PARTS.items():
    name = os.path.splitext(fn)[0]
    p = "%s/%s" % (BASE, name)
    tex_for[slot] = p
    unreal.log("SUI: tex %s exists=%s" % (p, EAL.does_asset_exist(p)))

# Then try to build a material per part, texture to base color, and VERIFY it's not blank
mat_for = {}
for slot in PARTS:
    mpath = "%s/M_TIE_%s" % (BASE, slot)
    if EAL.does_asset_exist(mpath): EAL.delete_asset(mpath)
    mat = AT.create_asset("M_TIE_%s" % slot, BASE, unreal.Material, unreal.MaterialFactoryNew())
    tex = unreal.load_asset(tex_for[slot])
    try:
        ts = MEL.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -350, 0)
        ts.set_editor_property("texture", tex)
        MEL.connect_material_property(ts, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
        MEL.recompile_material(mat)
    except Exception as e:
        unreal.log_error("SUI: mat build %s -> %s" % (slot, e))
    EAL.save_asset(mat.get_path_name())
    n = MEL.get_num_material_expressions(mat)
    unreal.log("SUI: M_TIE_%s expressions=%d" % (slot, n))
    mat_for[slot] = (mpath if n > 0 else None)

ok = all(v for v in mat_for.values())
unreal.log("SUI: all materials valid = %s" % ok)

# Assign to the mesh slots ONLY if the materials are real, not blank
sk = unreal.load_asset("%s/SK_TIEPilot" % BASE)
old = sk.get_editor_property("materials")
new = []
for m in old:
    name = str(m.get_editor_property("material_slot_name"))
    sm = unreal.SkeletalMaterial()
    sm.set_editor_property("material_slot_name", m.get_editor_property("material_slot_name"))
    mi = unreal.load_asset(mat_for[name]) if mat_for.get(name) else m.get_editor_property("material_interface")
    sm.set_editor_property("material_interface", mi)
    new.append(sm)
sk.set_editor_property("materials", new)
EAL.save_asset(sk.get_path_name())
for m in sk.get_editor_property("materials"):
    mi = m.get_editor_property("material_interface")
    unreal.log("SUI: slot %s -> %s" % (m.get_editor_property("material_slot_name"), mi.get_name() if mi else "None"))
unreal.log("SUI: tie textures/materials done (ok=%s)" % ok)
