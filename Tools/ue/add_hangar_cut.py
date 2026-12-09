"""Lets the ship material cut the hull away inside a hangar bay, so the bay can be seen and flown into from outside.

The game passes two boxes per ship - the bay's room and its door shaft, in the model's own space - as custom primitive
data 0-11: room centre xyz, room half-size xyz, door centre xyz, door half-size xyz. Pixels inside either box are not
drawn. A ship without a bay leaves them at zero, which cuts nothing.

Run headless with the editor closed:  .\\Tools\\run_editor_python.ps1 Tools\\ue\\add_hangar_cut.py
"""
import unreal

MASTER = "/Game/SUI/Materials/M_SUI_Ship"
MEL = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty

mat = unreal.load_asset(MASTER)
if not mat:
    raise RuntimeError("SUI: no master material at " + MASTER)

if "HangarRoomCenterX" in [str(n) for n in MEL.get_scalar_parameter_names(mat)]:
    print("SUI: hangar cut already in the master material")
else:
    def node(cls, x, y):
        return MEL.create_material_expression(mat, cls, x, y)

    def primitive_scalar(name, index, x, y):
        p = node(unreal.MaterialExpressionScalarParameter, x, y)
        p.set_editor_property("parameter_name", name)
        p.set_editor_property("use_custom_primitive_data", True)
        p.set_editor_property("primitive_data_index", index)
        p.set_editor_property("default_value", 0.0)
        return p

    def vector3(prefix, first, x, y):
        nx = primitive_scalar(prefix + "X", first, x, y)
        ny = primitive_scalar(prefix + "Y", first + 1, x, y + 60)
        nz = primitive_scalar(prefix + "Z", first + 2, x, y + 120)
        xy = node(unreal.MaterialExpressionAppendVector, x + 220, y + 20)
        MEL.connect_material_expressions(nx, "", xy, "A")
        MEL.connect_material_expressions(ny, "", xy, "B")
        xyz = node(unreal.MaterialExpressionAppendVector, x + 380, y + 60)
        MEL.connect_material_expressions(xy, "", xyz, "A")
        MEL.connect_material_expressions(nz, "", xyz, "B")
        return xyz

    local = node(unreal.MaterialExpressionLocalPosition, -1900, 1300)

    def outside_distance(prefix, first, y):
        # How far outside the box a point is along its worst axis, negative inside.
        center = vector3(prefix + "Center", first, -1900, y)
        half = vector3(prefix + "Half", first + 3, -1900, y + 220)
        offset = node(unreal.MaterialExpressionSubtract, -1350, y + 40)
        MEL.connect_material_expressions(local, "", offset, "A")
        MEL.connect_material_expressions(center, "", offset, "B")
        absolute = node(unreal.MaterialExpressionAbs, -1200, y + 40)
        MEL.connect_material_expressions(offset, "", absolute, "")
        beyond = node(unreal.MaterialExpressionSubtract, -1050, y + 80)
        MEL.connect_material_expressions(absolute, "", beyond, "A")
        MEL.connect_material_expressions(half, "", beyond, "B")
        masks = []
        for i, channel in enumerate(("r", "g", "b")):
            m = node(unreal.MaterialExpressionComponentMask, -900, y + i * 70)
            for c in ("r", "g", "b", "a"):
                m.set_editor_property(c, c == channel)
            MEL.connect_material_expressions(beyond, "", m, "")
            masks.append(m)
        first_max = node(unreal.MaterialExpressionMax, -750, y + 30)
        MEL.connect_material_expressions(masks[0], "", first_max, "A")
        MEL.connect_material_expressions(masks[1], "", first_max, "B")
        worst = node(unreal.MaterialExpressionMax, -600, y + 80)
        MEL.connect_material_expressions(first_max, "", worst, "A")
        MEL.connect_material_expressions(masks[2], "", worst, "B")
        return worst

    room = outside_distance("HangarRoom", 0, 1500)
    door = outside_distance("HangarDoor", 6, 2100)
    nearest = node(unreal.MaterialExpressionMin, -450, 1800)
    MEL.connect_material_expressions(room, "", nearest, "A")
    MEL.connect_material_expressions(door, "", nearest, "B")
    half = node(unreal.MaterialExpressionConstant, -450, 1950)
    half.set_editor_property("r", 0.5)
    shifted = node(unreal.MaterialExpressionAdd, -300, 1850)
    MEL.connect_material_expressions(nearest, "", shifted, "A")
    MEL.connect_material_expressions(half, "", shifted, "B")
    keep = node(unreal.MaterialExpressionSaturate, -150, 1850)
    MEL.connect_material_expressions(shifted, "", keep, "")
    ok = MEL.connect_material_property(keep, "", MP.MP_OPACITY_MASK)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("opacity_mask_clip_value", 0.5)
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(MASTER)
    print("SUI: hangar cut added (opacity mask connected: %s), blend %s, %d expressions" % (ok, mat.get_editor_property("blend_mode"), MEL.get_num_material_expressions(mat)))
