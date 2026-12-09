r"""Convert a DDS texture to PNG using Blender's image loader, handles DXT/BC the UE5 importer rejects.

Run inside Blender:
    blender --background --factory-startup --python Tools\convert\dds_to_png.py -- <in.dds> <out.png>
Prints SUI_DDS: lines. Exit 0 on success.
"""
import bpy
import sys
import os


def log(m):
    print("SUI_DDS: " + m, flush=True)


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(args) < 2:
        log("FAIL usage: <in.dds> <out.png>")
        return 2
    src, dst = args[0], args[1]
    if not os.path.isfile(src):
        log("FAIL input missing " + src)
        return 2
    try:
        img = bpy.data.images.load(src, check_existing=False)
    except Exception as e:
        log("FAIL load: %s" % e)
        return 3
    w, h = img.size[0], img.size[1]
    log("loaded %s  size=%dx%d  channels=%d" % (os.path.basename(src), w, h, img.channels))
    if w == 0 or h == 0:
        log("FAIL decoded to 0x0 (Blender could not read this DDS)")
        return 4
    os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
    img.file_format = 'PNG'
    img.filepath_raw = dst
    try:
        img.save()
    except Exception as e:
        log("FAIL save: %s" % e)
        return 5
    ok = os.path.isfile(dst) and os.path.getsize(dst) > 0
    log(("OK wrote %s (%d bytes)" % (dst, os.path.getsize(dst))) if ok else "FAIL no output")
    return 0 if ok else 6


if __name__ == "__main__":
    code = main()
    log("EXIT %d" % code)
    sys.exit(code)
