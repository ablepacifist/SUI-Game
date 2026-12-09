r"""Import the Stormtrooper skeletal mesh and its Mixamo clips.

Run headless, editor closed:  .\Tools\run_editor_python.ps1 Tools\ue\import_troops.py

Sources - Blender 4.2 exports, prefix stripped, 30 fps:
  SK_Stormtrooper.fbx          to /Game/ThirdParty/SW/Troops/SK_Stormtrooper and its _Skeleton
  A_Trooper_{Idle,Walk,Run,Fire,Death}.fbx, mesh+1 action each, to AnimSequences on that skeleton

Each clip FBX carries the skinned mesh, so Interchange will read it, but is imported with
import_only_animations=True, so only the AnimSequence is produced, bound to SK_Stormtrooper_Skeleton.
Wipes the Troops folder first, clearing the old broken BF2 clone and earlier attempts. Idempotent.
"""
import os
import glob
import unreal

SRCDIR = r"E:\installs\SUI_TROOPS_CLEAN"
MESH = os.path.join(SRCDIR, "SK_Stormtrooper.fbx")
DEST = "/Game/ThirdParty/SW/Troops"
TMP = "/Game/SUI/_tmp"
EAL = unreal.EditorAssetLibrary
IM = unreal.InterchangeManager.get_interchange_manager_scripted()


def cleanup():
    if not EAL.does_directory_exist(DEST):
        return
    for a in EAL.list_assets(DEST, recursive=True, include_folder=False):
        if EAL.find_asset_data(a).asset_class_path.asset_name in (
                "SkeletalMesh", "Skeleton", "PhysicsAsset", "AnimSequence"):
            try:
                EAL.delete_asset(a)
            except Exception as e:
                # orphaned anims, skeleton already gone, can't load. Force-delete the package
                try:
                    unreal.AssetToolsHelpers.get_asset_tools().delete_assets_by_path(a)
                except Exception:
                    unreal.log_warning("SUI: could not delete %s (%s)" % (a, e))


def pipeline(name, import_mesh, skeleton=None):
    dst = "%s/%s" % (TMP, name)
    if EAL.does_asset_exist(dst):
        EAL.delete_asset(dst)
    p = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, TMP, unreal.InterchangeGenericAssetsPipeline, None)
    mp = p.get_editor_property("mesh_pipeline")
    cs = p.get_editor_property("common_skeletal_meshes_and_animations_properties")
    mp.set_editor_property("import_static_meshes", False)
    mp.set_editor_property("import_skeletal_meshes", import_mesh)
    if import_mesh:
        mp.set_editor_property("import_morph_targets", False)
    else:
        cs.set_editor_property("import_only_animations", True)
    if skeleton:
        cs.set_editor_property("skeleton", skeleton)
    EAL.save_asset(p.get_path_name())
    return unreal.SoftObjectPath(p.get_path_name())


def do_import(fbx, dest, pipe_path):
    src = unreal.InterchangeManager.create_source_data(fbx)
    params = unreal.ImportAssetParameters()
    params.is_automated = True
    params.override_pipelines = [pipe_path]
    IM.import_asset(dest, src, params)


def find_one(folder, cls, before=None):
    out = []
    for a in EAL.list_assets(folder, recursive=False, include_folder=False):
        if EAL.find_asset_data(a).asset_class_path.asset_name == cls:
            if before is None or a not in before:
                out.append(a)
    return out


def P(name):
    return "%s/%s" % (DEST, name)


def rm(name):
    if EAL.does_asset_exist(P(name)):
        try: EAL.delete_asset(P(name))
        except Exception as e: unreal.log_warning("SUI: couldn't delete %s (%s)" % (name, e))


def main():
    cleanup()
    clips = sorted(glob.glob(os.path.join(SRCDIR, "A_Trooper_*.fbx")),
                   key=lambda p: (("Idle" not in p), p))  # Idle first = the mesh/skeleton source
    if not clips:
        unreal.log_error("SUI: no A_Trooper_*.fbx in %s" % SRCDIR); return

    # Interchange names assets after the FBX base: <base>, <base>_Skeleton, <base>_Anim, <base>_PhysicsAsset.
    # First clip to the shared skeletal mesh + skeleton + its anim, from ONE file, bind pose matches all clips.
    base0 = os.path.splitext(os.path.basename(clips[0]))[0]  # A_Trooper_Idle
    do_import(clips[0], DEST, pipeline("PL_Full", import_mesh=True, skeleton=None))
    EAL.save_directory(DEST, only_if_is_dirty=False, recursive=False)
    if not EAL.does_asset_exist(P(base0)) or not EAL.does_asset_exist(P(base0 + "_Skeleton")):
        unreal.log_error("SUI: first import missing mesh/skeleton for %s" % base0); return
    rm(base0 + "_PhysicsAsset")
    EAL.rename_asset(P(base0), P("SK_Stormtrooper"))          # move the mesh off <base0> first...
    EAL.rename_asset(P(base0 + "_Skeleton"), P("SK_Stormtrooper_Skeleton"))
    EAL.rename_asset(P(base0 + "_Anim"), P(base0))            # ...then the anim takes the clean clip name
    EAL.save_directory(DEST, only_if_is_dirty=False, recursive=False)
    skel = unreal.load_asset(P("SK_Stormtrooper_Skeleton"))
    unreal.log("SUI: shared mesh+skeleton from %s" % os.path.basename(clips[0]))

    # Remaining clips to full import BOUND to that skeleton. The identical mesh gives a clean bind with no retarget
    #    spikes. Drop the duplicate mesh/skeleton/physics, keep the anim.
    for fbx in clips[1:]:
        base = os.path.splitext(os.path.basename(fbx))[0]
        do_import(fbx, DEST, pipeline("PL_Full", import_mesh=True, skeleton=skel))
        EAL.save_directory(DEST, only_if_is_dirty=False, recursive=False)
        # drop the duplicate mesh/skeleton/physics this clip made, THEN give the anim the clean name
        rm(base + "_PhysicsAsset")
        rm(base + "_Skeleton")
        rm(base)                       # the duplicate skeletal mesh
        if EAL.does_asset_exist(P(base + "_Anim")):
            EAL.rename_asset(P(base + "_Anim"), P(base))
        else:
            unreal.log_error("SUI: NO anim produced for %s" % base)
    # delete any leftover dup skeletal meshes, clip meshes, that aren't the shared one
    for a in EAL.list_assets(DEST, recursive=False, include_folder=False):
        n = a.split("/")[-1].split(".")[0]
        cls = EAL.find_asset_data(a).asset_class_path.asset_name
        if cls == "SkeletalMesh" and n != "SK_Stormtrooper":
            rm(n)
        if cls == "Skeleton" and n != "SK_Stormtrooper_Skeleton":
            rm(n)
    EAL.save_directory(DEST, only_if_is_dirty=False, recursive=True)

    anims = find_one(DEST, "AnimSequence")
    sms = find_one(DEST, "SkeletalMesh")
    sks = find_one(DEST, "Skeleton")
    unreal.log("SUI: import_troops done  meshes=%s skeletons=%s anims=%d"
               % ([x.split('/')[-1].split('.')[0] for x in sms],
                  [x.split('/')[-1].split('.')[0] for x in sks], len(anims)))
    for a in sorted(anims):
        seq = unreal.load_asset(a)
        try: length = seq.get_editor_property("sequence_length")
        except Exception: length = -1
        unreal.log("   ANIM %s  len=%.2fs" % (a.split('/')[-1].split('.')[0], length))


main()
