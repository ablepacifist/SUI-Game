r"""Convert an Empire at War / Thrawn's Revenge .alo model to FBX, headless, via Blender.

Runs INSIDE Blender, not plain Python:
    "E:\Tools\Blender\blender.exe" --background --factory-startup --python Tools\convert\alo_to_fbx.py -- ^
        <input.alo> <output.fbx> <addon_parent_dir>

- <addon_parent_dir> is the folder that CONTAINS the `io_alamo_tools` package, the SUI-patched clone of
  Gaukler/Blender-ALAMO-Plugin. It is registered manually because Blender starts with --factory-startup, so no add-ons
  are auto-enabled.
- Geometry only: importAnimations=False. The .alo importer hides lower LODs / shadow / collision meshes;
  we export with use_visible=True so those are left out. Orientation/scale fit is corrected per-ship on the
  Unreal side, the visual-set entry, not here.
- Prints SUI_CONVERT: lines so the headless log can be parsed. Exit code 0 = FBX written.
"""
import bpy
import sys
import os
import traceback


def log(msg):
    print("SUI_CONVERT: " + msg, flush=True)


def repath_dds_to_png(png_dir):
    """UE 5.8 rejects legacy DXT DDS; Blender decodes them. Save every DDS-backed image as PNG and repath
    the image so the FBX, written with path_mode='COPY', carries PNGs Unreal can import."""
    os.makedirs(png_dir, exist_ok=True)
    n = 0
    for img in list(bpy.data.images):
        if img.source != 'FILE':
            continue
        fp = img.filepath_from_user()
        if not fp or os.path.splitext(fp)[1].lower() != '.dds':
            continue
        if img.size[0] == 0 or img.size[1] == 0:
            log("  WARN %s decoded 0x0, skipping" % os.path.basename(fp))
            continue
        png = os.path.join(png_dir, os.path.splitext(os.path.basename(fp))[0] + ".png")
        img.file_format = 'PNG'
        img.filepath_raw = png
        try:
            img.save()
            img.filepath = png
            n += 1
        except Exception as e:
            log("  WARN save %s: %s" % (os.path.basename(png), e))
    log("textures: %d DDS->PNG" % n)


def clear_scene():
    bpy.ops.object.select_all(action='SELECT')
    bpy.ops.object.delete()
    for coll in list(bpy.data.collections):
        try:
            bpy.data.collections.remove(coll)
        except Exception:
            pass


def main():
    argv = sys.argv
    if "--" not in argv:
        log("FAIL no args after --")
        return 2
    args = argv[argv.index("--") + 1:]
    if len(args) < 3:
        log("FAIL usage: <input.alo> <output.fbx> <addon_parent_dir> [png_dir]")
        return 2
    alo_path, fbx_path, addon_parent = args[0], args[1], args[2]
    # Optional 4th arg: where the ship's textures go. Per-ship PNG folders keep each ship's maps separate,
    # so the material builder can never pick another ship's textures. Default: _png next to the FBX.
    png_dir = args[3] if len(args) > 3 else os.path.join(os.path.dirname(fbx_path) or ".", "_png")
    log("blender " + bpy.app.version_string)
    log("in  " + alo_path)
    log("out " + fbx_path)

    if not os.path.isfile(alo_path):
        log("FAIL input not found")
        return 2

    # Register the SUI-patched ALAMO add-on from its folder - not installed; --factory-startup.
    if addon_parent not in sys.path:
        sys.path.insert(0, addon_parent)
    try:
        import io_alamo_tools
        io_alamo_tools.register()
    except Exception:
        log("FAIL add-on register:\n" + traceback.format_exc())
        return 3

    clear_scene()

    # Import. bl_idname is "import.alo"; "import" is a Python keyword, so reach it via getattr.
    try:
        import_submod = getattr(bpy.ops, "import")
        result = import_submod.alo(filepath=alo_path, importAnimations=False)
        log("import result " + str(result))
    except Exception:
        log("FAIL import:\n" + traceback.format_exc())
        return 4

    meshes = [o for o in bpy.data.objects if o.type == 'MESH']
    visible = [o for o in meshes if o.visible_get()]
    log("meshes total=%d visible=%d" % (len(meshes), len(visible)))
    for o in meshes[:30]:
        nverts = len(o.data.vertices) if o.data else 0
        log("  mesh %-32s verts=%-6d visible=%s" % (o.name[:32], nverts, o.visible_get()))

    if not visible:
        log("FAIL no visible mesh after import")
        return 5

    os.makedirs(os.path.dirname(fbx_path) or ".", exist_ok=True)
    repath_dds_to_png(png_dir)
    try:
        bpy.ops.export_scene.fbx(
            filepath=fbx_path,
            use_visible=True,
            object_types={'MESH'},
            use_mesh_modifiers=True,
            mesh_smooth_type='FACE',
            apply_unit_scale=True,
            bake_space_transform=False,
            path_mode='COPY',
            embed_textures=False,
        )
    except Exception:
        log("FAIL export:\n" + traceback.format_exc())
        return 6

    if os.path.isfile(fbx_path):
        log("OK wrote %s (%d bytes)" % (fbx_path, os.path.getsize(fbx_path)))
        return 0
    log("FAIL export produced no file")
    return 7


if __name__ == "__main__":
    code = 1
    try:
        code = main()
    except Exception:
        log("FAIL unhandled:\n" + traceback.format_exc())
        code = 99
    log("EXIT %d" % code)
    sys.exit(code)
