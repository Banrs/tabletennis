"""Editable shared Unreal materials for the Solis Blender kit."""
from pathlib import Path

import unreal

ASSET = unreal.EditorAssetLibrary
GRAPH = unreal.MaterialEditingLibrary
TOOLS = unreal.AssetToolsHelpers.get_asset_tools()
P = unreal.MaterialProperty
S = unreal.MaterialSamplerType
FOLDER = "/Game/Rally/Solis/Surfaces"
TILES = "/Game/Rally/Solis/Tiles"
# Textures per metre. UVs are authored one unit per metre in Blender.
TREATMENT = {
    "Court": ("Acrylic", .71), "Playing": ("Enamel", 2.3), "Paint": ("Enamel", 1.42),
    "Rubber": ("Acrylic", 5.), "Timber": ("Slats", 1.), "Stone": ("Lime", .73),
    "Meadow": ("Lime", .067), "Cloth": ("Weave", 2.63), "Pennant": ("Weave", 1.41),
    "Sea": ("Water", .074), "Pool": ("Water", .182),
}


def textures(folder):
    tasks = []
    for path in sorted(Path(folder).glob("T_SP_*.png")):
        task = unreal.AssetImportTask()
        task.filename = str(path)
        task.destination_path = TILES
        task.automated = True
        task.replace_existing = True
        task.save = False
        tasks.append(task)
    if len(tasks) != 12:
        raise ValueError("Rebuild Art/Solis first, including the surface pairs.")
    TOOLS.import_asset_tasks(tasks)
    for task in tasks:
        name = Path(task.filename).stem
        tile = unreal.load_asset(f"{TILES}/{name}")
        if not isinstance(tile, unreal.Texture2D):
            raise RuntimeError("Could not load " + name)
        mode = unreal.TextureCompressionSettings
        tile.set_editor_property("compression_settings", mode.TC_NORMALMAP if name.endswith("_N") else mode.TC_MASKS)
        tile.set_editor_property("srgb", False)
        ASSET.save_loaded_asset(tile)


def create(name, material_type, factory):
    path = f"{FOLDER}/{name}"
    if ASSET.does_asset_exist(path):
        asset = unreal.load_asset(path)
        if not isinstance(asset, material_type):
            raise TypeError(f"Unexpected asset at {path}")
        return asset
    return TOOLS.create_asset(name, FOLDER, material_type, factory())


class Material:
    def __init__(self, family, skeletal=False):
        self.asset = create("M_Solis_" + family, unreal.Material, unreal.MaterialFactoryNew)
        if family == "Water":
            # Each graph edit triggers a preview compile. Switch to the
            # volume shader only once its required output has been wired.
            self.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        GRAPH.delete_all_material_expressions(self.asset)
        self.asset.set_editor_property("used_with_skeletal_mesh" if skeletal else "used_with_instanced_static_meshes", True)
        self.asset.set_editor_property("two_sided", family in {"Canvas", "Leaf", "Glass", "Net", "Pennant", "Boat"})
        if family == "Leaf":
            self.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        elif family == "Glass":
            self.asset.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
            self.asset.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)

    def node(self, kind, connections=None, **props):
        n = GRAPH.create_material_expression(self.asset, getattr(unreal, "MaterialExpression" + kind), -300, -300)
        for key, value in props.items():
            n.set_editor_property(key, value)
        for key, upstream in (connections or {}).items():
            source, pin = upstream if isinstance(upstream, tuple) else (upstream, "")
            if not GRAPH.connect_material_expressions(source, pin, n, key):
                raise RuntimeError(f"Cannot connect {source.get_name()}.{pin} to {kind}.{key}")
        return n

    def output(self, source, prop):
        node, pin = source if isinstance(source, tuple) else (source, "")
        if not GRAPH.connect_material_property(node, pin, prop):
            raise RuntimeError(f"Cannot wire {node.get_name()}.{pin} to {prop}")

    def scalar(self, name, value):
        return self.node("ScalarParameter", parameter_name=name, default_value=value)

    def const(self, value):
        return self.node("Constant", r=value)

    def custom(self, name, code, inputs, scalar=False):
        pins = []
        for key in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        kind = unreal.CustomMaterialOutputType
        return self.node("Custom", inputs, description=name, code=code,
                         output_type=kind.CMOT_FLOAT1 if scalar else kind.CMOT_FLOAT3,
                         inputs=pins)

    def mul(self, x, y):
        return self.node("Multiply", {"A": x, "B": y})

    def tile(self, uv, normal=False):
        path = TILES + "/T_SP_Enamel_" + ("N" if normal else "Pack")
        return self.node("TextureSampleParameter2D", {"UVs": uv}, parameter_name="Detail" if normal else "Surface",
                         texture=unreal.load_asset(path), sampler_type=S.SAMPLERTYPE_NORMAL if normal else S.SAMPLERTYPE_MASKS)

    def finish(self):
        GRAPH.layout_material_expressions(self.asset)
        GRAPH.recompile_material(self.asset)
        ASSET.save_loaded_asset(self.asset)
        return self.asset


def master(family):
    g = Material(family)
    tint = g.node("VertexColor")
    if family == "Water":
        return water(g, tint)
    if family == "Net":
        # Integrate one square of nylon weave over the pixel. Continuous
        # coverage down to subpixel widths, including at oblique camera angles.
        g.asset.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
        g.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        g.asset.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
        weave = g.custom("Nylon weave", """
            float2 p = Coords * 88.0;
            float2 width = max(fwidth(p), 0.001);
            float2 a = p - width * 0.5;
            float2 b = p + width * 0.5;
            const float d = 0.187;
            float2 area = (floor(b) - floor(a)) * d + min(frac(b), d) - min(frac(a), d);
            float2 strand = saturate(area / width);
            return (strand.x + strand.y - strand.x * strand.y) * 0.94;
        """, {"Coords": g.node("TextureCoordinate")}, scalar=True)
        g.output(weave, P.MP_OPACITY)
        g.output(g.mul(tint, g.const(10500.)), P.MP_EMISSIVE_COLOR)
        return g.finish()
    roughness = g.scalar("Roughness", .61)
    metal = g.scalar("Metal", 0.)
    if family in {"Grain", "Canvas", "Court", "Playing", "Pennant"}:
        uv = g.mul(g.node("TextureCoordinate"), g.scalar("Tiling", 1.))
        pack = g.tile(uv)
        normal = (g.tile(uv, True), "RGB")
        g.output(normal, P.MP_NORMAL)
        if family == "Pennant":
            # The graphic and the actual cloth share the same attachments.
            # Evaluate in world space so flags on opposite rails agree.
            position = g.node("WorldPosition", world_position_shader_offset=
                              unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
            g.output(g.custom("Lee edge", """
                float loose = smoothstep(2.7,94.,abs(Local.y))*(1.-smoothstep(205.,442.,Local.z));
                float wind = dot(World.xy,float2(.015,.062))+.026*World.z-Seconds*2.86;
                float wave = sin(wind)+.27*sin(.47*wind+.074*World.y+Seconds*3.18);
                return float3(4.9*wave, .71*wave, 1.4*abs(wave))*loose;
            """, {"Local": g.node("LocalPosition"), "World": position,
                  "Seconds": g.node("Time")}), P.MP_WORLD_POSITION_OFFSET)
        elif family == "Playing":
            # A broad aqua reflection along the centre of the two leaves.
            # Local coordinates keep exactly the same values on both views.
            tint = g.custom("Blue lacquer", """
                float2 p = abs(Pos.xy) / float2(137., 76.25);
                float gloss = 1. - smoothstep(.05, 1.05, p.x * .71 + p.y * .36);
                float enamel = saturate((Dye.b - Dye.r) * 6.);
                float3 pigment = Dye * lerp(float3(.8,.78,.90), float3(1.,1.52,1.28), gloss);
                float3 colour = lerp(Dye, pigment, enamel);
                float size = max(.002, fwidth(Pos.y));
                float from = max(-.15, Pos.y - size * .5);
                float to = min(.15, Pos.y + size * .5);
                float centreStripe = saturate((to - from) / size) * step(75.94, Pos.z);
                return lerp(colour, float3(.905,.922,.807), centreStripe);
            """, {"Pos": g.node("LocalPosition"), "Dye": tint})
        elif family == "Court":
            # Separate the cyan perimeter, and round off the light beneath
            # the table without baking directional shadows into the floor.
            tint = g.custom("Hardcourt colour", """
                float2 p = Pos.xy / float2(452., 256.);
                float edge = smoothstep(.12, 1.56, dot(p,p));
                float acrylic = saturate((Dye.g - Dye.r) * 10.);
                float3 pigment = lerp(float3(1.,1.21,1.17), float3(.74,.76,.9), edge);
                float2 wheel = abs(abs(Pos.xy) - float2(74.15, 54.4)) - float2(31.95, 0.);
                float contact = 1. - smoothstep(3., 16., length(wheel));
                float table = 1. - smoothstep(0., 48., length(max(abs(Pos.xy) - float2(99., 52.), 0.)));
                return Dye * lerp(1., pigment, acrylic) * (1. - .17 * table - .52 * contact);
            """, {"Pos": g.node("LocalPosition"), "Dye": tint})
        tint = g.mul(tint, g.mul((pack, "R"), g.const(1.29)))
        roughness = g.mul(roughness, g.mul((pack, "G"), g.const(1.4)))
        g.output((pack, "B"), P.MP_AMBIENT_OCCLUSION)
    elif family == "Mosaic":
        tint = g.custom("Glazed tile with fine grout", """
            float2 p = UV * 8.;
            float2 w = max(fwidth(p), .002);
            float2 border = 1.-smoothstep(.01,.01+w, .5-abs(frac(p)-.5));
            float tone = frac(52.982 * frac(dot(floor(p), float2(.0671,.00584))));
            float fade = 1.-smoothstep(.14,.75,max(w.x,w.y));
            return lerp(Dye*(1.+(.14*tone-.07)*fade), float3(.57,.79,.79),
                        max(border.x,border.y)*fade*.56);
        """, {"Dye": tint, "UV": g.node("TextureCoordinate")})
    elif family == "Leaf":
        g.output(g.mul(tint, g.const(.83)), P.MP_SUBSURFACE_COLOR)
        # Keep the windswept motion under 1 cm and concentrated in the crowns.
        wind = g.node("MaterialFunctionCall", material_function=unreal.load_asset(
            "/Engine/Functions/Engine_MaterialFunctions01/WorldPositionOffset/SimpleGrassWind"))
        height = g.node("ComponentMask", {"": g.node("LocalPosition")}, r=False, g=False, b=True, a=False)
        weight = g.node("Saturate", {"": g.mul(height, g.const(.0013))})
        for pin, source in (("WindIntensity", g.scalar("Breeze", .136)), ("WindSpeed", g.const(.247)),
                            ("WindWeight", weight), ("AdditionalWPO", g.node("Constant3Vector"))):
            if not GRAPH.connect_material_expressions(source, "", wind, pin):
                raise RuntimeError("Could not connect foliage wind " + pin)
        g.output(wind, P.MP_WORLD_POSITION_OFFSET)
    elif family == "Glass":
        g.output(g.node("Fresnel", base_reflect_fraction=.158, exponent=4.8), P.MP_OPACITY)
    elif family == "Boat":
        # Apply a single rigid transform to each boat, around its own waterline.
        # The same swell drives the hulls and the water, with pitch and roll
        # damped by the beam. Each instance is still a single draw section.
        space = unreal.MaterialPositionTransformSource
        keel = g.node("TransformPosition", {"": g.node("Constant3Vector")},
                      transform_source_type=space.TRANSFORMPOSSOURCE_INSTANCE,
                      transform_type=space.TRANSFORMPOSSOURCE_WORLD)
        pos = g.node("WorldPosition", world_position_shader_offset=
                     unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        g.output(g.custom("At anchor", SWELL + """
            float3 arm = Point - Pos;
            float3 steep = height * cos(phase) * .01;
            float2 tilt = .27 * (k0 * steep.x + k1 * steep.y + k2 * steep.z);
            float3 up = normalize(float3(-tilt,1.));
            float3 axis = float3(-up.y,up.x,0.);
            float3 first = cross(axis,arm);
            float3 rotation = first + cross(axis,first) / (1.+up.z);
            return rotation + float3(0.,0.,dot(height,sin(phase))*.81);
        """, {"Pos": keel, "Point": pos, "Seconds": g.node("Time"),
              "Basin": g.const(0.)}), P.MP_WORLD_POSITION_OFFSET)
        roughness = g.custom("Cabin, hull and sail", """
            return lerp(lerp(.145,Resin,smoothstep(.06,.38,Dye.r)),.69,step(270.,Z));
        """, {"Dye": tint, "Resin": roughness,
              "Z": g.node("ComponentMask", {"": g.node("LocalPosition")}, r=False, g=False, b=True)}, scalar=True)
    elif family == "Ball":
        # Keep the sphere lit. The recessed side gets a soft sky fill so the
        # white ball keeps its value against palm shadows and both uniforms.
        g.output(g.custom("Pearl", """
            float front = saturate(dot(Nrm, ToEye));
            float wrap = smoothstep(-0.68, 0.62, dot(Nrm, float3(-.42, .42, .80)));
            float3 fill = lerp(float3(.73, .84, 1.), float3(1., .95, .82), wrap);
            return Dye * fill * (3050. + 5600. * front * front);
        """, {"Dye": tint, "Nrm": g.node("PixelNormalWS"), "ToEye": g.node("CameraVectorWS")}), P.MP_EMISSIVE_COLOR)
    elif family == "Bright":
        g.output(g.mul(tint, g.scalar("Fill", 2400.)), P.MP_EMISSIVE_COLOR)
    g.output(tint, P.MP_BASE_COLOR)
    g.output(roughness, P.MP_ROUGHNESS)
    g.output(metal, P.MP_METALLIC)
    return g.finish()


# World XY in metres, height in centimetres. Three non-collinear directions
# avoid the repeating diamond pattern of two equal-strength crossing waves.
SWELL = """
    float2 p = Pos.xy * .01;
    float2 k0 = float2(.276,.869), k1 = float2(1.177,1.607), k2 = float2(-.388,.169);
    float scale = lerp(1.,1.84,Basin);
    float3 phase = scale * float3(dot(p,k0),dot(p,k1),dot(p,k2)) - Seconds*float3(1.58,2.31,.918);
    float3 height = lerp(float3(4.3,1.36,5.7),float3(.49,.32,.25),Basin);
"""


def water(g, tint):
    """A dielectric surface over a depth-dependent participating volume.

    Local positions and extinction lengths are in Unreal centimetres. The
    basin and sandbank are modelled under the surface for the refraction pass.
    """
    g.asset.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    g.asset.set_editor_property("refraction_method", unreal.RefractionMode.RM_PIXEL_NORMAL_OFFSET)
    g.asset.set_editor_property("tangent_space_normal", False)
    uv = g.mul(g.node("TextureCoordinate"), g.scalar("Tiling", .074))
    long = g.node("Panner", {"Coordinate": uv}, speed_x=.013, speed_y=.031)
    cross = g.node("Panner", {"Coordinate": g.mul(uv, g.const(1.964))}, speed_x=-.052, speed_y=.011)
    a, b = (g.tile(long, True), "RGB"), (g.tile(cross, True), "RGB")
    pack = g.tile(long)
    pool = g.scalar("Basin", 0.)
    motion = {"Pos": g.node("LocalPosition"), "Seconds": g.node("Time"), "Basin": pool}
    # The long swell moves both silhouette and reflection. Small ripples
    # fade into the distance independently of the larger wave fronts.
    g.output(g.custom("Swell", SWELL + """
        return float3(0.,0.,dot(height,sin(phase)));
    """, motion), P.MP_WORLD_POSITION_OFFSET)
    g.output(g.custom("Wave slopes", SWELL + """
        float3 grad = scale * height * cos(phase) * .01;
        float3 band = 1.-smoothstep(.53, 3.45, fwidth(phase));
        grad *= band * (1.-smoothstep(5200., 17800., Dist));
        float slope = lerp(.465,.207,Basin);
        float2 normalXY = (A.xy + B.xy * .49) * slope * (1.-.81*smoothstep(2100.,13900.,Dist));
        return normalize(float3(normalXY - k0*grad.x - k1*grad.y - k2*grad.z, 1.));
    """, {**motion, "A": a, "B": b, "Dist": g.node("PixelDepth")}), P.MP_NORMAL)
    g.output(g.mul(tint, g.const(.19)), P.MP_BASE_COLOR)
    g.output(g.const(0.), P.MP_METALLIC)
    g.output(g.const(.255), P.MP_SPECULAR)
    g.output(g.scalar("Roughness", .14), P.MP_ROUGHNESS)
    g.output(g.scalar("SurfaceWeight", .034), P.MP_OPACITY)
    g.output(g.scalar("Bend", 1.041), P.MP_REFRACTION)
    # Red light is attenuated first. The lagoon gets bluer offshore.
    scatter = g.custom("Scattering per centimetre", """
        float shelf = smoothstep(.048, .56, Dye.g);
        float3 sea = lerp(float3(.00011,.00061,.00119),float3(.00028,.00168,.00182),shelf);
        return lerp(sea, float3(.00024,.00071,.00075),Basin);
    """, {"Basin": pool, "Dye": tint})
    absorb = g.custom("Absorption per centimetre", """
        float shelf = smoothstep(.048, .56, Dye.g);
        float3 sea = lerp(float3(.0087,.0034,.00134),float3(.0112,.0011,.00113),shelf);
        return lerp(sea, float3(.0057,.00095,.00059),Basin);
    """, {"Basin": pool, "Dye": tint})
    under = g.custom("Sunlight below the surface", """
        float focus = abs((Pattern-.77)*3.6 + B.x*.86 + A.y*.48);
        float caustic = 1.-smoothstep(.005,.093+fwidth(focus)*.48,focus);
        float fade = 1.-smoothstep(1650.,6200.,Depth);
        return float3(1.0,1.03,1.05) * (1.+(caustic-.2)*.41*fade);
    """, {"Pattern": (pack, "R"), "A": a, "B": b, "Depth": g.node("PixelDepth")})
    g.node("SingleLayerWaterMaterialOutput", {"ScatteringCoefficients": scatter,
           "AbsorptionCoefficients": absorb, "PhaseG": g.const(.14), "ColorScaleBehindWater": under})
    g.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_SINGLE_LAYER_WATER)
    return g.finish()


def tail(g):
    """Bend the long hair behind the body. ARallyPlayer::SwingHair writes the two offsets on the mesh every frame."""
    where = {}
    for name, index in (("Middle", 0), ("Tip", 4)):
        where[name] = g.node("VectorParameter", parameter_name="Hair " + name, default_value=unreal.LinearColor(0., 0., 0., 0.),
                             use_custom_primitive_data=True, primitive_data_index=index)
    return g.custom("Trailing hair", """
        // From the nape to the waist, at the back only. The rest of the hair stays on the head.
        float along = saturate((145. - Bind.z) / 48.) * smoothstep(7., 12., abs(Bind.y));
        float3 bend = 2. * Middle.xyz - .5 * Tip.xyz;
        return (2. * along * (1. - along) * bend + along * along * Tip.xyz) * On;
    """, {"Bind": g.node("PreSkinnedPosition"), **where, "On": g.scalar("Tail", 0.)})


def clothes(g):
    """Swing the loose hem and let the shirt give under an arm. ARallyPlayer::SwingCloth writes the numbers on the mesh every frame."""
    values = {}
    for index, name in enumerate(("Hem", "ShoulderL", "AlongL", "InL", "ShoulderR", "AlongR", "InR")):
        values[name] = g.node("VectorParameter", parameter_name=name, default_value=unreal.LinearColor(0., 0., 0., 0.),
                              use_custom_primitive_data=True, primitive_data_index=8 + 4 * index)
    position = g.node("WorldPosition", world_position_shader_offset=
                      unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    return g.custom("Clothes", """
        // Both hems sit between 72 and 80 cm. The waistband, socks and shoes stay where they are.
        float hem = smoothstep(60., 71., Bind.z) * (1. - smoothstep(79., 98., Bind.z));
        float3 offset = hem * Hem.xyz;
        offset -= min(0., dot(offset, Nrm)) * Nrm;

        // The sleeve tapers to a snug cuff. Where the arm meets the body it presses flat on it, its front
        // edge eases in so the line down the chest stays clean, and the shirt beside it gives a little.
        // The shirt keeps its shape first: any more and the chest looks pinched.
        const float press = 5.9, taper = .9;
        [unroll] for (int side = 0; side < 2; ++side) {
            float3 along = side == 0 ? AlongL.xyz : AlongR.xyz, into = side == 0 ? InL.xyz : InR.xyz;
            float size = length(along), room = length(into);
            if (size < 1. || room < 1.) continue;
            along /= size;
            into /= room;
            float3 ahead = side == 0 ? cross(along, into) : cross(into, along);
            float3 from = World - (side == 0 ? ShoulderL.xyz : ShoulderR.xyz);
            float down = dot(from, along), deep = dot(from, into), front = dot(from, ahead), beside = abs(front);
            float shirt = 1. - smoothstep(15.5, 19., side == 0 ? Bind.x : -Bind.x);
            float sleeve = (1. - shirt) * step(98., Bind.z) * step(abs(Bind.x), 33.);
            // The seam under the arm stays put, or a gap opens beside it.
            float loose = sleeve * smoothstep(19., 22., abs(Bind.x));

            float ease = .6 * loose * smoothstep(5., 9., down) * smoothstep(-3., 2., deep) * smoothstep(-2., 3., front);
            ease *= 1. - smoothstep(17., 22., room);
            float3 shape = -ease * (.85 * ahead + .35 * into);
            front -= .85 * ease;
            deep -= .35 * ease;
            float snug = taper * loose * smoothstep(4., 12., down) / max(1., length(float2(front, deep)));
            shape -= snug * (front * ahead + deep * into);
            deep -= snug * deep;

            float over = deep - (press - .6);
            float flatten = .85 * .5 * (over + sqrt(over * over + .16)) * step(-2., over);
            flatten *= sleeve * smoothstep(2., 7., down) * (1. - smoothstep(19., 22., down)) * (1. - smoothstep(16., 21., room));

            // Only beside the sleeve. Below the cuff the bare arm simply rests on the shirt.
            float give = press + .5 - taper - 12. * (1. - smoothstep(-5., 4., down)) - deep;
            give = .5 * (give + sqrt(give * give + .36)) * (1. - smoothstep(3., 14., beside)) * (1. - smoothstep(14., 21., down));
            give *= shirt * smoothstep(-11., -7., deep);
            give *= smoothstep(98., 104., Bind.z) * (1. - smoothstep(132., 143., Bind.z));
            offset += shape + (tanh(give) - flatten) * into;
        }
        return offset;
    """, {"Bind": g.node("PreSkinnedPosition"), "Nrm": g.node("VertexNormalWS"), "World": position, **values})


def covered_skin(g, enabled, more=None):
    # The collar moves with the clavicles, and the hem of the calf has more
    # ankle influence than the sock. Keep the covered skin just inside the
    # cloth as those joints rotate. Taper off before the exposed skin.
    inset = g.custom("Collar and sock clearance", """
        float collar = 1. - smoothstep(7.8, 10.1, abs(Bind.x));
        collar *= smoothstep(131., 135., Bind.z) * (1.-smoothstep(140.7, 142.85, Bind.z));
        float sock = 1. - smoothstep(14.6, 20., Bind.z);
        return -Normal * (1.61 * collar + 1.46 * sock) * Skin;
    """, {"Bind": g.node("PreSkinnedPosition"), "Normal": g.node("VertexNormalWS"), "Skin": enabled})
    g.output(g.node("Add", {"A": inset, "B": more}) if more else inset, P.MP_WORLD_POSITION_OFFSET)


RESPONSE = {
    # Roughness, specular, metal, reflected light, warmth, contour, gloss band
    "Skin":  (.53, .33, 0., 2540., .94, 1780., 0.),
    "Satin": (.57, .42, 0., 1750., .18, 2190., 0.),
    "Hair":  (.36, .42, 0., 1860., .41, 2870., 1120.),
    "Iris":  (.24, .48, 0., 5940., .50,  310., 0.),
    "Gold":  (.26, .5, 1., 2890., 1., 3280., 270.)
}


def tuned(name, parent, values, **more):
    """One surface of a character, from a line of the table above."""
    m = create(name, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew)
    GRAPH.set_material_instance_parent(m, parent)
    names = ("Roughness", "Specular", "Metal", "Bounce", "Warmth", "EdgeLight", "Band")
    for key, value in {**dict(zip(names, values)), **more}.items():
        if not GRAPH.set_material_instance_scalar_parameter_value(m, key, value):
            raise RuntimeError("Missing player parameter " + key)
    GRAPH.update_material_instance(m)
    ASSET.save_loaded_asset(m)
    return m


def sportswear(family, crowd=None):
    """The solid body receives the sun, sky, soft indirect colour and shadows. Guests share it, and bring their own movement."""
    g = Material("Guest" + family if crowd else family, skeletal=not crowd)
    tint = g.node("VertexColor")
    if crowd:
        g.output(crowd(g), P.MP_WORLD_POSITION_OFFSET)
    if family == "Jersey" and crowd:
        g.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_CLOTH)
        g.output(g.mul(tint, g.scalar("Fibre", .62)), P.MP_SUBSURFACE_COLOR)
        g.output(g.scalar("Cloth", .41), P.MP_CUSTOM_DATA0)
    elif family == "Jersey":
        g.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_CLOTH)
        g.output(clothes(g), P.MP_WORLD_POSITION_OFFSET)
        # Anchor the knit to the bind pose so it follows the fabric. Filter it
        # out at the match distance, long before it can alias as moving grain.
        coord = g.node("VertexInterpolator", {"": g.node("PreSkinnedPosition")})
        tint = g.custom("Piqué", """
            float2 pattern = float2(Pos.y + .61*Pos.x, Pos.z - .27*Pos.x) * 1.58;
            float2 width = fwidth(pattern);
            float fade = 1.-smoothstep(.18,.47,max(width.x,width.y));
            float2 stitch = cos(pattern * 6.2831853);
            return Dye * (1. + .096 * fade * stitch.x * stitch.y);
        """, {"Dye": tint, "Pos": coord})
        g.output(g.mul(tint, g.scalar("Fibre", .62)), P.MP_SUBSURFACE_COLOR)
        g.output(g.scalar("Cloth", .41), P.MP_CUSTOM_DATA0)
    elif family == "Skin":
        g.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_PREINTEGRATED_SKIN)
        if not crowd:
            covered_skin(g, g.const(1.))
        g.output(g.mul(tint, g.node("Constant3Vector", constant=unreal.LinearColor(.34, .16, .13, 1.))),
                 P.MP_SUBSURFACE_COLOR)
        g.output(g.scalar("Density", .51), P.MP_OPACITY)
    elif family == "Player" and not crowd:
        g.output(tail(g), P.MP_WORLD_POSITION_OFFSET)
    g.output(tint, P.MP_BASE_COLOR)
    g.output(g.scalar("Metal", 0.), P.MP_METALLIC)
    g.output(g.scalar("Roughness", .56), P.MP_ROUGHNESS)
    g.output(g.scalar("Specular", .42), P.MP_SPECULAR)
    bounce = g.custom("Warm bounce and cool edge", """
        float3 n = normalize(Nrm);
        float facing = saturate(dot(n, ToEye));
        float wrap = 0.42 + 0.58 * saturate(1.0 - n.z);
        float3 warm = float3(1.07, 0.89, 0.81);
        float3 sky = float3(0.68, 0.87, 1.0);
        float3 bounce = Dye * lerp(sky, warm, Warmth) * Fill * wrap;
        float high = saturate(0.5 + dot(n, float3(0.0, -0.42, 0.62)));
        float edge = pow(1.0 - facing, 3.0) * high;
        float band = 1.0 - smoothstep(0.045, 0.26, abs(n.z - 0.32));
        float3 sheen = pow(max(Dye, 0.001), 0.52);
        return bounce + sky * (0.3 + 0.7 * sheen) * edge * Rim + sheen * band * band * Gloss;
    """, {"Dye": tint, "Nrm": g.node("PixelNormalWS"), "ToEye": g.node("CameraVectorWS"),
          "Fill": g.scalar("Bounce", 1400.), "Warmth": g.scalar("Warmth", .30),
          "Rim": g.scalar("EdgeLight", 1750.), "Gloss": g.scalar("Band", 0.)})
    g.output(bounce, P.MP_EMISSIVE_COLOR)
    return g.finish()


def mood():
    """Where the ball is and how the guests feel. Court 01 writes these every frame. See RallyCrowd.h."""
    path = FOLDER + "/MPC_Crowd"
    if ASSET.does_asset_exist(path):
        found = unreal.load_asset(path)
        if not isinstance(found, unreal.MaterialParameterCollection):
            raise TypeError(f"Unexpected asset at {path}")
        return found
    made = TOOLS.create_asset(
        "MPC_Crowd", FOLDER, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    scalars = []
    for name in ("Clap", "Cheer"):
        item = unreal.CollectionScalarParameter()
        item.set_editor_property("parameter_name", name)
        item.set_editor_property("default_value", 0.)
        scalars.append(item)
    ball = unreal.CollectionVectorParameter()
    ball.set_editor_property("parameter_name", "Ball")
    ball.set_editor_property("default_value", unreal.LinearColor(0., 0., 90., 0.))
    made.set_editor_property("scalar_parameters", scalars)
    made.set_editor_property("vector_parameters", [ball])
    ASSET.save_loaded_asset(made)
    return made


def athlete():
    """Keep the models' painted colours, with separate surface responses."""
    bases = {name: sportswear(name) for name in ("Player", "Skin", "Jersey")}
    result = {}
    for part, values in RESPONSE.items():
        base = bases[{"Skin": "Skin", "Satin": "Jersey"}.get(part, "Player")]
        result[part] = tuned("MI_Solis_" + part, base, values, **({"Tail": 1.} if part == "Hair" else {}))

    clear_player()
    return result


def clear_player():
    g = Material("Clear", skeletal=True)
    g.asset.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    g.asset.set_editor_property("allow_translucent_custom_depth_writes", True)
    g.asset.set_editor_property("opacity_mask_clip_value", .08)
    g.asset.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    g.asset.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    g.asset.set_editor_property("enable_responsive_aa", True)
    cloth = g.mul(clothes(g), g.scalar("ClothSlot", 0.))
    covered_skin(g, g.scalar("SkinSlot", 0.), g.node("Add", {"A": tail(g), "B": cloth}))
    tint = g.node("VertexColor")
    edge = g.node("Fresnel", base_reflect_fraction=0., exponent=1.84)
    # The whole body is see-through while the ball is live, so it never hides the table.
    # The player's shadow belongs on the court. Sampling the noisy soft
    # shadow map on a transparent surface made the moving arms sparkle.
    g.output(g.custom("Daylight contour", """
        float3 n = normalize(Nrm);
        float light = dot(n, float3(-.42,.53,.735));
        float day = .78 * smoothstep(-.11, .88, light) + .22 * smoothstep(.14,.31,light);
        float3 sky = lerp(float3(.98,.78,.82),float3(.75,.98,1.21),saturate(.54+.63*n.z));
        float3 diffuse = Dye * (2880. * sky + day * float3(12000.,9720.,7850.));
        float3 rim = Edge * (float3(1640.,2450.,3190.) + 2100. * Dye);
        float band = pow(saturate(dot(n, normalize(ToEye + float3(-.3,.56,.735)))), 23.);
        return diffuse + rim + band * (750. + 2720. * Dye);
    """, {"Dye": tint, "Edge": edge, "Nrm": g.node("PixelNormalWS"),
          "ToEye": g.node("CameraVectorWS")}), P.MP_EMISSIVE_COLOR)
    # A fixed separation in centimetres breaks up the outline on a curved
    # shoulder or calf. Match the tolerance to this pixel's actual footprint.
    opacity = g.custom("Single visible layer", """
        float slope = min(1.55, fwidth(Zeye));
        float behind = Zeye - Front.r;
        float cover = 1.0 - smoothstep(0.17 + slope * 0.66, 0.39 + slope * 1.16, behind);
        return cover * lerp(1.0, lerp(0.34, 0.62, saturate(Edge)), Fade);
    """, {"Zeye": g.node("PixelDepth"),
          "Front": g.node("SceneTexture", scene_texture_id=unreal.SceneTextureId.PPI_CUSTOM_DEPTH),
          "Edge": edge, "Fade": g.scalar("Clear", 1.)}, scalar=True)
    g.output(opacity, P.MP_OPACITY)
    g.finish()


def build(folder, materials):
    textures(folder)
    athlete()
    bases = {}
    for name, (roughness, metal) in materials.items():
        family = {
            "Glass": "Glass", "Lamp": "Bright", "Foliage": "Leaf",
            "Sea": "Water", "Pool": "Water", "Mosaic": "Mosaic", "Cloth": "Canvas", "Pearl": "Ball",
            "Mesh": "Net", "Court": "Court", "Playing": "Playing",
            "Catamaran": "Boat", "Pennant": "Pennant"
        }.get(name, "Grain" if name in TREATMENT else "Plain")
        if family not in bases:
            bases[family] = master(family)
        inst = create("M_SP_" + name, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew)
        GRAPH.set_material_instance_parent(inst, bases[family])
        params = {} if family == "Net" else {"Metal": metal, "Roughness": roughness}
        if family == "Water":
            basin = name == "Pool"
            params = {"Roughness": roughness, "Basin": float(basin),
                      "Bend": 1.071 if basin else 1.034, "SurfaceWeight": .021 if basin else .044}
        if name in TREATMENT:
            kind, params["Tiling"] = TREATMENT[name]
            for slot, suffix in (("Surface", "Pack"), ("Detail", "N")):
                tile = unreal.load_asset(f"{TILES}/T_SP_{kind}_{suffix}")
                if not GRAPH.set_material_instance_texture_parameter_value(inst, slot, tile):
                    raise RuntimeError("Missing texture input " + slot)
        if family == "Bright":
            params["Fill"] = 510.
        for key, value in params.items():
            if not GRAPH.set_material_instance_scalar_parameter_value(inst, key, value):
                raise RuntimeError(f"Missing {family} parameter {key}")
        GRAPH.update_material_instance(inst)
        ASSET.save_loaded_asset(inst)
    unreal.log(f"Solis surfaces built from {len(bases)} masters.")
