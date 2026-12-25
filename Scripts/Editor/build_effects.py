"""Author Solis effects with the Unreal 5.9 editor Niagara and Python toolsets.

Use the Python scripting tool to run this file with runpy, then await
build(call_tool). Running as a normal script just refreshes audio and the bank.
"""
import hashlib
from pathlib import Path
import json
import unreal

SOURCE = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())) / "Art/Exports/SolisAudio"
FX, AUDIO = "/Game/Rally/Solis/Effects", "/Game/Rally/Solis/Audio"
SYSTEMS = {"hit": "NS_Rubber", "bounce": "NS_Skip", "confetti": "NS_MatchPoint"}
GROUPS = ("paddle_soft", "paddle_medium", "paddle_hard", "paddle_brush", "table", "net", "floor",
          "swish", "step", "squeak", "point_won", "point_lost", "game_won", "sea_loop", "breeze_loop",
          "ui_join", "ui_tap", "gull", "crowd_clap", "crowd_cheer", "crowd_gasp", "crowd_loop",
          "music_base_loop", "music_lead_loop")
TEMPLATES = "/Niagara/DefaultAssets/Templates/Emitters/"
TOOL = "NiagaraToolsets.NiagaraToolset_System."
assets = unreal.EditorAssetLibrary
edit = unreal.MaterialEditingLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
P = unreal.MaterialProperty


def made(name, folder, kind, factory):
    path = f"{folder}/{name}"
    return unreal.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, folder, kind, factory)


def ball_path():
    """Vertex colour carries the spin tint and how much it covers. Shadow corners sample a soft disc."""
    m = made("M_BallPath", FX, unreal.Material, unreal.MaterialFactoryNew())
    edit.delete_all_material_expressions(m)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("disable_depth_test", False)
    # Same pass as the translucent athlete so the shoe occlusion can draw
    # underneath, while the fast-moving trail stays above both layers.
    m.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    m.set_editor_property("enable_responsive_aa", True)
    uv = edit.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, -900, 0)
    tint = edit.create_material_expression(m, unreal.MaterialExpressionVertexColor, -900, 200)
    scene = edit.create_material_expression(m, unreal.MaterialExpressionSceneColor, -900, 400)
    normal = edit.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -900, 600)
    axis = edit.create_material_expression(m, unreal.MaterialExpressionVertexTangentWS, -900, 700)
    view = edit.create_material_expression(m, unreal.MaterialExpressionCameraVectorWS, -900, 800)

    # Where the ball is from the camera, in centimetres. The game moves it every frame.
    ball = edit.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -1200, 900)
    ball.set_editor_property("parameter_name", "Ball")
    ball.set_editor_property("default_value", unreal.LinearColor(0., 0., -1000000., 2.))
    eye = edit.create_material_expression(m, unreal.MaterialExpressionCameraPositionWS, -1200, 1100)
    to_ball = edit.create_material_expression(m, unreal.MaterialExpressionSubtract, -900, 950)
    if not all((edit.connect_material_expressions(ball, "", to_ball, "A"),
                edit.connect_material_expressions(eye, "", to_ball, "B"))):
        raise RuntimeError("Could not wire the flight material")

    def code(kind, y, text):
        node = edit.create_material_expression(m, unreal.MaterialExpressionCustom, -420, y)
        pins = []
        for name in ("UV", "Tint", "Cover", "Scene", "Normal", "Axis", "View", "ToBall", "BallSize"):
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", name)
            pins.append(pin)
        node.set_editor_property("inputs", pins)
        node.set_editor_property("output_type", kind)
        node.set_editor_property("code", text)
        wires = ((uv, "", "UV"), (tint, "", "Tint"), (tint, "A", "Cover"), (scene, "", "Scene"),
                 (normal, "", "Normal"), (axis, "", "Axis"), (view, "", "View"),
                 (to_ball, "", "ToBall"), (ball, "A", "BallSize"))
        if not all(edit.connect_material_expressions(source, pin, node, name) for source, pin, name in wires):
            raise RuntimeError("Could not wire the flight material")
        return node

    # The ribbon marks itself with a U of 2.5. It is lightly tinted glass: what is behind takes some of its colour,
    # so the table shows through without greying a yellow trail. It covers most along the middle and thins out
    # toward the long edges. Only one layer counts, although the near and far side both draw.
    # Light matches the fixed daylight exposure of the Solis court.
    light = code(unreal.CustomMaterialOutputType.CMOT_FLOAT3, -120, """
        float3 own = Tint.rgb * 13900.;
        if (UV.x < 1.5) return own;
        float3 glass = Tint.rgb / max(max(Tint.r, max(Tint.g, Tint.b)), 1e-3);
        // Measured around the ribbon's own axis, so it looks the same from the side and from behind.
        float3 along = normalize(Axis);
        float3 across = normalize(View - along * dot(View, along) + 1e-4);
        float cover = Cover * smoothstep(0., 1., abs(dot(normalize(Normal), across)));
        return lerp(Scene.rgb * lerp(1., glass, .35 * saturate(cover / .8)), own, cover);
    """)
    alpha = code(unreal.CustomMaterialOutputType.CMOT_FLOAT1, 160, """
        // The camera often looks along the trail, so leave the ball's own outline clear.
        float miss = length(ToBall - View * dot(ToBall, View));
        if (UV.x > 1.5) return saturate(12. * Cover) * smoothstep(BallSize, 1.12 * BallSize, miss);
        return Cover * (1. - smoothstep(.24, 1., length(2. * UV - 1.)));
    """)
    if not all((edit.connect_material_property(light, "", P.MP_EMISSIVE_COLOR),
                edit.connect_material_property(alpha, "", P.MP_OPACITY))):
        raise RuntimeError("Could not wire the flight material")
    edit.recompile_material(m)
    assets.save_loaded_asset(m)
    return m


def glow(name, shape, usage):
    """Unlit particle colour with the sprite mask in UV space."""
    m = made(name, FX, unreal.Material, unreal.MaterialFactoryNew())
    edit.delete_all_material_expressions(m)
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property(usage, True)

    def node(kind, y, **settings):
        n = edit.create_material_expression(m, getattr(unreal, "MaterialExpression" + kind), -600, y)
        for key, value in settings.items():
            n.set_editor_property(key, value)
        return n

    tint = node("ParticleColor", 0)
    level = node("EyeAdaptationInverse", 400)
    bright = node("Multiply", 100)
    strong = node("Multiply", 50, const_b=1.64)
    edit.connect_material_expressions(tint, "", strong, "A")
    edit.connect_material_expressions(strong, "", bright, "A")
    edit.connect_material_expressions(level, "", bright, "B")
    mask = node("Custom", 300, code=shape, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    pin = unreal.CustomInput()
    pin.set_editor_property("input_name", "UV")
    mask.set_editor_property("inputs", [pin])
    edit.connect_material_expressions(node("TextureCoordinate", 200), "", mask, "UV")
    alpha = node("Multiply", 500)
    edit.connect_material_expressions(tint, "A", alpha, "A")
    edit.connect_material_expressions(mask, "", alpha, "B")
    edit.connect_material_property(bright, "", P.MP_EMISSIVE_COLOR)
    edit.connect_material_property(alpha, "", P.MP_OPACITY)
    edit.recompile_material(m)
    assets.save_loaded_asset(m)
    return m


def paper():
    """Confetti is real paper in the real sun, so it is lit."""
    m = made("M_FxPaper", FX, unreal.Material, unreal.MaterialFactoryNew())
    edit.delete_all_material_expressions(m)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("used_with_niagara_sprites", True)
    tint = edit.create_material_expression(m, unreal.MaterialExpressionParticleColor, -400, 0)
    rough = edit.create_material_expression(m, unreal.MaterialExpressionConstant, -400, 200)
    rough.set_editor_property("r", 0.5)
    edit.connect_material_property(tint, "", P.MP_BASE_COLOR)
    edit.connect_material_property(rough, "", P.MP_ROUGHNESS)
    edit.recompile_material(m)
    assets.save_loaded_asset(m)
    return m


def kind(short):
    return {"refPath": {"float": "/Script/Niagara.NiagaraFloat", "int": "/Script/Niagara.NiagaraInt32", "colour": "/Script/CoreUObject.LinearColor",
                        "vec2": "/Script/CoreUObject.Vector2f", "vec3": "/Script/CoreUObject.Vector3f"}[short]}


def literal(short, v):
    if short in ("float", "int"):
        return {"struct": kind(short), "value": {"value": v}}
    return {"struct": kind(short), "value": dict(zip({"colour": "rgba", "vec2": "xy", "vec3": "xyz"}[short], v))}


class System:
    def __init__(self, name, **user):
        path = f"{FX}/{name}"
        self.name, self.ref, self.user = name, {"refPath": f"{path}.{name}"}, user

    async def start(self):
        await call_tool(TOOL + "CreateNiagaraSystem", assetName=self.name, assetPath=FX, templateSystem={"refPath": "/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst"})
        for name in ("RibbonTrailFollower", "OmnidirectionalBurst", "Ribbon_Trail_Leader"):
            await call_tool(TOOL + "RemoveEmitter", emitterRef={"system": self.ref, "emitterName": name})
        await call_tool(TOOL + "AddUserVariables", system=self.ref, variablesToAdd=[
            {"name": "User." + n, "type": {"classStructOrEnum": kind(t)}, "defaultValue": literal(t, v), "description": ""} for n, (t, v) in self.user.items()])
        return self

    async def emitter(self, name, template):
        await call_tool(TOOL + "AddEmitter", system=self.ref, templateEmitter={"refPath": f"{TEMPLATES}{template}.{template}"}, emitterName=name)
        self.at = {"system": self.ref, "emitterName": name}

    async def put(self, script, module, name, value):
        ref = {**self.at, "scriptName": script, "moduleName": module, "inputNameStack": [name]}
        if isinstance(value, str) and value.startswith("="):
            data = {"struct": {"refPath": "/Script/NiagaraEditor.NiagaraExt_StackInputData_HlslExpression"}, "value": {"hlslExpression": value[1:]}}
        elif isinstance(value, str):
            schema = await call_tool(TOOL + "GetStackInputSchema", stackInputRef=ref)
            schema = schema if isinstance(schema, dict) else json.loads(schema)
            entry = next(e for e in schema["enumEntries"] if e["displayName"] == value)
            data = {"struct": {"refPath": "/Script/NiagaraEditor.NiagaraExt_StackInputData_Enum"},
                    "value": {"enum": schema["type"]["classStructOrEnum"], "enumName": entry["name"], "displayName": value}}
        elif isinstance(value, bool):
            data = {"struct": {"refPath": "/Script/Niagara.NiagaraBool"}, "value": {"value": -1 if value else 0}}
        else:
            data = literal("int" if isinstance(value, int) else "float" if isinstance(value, float) else {2: "vec2", 3: "vec3", 4: "colour"}[len(value)], value)
        await call_tool(TOOL + "SetStackInputData", stackInputRef=ref, inputData=data)

    async def born(self, **values):
        for name, value in values.items():
            await self.put("ParticleSpawnScript", "InitializeParticle", name.replace("_", " "), value)

    async def module(self, script, path):
        await call_tool(TOOL + "AddModule", moduleLocationRef={**self.at, "scriptName": script}, moduleAsset={"refPath": path})

    async def drop(self, script, *modules):
        for module in modules:
            await call_tool(TOOL + "RemoveModule", moduleRef={**self.at, "scriptName": script, "moduleName": module})

    async def live(self, **formulas):
        """Formulas worked out every frame for each particle."""
        types = {"Color": "colour", "SpriteSize": "vec2", "SpriteFacing": "vec3"}
        zero = {"colour": (1, 1, 1, 1), "vec2": (1, 1), "float": 1.0, "vec3": (0, 0, 1)}
        made = await call_tool(TOOL + "AddSetParametersModule", moduleLocationRef={**self.at, "scriptName": "ParticleUpdateScript"}, parameters=[
            {"variable": {"name": "Particles." + n, "type": {"classStructOrEnum": kind(types[n])}}, "defaultValue": literal(types[n], zero[types[n]])} for n in formulas])
        made = made if isinstance(made, dict) else json.loads(made)
        for name, formula in formulas.items():
            await self.put("ParticleUpdateScript", made["moduleName"], "Particles." + name, formula)

    async def fade(self, power):
        """Alpha falls away with age. Higher powers fade sooner."""
        for name, value in (("ScaleRGB", False), ("ScaleA", True), ("Scale Alpha", f"=pow(saturate(1.0 - {AGE}), {power})")):
            await self.put("ParticleUpdateScript", "ScaleColor", name, value)

    async def look(self, material, **settings):
        values = {"Material": {"refPath": material.get_path_name()}, "bCastShadows": False, **settings}
        await call_tool(TOOL + "SetRendererData", rendererRef={**self.at, "rendererIndex": 0}, rendererData={"propertyValues": json.dumps(values)})

    async def finish(self):
        state = str(await call_tool(TOOL + "GetSystemCompileState", system=self.ref))
        system = unreal.load_asset(self.ref["refPath"])
        assets.save_loaded_asset(system)
        return system, "ok" if "'bHasErrors': False" in state else state[:3000]


AGE = "Particles.NormalizedAge"
CHANCE = "frac(sin(float(Particles.UniqueID) * 12.9898 + %s) * 43758.5453)"


async def burst(name, streak, table):
    """A spray of short streaks. Off the bat it is bright and quick, and off the table only a small flick."""
    s = await System(name, Colour=("colour", (1, 0.2, 0.3, 1)), Power=("float", 0.5)).start()
    small = 0.19 if table else 0.43
    await s.emitter("Spray", "OmnidirectionalBurst")
    await s.put("EmitterUpdateScript", "SpawnBurst_Instantaneous", "Spawn Count", "=int(2.0 + 2.0 * User.Power)" if table else "=int(3.0 + 6.0 * User.Power)")
    await s.born(Lifetime_Min=0.05, Lifetime_Max=0.16, Color="=lerp(User.Colour, float4(1,1,1,1), 0.55 * %s)" % (CHANCE % "3.0"))
    await s.put("ParticleSpawnScript", "ShapeLocation", "Sphere Radius", 2.0)
    await s.put("ParticleSpawnScript", "AddVelocity", "Velocity Speed", f"=({90 * small} + {420 * small} * User.Power) * (0.45 + 0.55 * {CHANCE % '7.0'})")
    if not table:
        await s.put("ParticleSpawnScript", "AddVelocity", "Origin Offset", (0.0, 0.0, 0.0))
    await s.put("ParticleUpdateScript", "Drag", "Drag", 3.0)
    await s.drop("ParticleUpdateScript", "ScaleSpriteSize")
    await s.fade(0.8)
    await s.live(SpriteSize=f"=float2(0.7, (2.8 + 5.5 * User.Power) * (1.0 - 0.7 * {AGE}))")
    await s.look(streak, Alignment="VelocityAligned")
    return await s.finish()


async def confetti(material):
    s = await System(SYSTEMS["confetti"], Colour=("colour", (1, 0.2, 0.3, 1)), Count=("float", 120.0)).start()
    await s.emitter("Paper", "ConfettiBurst")
    await s.put("EmitterUpdateScript", "SpawnBurst_Instantaneous", "Spawn Count", "=int(User.Count)")
    await s.born(Lifetime_Min=2.2, Lifetime_Max=3.8, Uniform_Sprite_Size_Min=1.7, Uniform_Sprite_Size_Max=3.2,
                 Color="=rand(1.0) < 0.4 ? User.Colour : rand(1.0) < 0.34 ? float4(1,0.6,0.04,1) : rand(1.0) < 0.5 ? float4(0.02,0.5,0.55,1) : float4(0.95,0.95,0.92,1)")
    await s.look(material)
    return await s.finish()


def sounds():
    if not SOURCE.exists():
        raise FileNotFoundError("Run python3 Art/Solis/audio.py first")
    pending = []
    files = []
    found = {key: [] for key in GROUPS}
    for filename in sorted(SOURCE.glob("*.wav")):
        name = filename.stem
        head, _, suffix = name.rpartition("_")
        group = head if suffix.isdigit() else name
        if group not in found:
            raise ValueError(f"Unknown sound family {name}")
        digest = hashlib.sha256(filename.read_bytes()).hexdigest()
        path = f"{AUDIO}/{name}"
        files.append((path, group, digest))
        if assets.does_asset_exist(path):
            old = unreal.load_asset(path)
            if assets.get_metadata_tag(old, "SolisWave") == digest:
                continue
        task = unreal.AssetImportTask()
        task.filename, task.destination_path = str(filename), AUDIO
        task.automated, task.replace_existing, task.save = True, True, False
        pending.append(task)
    if pending:
        tools.import_asset_tasks(pending)
    for path, group, digest in files:
        wave = unreal.load_asset(path)
        if not isinstance(wave, unreal.SoundWave):
            raise RuntimeError(f"Audio failed to import {path}")
        found[group].append(wave)
        looping = group.endswith("_loop")
        wave.set_editor_property("looping", looping)
        if looping:
            wave.set_editor_property("virtualization_mode", unreal.VirtualizationMode.PLAY_WHEN_SILENT)
        if not looping or group.startswith("music_"):
            wave.set_editor_property("loading_behavior", unreal.SoundWaveLoadingBehavior.RETAIN_ON_LOAD)
        assets.set_metadata_tag(wave, "SolisWave", digest)
        assets.save_loaded_asset(wave)
    missing = [name for name in GROUPS if not found[name]]
    if missing:
        raise RuntimeError(f"Missing sound families {missing}")
    return found


def bank():
    systems = {key: unreal.load_asset(f"{FX}/{asset}") for key, asset in SYSTEMS.items()}
    for name, system in systems.items():
        if not isinstance(system, unreal.NiagaraSystem):
            raise RuntimeError(f"Missing system {name}. Run build through the editor toolset first.")
    spread = made("SA_Court", AUDIO, unreal.SoundAttenuation, unreal.SoundAttenuationFactory())
    attenuation = spread.get_editor_property("attenuation")
    attenuation.set_editor_property("attenuation_shape_extents", unreal.Vector(665., 0., 0.))
    attenuation.set_editor_property("falloff_distance", 2750.)
    spread.set_editor_property("attenuation", attenuation)
    assets.save_loaded_asset(spread)

    sources = sounds()
    kit = made("DA_Solis", FX, unreal.RallyEffectSet, unreal.DataAssetFactory())
    kit.set_editor_property("ball_path_material", ball_path())
    for key, value in {**systems, **sources, "spread": spread}.items():
        kit.set_editor_property(key, value)
    kit.set_editor_property("near_colour", unreal.LinearColor(1., .134, .122, 1.))
    kit.set_editor_property("far_colour", unreal.LinearColor(.13, .823, .657, 1.))
    assets.save_loaded_asset(kit)
    return {key: len(values) for key, values in sources.items()}


async def build(invoke):
    """Called from the Python toolset. Existing Niagara systems remain editable in the editor."""
    global call_tool
    call_tool = invoke
    streak = glow("M_Ray", "float2 p = abs(UV - 0.5) * 2.0; return 1.0 - smoothstep(0.7, 1.0, p.x / max(1e-3, 1.0 - p.y * p.y));", "used_with_niagara_sprites")
    states = {}
    for key, asset in SYSTEMS.items():
        if assets.does_asset_exist(f"{FX}/{asset}"):
            states[key] = "existing"
        elif key == "confetti":
            _, states[key] = await confetti(paper())
        else:
            _, states[key] = await burst(asset, streak, key == "bounce")
    return json.dumps({"systems": states, "sounds": bank()})


if __name__ == "__main__":
    unreal.log(str(bank()))
