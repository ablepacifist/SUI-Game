r"""Build real ship materials from the converted PNG textures and assign them to an imported ship mesh.

the FBX from the .alo converter does not carry the ALAMO materials' textures through in a form UE's
importer connects, so SM_* come in untextured. This imports the PNGs - E:\installs\SUI_FBX\_png - as Texture2D
assets, makes one master material M_SUI_Ship with BaseColor, Normal, Emissive and EmissiveStrength, then creates
a material instance per mesh slot, textures picked by slot-name heuristic, and assigns them.

Run headless, editor closed:  .\Tools\run_editor_python.ps1 Tools\ue\build_ship_materials.py
Target one mesh with env SUI_SHIP, default /Game/ThirdParty/SW/SM_Venator. Emissive via SUI_EMISSIVE.
"""
import os
import re
import glob
import unreal

PNG_DIR = os.environ.get("SUI_PNG_DIR", r"E:\installs\SUI_FBX\_png")
TEX_DIR = "/Game/ThirdParty/SW/Textures"
MAT_DIR = "/Game/SUI/Materials"
MASTER = MAT_DIR + "/M_SUI_Ship"
TARGET = os.environ.get("SUI_SHIP", "/Game/ThirdParty/SW/SM_Venator")
EMISSIVE = float(os.environ.get("SUI_EMISSIVE", "6.0"))

AT = unreal.AssetToolsHelpers.get_asset_tools()
EAL = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty


def sanitize(n):
    return "T_" + re.sub(r"[^0-9A-Za-z]+", "_", n).strip("_")


def is_normal(name):
    low = name.lower()
    return low.endswith("_nm") or low.endswith("-nm")


def import_textures(png_dir, tex_dir):
    pngs = sorted(glob.glob(os.path.join(png_dir, "*.png")))
    tasks = []
    for png in pngs:
        name = sanitize(os.path.splitext(os.path.basename(png))[0])
        t = unreal.AssetImportTask()
        t.filename = png
        t.destination_path = tex_dir
        t.destination_name = name
        t.automated = True
        t.replace_existing = True
        t.save = True
        tasks.append((name, t))
    if not tasks:
        unreal.log_error("SUI: no PNG textures in %s" % png_dir)
        return
    AT.import_asset_tasks([t for _, t in tasks])
    for name, _ in tasks:
        p = tex_dir + "/" + name
        if not EAL.does_asset_exist(p):
            unreal.log_error("SUI: texture import FAILED %s" % p)
            continue
        tex = unreal.load_asset(p)
        if is_normal(name):
            tex.set_editor_property("srgb", False)
            tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        else:
            tex.set_editor_property("srgb", True)
        EAL.save_asset(p)
    unreal.log("SUI: imported %d textures to %s" % (len(tasks), tex_dir))


def ensure_master():
    # Reuse an existing master so a batch build doesn't null sibling ships' material-instance parents
    # , deleting the master would orphan every MIC already parented to it. Force a rebuild of the graph
    # itself with SUI_REBUILD_MASTER=1 when the master's node graph actually changes.
    if EAL.does_asset_exist(MASTER) and os.environ.get("SUI_REBUILD_MASTER", "") != "1":
        return unreal.load_asset(MASTER)
    if EAL.does_asset_exist(MASTER):
        EAL.delete_asset(MASTER)
    mat = AT.create_asset("M_SUI_Ship", MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())

    base = MEL.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -700, -150)
    base.set_editor_property("parameter_name", "BaseColor")
    cb = MEL.connect_material_property(base, "RGB", MP.MP_BASE_COLOR)

    nrm = MEL.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -700, 150)
    nrm.set_editor_property("parameter_name", "Normal")
    nrm.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    # A Normal-sampler param MUST default to a normal-compression texture, else the whole material fails to
    # compile and the game silently falls back to the grey Default Material - no textures, no emissive.
    # Search recursively so a per-ship texture subfolder still provides a default normal map.
    for a in EAL.list_assets(TEX_DIR, recursive=True):
        nm = a.split("/")[-1].split(".")[0]
        if nm.lower().endswith("_nm"):
            nrm.set_editor_property("texture", unreal.load_asset(a.split(".")[0]))
            break
    cn = MEL.connect_material_property(nrm, "RGB", MP.MP_NORMAL)

    # Emissive: EmissiveTex.RGB * EmissiveStrength to Emissive. Kept for now: emissive is not yet
    # rendering in-game and is a known TODO. Base colour + normal are the important, working part.
    emt = MEL.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -700, 450)
    emt.set_editor_property("parameter_name", "Emissive")
    stg = MEL.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -700, 760)
    stg.set_editor_property("parameter_name", "EmissiveStrength")
    stg.set_editor_property("default_value", 6.0)
    mul = MEL.create_material_expression(mat, unreal.MaterialExpressionMultiply, -350, 520)
    MEL.connect_material_expressions(emt, "RGB", mul, "A")
    MEL.connect_material_expressions(stg, "", mul, "B")
    eo = MEL.connect_material_property(mul, "", MP.MP_EMISSIVE_COLOR)

    rough = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -700, 1000)
    rough.set_editor_property("r", 0.72)
    cr = MEL.connect_material_property(rough, "", MP.MP_ROUGHNESS)

    MEL.recompile_material(mat)
    EAL.save_asset(MASTER)
    unreal.log("SUI: master connects base=%s nrm=%s em_out=%s rough=%s" % (cb, cn, eo, cr))
    return mat


def texture_sets(tex_dir):
    """Group imported textures into base to {color, normal, emissive}."""
    sets = {}
    for a in EAL.list_assets(tex_dir, recursive=False):
        name = a.split("/")[-1].split(".")[0]           # T_venator_class_cm
        if not name.startswith("T_"):
            continue
        core = name[2:]                                  # venator_class_cm
        m = re.match(r"(.*)_(cm|cl|nm|lm|lme|da)$", core, re.I)
        base = (m.group(1) if m else core).lower()
        suf = (m.group(2).lower() if m else "")
        slot = sets.setdefault(base, {})
        tex = unreal.load_asset(tex_dir + "/" + name)
        if suf in ("cm", "cl"):
            slot["color"] = tex
        elif suf == "nm":
            slot["normal"] = tex
        elif suf in ("lm", "lme"):
            slot["emissive"] = tex
        else:
            slot.setdefault("color", tex)
    return sets


def ship_token():
    return re.sub(r"[^a-z0-9]+", "", TARGET.split("/")[-1].lower().replace("sm_", ""))


def norm(s):
    return re.sub(r"[^a-z0-9]+", "", s.lower())


# Sets that belong to a sub-part, not the ship's main hull,  never merged into the hull.
HULL_EXCLUDE = ("turret", "blast", "shield", "engine")


def merged_hull(sets):
    """The ship's HULL look: merge every token-matching, non-sub-part set so a hull whose colour, normal
    and light maps are split across differently-named stems, for example CR90 = NR_CR90 colour/light + RV_CR90
    normal, comes out with all three. Falls back to the richest non-sub-part set, never another ship's."""
    tok = ship_token()
    merged = {}
    name = None
    for b, s in sets.items():
        if any(k in b for k in HULL_EXCLUDE):
            continue
        ba = norm(b)
        if tok and (tok in ba or ba in tok):
            name = name or b
            for k, v in s.items():
                merged.setdefault(k, v)
    if merged:
        return name, merged
    cands = [(b, s) for b, s in sets.items() if not any(k in b for k in HULL_EXCLUDE)]
    pool = cands or list(sets.items())
    return max(pool, key=lambda kv: len(kv[1]))


def pick_set(slot_name, sets):
    low = slot_name.lower()

    def find(substr):
        for b, s in sets.items():
            if substr in b:
                return b, s
        return None, None

    if "turret" in low:
        b, s = find("turret")
        if s:
            return b, s
    if "blast" in low:
        b, s = find("blast")
        if s:
            return b, s
    # Engine slots prefer THIS ship's own engine set, its own colour and glow such as EV_Carrack_engines, so the
    # engines light up even when the hull set has no light map. Never borrow another ship's engine texture
    # fall through to this ship's hull, which carries its own light map, instead.
    if "engine" in low:
        tok = ship_token()
        for b, s in sets.items():
            if "engine" in b and tok and (tok in norm(b) or norm(b) in tok):
                return b, s
    return merged_hull(sets)


def build_for_mesh(master, tex_dir):
    if not EAL.does_asset_exist(TARGET):
        unreal.log_error("SUI: target mesh not found %s" % TARGET)
        return
    sm = unreal.load_asset(TARGET)
    sets = texture_sets(tex_dir)
    unreal.log("SUI: texture sets: %s" % ", ".join(sorted(sets.keys())))
    mesh_name = TARGET.split("/")[-1]
    slots = sm.get_editor_property("static_materials")
    for i, sm_mat in enumerate(slots):
        slot_name = str(sm_mat.get_editor_property("material_slot_name"))
        base, s = pick_set(slot_name, sets)
        mi_name = "MI_%s_%02d_%s" % (mesh_name, i, re.sub(r"[^0-9A-Za-z]+", "_", slot_name)[:20])
        mi_path = MAT_DIR + "/" + mi_name
        if EAL.does_asset_exist(mi_path):
            EAL.delete_asset(mi_path)
        mic = AT.create_asset(mi_name, MAT_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
        MEL.set_material_instance_parent(mic, master)
        col = s.get("color") or s.get("emissive")
        if col:
            MEL.set_material_instance_texture_parameter_value(mic, "BaseColor", col)
        if s.get("normal"):
            MEL.set_material_instance_texture_parameter_value(mic, "Normal", s["normal"])
        em = s.get("emissive")
        strength = EMISSIVE
        if em is None and "blast" in base:
            em = s.get("color")          # engine-blast texture is itself the glow
            strength = EMISSIVE * 2.0
        if em:
            MEL.set_material_instance_texture_parameter_value(mic, "Emissive", em)
            MEL.set_material_instance_scalar_parameter_value(mic, "EmissiveStrength", strength)
        else:
            MEL.set_material_instance_scalar_parameter_value(mic, "EmissiveStrength", 0.0)
        EAL.save_asset(mi_path)
        sm.set_material(i, mic)
        got = MEL.get_material_instance_texture_parameter_value(mic, "Emissive")
        gstr = MEL.get_material_instance_scalar_parameter_value(mic, "EmissiveStrength")
        unreal.log("SUI:   slot %02d '%s' -> '%s' (col=%s nrm=%s em=%s) | MIC.Emissive=%s strength=%s"
                   % (i, slot_name, base, bool(s.get("color")), bool(s.get("normal")), bool(em),
                      got.get_name() if got else "None", gstr))
    EAL.save_asset(TARGET)
    unreal.log("SUI: assigned %d material instances to %s" % (len(slots), mesh_name))
    for i, sm_mat in enumerate(sm.get_editor_property("static_materials")):
        mi = sm_mat.get_editor_property("material_interface")
        cls = mi.get_class().get_name() if mi else "None"
        unreal.log("SUI:   verify slot %02d -> %s [%s]" % (i, mi.get_name() if mi else "None", cls))


def targets():
    """Ships to build: SUI_SHIPS, comma/semicolon list of names or paths, else SUI_SHIP, single, else
    every SM_* under the SW folder,  so a bare run textures the whole imported fleet in one editor launch."""
    env = os.environ.get("SUI_SHIPS", "").strip()
    if env:
        out = []
        for t in re.split(r"[,;]+", env):
            t = t.strip()
            if t:
                out.append(t if t.startswith("/Game") else "/Game/ThirdParty/SW/" + t)
        return out
    if os.environ.get("SUI_SHIP", ""):
        return [os.environ["SUI_SHIP"]]
    out = []
    for a in EAL.list_assets("/Game/ThirdParty/SW", recursive=False):
        nm = a.split("/")[-1].split(".")[0]
        if nm.startswith("SM_"):
            out.append("/Game/ThirdParty/SW/" + nm)
    return sorted(set(out))


def ship_name(target):
    return target.split("/")[-1].split(".")[0].replace("SM_", "").replace("sm_", "")


def main():
    global TARGET
    png_root = os.environ.get("SUI_PNG_ROOT", "").strip()
    if png_root:
        # Per-ship isolation: each ship's PNGs live in <root>/<name> and import into Textures/<name>, so no
        # ship can ever pick up another ship's textures, the way the fleet scales to hundreds of models.
        master = ensure_master()
        for t in targets():
            TARGET = t
            name = ship_name(t)
            png_dir = os.path.join(png_root, name)
            tex_dir = TEX_DIR + "/" + name
            unreal.log("SUI: === building materials for %s (png=%s) ===" % (TARGET, png_dir))
            import_textures(png_dir, tex_dir)
            build_for_mesh(master, tex_dir)
    else:
        # Legacy shared folder, the original Tier-1 build: all PNGs in one folder, picked by ship token.
        import_textures(PNG_DIR, TEX_DIR)
        master = ensure_master()
        for t in targets():
            TARGET = t
            unreal.log("SUI: === building materials for %s ===" % TARGET)
            build_for_mesh(master, TEX_DIR)
    unreal.log("SUI: build_ship_materials done")


main()
