"""Authored joint curves for the Solis strokes. Run with background Blender.

The armature stays in its reference space. Blender -Y is toward the net, -X is
the player's right. Translations below are mm, joint controls are degrees, times
are frames at 60 Hz. Runtime foot plants and contact IK are in the UE module.
"""
from pathlib import Path
import json
import math
import sys

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import motion as rig
from motion import P, V, X, Z, curve, mix, pulse, rx, rz, smooth, turn
from arcade import GAME, forearm

# Same fitted hand and bone lengths on every clip. This is the grip-to-rubber
# distance used by both the new paddle mesh and RallyPhysics.
mount = GAME.mount
grip = GAME.grip
centre = 0.149

# Keys mean last frame, end of preparation, impact, end of follow through.
BEATS = {
    "fh_drive": (58, 17, 25, 37), "bh_drive": (51, 15, 22, 32),
    "fh_loop": (67, 22, 31, 44), "bh_loop": (61, 19, 27, 39),
    "fh_open_loop": (71, 24, 34, 48), "bh_open_loop": (64, 20, 29, 42),
    "fh_flick": (44, 13, 20, 27), "bh_flick": (42, 12, 18, 25),
    "fh_lob": (72, 22, 33, 47), "bh_lob": (69, 20, 31, 45),
    "fh_push": (53, 16, 26, 34), "bh_push": (50, 15, 24, 33),
    "fh_chop": (61, 19, 29, 40), "bh_chop": (59, 18, 28, 39),
    "fh_block": (36, 10, 16, 21), "bh_block": (35, 10, 16, 21),
    "fh_smash": (63, 19, 27, 39), "bh_smash": (56, 17, 24, 35),
    "fh_lunge": (69, 22, 32, 45),
    "serve": (123, 66, 75, 86),
}
CLIPS = {k: (n + 1, dict(backswing=b, contact=c, follow=f), 0) for k, (n, b, c, f) in BEATS.items()}
CLIPS["serve"][1].update(toss=32)
CLIPS["ready"] = (150, {}, 0)
CLIPS["salute"] = (336, {}, 0)
for k in ("win_1", "win_2", "lose_1", "lose_2"):
    CLIPS[k] = (96, {}, 0)

GUARD = dict(x=0, y=44, h=790, hip=-7, chest=-5, lean=36, tilt=0, head=0, nod=7,
             pro=9, arm=5, out=19, yaw=112, pitch=-7, rise=41, sweep=0, drop=0,
             lpro=-10, larm=4, lout=17, laz=-19, lup=25, lsup=-10, heel_l=3, heel_r=4,
             pivot=0, opening=0, fist=0, palm=0, handtilt=0, bank=0, show=0, swivel=0,
             ulnar=3, flex=-7)
TORSO = "x y h hip chest lean tilt"
ARM = "pro arm out yaw pitch rise ulnar flex swivel"
FREE = "lpro larm lout laz lup lsup"


def open_palm():
    # In the two game skins the finger bones start in a tighter curl than
    # on the reference skeleton. Bind-pose phalanx vectors (mm) projected
    # along the palm, toward the index finger and up through the palm.
    # The last vector reaches the tip, beyond the last skeleton joint.
    segments = {
        "index": ((31, -1, 13), (13, -1, 22), (8, -1, 29)),
        "middle": ((39, -1, 10), (14, -1, 22), (11, 1, 32)),
        "ring": ((35, 0, 12), (13, 3, 20), (13, 1, 30)),
        "pinky": ((26, 0, 12), (11, 2, 19), (11, 2, 22)),
    }
    pose = rig.FLAT.copy()
    for j, (digit, chain) in enumerate(segments.items()):
        prior = rig.I
        # The central knuckles have a steeper local axis in the shared
        # animation rig. Aim in that space to keep a relaxed, narrow fan
        # once retargeted to either hand (see CheckMovement.py).
        spread = (.018, -.018, .014, -.046)[j]
        lift = (0., -.215, -.093, 0.)[j]
        for i, (x, y, z) in enumerate(chain):
            rest = rig.LU * x + rig.LV * y + rig.LW * z
            # The actual knuckle plane is tipped about 10° from the reference.
            extended = rig.LU + rig.LV * spread + rig.LW * (lift + (.098, .166, .205)[i])
            prior = (prior @ rest).rotation_difference(extended) @ prior
            pose[f"{digit}_0{i + 1}_l"] = prior
    return pose


FLAT = open_palm()


def fingers(name, t):
    marks = CLIPS[name][1]
    rel = GAME.rel.copy()
    if marks:
        c = marks["contact"]
        squeeze = smooth(c - 4, c, t) * (1 - smooth(c + 1, c + 8, t))
        setup = smooth(1, marks["backswing"] - 2, t) * (1 - smooth(marks["follow"], CLIPS[name][0] - 3, t))
        bh = name.startswith("bh")
        # The index finger lies against the rubber. The remaining three and
        # the thumb briefly tension at impact, then relax on the next load.
        for digit, flexion in (("thumb", -.24), ("middle", .32), ("ring", .39), ("pinky", .35)):
            bone = digit + "_03_r"
            rel[bone] = turn(mount @ Z, flexion * squeeze) @ rel[bone]
        rel["thumb_03_r"] = turn(mount @ X, (-4.8 if bh else -.7) * setup) @ rel["thumb_03_r"]
        for i in (1, 2, 3):
            bone = f"index_0{i}_r"
            rel[bone] = turn(mount @ X, (.68 if bh else -.78) * setup) @ rel[bone]
    return rel


def stance_at(name, sign, t):
    """Shoe placement before any pivot. Only this part needs a step."""
    x, y, yaw = (-285, 93, -10) if sign < 0 else (285, -49, 6)
    if name == "ready" or name in BEATS:
        x, y, yaw = (-332, 96, -11) if sign < 0 else (332, -52, 8)
    end = CLIPS[name][0] - 1
    k = 0.
    if name == "serve":
        # Side-on at the backhand corner. Left shoe is near the end line,
        # right shoe is both behind it and farther OUT past the sideline.
        k = smooth(0, 15, t) * (1 - smooth(79 if sign < 0 else 97, 97 if sign < 0 else 108, t))
        stance = (168, 235, -102) if sign < 0 else (-165, -176, -52)
    elif name in BEATS:
        _, back, hit, follow = BEATS[name]
        k = smooth(1, back - 1, t) * (1 - smooth(follow, end - 3, t))
        if name.endswith(("push", "flick")):
            stance = (-284, -152, -7) if sign < 0 else (319, 59, 8)
        elif name == "fh_lunge":
            stance = (-418, 34, -15) if sign < 0 else (249, -64, 8)
        elif name.startswith("bh"):
            stance = (-337, 24, -7) if sign < 0 else (338, -13, 7)
        elif name == "fh_block":
            stance = (x, y, yaw)
        else:
            stance = (-340, 190, -22) if sign < 0 else (342, -80, 5)
    else:
        stance = (x, y, yaw)
    return tuple(mix(v, w, k) for v, w in zip((x, y, yaw), stance))


def step(name, sign, t, a):
    side = "r" if sign < 0 else "l"
    # The ball of the foot is the pivot. A rotating heel must not skate the toe.
    offset = P["ball_" + side] - P["foot_" + side]
    x, y, yaw = stance_at(name, sign, t)
    anchor = V((x * .001, y * .001, .08284)) + rz(yaw) @ offset
    if sign < 0:
        yaw += a["pivot"]
    heel = a["heel_" + side]
    toe = rz(yaw)
    ankle = toe @ rx(heel)
    return anchor - ankle @ offset, ankle, toe @ rx(-2.2 * smooth(10, 22, heel)), 6.5 + sign * yaw


def choreography(name, t):
    end, marks, _ = CLIPS[name]
    end -= 1
    pose = GUARD.copy()

    def tracks(channels, *rows):
        for j, key in enumerate(channels.split(), 1):
            keys = [(frame[0], frame[j]) for frame in rows]
            pose[key] = curve(t, (0, GUARD[key]), *keys, (end, GUARD[key]))

    if name == "ready":
        cycle = math.tau * t / (end + 1)
        drift = math.sin(cycle)
        spring = math.sin(2 * cycle)
        pose.update(x=17 * drift, y=44 + 4 * drift, h=790 + 5 * spring,
                    hip=-7 + 2.1 * drift, chest=-5 + 3 * drift, tilt=1.4 * drift,
                    arm=5 + 1.4 * drift, larm=4 - 1.7 * drift, rise=41 + 2.2 * drift,
                    heel_l=3 - 1.3 * drift, heel_r=4 + 1.5 * drift, lsup=-10 + 4 * spring,
                    flex=-7 + 1.7 * spring, yaw=112 - 3.4 * drift, pitch=-7 - 2.6 * spring)
    elif name == "serve":
        # Right-handed pendulum. The toss comes off the front side. The hips
        # start toward the left knee while the shoulders are still winding.
        # Brush beside the ribs, then let the back leg come round to receive.
        tracks(TORSO,
               (13, -4, 8, 784, -72, -83, 45, -2),
               (21, -13, -20, 771, -89, -94, 57, -3),
               (26, -15, -22, 770, -89, -94, 57, -3),
               (32, -11, -16, 785, -89, -94, 51, -2),
               (44, 4, 17, 809, -91, -99, 43, 0),
               (57, 29, 38, 796, -94, -108, 44, 1),
               (64, 24, 19, 773, -89, -105, 47, 2),
               (70, 12, -25, 751, -78, -93, 50, 1),
               (75, -5, -61, 740, -66, -74, 52, -1),
               (80, -24, -75, 750, -48, -48, 49, -3),
               (87, -22, -52, 777, -26, -21, 41, -2),
               (97, 8, 4, 778, -9, -1, 36, 1),
               (108, -12, 22, 788, -5, -3, 34, 1))
        tracks(FREE,
               (14, -13, 19, 10, -68, -13, 0),
               (21, -11, 13, 7, -75, -14, 0),
               (28, -11, 17, 7, -75, -10, 0),
               (32, -12, 24, 8, -75, -1, 0),
               (38, -15, 40, 12, -72, 17, 1),
               (45, -14, 44, 16, -66, 18, 2),
               (51, -9, 38, 19, -63, 13, 0),
               (57, -4, 23, 18, -62, 6, -4),
               (61, 2, 2, 21, -48, -7, -11),
               (65, 9, -26, 33, -20, -24, -20),
               (70, 14, -44, 36, 16, -25, -26),
               (76, 11, -52, 27, 41, -16, -25),
               (86, 3, -37, 24, 34, -6, -17),
               (100, -6, -8, 20, 9, 4, -10),
               (111, -9, 10, 19, -14, 17, -8))
        # The tip trails the hand away from the table as the elbow rises.
        # Swing under the elbow, then fold in front of the body. The last
        # few frames are fitted to the chosen service and descending toss.
        tracks(ARM,
               (13, 6, -5, 23, 73, 24, 29, 12, -17, 0),
               (21, 5, -12, 29, 59, 31, 18, 22, -20, 0),
               (32, 4, -15, 35, 55, 29, 14, 22, -21, 0),
               (46, 2, -36, 43, 15, 34, -15, 17, -24, 0),
               (54, -1, -39, 43, -16, 34, -22, 4, -25, 0),
               (59, -3, -53, 42, -31, 41, -11, -10, -26, 0),
               (66, -4, -54, 39, -33, 51, 8, -14, -27, 0),
               (70, -2, -41, 49, -33, 55, -22, -13, -26, 0),
               (73, 2, -35, 57, -5, 60, -12, -10, -24, 0),
               (75, 7, -35, 63, 32, 64, 5, -8, -21, 0),
               (77, 11, -13, 54, 47, 63, 0, -4, -19, 0),
               (81, 13, -9, 51, 65, 48, -5, 6, -12, 0),
               (86, 12, -4, 43, 92, 30, 6, 17, -9, 0),
               (93, 11, -5, 28, 111, 6, 31, 8, -9, 0),
               (104, 9, 1, 22, 112, -3, 41, 3, -7, 0))
        tracks("head nod", (17, -41, 25), (27, -43, 28), (39, -39, 9), (53, -39, 6),
               (66, -39, 16), (74, -39, 29), (80, -24, 21), (94, -3, 9))
        tracks("palm opening handtilt", (15, 1, 1, 0), (32, 1, 1, 0), (39, .96, 1, 8),
               (53, .38, .76, 9), (67, 0, .38, 0), (89, 0, .14, 0))
        tracks("heel_l heel_r pivot", (19, 1, 4, 0), (47, 3, 3, 0), (62, 5, 2, 0),
               (69, 3, 8, 3), (75, 1, 18, 11), (81, 1, 24, 22), (96, 4, 5, 0))
    elif name in BEATS:
        drive(name, marks, tracks)
        if name.endswith("block"):
            # The block redirects incoming speed from a quiet, set platform.
            for key in TORSO.split():
                pose[key] = mix(GUARD[key], pose[key], .38)
        elif name.endswith("push"):
            for key in ("x", "hip", "chest", "tilt"):
                pose[key] = mix(GUARD[key], pose[key], .61)
    elif name == "salute":
        # Acknowledge the near stand, wave to the other side, then settle.
        # This loop is also visible if the player stays on the result card.
        def loop(channels, *rows):
            for j, key in enumerate(channels.split(), 1):
                values = [(frame[0], frame[j]) for frame in rows]
                pose[key] = curve(t, *values, (end + 1, values[0][1]))

        loop(TORSO, (0, -14, 20, 897, -6, -9, 12, -1), (43, -34, 15, 906, -8, -14, 7, -3),
             (94, -39, 12, 899, -6, -9, 9, -1), (147, 16, 14, 892, 3, 9, 12, 3),
             (196, 39, 12, 902, 8, 15, 8, 2), (241, 31, 18, 896, 7, 9, 11, 2),
             (295, -7, 23, 887, -3, -6, 15, -1))
        loop(ARM, (0, 7, 18, 21, 54, -6, 29, 9, -8, -2), (37, 5, 29, 27, 37, -8, 62, 9, -7, -7),
             (68, 5, 27, 24, 47, -3, 55, 11, -3, -3), (108, 2, 7, 18, 52, -6, -14, 12, -9, 0),
             (186, 3, 4, 20, 46, -4, -21, 14, -6, -2), (258, 6, 10, 19, 51, -8, -14, 12, -9, 0),
             (299, 7, 20, 22, 54, -8, 24, 9, -6, -1))
        loop(FREE, (0, -6, 3, 16, -16, -19, -4), (70, -4, 0, 17, -12, -27, -6),
             (113, -6, 6, 18, -21, -18, -8), (146, -12, 39, 47, 29, 65, 12),
             (164, -13, 42, 48, -14, 76, 8), (185, -11, 41, 50, 31, 64, 11),
             (202, -11, 43, 48, -6, 74, 7), (222, -11, 34, 43, 22, 61, 11),
             (257, -6, 8, 17, -14, -11, -3), (294, -6, 1, 17, -15, -26, -4))
        loop("head nod bank", (0, 2, 2, 0), (31, -9, -4, -4), (56, -8, 5, -2),
             (74, -6, -3, -1), (128, 18, 2, 2), (183, 22, -5, 5), (218, 13, -2, 2),
             (252, 4, 7, -2), (287, -1, 2, 0))
        pose["show"] = pose["opening"] = smooth(114, 145, t) * (1 - smooth(222, 250, t))
    elif name.startswith("win"):
        # A short raise of the racket or an open-handed acknowledgement.
        wave = name.endswith("2")
        sign = 1 if wave else -1
        tracks(TORSO, (10, 5, 34, 812, -6, -6, 31, 0),
               (27, sign * 31, 14, 900, sign * 8, sign * 11, 8, sign * 3),
               (42, sign * 36, 17, 885, sign * 6, sign * 13, 12, sign * 2),
               (65, 7, 21, 874, 1, 5, 15, 1))
        tracks("head nod bank", (13, sign * 3, 8, 1), (27, sign * 11, -6, sign * 4),
               (39, sign * 8, 6, sign * 2), (52, sign * 7, -2, 0), (72, 2, 5, 0))
        tracks("heel_l heel_r", (13, 3, 3), (24, 8, 11), (38, 2, 4), (68, 3, 3))
        if wave:
            tracks(FREE, (11, -11, 12, 20, -17, 18, 1), (27, -11, 42, 49, 29, 64, 10),
                   (38, -14, 47, 49, -15, 73, 7), (53, -13, 44, 48, 24, 62, 11),
                   (72, -10, 10, 22, -15, 11, -6))
            tracks("show opening", (10, 0, 0), (26, 1, 1), (54, 1, 1), (71, 0, 0))
            tracks(ARM, (25, 5, 5, 24, 51, -9, -15, 13, -9, -4), (60, 5, 7, 20, 42, -4, -21, 15, -8, 0))
        else:
            tracks(ARM, (14, 5, 10, 26, 49, -9, 14, 11, -9, -4),
                   (26, 6, 41, 32, 35, -3, 63, 13, -7, -7), (39, 4, 21, 25, 47, -7, 53, 10, -6, 1),
                   (59, 6, 16, 21, 57, -5, 33, 11, -8, 0), (74, 6, 12, 17, 73, -7, 15, 14, -7, 0))
            tracks(FREE, (20, -6, -2, 23, -14, -19, -9), (46, -5, 3, 18, -9, -22, -2))
    else:
        shrug = name.endswith("2")
        tracks(TORSO, (15, 11, 32, 850, 4, 12, 21, 2),
               (38, -19, 25, 893, -8, -13, 12 if shrug else 19, -3),
               (66, -4, 29, 870, 4, 7, 18, 1))
        tracks(ARM, (23, 4, 7, 23, 51, -9, -15, 13, -9, -4),
               (46, 5, 9, 23, 60, 12 if shrug else -4, 7 if shrug else -21, 15, -8, 0))
        tracks(FREE, (14, -14, 13, 19, -20, 12, 3), (36, -5, 8, 33 if shrug else 19, 17, 9 if shrug else -16, -12),
               (58, -6, 9, 20, -11, 1, -8))
        tracks("palm opening", (14, 0, 0), (34, .85 * shrug, .8 * shrug), (46, .68 * shrug, .76 * shrug), (60, 0, 0))
        tracks("nod head bank", (14, 4, -3, 0), (36, 12 if shrug else 26, 14 if shrug else -16, -6),
               (48, 15 if shrug else 24, -9 if shrug else -12, 1), (65, 9, 3, 0))
    return pose


def drive(name, marks, tracks):
    """Load, swing, brake and recover. Angles in ARM are player-space."""
    b, c, f = (marks[k] for k in ("backswing", "contact", "follow"))
    bh = name.startswith("bh")
    loop = name.endswith("loop")
    opening = name.endswith("open_loop")
    smash = name.endswith("smash")
    reach = name == "fh_lunge"
    push = name.endswith("push")
    block = name.endswith("block")
    if name.endswith("flick"):
        # Over the table. Lead with the elbow and fold the tip in toward
        # the belly. Let the forearm and wrist turn out together, then stop.
        side = 1 if bh else -1
        tracks(TORSO, (b - 5, 8 * side, 31, 788, -3, 8 * side, 38, 1),
               (b, 31 * side, 13, 772, 5 * side, 17 * side, 43, 2 * side),
               (c, -8 * side, -27, 784, -3, 4 * side, 43, -side),
               (f, -19 * side, -17, 802, -7 * side, -11 * side, 36, -2 * side),
               (f + 6, -12 * side, 21, 793, -5, -2, 34, 0))
        if bh:
            tracks(ARM, (b - 4, 12, 31, 14, 156, -5, 22, 8, 10, -6),
                   (b, 17, 49, 17, 193, -16, 20, -5, 26, -10),
                   (c - 2, 19, 55, 14, 176, -8, 16, -1, 18, -9),
                   (c, 20, 52, 12, 148, 2, 23, 8, 0, -6),
                   (c + 2, 18, 55, 12, 123, 14, 38, 14, -15, -2),
                   (f, 17, 58, 14, 100, 20, 48, 19, -23, 0),
                   (f + 6, 14, 40, 11, 115, 6, 40, 9, -9, -2))
            tracks(FREE, (b, -8, -14, 38, 18, 17, -10), (c, -8, -16, 43, 29, 23, -13),
                   (f, -7, -8, 29, 13, 22, -9))
        else:
            tracks(ARM, (b - 4, 9, 8, 13, 54, 7, 29, 3, -12, -4),
                   (b, 15, 21, 9, 17, 19, 14, -4, -24, -9),
                   (c - 2, 15, 24, 10, 19, 14, 8, 1, -22, -8),
                   (c, 17, 33, 13, 37, 0, 21, 11, -15, -5),
                   (c + 2, 18, 42, 11, 63, -13, 39, 16, -4, -3),
                   (f, 17, 46, 10, 83, -19, 52, 19, 5, 1),
                   (f + 6, 12, 32, 13, 96, -10, 41, 9, 2, 1))
            tracks(FREE, (b, -13, 9, 21, -19, 16, -4), (c, -10, 2, 32, -15, 15, -8),
                   (f, -7, 0, 27, -6, 17, -10))
        tracks("head nod", (b, side * 12, 16), (c, side * 14, 19), (f, side * 6, 13))
        tracks("heel_l heel_r pivot", (b, 8, 2, 0), (c, 9, 2, 1), (f, 6, 3, 3))
        return
    if name.endswith("lob"):
        # Give ground and make space beside the outside knee. Lift the
        # forearm on an open palm. Finish above and outside the shoulder.
        side = 1 if bh else -1
        tracks(TORSO, (b - 6, 48 * side, 61, 765, 11 * side, 16 * side, 37, 3 * side),
               (b, 82 * side, 70, 728, 20 * side, 31 * side, 41, 8 * side),
               (c - 3, 69 * side, 53, 743, 15 * side, 22 * side, 39, 7 * side),
               (c, 31 * side, 30, 781, 6 * side, 11 * side, 31, 4 * side),
               (c + 4, 4 * side, 23, 817, -3 * side, -1 * side, 23, -2 * side),
               (f, -35 * side, 39, 841, -8 * side, -15 * side, 18, -4 * side),
               (f + 9, -14 * side, 43, 806, -5, -5, 27, 0))
        if bh:
            tracks(ARM, (b - 5, 10, 29, 14, 171, -12, 13, 1, 12, -4),
                   (b, 16, 31, 12, 201, -19, -11, 3, 16, -9),
                   (c - 3, 16, 39, 10, 184, -20, 0, 3, 12, -8),
                   (c, 17, 46, 8, 159, -21, 25, 6, 6, -6),
                   (c + 4, 16, 67, 14, 140, -20, 57, 12, 1, -3),
                   (f, 15, 80, 21, 123, -10, 74, 12, -6, -2),
                   (f + 8, 14, 50, 17, 120, -3, 54, 8, -8, -2))
            tracks(FREE, (b, -11, -12, 41, 28, 15, -8), (c, -8, -16, 46, 26, 18, -11),
                   (f, -10, 2, 38, 3, 29, -8))
        else:
            tracks(ARM, (b - 6, 4, 1, 24, 40, 12, 18, 6, -11, -6),
                   (b, 1, -13, 24, 7, 21, -18, 2, -19, -8),
                   (c - 3, 6, -4, 23, 10, 24, -2, 5, -19, -7),
                   (c, 10, 14, 22, 25, 21, 26, 13, -12, -5),
                   (c + 4, 14, 50, 20, 42, 14, 65, 18, -7, -2),
                   (f, 16, 79, 20, 62, 5, 88, 16, -2, 0),
                   (f + 9, 12, 40, 24, 86, 3, 62, 12, -5, -2))
            tracks(FREE, (b, -14, 17, 25, -22, 26, 2), (c, -8, 6, 34, -9, 20, -7),
                   (f, -7, -7, 37, -9, 21, -11))
        tracks("head nod", (b, 15 * side, 14), (c, 20 * side, 13), (f, 4 * side, -12))
        tracks("heel_l heel_r pivot", (b, 3, 2, 0), (c, 4, 5, 3), (f, 5, 9, 8))
        return
    if name.endswith("chop"):
        # A long cut starts above the ball. Get the elbow out of the way,
        # drop the centre of mass and slice down through the far end of the push.
        side = 1 if bh else -1
        tracks(TORSO,
               (b - 6, 23 * side, 57, 795, 14 * side, 21 * side, 30, side),
               (b, 62 * side, 62, 805, 20 * side, 35 * side, 27, 4 * side),
               (c - 3, 34 * side, 33, 779, 11 * side, 22 * side, 34, 3 * side),
               (c, 3 * side, -3, 756, 3 * side, 10 * side, 38, side),
               (f, -42 * side, -32, 745, -12 * side, -12 * side, 42, -3 * side),
               (f + 8, -12 * side, 23, 768, -7, -5, 37, -side))
        if bh:
            tracks(ARM, (b - 6, 14, 42, 16, 158, -19, 34, 5, 9, -5),
                   (b, 16, 54, 23, 195, -27, 53, -2, 14, -8),
                   (c - 3, 16, 51, 17, 170, -32, 36, 6, 9, -7),
                   (c, 18, 48, 12, 147, -28, 22, 13, -3, -5),
                   (c + 4, 19, 41, 9, 123, -23, 9, 17, -8, -2),
                   (f, 16, 39, 14, 109, -19, 3, 18, -10, 0),
                   (f + 7, 11, 21, 15, 107, -12, 21, 11, -9, 0))
            tracks(FREE, (b - 5, -8, 1, 30, 17, 20, -6), (b, -6, -9, 39, 29, 17, -12),
                   (c, -5, -15, 42, 35, 18, -14), (f, -8, -4, 31, 17, 14, -9))
        else:
            tracks(ARM, (b - 6, 5, 4, 24, 48, 16, 37, 6, -12, -4),
                   (b, 1, -12, 36, 13, 22, 63, 1, -17, -8),
                   (c - 3, 7, 8, 23, 14, 29, 36, 4, -19, -7),
                   (c, 11, 26, 14, 27, 25, 16, 10, -20, -6),
                   (c + 4, 14, 35, 13, 41, 19, 6, 15, -16, -4),
                   (f, 17, 36, 14, 61, 21, 0, 12, -17, -2),
                   (f + 8, 13, 24, 16, 84, 13, 12, 10, -11, 0))
            tracks(FREE, (b, -13, 21, 18, -21, 18, 2), (c, -8, 13, 22, -5, 18, -5),
                   (f, -6, 4, 26, -9, 19, -8))
        tracks("head nod", (b, 11 * side, 9), (c, 17 * side, 18), (f, 3 * side, 13))
        tracks("heel_l heel_r pivot", (b, 4, 4, 0), (c, 6 if bh else 2, 3 if bh else 9, 0 if bh else 8),
               (f, 9 if bh else 3, 2 if bh else 13, 0 if bh else 15))
        return
    if bh:
        # The elbow goes ahead of the wrist. The hand comes back to the
        # waist on the load, then unfolds around the elbow out to the right.
        low = 100 if opening else 32 if loop else -20 if smash else 0
        tracks(TORSO,
               (b - 5, 23, 49, 785 - low / 2, 6, 10, 36, 1),
               (b, 40, 54, 777 - low, 8, 20, 39 if loop else 34, 3),
               (c - 3, 11, 33, 789 - low * (.72 if opening else .5), -2, 14, 36, 2),
               (c + 1, -23, 2, 788 if opening else 825 if loop or smash else 802, -9, -3, 31, -1),
               (f, -41, 4, 830 if loop else 808, -11, -16, 29, -3),
               (f + 8, -16, 31, 793, -7, -8, 34, -1))
        if block:
            tracks(ARM, (b, 14, 43, 18, 177, 12, 28, -6, 9, -6),
                   (c, 15, 49, 16, 163, 12, 27, -2, 1, -6),
                   (f, 14, 53, 15, 140, 12, 36, 2, -12, -4),
                   (f + 5, 12, 36, 17, 132, 5, 34, 4, -9, -2))
        elif push:
            # Receive high, extend the tip under the back of the ball.
            tracks(ARM, (b, 17, 29, 23, 174, -25, 38, 2, 12, -4),
                   (c - 3, 18, 39, 15, 159, -29, 28, 9, 6, -5),
                   (c, 19, 46, 7, 140, -27, 17, 15, -1, -5),
                   (f, 18, 46, 4, 116, -25, 3, 24, -3, -2),
                   (f + 7, 13, 34, 11, 116, -16, 15, 17, -6, 0))
        elif smash:
            tracks(ARM, (b - 6, 14, 39, 19, 170, -2, 37, 10, 15, -6),
                   (b, 17, 54, 22, 211, 8, 42, 9, 22, -7),
                   (c - 3, 19, 60, 18, 198, 10, 37, 7, 19, -7),
                   (c, 20, 63, 11, 162, 13, 32, 5, 5, -5),
                   (c + 3, 21, 64, 13, 118, 20, 36, 10, -15, -3),
                   (f, 16, 44, 22, 81, 27, 43, 12, -25, 0),
                   (f + 8, 11, 25, 22, 88, 8, 41, 6, -13, 0))
        else:
            tracks(ARM, (b - 6, 14, 27, 20, 159, -2, 22, 7, 8, -4),
                   (b, 12, 25, 12, 209, 6, -14 if opening else -3, 12, 25, -6) if loop else
                   (b, 14, 35, 23, 202, 9, 14, -1, 20, -6),
                   (c - 3, 15, 44, 15, 195, 13, -5 if opening else 8 if loop else 18, 1, 16, -8),
                   (c, 17, 49, 10, 168, 17 if loop else 10, 26, 0, 5, -7),
                   (c + 3, 19, 56, 12, 132, 19 if loop else 12, 47 if loop else 40, 5, -12, -4),
                   (f, 18, 66, 12, 96, 23, 49 if opening else 44, 17, -10, 0) if loop else
                   (f, 18, 52, 17, 98, 13, 57, 7, -24, 0),
                   (f + 7, 13, 31, 18, 100, 4, 41, 5, -14, 0))
        # Make room for the chambered blade. Leave the free hand out until
        # the playing wrist has cleared the centre of the body.
        tracks(FREE, (b - 6, -9, 1, 29, 9, 23, -7),
               (b, -8, -5, 36, 22, 22, -12),
               (c, -6, -9, 39, 28, 18, -14),
               (f, -7, -2, 33, 16, 17, -11),
               (f + 7, -9, 3, 24, 4, 21, -9))
        tracks("head nod", (b, 8, 12), (c, 8, 7 if smash else 16), (f, -3, 8))
        tracks("heel_l heel_r", (b, 2, 5), (c, 3 if block else 7, 3), (f, 4 if block else 9, 2))
        return

    # Forehand. Pressure moves towards the lead leg while the shoulders
    # are still closing. Finish a drive beside the brow, a flat put-away
    # farther across, and a cut lower, out in front of the body.
    amount = .34 if block else .64 if push else 1.12 if smash else 1.
    # Open against a long cut from the legs. The racket drops beside the
    # outside knee, then the hips start up before the racket accelerates.
    sink = 105 if opening else 34 if loop else 29 if reach else -25 if smash else 0
    tracks(TORSO,
           (b - 5, -59 * amount, 68, 781 - sink / 2, -7 - 26 * amount, -7 - 27 * amount, 36, -3),
           (b, -128 if reach else -85 * amount, 87, 773 - sink, -6 - 25 * amount, -7 - 42 * amount, 29 if smash else 38, -6),
           (c - 3, -103 if reach else -30 * amount, 56, 786 - sink * (.72 if opening else .5), -4 - 11 * amount, -4 - 31 * amount, 34, -5),
           (c, -66 if reach else 18 * amount, -17 if push else 14, 774 if opening else 781 if push else 842 if smash else 809, -5 + 12 * amount, -6, 40 if push else 31, -2),
           (c + 4, -27 if reach else 75 * amount, -21 if push else 3, 793 if push else 805 if opening else 829, -2 + 19 * amount, 19 * amount, 36 if push else 30 if opening else 26, 2),
           (f, 62 * amount, 11, 806 if opening else 812, 13 * amount, 27 * amount, 32 if opening else 30, 4),
           (f + 9, 11, 37, 792, -5, 0, 34, 1))
    if block:
        tracks(ARM, (b, 8, -9, 7, 30, -7, 33, 12, -19, -6),
               (c, 11, 1, 10, 25, -12, 34, 14, -19, -5),
               (f, 14, 10, 11, 42, -7, 48, 17, -19, -3),
               (f + 5, 12, 12, 13, 66, -6, 45, 11, -12, -1))
    elif push:
        tracks(ARM, (b, 8, 1, 6, 27, 31, 36, -4, -20, -5),
               (c - 3, 12, 16, 10, 25, 28, 26, 2, -20, -6),
               (c, 15, 29, 10, 29, 25, 15, 8, -20, -6),
               (f, 18, 36, 13, 44, 21, 2, 10, -23, -3),
               (f + 7, 14, 23, 14, 76, 14, 14, 13, -15, 0))
    elif smash:
        tracks(ARM, (b - 6, 2, 5, 37, 39, -5, 40, 15, -8, -6),
               (b, -4, -11, 45, -16, -5, 54, 22, -14, -9),
               (c - 3, 1, 17, 39, 0, -12, 48, 24, -15, -10),
               (c, 10, 43, 20, 20, -15, 37, 21, -17, -7),
               (c + 4, 17, 61, 18, 89, -23, 38, 11, -10, -3),
               (f, 18, 58, 27, 149, -26, 42, 0, -11, 0),
               (f + 9, 14, 32, 22, 131, -13, 37, 0, -9, 0))
    else:
        tracks(ARM, (b - 7, 6, 3, 19, 55, -6, 20, 10, -10, -6),
               (b, 4, -15, 10, -2, -13, -7, 5, -18, -3) if opening else
               (b, 4, -19, 11, -5, -12, -4, 11, -24, -6) if loop else
               (b, 3, -24, 13, 8, -9, 15, 9, -22, -7),
               (c - 3, 7, -1, 32, 19, -15, -2, 14, -11, -3) if opening else
               (c - 3, 6, -14, 19 if reach else 11, 12, -14, 5 if loop else 16, 13, -22, -8),
               (c, 11, 23, 17, 16, -6, 21, 17, -21, -4) if opening else
               (c, 11, 14, 26 if reach else 12, 23, -17 if loop else -12, 24, 18, -20, -9),
               (c + 3, 17, 50, 18, 35, -12, 50, 0, -8, 0) if opening else
               (c + 3, 16, 39, 18, 53, -20, 44 if loop else 36, 16, -9, -5),
               # Carry the elbow toward the net and turn the forearm in.
               # The tip crosses in front of the chest, clear of the face.
               (f, 18, 66, 32, 107, -13, 84, 29, 5, 0) if opening else
               (f, 18, 59, 23, 118, -15, 74, 29, 5, 0) if loop else
               (f, 18, 42, 25, 114, -18, 69, 21, 16, 0),
               (f + 9, 13, 26, 16, 110, -10, 44, 9, -5, 0))
    tracks(FREE, (b, -17, 21, 16, -22, 24, 6),
           (c, -11, 4, 24, -2, 18, 1) if loop else (c, -10, 12, 24, -6, 20, 1),
           (f, -5, 0, 27, -10, 16, -13))
    tracks("heel_l heel_r pivot", (b, 5, 2, 0), (c, 2, 4 + 9 * amount, 9 * amount),
           (f, 3, 4 + 12 * amount, 18 * amount), (f + 9, 4, 5, 5 * amount))
    tracks("head nod", (b, -16, 10), (c - 1, -27, 5 if smash else 16), (f, -6, 9))


def bake(name):
    frames, marks, _ = CLIPS[name]
    record = dict(fps=60, loop=name in ("ready", "salute"), marks=marks, travel=[0, 0, 0],
                  pelvis=[], paddle=[], plant_yaw=[], bones={k: [] for k in rig.ACTIVE},
                  check={k: [] for k in (*rig.CHECK, "blade")}, fitted_grip=True)
    if name == "serve":
        record["ball"] = []
    max_bend = max_step = max_axial = 0.
    previous = None
    for t in range(frames):
        r = rig.solve(name, t, sys.modules[__name__])
        if "ball" in record:
            record["ball"].append(rig.data(r.palm))
        record["pelvis"].append(rig.data(r.p["pelvis"]))
        record["plant_yaw"].append([round(stance_at(name, s, t)[2], 5) for s in (1, -1)])
        for bone, keys in record["bones"].items():
            keys.append(rig.continuous(r.q[bone], keys))
        record["paddle"].append(rig.data(r.grip) + rig.continuous(r.bat, record["paddle"]))
        for bone, trace in record["check"].items():
            trace.append(rig.data(r.blade if bone == "blade" else r.p[bone]))
        if previous:
            max_step = max(max_step, (previous - r.blade).length * 60.)
        previous = r.blade
        max_bend = max(max_bend, r.bend)
        max_axial = max(max_axial, abs(r.axial))
    out = ROOT / "Technique"
    out.mkdir(exist_ok=True)
    (out / f"{name}.json").write_text(json.dumps(record, separators=(",", ":"), allow_nan=False) + "\n")
    return [round(max_bend, 1), round(max_axial, 1), round(max_step, 1)]


def generate():
    return {k: bake(k) for k in CLIPS}


if __name__ == "__main__":
    print(generate())
