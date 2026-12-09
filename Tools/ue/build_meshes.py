r"""Builds SUIGame's generated meshes, Content/SUI/Meshes, so every .uasset can be regenerated.

Run headless, the editor must be closed:  .\Tools\run_editor_python.ps1 Tools\ue\build_meshes.py
SM_SUI_Sphere: a smooth unit sphere - 1 m across, like /Engine/BasicShapes/Sphere - for planets, atmospheres and the
sky. The engine's basic sphere is too coarse: scaled to a 3 km planet its facets show on the horizon.
"""
import unreal

PATH = "/Game/SUI/Meshes"
EAL = unreal.EditorAssetLibrary


def sphere(name, steps_phi, steps_theta):
    full = f"{PATH}/{name}"
    if EAL.does_asset_exist(full):
        EAL.delete_asset(full)
    mesh = unreal.DynamicMesh()
    unreal.GeometryScript_Primitives.append_sphere_lat_long(
        mesh, unreal.GeometryScriptPrimitiveOptions(), unreal.Transform(), 50.0, steps_phi, steps_theta)
    options = unreal.GeometryScriptCreateNewStaticMeshAssetOptions()
    options.set_editor_property("enable_collision", False)
    options.set_editor_property("enable_nanite", False)
    asset, outcome = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(mesh, full, options)
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS or asset is None:
        raise RuntimeError(f"could not create {full}")
    EAL.save_asset(full)
    unreal.log(f"SUI: built {full} ({mesh.get_triangle_count()} triangles)")


for args in (("SM_SUI_Sphere", 128, 256),):
    try:
        sphere(*args)
    except Exception as e:
        unreal.log_error(f"SUI: {args[0]} failed: {e}")
