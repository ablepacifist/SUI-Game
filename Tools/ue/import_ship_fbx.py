r"""Import converted ship FBX from E:\installs\SUI_FBX\*.fbx into the project as Static Meshes.

Run headless, editor closed:  .\Tools\run_editor_python.ps1 Tools\ue\import_ship_fbx.py

Each SW_<name>.fbx to /Game/ThirdParty/SW/SM_<name>, one combined static mesh with its materials and textures.
The ship stays greybox until a visualset entry points its visualKey at the mesh, Content/SUI/Data/visualsets.
Idempotent: replace_existing=True. Set SUI_FBX_DIR to override the source folder.
"""
import os
import glob
import unreal

SRC = os.environ.get("SUI_FBX_DIR", r"E:\installs\SUI_FBX")
DEST = "/Game/ThirdParty/SW"


def make_task(fbx):
    name = "SM_" + os.path.splitext(os.path.basename(fbx))[0].replace("SW_", "")
    task = unreal.AssetImportTask()
    task.filename = fbx
    task.destination_path = DEST
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True

    opts = unreal.FbxImportUI()
    opts.import_mesh = True
    opts.import_as_skeletal = False
    opts.import_materials = True
    opts.import_textures = True
    opts.set_editor_property("mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
    smd = opts.static_mesh_import_data
    smd.set_editor_property("combine_meshes", True)
    smd.set_editor_property("generate_lightmap_u_vs", True)
    smd.set_editor_property("auto_generate_collision", False)
    task.options = opts
    return name, task


def main():
    # Windows is case-insensitive, so *.fbx and *.FBX match the same files. Dedupe by lowercased path.
    seen = {}
    for f in glob.glob(os.path.join(SRC, "*.fbx")) + glob.glob(os.path.join(SRC, "*.FBX")):
        seen.setdefault(os.path.normcase(os.path.abspath(f)), f)
    fbxs = sorted(seen.values())
    if not fbxs:
        unreal.log_error("SUI: no FBX found in %s" % SRC)
        return
    tasks = []
    names = []
    for fbx in fbxs:
        name, task = make_task(fbx)
        names.append(name)
        tasks.append(task)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)

    EAL = unreal.EditorAssetLibrary
    for name in names:
        path = "%s/%s" % (DEST, name)
        if EAL.does_asset_exist(path):
            sm = unreal.load_asset(path)
            try:
                b = sm.get_bounding_box()
                size = b.max - b.min
                nmat = len(sm.static_materials) if hasattr(sm, "static_materials") else -1
                unreal.log("SUI: imported %s  size(cm)=(%.0f,%.0f,%.0f)  materials=%d"
                           % (path, size.x, size.y, size.z, nmat))
            except Exception as e:
                unreal.log("SUI: imported %s (stats failed: %s)" % (path, e))
        else:
            unreal.log_error("SUI: FAILED to import %s" % path)
    unreal.log("SUI: import_ship_fbx done (%d assets)" % len(names))


main()
