import unreal
sk = unreal.load_asset("/Game/ThirdParty/SW/Pilots/XWingPilot/SK_XWingPilot")
mats = sk.get_editor_property("materials")
unreal.log("SUI: SK_XWingPilot slot count = %d" % len(mats))
for i, m in enumerate(mats):
    slotname = m.get_editor_property("material_slot_name")
    mi = m.get_editor_property("material_interface")
    unreal.log("SUI:   slot %d  name=%s  material=%s" % (i, slotname, (mi.get_name() if mi else "None")))
# also confirm anims still exist
for st in ("Idle","Walk","Run","Fire","Death"):
    p = "/Game/ThirdParty/SW/Pilots/XWingPilot/A_XWingPilot_%s" % st
    unreal.log("SUI: anim %s exists=%s" % (st, unreal.EditorAssetLibrary.does_asset_exist(p)))
