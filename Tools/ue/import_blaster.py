"""Import the textured 'Blaster' gun, model and PBR textures, and build a material, for the interior troopers.
Run with the editor CLOSED:  Tools/run_editor_python.ps1 Tools/ue/import_blaster.py
"""
import unreal

SRC = r"E:/installs/more weapons"
TEXSRC = SRC + r"/_textures_extracted/Textures"
DEST = "/Game/ThirdParty/SW/Weapons"
TEXDEST = DEST + "/BlasterTex"

tools = unreal.AssetToolsHelpers.get_asset_tools()

def task(filename, dest, options=None):
    t = unreal.AssetImportTask()
    t.filename = filename
    t.destination_path = dest
    t.automated = True
    t.replace_existing = True
    t.save = True
    if options:
        t.options = options
    return t

# --- Static mesh import options ---
ui = unreal.FbxImportUI()
ui.import_mesh = True
ui.import_as_skeletal = False
ui.import_materials = False
ui.import_textures = False
ui.static_mesh_import_data.combine_meshes = True

# --- Textures to import: - file, srgb, compression ---
TEXES = [
    ("Blaster_Base_Color.jpg",     True,  unreal.TextureCompressionSettings.TC_DEFAULT),
    ("Blaster_Metallic.jpg",       False, unreal.TextureCompressionSettings.TC_MASKS),
    ("Blaster_Roughness.jpg",      False, unreal.TextureCompressionSettings.TC_MASKS),
    ("Blaster_Mixed_AO.jpg",       False, unreal.TextureCompressionSettings.TC_MASKS),
    ("Blaster_Normal_DirectX.jpg", False, unreal.TextureCompressionSettings.TC_NORMALMAP),
]

tasks = [task(SRC + "/Baster+FBX.fbx", DEST, ui)]
for fn, _srgb, _comp in TEXES:
    tasks.append(task(TEXSRC + "/" + fn, TEXDEST))
tools.import_asset_tasks(tasks)

# Fix texture settings after import, sRGB / compression, and collect them.
tex_objs = {}
for fn, srgb, comp in TEXES:
    name = fn.rsplit(".", 1)[0]
    path = TEXDEST + "/" + name + "." + name
    t = unreal.load_object(None, path)
    if t:
        t.set_editor_property("srgb", srgb)
        t.set_editor_property("compression_settings", comp)
        unreal.EditorAssetLibrary.save_loaded_asset(t)
        tex_objs[name] = t
        print("TEX ok", name)
    else:
        print("TEX MISSING", path)

# --- Build the material ---
mat = tools.create_asset("M_Blaster", DEST, unreal.Material, unreal.MaterialFactoryNew())
mel = unreal.MaterialEditingLibrary

def sample(tex, y, sampler):
    n = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -500, y)
    n.texture = tex
    n.sampler_type = sampler
    return n

base = sample(tex_objs["Blaster_Base_Color"], -300, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
mel.connect_material_property(base, "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
metal = sample(tex_objs["Blaster_Metallic"], -100, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
mel.connect_material_property(metal, "R", unreal.MaterialProperty.MP_METALLIC)
rough = sample(tex_objs["Blaster_Roughness"], 100, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
mel.connect_material_property(rough, "R", unreal.MaterialProperty.MP_ROUGHNESS)
ao = sample(tex_objs["Blaster_Mixed_AO"], 300, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
mel.connect_material_property(ao, "R", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
nrm = sample(tex_objs["Blaster_Normal_DirectX"], 500, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
mel.connect_material_property(nrm, "RGB", unreal.MaterialProperty.MP_NORMAL)
mel.recompile_material(mat)
unreal.EditorAssetLibrary.save_loaded_asset(mat)
print("MATERIAL ok")

# --- Assign the material to the mesh + report its size ---
mesh = unreal.load_object(None, DEST + "/SM_Blaster.SM_Blaster")
if mesh:
    mesh.set_material(0, mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mesh)
    bb = mesh.get_bounding_box()
    sz = unreal.Vector(bb.max.x - bb.min.x, bb.max.y - bb.min.y, bb.max.z - bb.min.z)
    print("MESH SM_Blaster size cm = (%.2f, %.2f, %.2f)" % (sz.x, sz.y, sz.z))
else:
    print("MESH MISSING SM_Blaster")
print("DONE")
