"""Imports the arcade paddle's textures and builds its materials. Run in the editor. Safe to run again."""
import glob
import os
import unreal

SOURCE = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()), "Art/Shared/Textures")
TEXTURES, SURFACES = "/Game/Rally/Textures", "/Game/Rally/Surfaces"
assets = unreal.EditorAssetLibrary
edit = unreal.MaterialEditingLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
P = unreal.MaterialProperty
WHITE, FLAT = "/Engine/EngineResources/WhiteSquareTexture", "/Engine/EngineMaterials/DefaultNormal"


def textures():
    tasks = []
    for path in sorted(glob.glob(SOURCE + "/*.png")):
        task = unreal.AssetImportTask()
        task.filename, task.destination_path = path, TEXTURES
        task.automated, task.replace_existing, task.save = True, True, False
        tasks.append(task)
    tools.import_asset_tasks(tasks)
    for path in assets.list_assets(TEXTURES):
        t = unreal.load_asset(path)
        name = t.get_name()
        if name.endswith("_Normal"):
            t.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            t.set_editor_property("srgb", False)
            # The maps follow the OpenGL convention.
            t.set_editor_property("flip_green_channel", True)
        elif name.endswith("_ORM"):
            t.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
            t.set_editor_property("srgb", False)
        assets.save_loaded_asset(t)
    return len(tasks)


class Graph:
    """A few helpers to write a material as code."""

    def __init__(self, name, **settings):
        path = f"{SURFACES}/{name}"
        self.m = unreal.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, SURFACES, unreal.Material, unreal.MaterialFactoryNew())
        edit.delete_all_material_expressions(self.m)
        if settings.get("blend_mode") != unreal.BlendMode.BLEND_TRANSLUCENT and settings.get("shading_model") != unreal.MaterialShadingModel.MSM_SINGLE_LAYER_WATER:
            self.m.set_editor_property("used_with_nanite", True)
        for key, value in settings.items():
            self.m.set_editor_property(key, value)
        self.y = 0

    def node(self, kind, inputs=None, **settings):
        self.y += 120
        n = edit.create_material_expression(self.m, getattr(unreal, "MaterialExpression" + kind), -900 + 300 * (self.y // 1800), self.y % 1800)
        for key, value in settings.items():
            n.set_editor_property(key, value)
        for pin, source in (inputs or {}).items():
            self.link(source, n, pin)
        return n

    @staticmethod
    def link(source, to, pin):
        node, out = source if isinstance(source, tuple) else (source, "")
        if not edit.connect_material_expressions(node, out, to, pin):
            raise RuntimeError(f"cannot connect {node.get_name()}.{out} to {to.get_name()}.{pin}")

    def out(self, source, slot):
        node, pin = source if isinstance(source, tuple) else (source, "")
        if not edit.connect_material_property(node, pin, slot):
            raise RuntimeError(f"cannot connect {node.get_name()}.{pin} to {slot}")

    def scalar(self, name, value):
        return self.node("ScalarParameter", parameter_name=name, default_value=value)

    def colour(self, name, value):
        return self.node("VectorParameter", parameter_name=name, default_value=unreal.LinearColor(*value))

    def map(self, name, default, kind, uv=None):
        n = self.node("TextureSampleParameter2D", parameter_name=name, texture=unreal.load_asset(default), sampler_type=kind)
        if uv:
            self.link(uv, n, "UVs")
        return n

    def mul(self, a, b):
        return self.node("Multiply", {"A": a, "B": b})

    def add(self, a, b):
        return self.node("Add", {"A": a, "B": b})

    def done(self):
        edit.recompile_material(self.m)
        assets.save_loaded_asset(self.m)
        return self.m


S = unreal.MaterialSamplerType


def surface():
    """Base colour, normal and packed maps, all optional. Plain colours use the same material with white maps."""
    g = Graph("M_Surface")
    base = g.map("BaseColorMap", WHITE, S.SAMPLERTYPE_COLOR)
    normal = g.map("NormalMap", FLAT, S.SAMPLERTYPE_NORMAL)
    orm = g.map("OrmMap", TEXTURES + "/T_White_ORM", S.SAMPLERTYPE_MASKS)
    colour = g.mul((base, "RGB"), g.colour("Tint", (1, 1, 1, 1)))
    g.out((normal, "RGB"), P.MP_NORMAL)
    g.out(g.mul((orm, "G"), g.scalar("Roughness", 1.0)), P.MP_ROUGHNESS)
    g.out(g.mul((orm, "B"), g.scalar("Metallic", 1.0)), P.MP_METALLIC)
    g.out((orm, "R"), P.MP_AMBIENT_OCCLUSION)
    # Large soft variation in world space keeps a surface from looking like one repeated tile.
    noise = g.node("Noise", scale=0.004, levels=3, output_min=-1.0, output_max=1.0, turbulence=False)
    shade = g.add(g.node("Constant", r=1.0), g.mul(noise, g.scalar("Variation", 0.0)))
    g.out(g.mul(colour, shade), P.MP_BASE_COLOR)
    return g.done()


def instances(parent):
    plain = {"Microcell_sponge": ((0.451, 0.016, 0.023), 0.81, 0), "Sea_glass": ((0.107, 0.361, 0.342), 0.21, 0.32),
             "Sea_glass_back": ((0.107, 0.361, 0.342), 0.21, 0.32)}
    made = []

    def instance(name):
        path = f"{SURFACES}/M_{name}"
        i = unreal.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(f"M_{name}", SURFACES, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(i, parent)
        made.append(name)
        return i

    for path in sorted(glob.glob(SOURCE + "/*_BaseColor.png")):
        name = os.path.basename(path)[2:-len("_BaseColor.png")]
        i = instance(name)
        for slot, suffix in (("BaseColorMap", "BaseColor"), ("NormalMap", "Normal"), ("OrmMap", "ORM")):
            edit.set_material_instance_texture_parameter_value(i, slot, unreal.load_asset(f"{TEXTURES}/T_{name}_{suffix}"))
        assets.save_loaded_asset(i)
    for name, (tint, rough, metal) in plain.items():
        i = instance(name)
        edit.set_material_instance_vector_parameter_value(i, "Tint", unreal.LinearColor(*tint, 1))
        edit.set_material_instance_scalar_parameter_value(i, "Roughness", rough)
        edit.set_material_instance_scalar_parameter_value(i, "Metallic", metal)
        assets.save_loaded_asset(i)
    return made


count = textures()
[count, instances(surface())]
