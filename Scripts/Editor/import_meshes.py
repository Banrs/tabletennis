"""Imports the arcade paddle and gives them the materials from build_surfaces.py. Run in the editor."""
import os
import unreal

SOURCE = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()), "Art/Exports")
MESHES, SURFACES, INBOX = "/Game/Rally/Meshes", "/Game/Rally/Surfaces", "/Game/Rally/Inbox"
assets = unreal.EditorAssetLibrary


def load(path):
    pipeline = unreal.InterchangeGenericAssetsPipeline()
    pipeline.get_editor_property("material_pipeline").set_editor_property("import_materials", False)
    pipeline.get_editor_property("material_pipeline").get_editor_property("texture_pipeline").set_editor_property("import_textures", False)
    pipeline.get_editor_property("mesh_pipeline").set_editor_property("combine_static_meshes_behavior", unreal.InterchangeCombineStaticMeshesBehavior.DO_NOT_COMBINE)
    pipeline.get_editor_property("mesh_pipeline").set_editor_property("collision", False)
    given = unreal.ImportAssetParameters()
    given.set_editor_property("is_automated", True)
    given.set_editor_property("replace_existing", True)
    given.set_editor_property("override_pipelines", [unreal.SoftObjectPath(pipeline.get_path_name())])
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    return manager.import_asset(INBOX, unreal.InterchangeManager.create_source_data(path), given)


done, missing = [], set()
for path in [f"{SOURCE}/SM_PaddleArcade.glb"]:
    if not load(path):
        raise RuntimeError("could not import " + path)
    for item in assets.list_assets(INBOX):
        mesh = unreal.load_asset(item)
        if not isinstance(mesh, unreal.StaticMesh):
            assets.delete_asset(item)
            continue
        name = mesh.get_name()
        for index, slot in enumerate(mesh.static_materials):
            want = f"{SURFACES}/{slot.material_slot_name}"
            if assets.does_asset_exist(want):
                mesh.set_material(index, unreal.load_asset(want))
            else:
                missing.add(str(slot.material_slot_name))
        nanite = mesh.get_editor_property("nanite_settings")
        nanite.set_editor_property("enabled", True)
        mesh.set_editor_property("nanite_settings", nanite)
        target = f"{MESHES}/{name}"
        if assets.does_asset_exist(target):
            assets.delete_asset(target)
        assets.rename_asset(item, target)
        assets.save_asset(target)
        done.append(name)
assets.delete_directory(INBOX)
[len(done), done, sorted(missing)]
