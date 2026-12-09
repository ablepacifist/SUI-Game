import unreal
BASE = "/Game/ThirdParty/SW/Pilots/XWingPilot"
sk = unreal.load_asset("%s/SK_XWingPilot" % BASE)

# slot name to hand-made textured material
WANT = {
    "Torso":  "%s/XWingPilot_Torso_CS_Mat" % BASE,
    "Helmet": "%s/XWingPilot_Helmet_CS_Mat" % BASE,
    "Legs":   "%s/XWingPilot_Legs_CS_Mat" % BASE,
    "Gloves": "%s/XWingPilot_Gloves_CS_Mat" % BASE,
    # Visor + Head left on their imported placeholder materials for the editor step.
}

old = sk.get_editor_property("materials")
new = []
for m in old:
    name = str(m.get_editor_property("material_slot_name"))
    sm = unreal.SkeletalMaterial()
    sm.set_editor_property("material_slot_name", m.get_editor_property("material_slot_name"))
    path = WANT.get(name)
    mi = unreal.load_asset(path) if path else m.get_editor_property("material_interface")
    sm.set_editor_property("material_interface", mi)
    new.append(sm)
sk.set_editor_property("materials", new)
unreal.EditorAssetLibrary.save_asset(sk.get_path_name())

for m in sk.get_editor_property("materials"):
    mi = m.get_editor_property("material_interface")
    unreal.log("SUI: slot %s -> %s" % (m.get_editor_property("material_slot_name"), mi.get_name() if mi else "None"))
unreal.log("SUI: assign done")
