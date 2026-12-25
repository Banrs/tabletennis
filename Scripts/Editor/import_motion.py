"""Turns Art/Motion/Technique/*.json into AnimSequences and the DA_Moves asset. Run in the editor. It updates what exists.

The clips hold each bone's turn from rest in the armature's own axes. Blender's Y is Unreal's -Y."""
import glob
import json
import os

import unreal

FOLDER = "/Game/Rally/Moves"
MESH = "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"
SOURCE = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()), "Art/Motion/Technique")
assets = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
mesh = unreal.load_asset(MESH)
skeleton = mesh.get_editor_property("skeleton")


def turn(q):
    return unreal.Quat(-q[1], q[2], -q[3], q[0])


def place(p):
    return unreal.Vector(p[0] * 100, -p[1] * 100, p[2] * 100)


pose = skeleton.get_reference_pose()
names = [str(n) for n in pose.get_bone_names()]
LOCAL = {n: pose.get_ref_bone_pose(n, unreal.AnimPoseSpaces.LOCAL) for n in names}
WORLD = {n: pose.get_ref_bone_pose(n, unreal.AnimPoseSpaces.WORLD) for n in names}
modifier = unreal.SkeletonModifier()
modifier.set_skeletal_mesh(mesh)
PARENT = {n: str(modifier.get_parent_name(n)) for n in names}


def made(name, kind, factory):
    path = f"{FOLDER}/{name}"
    return unreal.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, FOLDER, kind, factory)


def sequence(name, clip):
    factory = unreal.AnimSequenceFactory()
    factory.set_editor_property("target_skeleton", skeleton)
    factory.set_editor_property("preview_skeletal_mesh", mesh)
    anim = made("A_" + name, unreal.AnimSequence, factory)
    frames = len(clip["pelvis"])
    bones = [b for b in names if b in clip["bones"]]
    keys = {b: ([], []) for b in bones}
    worst = 0.0
    stands = {"l": [], "r": []}
    for f in range(frames):
        now = {}
        for b in names:
            up = PARENT.get(b)
            parent = now.get(up)
            if b in clip["bones"]:
                spin = turn(clip["bones"][b][f]) * WORLD[b].rotation
            else:
                spin = (parent.rotation * LOCAL[b].rotation) if parent else WORLD[b].rotation
            at = place(clip["pelvis"][f]) if b == "pelvis" else (parent.transform_location(LOCAL[b].translation) if parent else WORLD[b].translation)
            now[b] = unreal.Transform(location=at)
            now[b].rotation = spin.normalized()
            if b in keys:
                local = now[b].make_relative(parent) if parent else now[b]
                keys[b][0].append(local.translation)
                keys[b][1].append(local.rotation)
        for b, track in ((b, t) for b, t in clip["check"].items() if b in now):
            worst = max(worst, (now[b].translation - place(track[f])).length())
        # Anchor the ball of each foot, not the ankle. Keep turns made on
        # that pivot in the animation, separate from the turning step.
        for index, side in enumerate("lr"):
            ball = now["ball_" + side].translation
            stands[side].append(unreal.Vector(ball.x, ball.y, 90. - clip["plant_yaw"][f][index]))
        if f == 0 and name == "ready":
            p = clip["paddle"][0]
            paddle = unreal.Transform(location=place(p[:3]))
            paddle.rotation = turn(p[3:])
            grip.append(paddle.make_relative(now["hand_r"]))
    control = anim.get_editor_property("controller")
    control.open_bracket("Import")
    control.remove_all_bone_tracks()
    control.set_frame_rate(unreal.FrameRate(clip["fps"], 1))
    control.set_number_of_frames(unreal.FrameNumber(frames - 1))
    one = unreal.Vector(1, 1, 1)
    for b in bones:
        control.add_bone_curve(b)
        control.set_bone_track_keys(b, keys[b][0], keys[b][1], [one] * frames)
    control.close_bracket()
    assets.save_loaded_asset(anim)
    return anim, worst, stands


grip, clips, errors = [], {}, {}
for path in sorted(glob.glob(SOURCE + "/*.json"), key=lambda p: "ready" not in p):
    name = os.path.basename(path)[:-5]
    with open(path) as file:
        clip = json.load(file)
    if clip["loop"]:
        # Close the loop, so that the last frame leads back into the first.
        for track in [clip["pelvis"], clip["paddle"], clip["plant_yaw"], *clip["bones"].values(), *clip["check"].values()]:
            track.append(track[0])
    anim, errors[name], stands = sequence(name, clip)
    marks, fps = clip["marks"], clip["fps"]
    entry = unreal.RallyClip()
    entry.set_editor_property("sequence", anim)
    for key in ("backswing", "contact", "follow", "toss"):
        if key in marks:
            entry.set_editor_property(key, marks[key] / fps)
    entry.set_editor_property("length", (len(clip["pelvis"]) - 1) / fps)
    entry.set_editor_property("loop", bool(clip["loop"]))
    paddles = []
    for p in clip["paddle"]:
        t = unreal.Transform(location=place(p[:3]))
        t.rotation = turn(p[3:])
        paddles.append(t)
    entry.set_editor_property("paddle", paddles)
    entry.set_editor_property("ball", [place(p) for p in clip.get("ball", [])])
    entry.set_editor_property("left_foot", stands["l"])
    entry.set_editor_property("right_foot", stands["r"])
    clips[name] = entry

factory = unreal.DataAssetFactory()
factory.set_editor_property("data_asset_class", unreal.RallyMoves)
moves = made("DA_Moves", unreal.RallyMoves, factory)
moves.set_editor_property("clips", clips)
moves.set_editor_property("grip", grip[0])
moves.set_editor_property("head_height", WORLD["head"].translation.z)
moves.set_editor_property("hand_length", (WORLD["hand_r"].translation - WORLD["middle_01_r"].translation).length())
assets.save_loaded_asset(moves)
# BP_Noa and BP_Teo already reference this asset. Never re-save the character
# packages or the shared rig when updating the motion data.
unreal.log("Rally motion, worst error in cm: " + str({n: round(e, 4) for n, e in errors.items()}))
