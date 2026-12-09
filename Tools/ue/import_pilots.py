r"""Import the re-rigged SW pilots, one per faction, and their clips.

Run headless:  .\Tools\run_editor_python.ps1 Tools\ue\import_pilots.py
Optional env SUI_PILOT=xwing|tie to do just one - default: both.

Source packs - from Mixamo. Character and clips on the same mixamorig skeleton:
  E:\installs\character_models\animation\rebel pilot\Pro Rifle Pack\xwing_pilot.fbx   - char, With Skin
  E:\installs\character_models\animation\imperiel tie fighter\Pro Rifle Pack\tie_pilot.fbx
  + motion-only clips in the same folder.
Produces /Game/ThirdParty/SW/Pilots/<Key>/SK_<Key> with its _Skeleton, and A_<Key>_{Idle,Walk,Run,Fire,Death}.
"""
import os, unreal

EAL = unreal.EditorAssetLibrary
IM = unreal.InterchangeManager.get_interchange_manager_scripted()
TMP = "/Game/SUI/_tmp"
BASE = r"E:\installs\character_models\animation"

PILOTS = {
    "XWingPilot": {
        "dir": os.path.join(BASE, "rebel pilot", "Pro Rifle Pack"),
        "char": "xwing_pilot.fbx",
        # Mesh with 6 slots, Torso/Helmet/Visor/Legs/Gloves/Head, matched to the original SWBF2 model.
        # Clips bind by bone name.
        "char_path": r"E:\installs\pilot_rematerialize\xwing_pilot_mat.fbx",
    },
    "TIEPilot": {
        "dir": os.path.join(BASE, "imperiel tie fighter", "Pro Rifle Pack"),
        "char": "tie_pilot.fbx",
        # Re-materialised mesh: 5 per-part slots, Torso/Helmet/Legs/Gloves/Breather,
        # matched to the original SWS_TIEPilotClassic parts. Rig/weights preserved.
        "char_path": r"E:\installs\pilot_rematerialize\tie_pilot_mat.fbx",
    },
}
# state to clip filename - Pro Rifle Pack has no dedicated 'fire', so Fire uses the aiming stance
CLIPS = [("Idle", "idle.fbx"), ("Walk", "walk forward.fbx"), ("Run", "run forward.fbx"),
         ("Fire", "idle aiming.fbx"), ("Death", "death from the front.fbx")]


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


def lock_root(anim_path):
    """Pin the clip's root to the ref pose each frame: no root-motion drift, walk-ahead, and no
    end-of-loop snap-back. The sim owns the body position. The clip only cycles the legs/arms."""
    a = unreal.load_asset(anim_path)
    if not a:
        unreal.log_error("SUI: lock_root could not load %s" % anim_path); return
    try:
        a.set_editor_property("enable_root_motion", False)
    except Exception: pass
    try:
        a.set_editor_property("force_root_lock", True)
    except Exception: pass
    try:
        a.set_editor_property("root_motion_root_lock", unreal.RootMotionRootLock.ANIM_FIRST_FRAME)
    except Exception: pass
    unreal.EditorAssetLibrary.save_asset(anim_path)


def do_import(fbx, dest, pipe_path):
    src = unreal.InterchangeManager.create_source_data(fbx)
    params = unreal.ImportAssetParameters()
    params.is_automated = True
    params.override_pipelines = [pipe_path]
    IM.import_asset(dest, src, params)


def run_pilot(key, cfg):
    dest = "/Game/ThirdParty/SW/Pilots/%s" % key
    # wipe prior
    if EAL.does_directory_exist(dest):
        for a in EAL.list_assets(dest, recursive=True, include_folder=False):
            if EAL.find_asset_data(a).asset_class_path.asset_name in ("SkeletalMesh","Skeleton","PhysicsAsset","AnimSequence"):
                try: EAL.delete_asset(a)
                except Exception: pass

    char = cfg.get("char_path") or os.path.join(cfg["dir"], cfg["char"])
    if not os.path.exists(char):
        unreal.log_error("SUI: missing char %s" % char); return
    # Character to skeletal mesh + skeleton
    do_import(char, dest, pipeline("PL_PMesh", import_mesh=True))
    EAL.save_directory(dest, only_if_is_dirty=False, recursive=False)
    base = os.path.splitext(cfg["char"])[0]  # xwing_pilot
    sm = sk = None
    for a in EAL.list_assets(dest, recursive=False, include_folder=False):
        cls = EAL.find_asset_data(a).asset_class_path.asset_name
        if cls == "SkeletalMesh": sm = a
        elif cls == "Skeleton": sk = a
    if not sm or not sk:
        unreal.log_error("SUI: %s mesh/skeleton missing (%s/%s)" % (key, sm, sk)); return
    if sm.split("/")[-1].split(".")[0] != "SK_"+key:
        EAL.rename_asset(sm, "%s/SK_%s" % (dest, key)); sm = "%s/SK_%s" % (dest, key)
    if sk.split("/")[-1].split(".")[0] != "SK_%s_Skeleton" % key:
        EAL.rename_asset(sk, "%s/SK_%s_Skeleton" % (dest, key)); sk = "%s/SK_%s_Skeleton" % (dest, key)
    EAL.save_directory(dest, only_if_is_dirty=False, recursive=False)
    skel = unreal.load_asset(sk)
    unreal.log("SUI: %s mesh=%s skel=%s" % (key, sm, sk))
    # delete the char's own baked anim, keep only our named ones
    for a in EAL.list_assets(dest, recursive=False, include_folder=False):
        if EAL.find_asset_data(a).asset_class_path.asset_name == "AnimSequence":
            try: EAL.delete_asset(a)
            except Exception: pass

    # Clips to anim-only against the matching mixamorig skeleton
    made = 0
    for state, fname in CLIPS:
        fbx = os.path.join(cfg["dir"], fname)
        if not os.path.exists(fbx):
            unreal.log_error("SUI: missing clip %s" % fbx); continue
        before = set(EAL.list_assets(dest, recursive=False, include_folder=False))
        do_import(fbx, dest, pipeline("PL_PAnim", import_mesh=False, skeleton=skel))
        EAL.save_directory(dest, only_if_is_dirty=False, recursive=False)
        new = [a for a in EAL.list_assets(dest, recursive=False, include_folder=False)
               if a not in before and EAL.find_asset_data(a).asset_class_path.asset_name == "AnimSequence"]
        if new:
            path = "%s/A_%s_%s" % (dest, key, state)
            EAL.rename_asset(new[0], path)
            lock_root(path)   # keep the clip in place. The sim moves the body, no walk-ahead / snap-back
            made += 1
        else:
            unreal.log_error("SUI: NO anim for %s %s (motion-only rejected?)" % (key, state))
    EAL.save_directory(dest, only_if_is_dirty=False, recursive=True)
    unreal.log("SUI: %s DONE anims=%d" % (key, made))


which = os.environ.get("SUI_PILOT", "").strip().lower()
for key, cfg in PILOTS.items():
    if which and which not in key.lower():
        continue
    run_pilot(key, cfg)
unreal.log("SUI: import_pilots complete")
