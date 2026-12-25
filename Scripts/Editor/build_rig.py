"""Builds the body rig and its Anim Blueprint, and the two players if they are missing. It replaces the first two.

Run through the editor MCP Python toolset, which supplies `call_tool` and allows the awaits below."""
import unreal

FOLDER = "/Game/Rally/Players"
SKELETON = "/Game/Characters/Mannequins/Meshes/SK_Mannequin"
assets = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()


def control_rig():
    path = f"{FOLDER}/CR_Rally"
    rig = unreal.load_asset(path) if assets.does_asset_exist(path) else unreal.ControlRigBlueprintFactory.create_new_control_rig_asset(path)
    rig.get_hierarchy_controller().import_bones(unreal.load_asset(SKELETON))
    rig.set_preview_mesh(unreal.load_asset("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple"))
    graph = rig.get_controller()
    for node in list(graph.get_graph().get_nodes()):
        try:
            graph.remove_node(node)
        except RuntimeError:
            pass  # A changed C++ pin complains on its way out.
    for variable in rig.get_member_variables():
        rig.remove_member_variable(variable.name)

    at = unreal.Vector2D
    graph.add_unit_node_from_struct_path("/Script/ControlRig.RigUnit_BeginExecution", "Execute", at(0, 0), "Begin")
    graph.add_unit_node_from_struct_path("/Script/TableTennis.RigUnit_RallyGoals", "Execute", at(170, 0), "Goals")
    graph.add_unit_node_from_struct_path("/Script/TableTennis.RigUnit_RallyStance", "Execute", at(350, 0), "Stance")
    graph.add_unit_node_from_struct_path("/Script/PBIK.RigUnit_PBIK", "Execute", at(750, 0), "Reach")
    graph.add_unit_node_from_struct_path("/Script/TableTennis.RigUnit_RallyTwist", "Execute", at(1250, 0), "Hands")
    links = [("Begin.ExecutePin", "Goals.ExecutePin"), ("Goals.ExecutePin", "Stance.ExecutePin"), ("Stance.ExecutePin", "Reach.ExecutePin"), ("Reach.ExecutePin", "Hands.ExecutePin"),
             ("Goals.Pose", "Stance.Pose")]

    graph.set_pin_default_value("Reach.Root", "pelvis")
    effectors = [("hand_r", "HandRight", 1.0), ("foot_l", "FootLeft", 1.0), ("foot_r", "FootRight", 1.0)]
    graph.set_array_pin_size("Reach.Effectors", len(effectors))
    for i, (bone, goal, strength) in enumerate(effectors):
        graph.set_pin_default_value(f"Reach.Effectors.{i}.Bone", bone)
        graph.set_pin_default_value(f"Reach.Effectors.{i}.StrengthAlpha", str(strength))
        links.append((f"Stance.{goal}", f"Reach.Effectors.{i}.Transform"))
    # The hips stay where the footwork puts them, and the trunk gives a little to help the hand.
    graph.set_pin_default_value("Reach.Settings.RootBehavior", "PinToInput")
    graph.set_pin_default_value("Reach.Settings.Iterations", "10")
    graph.set_pin_default_value("Reach.Settings.bAllowStretch", "False")
    stiff = {"spine_01": 0.8, "spine_02": 0.7, "spine_03": 0.7, "spine_04": 0.8, "spine_05": 0.8, "clavicle_r": 0.35}
    graph.set_array_pin_size("Reach.BoneSettings", len(stiff))
    for i, (bone, amount) in enumerate(stiff.items()):
        graph.set_pin_default_value(f"Reach.BoneSettings.{i}.Bone", bone)
        graph.set_pin_default_value(f"Reach.BoneSettings.{i}.RotationStiffness", str(amount))
    failed = [f"{a} -> {b}" for a, b in links if not graph.add_link(a, b)]
    unreal.BlueprintEditorLibrary.compile_blueprint(rig)
    assets.save_loaded_asset(rig)
    return failed


def anim_blueprint():
    path = f"{FOLDER}/ABP_Rally"
    if assets.does_asset_exist(path):
        return path
    factory = unreal.AnimBlueprintFactory()
    factory.set_editor_property("target_skeleton", unreal.load_asset(SKELETON))
    factory.set_editor_property("parent_class", unreal.RallyAnim)
    made = tools.create_asset("ABP_Rally", FOLDER, unreal.AnimBlueprint, factory)
    assets.save_loaded_asset(made)
    return path


def player(name, mesh):
    """Makes a player only if it is missing. The court swaps in the match paddle."""
    path = f"{FOLDER}/{name}"
    if assets.does_asset_exist(path):
        return unreal.load_asset(path)
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", unreal.RallyPlayer)
    made = tools.create_asset(name, FOLDER, unreal.Blueprint, factory)
    default = unreal.get_default_object(made.generated_class())
    body = default.get_editor_property("body")
    body.set_skinned_asset_and_update(unreal.load_asset(mesh))
    body.set_editor_property("animation_mode", unreal.AnimationMode.ANIMATION_BLUEPRINT)
    body.set_editor_property("anim_class", unreal.load_object(None, f"{FOLDER}/ABP_Rally.ABP_Rally_C"))
    default.get_editor_property("paddle").set_static_mesh(unreal.load_asset("/Game/Rally/Meshes/SM_PaddleArcade"))
    unreal.BlueprintEditorLibrary.compile_blueprint(made)
    assets.save_loaded_asset(made)
    return made


GRAPH = """
(animgraph `AnimGraph`
  (bind Ready (`SequenceEvaluator` :`Sequence` (`self.ReadyMove`) :`ExplicitTime` (`self.ReadyTime`) :`bTeleportToExplicitTime` true))
  (bind First (`SequenceEvaluator` :`Sequence` (`self.FirstMove`) :`ExplicitTime` (`self.FirstTime`) :`bTeleportToExplicitTime` true))
  (bind Second (`SequenceEvaluator` :`Sequence` (`self.SecondMove`) :`ExplicitTime` (`self.SecondTime`) :`bTeleportToExplicitTime` true))
  (bind Move (`TwoWayBlend` :`A` First :`B` Second :`Alpha` (`self.MoveMix`)))
  (bind Body (`TwoWayBlend` :`A` Ready :`B` Move :`Alpha` (`self.MoveWeight`)))
  (bind Rig (`ControlRig` :`Source` Body :`ControlRigAssetReference` (struct :`BlueprintRigClass` "/Game/Rally/Players/CR_Rally.CR_Rally_C")))
  (bind Out (`Root` :`Result` Rig)))
"""

failed, path = control_rig(), anim_blueprint()
await call_tool("AnimBlueprintToolset.AnimBlueprintDslToolset.Write", assetPath=f"{path}.ABP_Rally", dsl=GRAPH)
blueprint = unreal.load_asset(path)
unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
saved = assets.save_loaded_asset(blueprint, False)
for name, mesh in (("BP_Noa", "/Game/Rally/Mio/SKM_Mio"), ("BP_Teo", "/Game/Rally/Teo/SKM_Teo")):
    player(name, mesh)
[failed, path, saved]
