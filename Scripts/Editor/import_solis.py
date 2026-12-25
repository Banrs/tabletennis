"""Rebuild the generated Solis level from Art/Solis/build.py. Run in UE 5.9."""
import hashlib
import json
import runpy
from collections import defaultdict
from pathlib import Path

import unreal

SOURCE = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())) / "Art/Exports/Solis"
LAND = "/Game/Rally/Solis"
MESHES = LAND + "/Meshes"
STAGE = "/Game/Rally/Maps/Solis"
ACTORS = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
LEVELS = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
ASSETS = unreal.EditorAssetLibrary
TAG = "SolisGenerated"
META = "SolisGLB"
PLAN = json.loads((SOURCE / "layout.json").read_text())


def require(path, kind):
    asset = unreal.load_asset(path)
    if not isinstance(asset, kind):
        raise RuntimeError(f"Missing {path} ({kind})")
    return asset


def load_mesh(path):
    pipeline = unreal.InterchangeGenericAssetsPipeline()
    materials = pipeline.get_editor_property("material_pipeline")
    materials.set_editor_property("import_materials", False)
    materials.get_editor_property("texture_pipeline").set_editor_property("import_textures", False)
    geometry = pipeline.get_editor_property("mesh_pipeline")
    geometry.set_editor_property("collision", False)
    geometry.set_editor_property("build_nanite", False)
    if path.stem in {"SM_Pool", "SM_Sandbank"} or path.stem.startswith(("SM_Match", "SM_Net", "SM_Lagoon", "SM_Headland")):
        geometry.set_editor_property("distance_field_resolution_scale", 0.)
    options = pipeline.get_editor_property("common_meshes_properties")
    options.set_editor_property("vertex_color_import_option", unreal.InterchangeVertexColorImportOption.IVCIO_REPLACE)
    params = unreal.ImportAssetParameters()
    params.set_editor_property("is_automated", True)
    params.set_editor_property("replace_existing", True)
    params.set_editor_property("override_pipelines", [unreal.SoftObjectPath(pipeline.get_path_name())])
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    if not manager.import_asset(MESHES, unreal.InterchangeManager.create_source_data(str(path)), params):
        raise RuntimeError(f"Could not import {path.name}")
    return require(f"{MESHES}/{path.stem}", unreal.StaticMesh)


def meshes(plan):
    changed = 0
    for name, info in plan["meshes"].items():
        path = SOURCE / f"{name}.glb"
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        asset = f"{MESHES}/{name}"
        mesh = require(asset, unreal.StaticMesh) if ASSETS.does_asset_exist(asset) else None
        if not mesh or ASSETS.get_metadata_tag(mesh, META) != digest:
            mesh = load_mesh(path)
            changed += 1
            ASSETS.set_metadata_tag(mesh, META, digest)
        seen = []
        for i, slot in enumerate(mesh.static_materials):
            surface = str(slot.material_slot_name)
            seen.append(surface)
            material = require(f"{LAND}/Surfaces/{surface}", unreal.MaterialInterface)
            if material != slot.material_interface:
                mesh.set_material(i, material)
        if set(seen) != set(info["slots"]):
            raise RuntimeError(f"{name} slot mismatch {seen} {info['slots']}")
        # Full resolution kit, particularly the subpixel net and embossing.
        settings = mesh.get_editor_property("nanite_settings")
        if settings.get_editor_property("enabled"):
            settings.set_editor_property("enabled", False)
            mesh.set_editor_property("nanite_settings", settings)
        ASSETS.save_loaded_asset(mesh)
    unreal.log(f"Checked all {len(plan['meshes'])} kit pieces. Imported {changed} GLBs.")
    return changed


def place(rec):
    x, y, z = rec["at"]
    return unreal.Transform(unreal.Vector(x * 100, -y * 100, z * 100),
                            unreal.Rotator(yaw=-rec["yaw"]), unreal.Vector(*([rec["scale"]] * 3)))


def spawn(cls, name, path="Play", position=None, rotation=None):
    actor = ACTORS.spawn_actor_from_class(cls, position or unreal.Vector(), rotation or unreal.Rotator())
    if not actor:
        raise RuntimeError(f"Failed to spawn {name}")
    actor.set_actor_label(name)
    actor.set_folder_path("Solis/" + path)
    actor.set_editor_property("tags", [unreal.Name(TAG)])
    return actor


def scenery(plan):
    groups = defaultdict(list)
    for record in plan["placements"]:
        groups[record["mesh"]].append(place(record))
    for key, group in groups.items():
        asset = require(f"{MESHES}/{key}", unreal.StaticMesh)
        if len(group) > 1:
            actor = spawn(unreal.RallyScenery, key[3:], "Grounds")
            comp = actor.get_editor_property("instances")
            comp.set_static_mesh(asset)
            comp.add_instances(group, False, False, False)
            if comp.get_instance_count() != len(group):
                raise RuntimeError("Instance count mismatch " + key)
        else:
            actor = spawn(unreal.StaticMeshActor, key[3:], "Court")
            comp = actor.static_mesh_component
            comp.set_static_mesh(asset)
            actor.set_actor_transform(group[0], False, False)
        comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        if key == "SM_Net":
            # Render behind the near player's transparent layer in either view.
            comp.set_editor_property("translucency_sort_priority", -15)
        if key in {"SM_Windbreak", "SM_Sideline", "SM_SidelineSun"}:
            # Newly instanced actors have empty cached bounds until the next
            # render tick. Check the imported sole on every world transform.
            sole = unreal.Vector(0., 0., asset.get_bounding_box().min.z)
            gaps = []
            for index in range(comp.get_instance_count()):
                xform = comp.get_instance_transform(index, True)
                base = unreal.MathLibrary.transform_location(xform, sole).z
                gaps.append(abs(base - 100. * plan["apron_z"]))
            if max(gaps) > .05:
                raise RuntimeError(f"{key} support error on the apron: {max(gaps) * 10.:.2f} mm")
            unreal.log(f"Solis {key} ({len(group)} boards) maximum base offset: {max(gaps) * 10.:.3f} mm")
        if key in {"SM_Pool", "SM_Sandbank"} or key.startswith(("SM_Lagoon", "SM_Headland")):
            comp.set_cast_shadow(False)
        if key in {"SM_Pool", "SM_Lagoon"}:
            comp.set_editor_property("affect_distance_field_lighting", False)
            comp.set_editor_property("visible_in_ray_tracing", False)
        if key in {"SM_Competition", "SM_Net", "SM_Hardcourt"}:
            low, high = plan["meshes"][key]["bounds"]
            center, extent = actor.get_actor_bounds(False)
            expected = unreal.Vector(*[50. * (high[i] - low[i]) for i in range(3)])
            if (extent - expected).length() > .25 or abs(center.z - (high[2] + low[2]) * 50.) > .1:
                raise RuntimeError(f"Bounds mismatch {key} {center} {extent} {expected}")
    return len(groups)


def service_hand(mesh):
    """Recover the painted gradients under the left hand's grip mask.

    These skins bind even the tips 74% to the wrist. Keep that firm grip
    on the paddle side. On the throwing side the joints need to articulate
    independently. Generate a court skin without changing the source rig.
    """
    name = mesh.get_name()
    path = f"{LAND}/Players/{name}_Service"
    src = SOURCE.parents[2] / "Content" / (mesh.get_path_name().split(".")[0][6:] + ".uasset")
    digest = hashlib.sha256(src.read_bytes()).hexdigest()
    key = "SolisServiceSkin"
    recipe = digest + "-1"
    # Reimporting a source skin may change the vertex order even if its
    # count stays the same. Start with a new duplicate and leave any older
    # level's references intact. Repeated builds of the same source reuse it.
    if ASSETS.does_asset_exist(path):
        current = require(path, unreal.SkeletalMesh)
        if not str(ASSETS.get_metadata_tag(current, key)).startswith(digest + "-"):
            path += "_" + digest[:12]
    if ASSETS.does_asset_exist(path):
        fitted = require(path, unreal.SkeletalMesh)
        tag = str(ASSETS.get_metadata_tag(fitted, key))
        if tag == recipe:
            return fitted
        if not tag.startswith(digest + "-"):
            raise RuntimeError(f"Another asset already occupies the generated skin path {path}")
    else:
        fitted = ASSETS.duplicate_asset(mesh.get_path_name().split(".")[0], path)
    original, target = unreal.SkinWeightModifier(), unreal.SkinWeightModifier()
    if not fitted or not original.set_skeletal_mesh(mesh) or not target.set_skeletal_mesh(fitted):
        raise RuntimeError(f"Cannot read {name} skinning")
    if target.get_num_vertices() != original.get_num_vertices():
        raise RuntimeError(f"{name} topology mismatch")
    changed = 0
    for i in range(original.get_num_vertices()):
        weights = original.get_vertex_weights(i)
        if "hand_l" not in weights:
            continue
        digits = {str(b): w for b, w in weights.items()
                  if str(b).endswith("_l") and str(b).startswith(("index_", "middle_", "ring_", "pinky_", "thumb_"))}
        if not digits:
            continue
        # Keep some palm influence at the thumb web and a softer transition
        # at the knuckles. Preserve the blend between individual phalanges.
        total = sum(digits.values())
        if not 0. < total < .27:
            raise RuntimeError(f"Unexpected grip mask on {name} at vertex {i}")
        scale = (.72 if any(k.startswith("thumb_") for k in digits) else .94) / .26
        updated = {**{str(k): w for k, w in weights.items()}, **{k: w * scale for k, w in digits.items()}}
        updated["hand_l"] -= total * (scale - 1.)
        if updated["hand_l"] < 0. or not target.set_vertex_weights(i, updated, True):
            raise RuntimeError(f"Invalid service hand {name} at vertex {i}")
        changed += 1
    if not changed or not target.commit_weights_to_skeletal_mesh():
        raise RuntimeError(f"Could not reweight {name}")
    ASSETS.set_metadata_tag(fitted, key, recipe)
    if not ASSETS.save_loaded_asset(fitted):
        raise RuntimeError(f"Could not save {path}")
    unreal.log(f"Solis {name} service hand, {changed} vertices")
    return fitted


def court():
    match = spawn(unreal.RallyCourt, "Court 01", position=unreal.Vector(0., 0., 76.))
    surfaces, skins = {}, {}
    for player in ("Mio", "Teo"):
        mesh = require(f"/Game/Rally/{player}/SKM_{player}", unreal.SkeletalMesh)
        skins[mesh.get_name()] = service_hand(mesh)
        for slot in mesh.materials:
            name = str(slot.material_slot_name)
            part = name.rsplit("_", 1)[-1]
            surfaces[name] = require(f"{LAND}/Surfaces/MI_Solis_{part}", unreal.MaterialInterface)
    match.set_editor_property("player_skins", skins)
    match.set_editor_property("player_surfaces", surfaces)
    match.set_editor_property("clear_surface", require(f"{LAND}/Surfaces/M_Solis_Clear", unreal.MaterialInterface))
    match.set_editor_property("crowd", require(f"{LAND}/Surfaces/MPC_Crowd", unreal.MaterialParameterCollection))
    for key, name in (("near_player_class", "BP_Noa"), ("far_player_class", "BP_Teo")):
        blueprint = require("/Game/Rally/Players/" + name, unreal.Blueprint)
        match.set_editor_property(key, blueprint.generated_class())
    match.get_editor_property("ball_mesh").set_static_mesh(require(f"{MESHES}/SM_MatchBall", unreal.StaticMesh))
    match.set_editor_property("match_paddle", require(f"{MESHES}/SM_MatchPaddle", unreal.StaticMesh))
    match.get_editor_property("effects").set_editor_property("set", require(f"{LAND}/Effects/DA_Solis", unreal.RallyEffectSet))


def marine_clouds():
    """A broken band of low cumulus. Keep the sun on the playing surface constant."""
    src = require("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst", unreal.MaterialInstanceConstant)
    path = LAND + "/Surfaces/MI_Solis_Cumulus"
    if ASSETS.does_asset_exist(path):
        mat = require(path, unreal.MaterialInstanceConstant)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset("MI_Solis_Cumulus", LAND + "/Surfaces",
            unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    graph = unreal.MaterialEditingLibrary
    graph.set_material_instance_parent(mat, src)
    for name, value in (("Layout_CloudGlobalScale", 83.), ("Cloud_GlobalCoverage", -.09),
                        ("Cloud_GlobalDensity", .052), ("StormClouds", 0.)):
        if not graph.set_material_instance_scalar_parameter_value(mat, name, value):
            raise ValueError(f"Cloud material missing {name}")
    graph.update_material_instance(mat)
    ASSETS.save_loaded_asset(mat)
    cloud = spawn(unreal.VolumetricCloud, "Cumulus over the channel", "Light")
    component = cloud.get_component_by_class(unreal.VolumetricCloudComponent)
    for key, value in {"material": mat, "layer_bottom_altitude": .67, "layer_height": 2.11,
                       "tracing_max_distance": 28., "shadow_tracing_distance": 3.,
                       "view_sample_count_scale": 1.24, "shadow_view_sample_count_scale": .78,
                       "reflection_view_sample_count_scale_value": .53,
                       "shadow_reflection_view_sample_count_scale_value": .45,
                       "visible_in_real_time_sky_captures": True}.items():
        component.set_editor_property(key, value)


def daylight(plan):
    x, y, z = plan["to_sun"]
    aim = unreal.MathLibrary.make_rot_from_x(unreal.Vector(-x, y, -z))
    sun = spawn(unreal.DirectionalLight, "Sun", "Light", unreal.Vector(0, 0, 750), aim)
    light = sun.light_component
    light.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
    light.set_editor_property("intensity", 97200.)
    light.set_editor_property("atmosphere_sun_light", True)
    light.set_editor_property("light_source_angle", 2.09)
    light.set_editor_property("light_source_soft_angle", .41)
    light.set_editor_property("shadow_amount", .962)
    light.set_editor_property("cast_cloud_shadows", False)
    light.set_editor_property("cloud_scattered_luminance_scale", unreal.LinearColor(2.05, 2.04, 1.95, 1))
    light.set_editor_property("use_temperature", True)
    light.set_editor_property("temperature", 5620.)
    sky = spawn(unreal.SkyAtmosphere, "Maritime sky", "Light")
    air = sky.get_component_by_class(unreal.SkyAtmosphereComponent)
    air.set_editor_property("sky_luminance_factor", unreal.LinearColor(1.44, 2.15, 2.83, 1))
    air.set_editor_property("multi_scattering_factor", 1.44)
    air.set_editor_property("mie_scattering_scale", .0023)
    air.set_editor_property("rayleigh_scattering_scale", .036)
    marine_clouds()
    fill = spawn(unreal.SkyLight, "Sky light", "Light", unreal.Vector(0, 0, 620)).light_component
    fill.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
    fill.set_editor_property("real_time_capture", True)
    fill.set_editor_property("intensity", 1.72)
    haze = spawn(unreal.ExponentialHeightFog, "Sea mist", "Light").component
    haze.set_editor_property("fog_density", .048)
    haze.set_editor_property("start_distance", 1020.)
    haze.set_editor_property("fog_height_falloff", .128)
    haze.set_editor_property("fog_inscattering_luminance", unreal.LinearColor(0, 0, 0, 1))
    haze.set_editor_property("sky_atmosphere_ambient_contribution_color_scale", unreal.LinearColor(1, 1, 1, 1))
    volume = spawn(unreal.PostProcessVolume, "Daylight", "Light")
    volume.set_editor_property("unbound", True)
    settings = volume.get_editor_property("settings")
    for key, value in {
        "auto_exposure_method": unreal.AutoExposureMethod.AEM_MANUAL,
        "auto_exposure_apply_physical_camera_exposure": False,
        "auto_exposure_bias": -13.53,
        "motion_blur_amount": 0.,
        "bloom_intensity": .245,
        "vignette_intensity": .145,
        "film_slope": .851,
        "film_toe": .489,
        "film_shoulder": .275,
        "color_saturation": unreal.Vector4(1.014, 1., 1., 1.045),
        "color_gain_shadows": unreal.Vector4(.964, 1.035, 1.103, 1.),
        "color_gain_highlights": unreal.Vector4(1.036, 1.002, .955, 1.),
        "local_exposure_highlight_contrast_scale": .87,
        "local_exposure_shadow_contrast_scale": .856,
        "lumen_final_gather_quality": 1.4,
        "lumen_reflection_quality": 1.35,
        "lumen_max_roughness_to_trace_reflections": .385,
        "sharpen": .21,
    }.items():
        settings.set_editor_property("override_" + key, True)
        settings.set_editor_property(key, value)
    volume.set_editor_property("settings", settings)


def level(plan):
    if ASSETS.does_asset_exist(STAGE):
        if not LEVELS.load_level(STAGE):
            raise RuntimeError(f"Unable to open {STAGE}")
        # Leave authored work in the level alone. Only replace our tagged actors.
        generated = [actor for actor in ACTORS.get_all_level_actors() if actor.actor_has_tag(TAG)]
        if generated and not ACTORS.destroy_actors(generated):
            raise RuntimeError("Could not remove previous generated actors")
    elif not LEVELS.new_level(STAGE):
        raise RuntimeError(f"Unable to create {STAGE}")
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    world.get_world_settings().set_editor_property("default_game_mode", unreal.RallyGameMode)
    count = scenery(plan)
    court()
    daylight(plan)
    view = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    view.set_level_viewport_camera_info(unreal.Vector(-598., 235., 272.), unreal.Rotator(pitch=-14., yaw=-21.))
    if not LEVELS.save_current_level():
        raise RuntimeError("Could not save Solis")
    return {"groups": count, "placements": len(plan["placements"])}


def build():
    materials = runpy.run_path(str(Path(__file__).with_name("solis_materials.py")))
    materials["build"](SOURCE, PLAN["surfaces"])
    meshes(PLAN)
    result = level(PLAN)
    unreal.log(f"Solis built. {result}")


if __name__ == "__main__":
    build()
