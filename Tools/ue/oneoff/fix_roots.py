import unreal, os
# Re-apply root-lock to already-imported pilot clips - no re-import, so materials stay assigned.
KEYS = os.environ.get("SUI_KEYS", "XWingPilot").split(",")
for key in KEYS:
    base = "/Game/ThirdParty/SW/Pilots/%s" % key
    for st in ("Idle", "Walk", "Run", "Fire", "Death"):
        p = "%s/A_%s_%s" % (base, key, st)
        a = unreal.load_asset(p)
        if not a:
            unreal.log_error("SUI: missing %s" % p); continue
        for prop, val in (("enable_root_motion", False), ("force_root_lock", True)):
            try: a.set_editor_property(prop, val)
            except Exception as e: unreal.log_error("SUI: %s %s -> %s" % (p, prop, e))
        try: a.set_editor_property("root_motion_root_lock", unreal.RootMotionRootLock.ANIM_FIRST_FRAME)
        except Exception: pass
        unreal.EditorAssetLibrary.save_asset(p)
        unreal.log("SUI: locked %s  force_root_lock=%s enable_root_motion=%s" % (
            p, a.get_editor_property("force_root_lock"), a.get_editor_property("enable_root_motion")))
unreal.log("SUI: root-lock pass done")
