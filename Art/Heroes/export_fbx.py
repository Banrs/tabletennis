"""Run in background Blender on SKM_Mio.blend or SKM_Teo.blend. See Art/MODELLING.md."""
from pathlib import Path

import bpy
from mathutils import Matrix


def export():
    source = Path(bpy.data.filepath)
    if not bpy.app.background or source.stem not in {"SKM_Mio", "SKM_Teo"}:
        raise ValueError("Open a game skin in background Blender (-b SKM_<name>.blend)")
    scene = bpy.context.scene
    mesh = scene.objects[source.stem]
    rig = mesh.find_armature()
    if not rig or len(rig.data.bones) != 89 or len(mesh.material_slots) != 5:
        raise ValueError("Expected the 89-bone mannequin and five material slots")
    if scene.unit_settings.scale_length != 1:
        raise ValueError("The game skin source must be in metres")

    # Match the original centimetre bind pose. Only the in-memory copy changes.
    scene.frame_set(1)
    rig.data.pose_position = "REST"
    bpy.ops.object.select_all(action="DESELECT")
    for obj in (mesh, rig):
        obj.hide_set(False)
        obj.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    bones = rig.data.edit_bones
    rest = {b.name: (b.head * 100, b.tail * 100, b.roll) for b in bones}
    for bone in bones:
        bone.head, bone.tail, bone.roll = rest[bone.name]
    bpy.ops.object.mode_set(mode="OBJECT")
    mesh.data.transform(Matrix.Scale(100, 4))
    scene.unit_settings.system = "METRIC"
    scene.unit_settings.scale_length = 0.01
    bpy.context.view_layer.update()

    target = source.with_suffix(".fbx")
    staged = target.with_name("." + target.stem + ".export.fbx")
    result = bpy.ops.export_scene.fbx(
        filepath=str(staged), check_existing=False, use_selection=True,
        axis_forward="-Y", axis_up="Z", apply_unit_scale=True,
        apply_scale_options="FBX_SCALE_NONE", use_mesh_modifiers=False,
        add_leaf_bones=False, use_armature_deform_only=False,
        mesh_smooth_type="FACE", bake_anim=False, colors_type="LINEAR", use_tspace=True,
    )
    if "FINISHED" not in result or not staged.stat().st_size:
        raise RuntimeError(f"FBX export failed for {source}")
    staged.replace(target)
    print(f"Exported {target}")


export()
