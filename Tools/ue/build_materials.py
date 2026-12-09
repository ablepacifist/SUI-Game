"""Builds SUIGame's materials, Content/SUI/Materials, from code, so every .uasset can be regenerated.

Run headless, the editor must be closed:
    UnrealEditor-Cmd.exe SUIGame.uproject -run=pythonscript -script="<this file>" -unattended -nosplash
or from Tools/build_materials.ps1. Re-running replaces the materials.
"""
import unreal

PATH = "/Game/SUI/Materials"
AT = unreal.AssetToolsHelpers.get_asset_tools()
MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary
MP = unreal.MaterialProperty


def new_material(name):
    full = f"{PATH}/{name}"
    if EAL.does_asset_exist(full):
        EAL.delete_asset(full)
    return AT.create_asset(name, PATH, unreal.Material, unreal.MaterialFactoryNew())


def expr(m, cls, x, y, **props):
    e = MEL.create_material_expression(m, cls, x, y)
    for k, v in props.items():
        e.set_editor_property(k, v)
    return e


def scalar(m, name, value, x, y):
    return expr(m, unreal.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=value)


def vector(m, name, rgba, x, y):
    return expr(m, unreal.MaterialExpressionVectorParameter, x, y, parameter_name=name, default_value=unreal.LinearColor(*rgba))


def custom_input(name):
    ci = unreal.CustomInput()
    ci.set_editor_property("input_name", name)
    return ci


def link(a, b, pin_b, pin_a=""):
    MEL.connect_material_expressions(a, pin_a, b, pin_b)


def finish(m):
    MEL.recompile_material(m)
    EAL.save_asset(m.get_path_name())
    unreal.log(f"SUI: built {m.get_path_name()}")


def glow():
    """Additive unlit glow: colour - HDR, so bloom picks it up - from per-instance custom data 0..2."""
    m = new_material("M_SUI_Glow")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    cd = expr(m, unreal.MaterialExpressionPerInstanceCustomData3Vector, -700, 0, data_index=0)
    inten = scalar(m, "Intensity", 1.0, -700, 200)
    mul = expr(m, unreal.MaterialExpressionMultiply, -350, 0)
    link(cd, mul, "A")
    link(inten, mul, "B")
    MEL.connect_material_property(mul, "", MP.MP_EMISSIVE_COLOR)
    finish(m)


BILLBOARD_HLSL = """
float2 uv = UV * 2.0 - 1.0;
float a;
if (Shape < 0.5)
{
    // Flash: soft falloff with a hot core.
    float d = length(uv);
    float soft = saturate(1.0 - d);
    a = soft * soft + 2.0 * pow(saturate(1.0 - d * 3.0), 2.0);
}
else if (Shape < 1.5)
{
    // Ring: a soft band just inside the edge.
    float d = length(uv);
    float t = max(Thickness, 0.02);
    float band = saturate(1.0 - abs(d - (1.0 - t)) / t);
    a = band * band;
}
else
{
    // Streak: a capsule along the card's length (V) with a bright centre line.
    float along = max(abs(uv.y) - 0.5, 0.0) * 2.0;
    float d = length(float2(uv.x, along));
    float soft = saturate(1.0 - d);
    a = soft * soft + 1.5 * saturate(1.0 - abs(uv.x) * 3.0) * saturate(1.0 - along);
}
return a;
"""


def billboard():
    """Additive glow card, port of the Unity SUI/Glow shader: flash, ring or streak, colour from custom data."""
    m = new_material("M_SUI_Billboard")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    color = expr(m, unreal.MaterialExpressionPerInstanceCustomData3Vector, -900, -200, data_index=0)
    shape = expr(m, unreal.MaterialExpressionPerInstanceCustomData, -900, 100, data_index=3)
    thick = expr(m, unreal.MaterialExpressionPerInstanceCustomData, -900, 250, data_index=4)
    uv = expr(m, unreal.MaterialExpressionTextureCoordinate, -900, 0)
    custom = expr(m, unreal.MaterialExpressionCustom, -550, 50, code=BILLBOARD_HLSL,
                  output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1, description="SUI glow shape")
    custom.set_editor_property("inputs", [custom_input("UV"), custom_input("Shape"), custom_input("Thickness")])
    link(uv, custom, "UV")
    link(shape, custom, "Shape")
    link(thick, custom, "Thickness")
    mul = expr(m, unreal.MaterialExpressionMultiply, -250, -100)
    link(color, mul, "A")
    link(custom, mul, "B")
    MEL.connect_material_property(mul, "", MP.MP_EMISSIVE_COLOR)
    finish(m)


def hull():
    """Lit hull: team colour, dynamic instances set TeamColor, slightly metallic."""
    m = new_material("M_SUI_Hull")
    m.set_editor_property("used_with_instanced_static_meshes", True)
    col = vector(m, "TeamColor", (0.12, 0.45, 0.95, 1.0), -500, 0)
    MEL.connect_material_property(col, "", MP.MP_BASE_COLOR)
    MEL.connect_material_property(scalar(m, "Metallic", 0.35, -500, 200), "", MP.MP_METALLIC)
    MEL.connect_material_property(scalar(m, "Roughness", 0.5, -500, 300), "", MP.MP_ROUGHNESS)
    finish(m)


# Hash and value-noise helpers shared by the procedural space materials, port of the Unity SpaceNoise.hlsl.
# Custom nodes are function bodies, so helpers live in a local struct.
NOISE_HLSL = """
struct SuiNoiseLib
{
    // Integer hashes of lattice cells (PCG3D). A float hash such as frac(p * 0.1031) differs between the two cells
    // that share a corner once the compiler fuses the corner offset into a multiply-add, which shows as blocky seams.
    uint3 Pcg3d(uint3 v)
    {
        v = v * 1664525u + 1013904223u;
        v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
        v ^= v >> 16u;
        v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
        return v;
    }
    float Hash31(int3 c, uint salt) { return Pcg3d(uint3(c) + salt * uint3(0x9E3779B9u, 0x85EBCA6Bu, 0xC2B2AE35u)).x * (1.0 / 4294967296.0); }
    float3 Hash33(int3 c, uint salt) { return float3(Pcg3d(uint3(c) + salt * uint3(0x27D4EB2Fu, 0x165667B1u, 0x9E3779B9u))) * (1.0 / 4294967296.0); }
    uint Salt(float seed) { return uint(int(seed * 1000.0)); }
    float Noise(float3 p, uint salt)
    {
        int3 i = int3(floor(p)); float3 f = p - floor(p); float3 u = f * f * (3.0 - 2.0 * f);
        return lerp(lerp(lerp(Hash31(i, salt), Hash31(i + int3(1,0,0), salt), u.x), lerp(Hash31(i + int3(0,1,0), salt), Hash31(i + int3(1,1,0), salt), u.x), u.y),
                    lerp(lerp(Hash31(i + int3(0,0,1), salt), Hash31(i + int3(1,0,1), salt), u.x), lerp(Hash31(i + int3(0,1,1), salt), Hash31(i + int3(1,1,1), salt), u.x), u.y), u.z);
    }
    float Fbm(float3 p, float seed)
    {
        uint salt = Salt(seed); float s = 0.0; float a = 0.5;
        for (int o = 0; o < 5; o++) { s += a * Noise(p, salt + uint(o)); p = p * 2.03; a *= 0.5; }
        return s;
    }
    float Fbm(float3 p) { return Fbm(p, 0.0); }
    float StarLayer(float3 d, float scale, float density, float seed)
    {
        float3 p = d * scale; int3 cell = int3(floor(p));
        uint salt = Salt(seed);
        if (Hash31(cell, salt) > density) return 0.0;
        float3 centre = Hash33(cell, salt + 1u) * 0.6 + 0.2;
        float dist = length((p - floor(p)) - centre);
        float size = 0.09 + 0.08 * Hash31(cell, salt + 2u);
        float brightness = 0.35 + 3.0 * pow(Hash31(cell, salt + 3u), 8.0);
        return smoothstep(size, 0.0, dist) * brightness;
    }
};
SuiNoiseLib L;
"""

SKY_HLSL = NOISE_HLSL + """
float3 d = normalize(Dir);
float seed = Seed * 13.7;
float n1 = L.Fbm(d * 1.7 + seed);
float n2 = L.Fbm(d * 3.3 + seed + 7.3);
float3 col = NebulaA * smoothstep(0.45, 0.85, n1) * 0.35 + NebulaB * smoothstep(0.5, 0.9, n2) * 0.25;
float density = saturate(StarDensity);
float stars = L.StarLayer(d, 140.0, 0.12 * density, seed) + 0.6 * L.StarLayer(d, 330.0, 0.18 * density, seed + 3.1);
float tint = L.Hash31(int3(floor(d * 140.0)), L.Salt(seed) + 4u);
col += stars * lerp(float3(0.75, 0.85, 1.0), float3(1.0, 0.9, 0.75), tint);
float sun = dot(d, normalize(SunDir));
col += SunColor * (smoothstep(0.99955, 0.9998, sun) * 25.0 + pow(saturate(sun), 600.0) * 3.0 + pow(saturate(sun), 24.0) * 0.12);
return col;
"""

PLANET_HLSL = NOISE_HLSL + """
float3 n = normalize(Dir);
float3 p = n * NoiseScale + Seed * 3.17;
float h = L.Fbm(p);
float detail = L.Fbm(p * 4.1 + 11.0);
float land = smoothstep(0.47, 0.56, h + (detail - 0.5) * 0.18);
float3 col = lerp(ColorA, ColorB, land) * (0.8 + 0.4 * detail);
float ice = smoothstep(0.8, 0.9, abs(n.z) + (detail - 0.5) * 0.12);
return lerp(col, IceColor, ice);
"""

ATMOSPHERE_HLSL = """
float ndv = saturate(dot(normalize(N), normalize(V)));
float rim = pow(1.0 - ndv, 3.0);
float edge = smoothstep(0.0, 0.25, ndv);
float day = saturate(dot(normalize(N), normalize(SunDir)) * 0.9 + 0.3);
return Glow * (rim * edge * day * Intensity);
"""


def custom(m, code, inputs, x, y, output=unreal.CustomMaterialOutputType.CMOT_FLOAT3):
    c = expr(m, unreal.MaterialExpressionCustom, x, y, code=code, output_type=output, description="SUI")
    c.set_editor_property("inputs", [custom_input(n) for n in inputs])
    return c


def planet():
    """Lit planet surface - port of the Unity planet shader's colours: lowlands, highlands, polar caps, detail."""
    m = new_material("M_SUI_Planet")
    pos = expr(m, unreal.MaterialExpressionLocalPosition, -1100, 0)
    c = custom(m, PLANET_HLSL, ["Dir", "NoiseScale", "Seed", "ColorA", "ColorB", "IceColor"], -500, 0)
    link(pos, c, "Dir")
    link(scalar(m, "NoiseScale", 2.4, -900, 150), c, "NoiseScale")
    link(scalar(m, "Seed", 1.0, -900, 250), c, "Seed")
    link(vector(m, "SurfaceA", (0.15, 0.25, 0.45, 1.0), -900, 350), c, "ColorA")
    link(vector(m, "SurfaceB", (0.55, 0.5, 0.4, 1.0), -900, 500), c, "ColorB")
    link(vector(m, "IceColor", (0.9, 0.93, 1.0, 1.0), -900, 650), c, "IceColor")
    MEL.connect_material_property(c, "", MP.MP_BASE_COLOR)
    MEL.connect_material_property(scalar(m, "Roughness", 0.85, -500, 400), "", MP.MP_ROUGHNESS)
    finish(m)


def sky():
    """Unlit procedural space backdrop, port of the Unity skybox: two star layers, a faint nebula, the sun's disc."""
    m = new_material("M_SUI_Sky")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("is_sky", True)
    view = expr(m, unreal.MaterialExpressionCameraVectorWS, -1300, 0)
    neg = expr(m, unreal.MaterialExpressionMultiply, -1100, 0, const_b=-1.0)
    link(view, neg, "A")
    c = custom(m, SKY_HLSL, ["Dir", "NebulaA", "NebulaB", "StarDensity", "SunDir", "SunColor", "Seed"], -500, 0)
    link(neg, c, "Dir")
    link(vector(m, "NebulaA", (0.12, 0.22, 0.45, 1.0), -900, 150), c, "NebulaA")
    link(vector(m, "NebulaB", (0.35, 0.12, 0.4, 1.0), -900, 300), c, "NebulaB")
    link(scalar(m, "StarDensity", 0.5, -900, 450), c, "StarDensity")
    link(vector(m, "SunDir", (0.4, 0.6, -0.7, 0.0), -900, 550), c, "SunDir")
    link(vector(m, "SunColor", (1.0, 0.95, 0.85, 1.0), -900, 700), c, "SunColor")
    link(scalar(m, "Seed", 1.0, -900, 850), c, "Seed")
    MEL.connect_material_property(c, "", MP.MP_EMISSIVE_COLOR)
    finish(m)


def atmosphere():
    """Additive rim glow on a shell slightly larger than the planet, brighter on the day side, port of Unity's."""
    m = new_material("M_SUI_Atmosphere")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    normal = expr(m, unreal.MaterialExpressionVertexNormalWS, -1000, 0)
    view = expr(m, unreal.MaterialExpressionCameraVectorWS, -1000, 120)
    c = custom(m, ATMOSPHERE_HLSL, ["N", "V", "SunDir", "Glow", "Intensity"], -500, 0)
    link(normal, c, "N")
    link(view, c, "V")
    link(vector(m, "SunDir", (0.4, 0.6, -0.7, 0.0), -900, 250), c, "SunDir")
    link(vector(m, "Glow", (0.45, 0.65, 1.0, 1.0), -900, 400), c, "Glow")
    link(scalar(m, "Intensity", 3.0, -900, 550), c, "Intensity")
    MEL.connect_material_property(c, "", MP.MP_EMISSIVE_COLOR)
    finish(m)

OUTLINE_HLSL = """
// Base: this pixel's colour. Stencil, CustomDepth and SceneDepth are wired in only so the material binds them.
float3 base = Base.rgb;
if (SceneTextureFetch(PPI_CustomStencil, float2(0, 0)).r > 0.5) return base; // inside a silhouette
float selfDepth = SceneTextureFetch(PPI_SceneDepth, float2(0, 0)).r;
const float2 dirs[8] = { float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1),
                         float2(0.7071, 0.7071), float2(-0.7071, 0.7071), float2(0.7071, -0.7071), float2(-0.7071, -0.7071) };
float bestDepth = 1e30;
float bestStencil = 0.0;
for (int r = 1; r <= 2; r++)
{
    for (int k = 0; k < 8; k++)
    {
        float2 o = dirs[k] * (Width * r * 0.5);
        float s = SceneTextureFetch(PPI_CustomStencil, o).r;
        if (s < 0.5) continue;
        float cd = SceneTextureFetch(PPI_CustomDepth, o).r;
        float sd = SceneTextureFetch(PPI_SceneDepth, o).r;
        if (cd > sd * 1.001 + 1.0) continue;        // the ship is covered there (planet, nearer hull)
        if (selfDepth < cd * 0.999 - 1.0) continue; // something nearer than the ship covers this pixel
        if (cd < bestDepth) { bestDepth = cd; bestStencil = s; }
    }
}
if (bestStencil < 0.5) return base;
float3 col = bestStencil < 1.5 ? Friendly.rgb : bestStencil < 2.5 ? Enemy.rgb : bestStencil < 3.5 ? FriendlyHighlight.rgb : EnemyHighlight.rgb;
return lerp(base, col, Opacity);
"""


def outline():
    """Friend/foe outline post-process: a constant-width edge round every custom-depth silhouette, coloured by its
    stencil - 1 friendly, 2 enemy, 3 selected friendly, 4 locked enemy. See SuiOutline.h. Hidden where covered."""
    m = new_material("M_SUI_Outline")
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property("blendable_location", unreal.BlendableLocation.BL_SCENE_COLOR_AFTER_TONEMAPPING)
    names = ["Base", "Stencil", "CustomDepth", "SceneDepth", "Width", "Opacity",
             "Friendly", "Enemy", "FriendlyHighlight", "EnemyHighlight"]
    c = custom(m, OUTLINE_HLSL, names, -400, 0)
    ids = unreal.SceneTextureId
    for i, (name, tex) in enumerate((("Base", ids.PPI_POST_PROCESS_INPUT0), ("Stencil", ids.PPI_CUSTOM_STENCIL),
                                     ("CustomDepth", ids.PPI_CUSTOM_DEPTH), ("SceneDepth", ids.PPI_SCENE_DEPTH))):
        t = expr(m, unreal.MaterialExpressionSceneTexture, -900, i * 120, scene_texture_id=tex)
        link(t, c, name)
    link(scalar(m, "Width", 2.0, -900, 500), c, "Width")
    link(scalar(m, "Opacity", 0.9, -900, 600), c, "Opacity")
    link(vector(m, "Friendly", (0.15, 0.95, 0.3, 1.0), -900, 700), c, "Friendly")
    link(vector(m, "Enemy", (1.0, 0.18, 0.12, 1.0), -900, 850), c, "Enemy")
    link(vector(m, "FriendlyHighlight", (0.7, 1.0, 0.75, 1.0), -900, 1000), c, "FriendlyHighlight")
    link(vector(m, "EnemyHighlight", (1.0, 0.85, 0.2, 1.0), -900, 1150), c, "EnemyHighlight")
    MEL.connect_material_property(c, "", MP.MP_EMISSIVE_COLOR)
    finish(m)


SHIELD_HLSL = """
// Port of the Unity ShieldBubble shader: a faint rim plus a bright spot where the shot landed.
float3 hit = normalize(Hit + 1e-5);
float rim = pow(1.0 - saturate(dot(normalize(N), normalize(V))), 3.0);
float spot = pow(saturate(dot(normalize(Dir), hit)), 6.0);
return Color * (rim * 0.35 + spot * 1.5);
"""


def shield():
    """Additive shield bubble round a ship: colour, faded, in custom data 0..2, hit direction, bubble space, in 3..5."""
    m = new_material("M_SUI_ShieldBubble")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    c = custom(m, SHIELD_HLSL, ["N", "V", "Dir", "Hit", "Color"], -400, 0)
    link(expr(m, unreal.MaterialExpressionVertexNormalWS, -900, 0), c, "N")
    link(expr(m, unreal.MaterialExpressionCameraVectorWS, -900, 120), c, "V")
    link(expr(m, unreal.MaterialExpressionLocalPosition, -900, 240), c, "Dir")
    link(expr(m, unreal.MaterialExpressionPerInstanceCustomData3Vector, -900, 360, data_index=3), c, "Hit")
    link(expr(m, unreal.MaterialExpressionPerInstanceCustomData3Vector, -900, 480, data_index=0), c, "Color")
    MEL.connect_material_property(c, "", MP.MP_EMISSIVE_COLOR)
    finish(m)


ZONE_HLSL = """
// Reinforcement drop-zone sphere: a tight fresnel shell so the spherical boundary glows at its silhouette and
// the interior stays clear (the camera near or inside the zone is not washed out). Colour from custom data.
float rim = pow(1.0 - saturate(dot(normalize(N), normalize(V))), 4.0);
return Color * (rim * 0.7);
"""


def zone():
    """Additive drop-zone / placement-marker sphere: a thin fresnel shell, near hemisphere, colour in custom data 0..2."""
    m = new_material("M_SUI_Zone")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property("used_with_instanced_static_meshes", True)
    c = custom(m, ZONE_HLSL, ["N", "V", "Color"], -400, 0)
    link(expr(m, unreal.MaterialExpressionVertexNormalWS, -900, 0), c, "N")
    link(expr(m, unreal.MaterialExpressionCameraVectorWS, -900, 120), c, "V")
    link(expr(m, unreal.MaterialExpressionPerInstanceCustomData3Vector, -900, 240, data_index=0), c, "Color")
    MEL.connect_material_property(c, "", MP.MP_EMISSIVE_COLOR)
    finish(m)


for build in (glow, billboard, hull, planet, sky, atmosphere, outline, shield, zone):
    try:
        build()
    except Exception as e:  # report and carry on, so one failure doesn't hide the rest
        unreal.log_error(f"SUI: {build.__name__} failed: {e}")
