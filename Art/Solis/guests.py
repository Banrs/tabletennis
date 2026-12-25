"""Club guests in the side stand. Run in a blank Blender scene, on its own.

They share the players' own bodies, faces and hands, so they belong to the same world. Each gets its own hair, skin,
clothes and way of sitting, and none wears a player's kit or badge. The pose is baked from the players' skeleton, with
the way to clapping hands and raised arms kept in the spare UV sets for the guest materials to follow.
"""
import json
import math
import random
import sys
from pathlib import Path

import bpy

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

import bmesh
import numpy as np
from mathutils import Matrix, Quaternion

import geometry
from geometry import OUT, V, linear

HEROES = Path(__file__).resolve().parent.parent / "Heroes"
geometry.SURFACES.update(GuestSkin=(.53, 0), GuestCloth=(.57, 0), GuestHair=(.36, 0), GuestEyes=(.24, 0))
SLOTS = {"Skin": "GuestSkin", "Satin": "GuestCloth", "Hair": "GuestHair", "Iris": "GuestEyes", "Gold": "GuestCloth"}
# How much of each surface survives. Faces keep the most.
KEEP = {"Skin": .17, "Satin": .085, "Hair": .15, "Iris": .17, "Gold": .3}
# The deck is this far under the seat.
FLOOR = -.3365

TONES = dict(fair="F7CDB2", warm="E9B48E", tan="C98F69", brown="96603F", deep="6B4330")


def reach(side, forward, up):
    """A point beside, in front of and above the seat, on the skeleton's own axes."""
    return V((side, -forward, up))


class Body:
    """One player's model, made light enough for the stands."""

    def __init__(self, hero, look):
        self.hero, self.look = hero, look
        with bpy.data.libraries.load(str(HEROES / hero / f"SKM_{hero}.blend")) as (_, wanted):
            wanted.objects = [f"SKM_{hero}", "Armature"]
        self.mesh, self.rig = wanted.objects
        for obj in wanted.objects:
            bpy.context.scene.collection.objects.link(obj)
        self.rig.animation_data_clear()
        for bone in self.rig.pose.bones:
            bone.matrix_basis = Matrix()
            for c in list(bone.constraints):
                bone.constraints.remove(c)
        self.groups = [g.name for g in self.mesh.vertex_groups]
        self.read()
        self.tidy()

    def read(self):
        me = self.mesh.data
        self.points = np.array([v.co for v in me.vertices])
        self.dye = np.array([c.color[:3] for c in me.color_attributes[0].data])
        self.faces = [tuple(p.vertices) for p in me.polygons]
        self.kind = [me.materials[p.material_index].name.split("_")[1].split(".")[0] for p in me.polygons]
        self.skin = [{self.groups[g.group]: g.weight for g in v.groups if g.weight > .002} for v in me.vertices]
        # Loose pieces: strands, laces, badges, eyes.
        parent = list(range(len(self.points)))
        def root(i):
            while parent[i] != i:
                parent[i] = parent[parent[i]]
                i = parent[i]
            return i
        for f in self.faces:
            for a, b in zip(f, f[1:]):
                parent[root(a)] = root(b)
        self.piece = np.array([root(i) for i in range(len(self.points))])
        self.sizes = dict(zip(*np.unique(self.piece, return_counts=True)))
        self.boxes = {}
        for r in self.sizes:
            p = self.points[self.piece == r]
            self.boxes[r] = (p.min(axis=0), p.max(axis=0))

    def tidy(self):
        """Drop badges, zips and the racket hand, and change the hair."""
        neck = 1.44 if self.hero == "Mio" else 1.50
        drop = set()
        for r, (low, high) in self.boxes.items():
            kind = next(k for f, k in zip(self.faces, self.kind) if self.piece[f[0]] == r) if self.sizes[r] < 1100 else None
            mid = (low + high) / 2
            # Badges, buckles, zips and piping on the body.
            if kind in ("Satin", "Gold") and .72 < mid[2] < neck - .05 and self.sizes[r] < 170 and abs(mid[0]) < .3:
                drop.add(r)
            # Wristbands. A few guests keep one as a watch.
            if kind in ("Satin", "Gold") and abs(mid[0]) > .33 and .9 < mid[2] < 1.2 and not (self.look["watch"] and mid[0] > 0):
                drop.add(r)
            # The right hand is shaped round a paddle. Mirror the open one instead.
            if self.sizes[r] > 2000 and kind is None and high[0] < -.08 and low[2] < .95:
                drop.add(r)
            if kind == "Hair" and self.look["hair"] != "tail" and self.hero == "Mio" and (high[1] > .125 or low[2] < 1.40):
                drop.add(r)
            if kind in ("Satin", "Gold") and self.hero == "Mio" and self.look["hair"] != "tail" and low[1] > .03 and mid[2] > 1.5:
                drop.add(r)
        arm = [r for r, (low, high) in self.boxes.items() if self.sizes[r] > 2000 and low[0] > .08 and low[2] < .95]
        if len(arm) != 1:
            raise ValueError(f"Expected one open arm on {self.hero}, found {len(arm)}")
        # Legs end inside the socks.
        inside = lambda f, k: k == "Skin" and all(self.points[i][2] < .185 for i in f)
        keep = [i for i, f in enumerate(self.faces) if self.piece[f[0]] not in drop and not inside(f, self.kind[i])]
        # Remember which garment a corner belongs to. The names ride along with the bones and are left out of the pose.
        cloth = {self.piece[f[0]] for f, k in zip(self.faces, self.kind) if k in ("Satin", "Gold")}
        for r in cloth - drop:
            low, high = self.boxes[r]
            if high[2] < .24:
                part = "sock" if low[2] > .07 else "shoe"
            elif low[2] > neck - .02:
                part = "face" if high[2] > neck + .10 else "collar"
            elif low[2] > .33 and abs(low[0] + high[0]) > .66:
                part = "watch"
            else:
                part = "top" if (low[2] + high[2]) / 2 > 1.1 else "bottom"
            for i in np.flatnonzero(self.piece == r):
                self.skin[i]["#" + part] = 1.
        faces, kinds = [self.faces[i] for i in keep], [self.kind[i] for i in keep]
        other = {i: len(self.points) + n for n, i in enumerate(np.flatnonzero(self.piece == arm[0]))}
        for f, k in zip(self.faces, self.kind):
            if f[0] in other:
                faces.append(tuple(other[i] for i in reversed(f)))
                kinds.append(k)
        mirror = list(other)
        self.points = np.vstack((self.points, self.points[mirror] * (-1, 1, 1)))
        self.dye = np.vstack((self.dye, self.dye[mirror]))
        self.skin += [{(g[:-2] + "_r" if g.endswith("_l") else g): w for g, w in self.skin[i].items()} for i in mirror]
        self.faces, self.kind = faces, kinds

    def add(self, points, faces, colour, kind="Gold", bone="head"):
        """Something worn. It moves with one bone."""
        start = len(self.points)
        self.points = np.vstack((self.points, np.array([tuple(p) for p in points])))
        self.dye = np.vstack((self.dye, np.tile(geometry.shade(colour), (len(points), 1))))
        self.skin += [{bone: 1.}] * len(points)
        self.faces += [tuple(start + i for i in f) for f in faces]
        self.kind += [kind] * len(faces)

    def turned(self, centre, rings, colour, n=36, squash=.92, tilt=0., kind="Worn"):
        """A lathed hat part. Rings are (radius, height)."""
        turn = Matrix.Rotation(tilt, 3, "X")
        pts = [V(centre) + turn @ V((r * squash * math.sin(math.tau * i / n), -r * math.cos(math.tau * i / n), z))
               for r, z in rings for i in range(n)]
        faces = [(k * n + i, k * n + (i + 1) % n, (k + 1) * n + (i + 1) % n, (k + 1) * n + i)
                 for k in range(len(rings) - 1) for i in range(n)]
        self.add(pts, faces, colour, kind)


def hat(body, top, centre):
    """A woven sun hat or a cap, with the hair tucked in under it."""
    look = body.look
    style, colour = look["hat"]
    centre = centre - V((0., 0., .013 if body.hero == "Mio" else .020))
    line = centre.z + .012
    # Hair above the band goes inside the crown.
    hair = np.zeros(len(body.points), bool)
    for f, k in zip(body.faces, body.kind):
        if k == "Hair":
            hair[list(f)] = True
    for i in np.flatnonzero(hair & (body.points[:, 2] > line - .03)):
        d = body.points[i] - np.array(centre)
        out = math.hypot(d[0] / .098, d[1] / .107)
        if out > 1.:
            body.points[i][:2] = np.array(centre)[:2] + d[:2] / out
        body.points[i][2] = min(body.points[i][2], line + .066)
    if style == "sun":
        # A brim that dips front and back, a rolled edge, a ribbon and a pinched crown.
        body.turned(centre, [(.110, .010), (.150, .006), (.196, -.008), (.220, -.022), (.225, -.026), (.221, -.032),
                             (.196, -.018), (.150, -.004), (.110, 0.)], "E9C98A", 40, .97, -.10)
        body.turned(centre, [(.123, .002), (.123, .038), (.120, .040)], colour, 36, .92, -.10)
        body.turned(centre, [(.120, .034), (.117, .078), (.107, .102), (.085, .114), (.049, .107), (.0, .100)], "EFD29A", 36, .92, -.10)
    else:
        body.turned(centre, [(.121, -.014), (.124, .006), (.122, .045), (.107, .080), (.076, .101), (.037, .110), (.0, .112)], colour, 32, .92, -.06)
        # A curved peak.
        pts, faces, wide = [], [], 12
        for layer in (0., -.006):
            for j in range(5):
                for i in range(wide + 1):
                    a = (i / wide - .5) * 2.1
                    r = .117 + .080 * (j / 4) * math.cos(a * .72)
                    pts.append(V(centre) + V((r * .92 * math.sin(a), -r * math.cos(a), .002 + layer - .020 * (j / 4) - .018 * (a / 1.05) ** 2 * (j / 4))))
        n = wide + 1
        for layer in range(2):
            for j in range(4):
                for i in range(wide):
                    q = [layer * 5 * n + j * n + i, layer * 5 * n + j * n + i + 1, layer * 5 * n + (j + 1) * n + i + 1, layer * 5 * n + (j + 1) * n + i]
                    faces.append(tuple(q if layer == 0 else reversed(q)))
        faces += [(4 * n + i, 4 * n + i + 1, 9 * n + i + 1, 9 * n + i) for i in range(wide)]
        body.add(pts, faces, look["peak"] or colour, "Worn")


def glasses(body, eyes, colour):
    """Rounded sunglasses that follow the face."""
    for s in (-1, 1):
        n, pts = 18, []
        for depth, grow in ((0., 1.), (-.007, .86)):
            for i in range(n):
                a = math.tau * i / n
                x = math.copysign(abs(math.cos(a)) ** .72, math.cos(a)) * .0365 * grow
                z = math.copysign(abs(math.sin(a)) ** .80, math.sin(a)) * .0262 * grow
                across = s * .0415 + x
                pts.append(V((across, eyes.y - .017 + depth + 9. * across * across, eyes.z - .001 + z)))
        faces = [(i, (i + 1) % n, n + (i + 1) % n, n + i) for i in range(n)] + [tuple(range(n, 2 * n))]
        body.add(pts, faces if s > 0 else faces, colour, "Worn")
        # The arm over the ear.
        a, b = V((s * .074, eyes.y + .036, eyes.z + .008)), V((s * .098, eyes.y + .115, eyes.z + .010))
        up, out = V((0., 0., .0035)), V((s * .003, 0., 0.))
        body.add([a - up, a + up, a + up + out, a - up + out, b - up, b + up, b + up + out, b - up + out],
                 [(0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7), (0, 3, 2, 1), (4, 5, 6, 7)], colour, "Worn")
    bridge = [V((x, eyes.y - .021 + 9. * x * x, eyes.z + z)) for x in (-.010, .010) for z in (.004, .010)]
    body.add(bridge, [(0, 2, 3, 1)], colour, "Worn")


def bun(body, at, size=.047):
    """A coiled knot of hair, wound from a few overlapping turns."""
    pts, faces, around, along = [], [], 10, 54
    for i in range(along + 1):
        t = i / along
        a, r = t * math.tau * 2.4, size * (1. - .62 * t)
        c = V(at) + V((r * math.cos(a), .012 + .040 * t, r * math.sin(a)))
        thick = .0215 * (1. - .25 * t) * min(1., .35 + 6. * t) * min(1., .3 + 5. * (1. - t))
        out = V((math.cos(a), 0., math.sin(a)))
        for j in range(around):
            b = math.tau * j / around
            pts.append(c + out * thick * math.cos(b) + V((0., 1., 0.)) * thick * math.sin(b))
    for i in range(along):
        for j in range(around):
            k = (j + 1) % around
            faces.append((i * around + j, i * around + k, (i + 1) * around + k, (i + 1) * around + j))
    grey = body.dye[[i for f, k in zip(body.faces, body.kind) if k == "Hair" for i in f]].mean(axis=0)
    body.add(pts, faces, tuple(grey * 1.15), "Hair")


def dress(body):
    """Paint skin, hair and clothes. Clothes are plain, with crisp trims."""
    look, rng = body.look, random.Random(body.look["name"])
    count = len(body.points)
    kind = np.empty(count, dtype=object)
    for f, k in zip(body.faces, body.kind):
        kind[list(f)] = k
    luma = np.array((.2126, .7152, .0722))
    base = np.median(body.dye[kind == "Skin"], axis=0)
    tone = np.array(linear(TONES[look["skin"]]))
    skin = kind == "Skin"
    # Keep the painted blush, lips and shading.
    body.dye[skin] = np.clip(tone * np.clip(body.dye[skin] / base, .12, 1.35), 0., 1.)
    hair = kind == "Hair"
    light = body.dye[hair] @ luma
    body.dye[hair] = np.array(linear(look["dye"])) * np.clip((light / np.median(light)) ** .55, .55, 1.6)[:, None]
    body.kind = ["Satin" if k == "Gold" and look["watch"] is None else k for k in body.kind]


def lighten(body):
    """Thin the model out one surface at a time and hand it back to the skeleton."""
    parts = []
    groups = sorted({g for w in body.skin for g in w})
    for kind in sorted(set(body.kind)):
        faces = [f for f, k in zip(body.faces, body.kind) if k == kind]
        used = sorted({i for f in faces for i in f})
        at = {i: n for n, i in enumerate(used)}
        me = bpy.data.meshes.new(kind)
        me.from_pydata([tuple(body.points[i]) for i in used], [], [tuple(at[i] for i in f) for f in faces])
        tint = me.color_attributes.new(name="Tint", type="FLOAT_COLOR", domain="POINT")
        tint.data.foreach_set("color", np.column_stack((body.dye[used], np.ones(len(used)))).astype(np.float32).ravel())
        obj = bpy.data.objects.new(kind, me)
        bpy.context.scene.collection.objects.link(obj)
        for g in groups:
            obj.vertex_groups.new(name=g)
        for n, i in enumerate(used):
            for g, w in body.skin[i].items():
                obj.vertex_groups[g].add([n], w, "REPLACE")
        ratio = KEEP.get(kind, 1.)
        names = [g.name[1:] if g.name.startswith("#") else "" for g in obj.vertex_groups]
        if ratio < 1.:
            m = obj.modifiers.new("Thin", "DECIMATE")
            m.ratio, m.use_collapse_triangulate = ratio, True
            bpy.context.view_layer.update()
            graph = bpy.context.evaluated_depsgraph_get()
            light = bpy.data.meshes.new_from_object(obj.evaluated_get(graph), preserve_all_data_layers=True, depsgraph=graph)
            obj.modifiers.clear()
            obj.data = light
        if kind == "Satin":
            obj.data["garments"] = names
            cut(obj.data, trims(body))
        obj.parent = body.rig
        obj.modifiers.new("Skeleton", "ARMATURE").object = body.rig
        parts.append(obj)
    return parts


def trims(body):
    """Where the cloth changes colour, as (garment, point, direction). Cut along these so the edges stay crisp."""
    look, mio = body.look, body.hero == "Mio"
    up = 0. if mio else .057
    flat = [("sock", .200), ("shoe", .034), ("bottom", .795 if mio else .728), ("top", 1.405 if mio else 1.468)]
    flat += [("top", z + up) for band in look["stripes"] for z in band]
    out = [(part, V((0., 0., z)), V((0., 0., 1.))) for part, z in flat]
    if not mio:
        out += [("top", V((s * CUFF, 0., 1.41)), V((s, 0., -.62))) for s in (1, -1)]
    return out


CUFF = .345


def cut(mesh, places):
    bm = bmesh.new()
    bm.from_mesh(mesh)
    ids = {n: i for i, n in enumerate(mesh.get("garments", ()))}
    deform = bm.verts.layers.deform.verify()
    for part, at, way in places:
        if part not in ids:
            continue
        verts = [v for v in bm.verts if v[deform].get(ids[part], 0.) > .5]
        inside = set(verts)
        edges = [e for e in bm.edges if e.verts[0] in inside and e.verts[1] in inside]
        faces = [f for f in bm.faces if all(v in inside for v in f.verts)]
        bmesh.ops.bisect_plane(bm, geom=verts + edges + faces, dist=.0008, plane_co=at, plane_no=way)
    bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])
    bm.to_mesh(mesh)
    bm.free()


class Poser:
    """Sit the skeleton down. Everything is measured from the middle of the seat."""

    def __init__(self, rig):
        self.rig = rig
        self.bones = rig.pose.bones
        self.rest = {b.name: b.matrix.copy() for b in self.bones}

    def update(self):
        bpy.context.view_layer.update()

    def turn(self, name, q):
        b = self.bones[name]
        b.matrix = Matrix.Translation(b.head) @ q.to_matrix().to_4x4() @ Matrix.Translation(-b.head) @ b.matrix
        self.update()

    def aim(self, name, child, direction):
        self.turn(name, (self.bones[child].head - self.bones[name].head).rotation_difference(direction))

    def limb(self, upper, lower, end, target, pole):
        """Bend the middle joint toward the pole, and put the end on its target."""
        a, b, c = (self.bones[n].head.copy() for n in (upper, lower, end))
        l1, l2 = (b - a).length, (c - b).length
        to = target - a
        d = min(to.length, (l1 + l2) * .995)
        to.normalize()
        along = (l1 * l1 - l2 * l2 + d * d) / (2. * d)
        side = pole - to * pole.dot(to)
        side.normalize()
        mid = a + to * along + side * math.sqrt(max(0., l1 * l1 - along * along))
        self.aim(upper, lower, mid - a)
        self.aim(lower, end, a + to * d - self.bones[lower].head)

    def hand(self, s, fingers, palm):
        """Point the hand, and let the forearm share the twist."""
        t = "_l" if s > 0 else "_r"
        # Both hands are the left one's shape, so the right one is read as its mirror.
        def frame(point):
            f = (point("middle_01") - point("hand")).normalized()
            a = point("index_01") - point("pinky_01")
            p = f.cross(a) if s > 0 else a.cross(f)
            p.normalize()
            return Matrix((f, p, f.cross(p))).transposed()
        def left(n):
            p = self.rest[n + "_l"].translation
            return p if s > 0 else V((-p.x, p.y, p.z))
        moved = self.bones["hand" + t].matrix @ self.rest["hand" + t].inverted()
        now = moved.to_3x3().normalized() @ frame(left)
        f = fingers.normalized()
        p = (palm - f * palm.dot(f)).normalized()
        want = Matrix((f, p, f.cross(p))).transposed()
        before = self.bones["lowerarm" + t].matrix.to_3x3().normalized()
        self.turn("hand" + t, (want @ now.transposed()).to_quaternion())
        axis = (self.bones["hand" + t].head - self.bones["lowerarm" + t].head).normalized()
        q = (want @ now.transposed()).to_quaternion()
        twist = 2. * math.atan2(V((q.x, q.y, q.z)).dot(axis), q.w)
        twist = (twist + math.pi) % math.tau - math.pi
        for name, share in (("lowerarm_twist_02", .33), ("lowerarm_twist_01", .72)):
            self.turn(name + t, Quaternion(axis, twist * share))

    def sit(self, lean=0., arms=None, lift=0., head=0., apart=.0):
        for b in self.bones:
            b.matrix_basis = Matrix()
        self.update()
        p = self.bones["pelvis"]
        p.matrix = Matrix.Translation(V((0., .03, .105)) - p.head) @ p.matrix
        self.update()
        self.turn("pelvis", Quaternion((1., 0., 0.), math.radians(-14. + .45 * lean)))
        for i in range(1, 6):
            self.turn(f"spine_0{i}", Quaternion((1., 0., 0.), math.radians((14. + .55 * lean) / 5.)))
        for n in ("neck_01", "head"):
            self.turn(n, Quaternion((1., 0., 0.), math.radians(-.40 * lean + head / 2.)))
        for s, t in ((1, "_l"), (-1, "_r")):
            wide = .115 + apart
            foot = V((s * (wide + .015), -.29, FLOOR + self.rest["foot_l"].translation.z))
            self.limb("thigh" + t, "calf" + t, "foot" + t, foot, V((s * .25, -1., .9)))
            # Flat on the deck, turned out a little.
            sole = self.rest["ball_l"].translation - self.rest["foot_l"].translation
            flat = math.hypot(sole.x, sole.y)
            self.aim("foot" + t, "ball" + t, V((s * .17 * flat, -.985 * flat, sole.z)))
            self.turn("clavicle" + t, Quaternion((0., 1., 0.), -s * math.radians(lift)))
        size = self.rest["head"].translation.z / 1.521
        for s, t in ((1, "_l"), (-1, "_r")):
            at, pole, fingers, palm = arms(s)
            self.limb("upperarm" + t, "lowerarm" + t, "hand" + t, V((at.x * size, at.y * size, at.z * size)), pole)
            self.hand(s, fingers, palm)


# How they wait. Each gives the lean and, for a side, the wrist, the elbow's way out, the fingers and the palm.
def on_knees(s):
    return reach(s * .155, .315, .275), reach(s * .8, -.4, -.3), reach(-s * .15, 1., -.32), reach(0., -.25, -1.)

def in_lap(s):
    return reach(s * .070, .235, .235 + .012 * s), reach(s * .9, -.35, -.4), reach(-s * 1., .42, -.12), reach(0., -.5, -.9 * s)

def folded(s):
    # The right forearm lies over the left one.
    return reach(-s * .055, .185 + (.030 if s < 0 else 0.), .345 + (.014 if s < 0 else -.012)), reach(s * .9, .05, -.6), \
        reach(-s * 1., .10, .10), reach(0., -1., -.12)

def leaning(s):
    return reach(s * .052, .470, .290), reach(s * .7, -.1, -.6), reach(-s * .42, 1., -.28), reach(-s * 1., -.28, 0.)

def chin(s):
    if s > 0:
        return reach(.050, .330, .505), reach(.30, .10, -1.), reach(-.35, -.30, .9), reach(-.2, -1., -.1)
    return reach(.045, .245, .240), reach(-.9, -.3, -.4), reach(1., .25, 0.), reach(0., -.3, -1.)

def clap(gap):
    return lambda s: (reach(s * (.030 + gap), .300, .440), reach(s * .8, -.2, -.75), reach(-s * .12, .62, .80), reach(-s * 1., 0., .05))

def cheer(s):
    return reach(s * .245, .080, .915), reach(s * 1., .15, .10), reach(s * .10, .05, 1.), reach(-s * .35, 1., 0.)

WAITS = dict(knees=(4., on_knees), lap=(0., in_lap), folded=(-4., folded), leaning=(27., leaning), chin=(12., chin))


def paint(point, part, look, hero):
    """A flat colour for a piece of cloth, from where it sits on the unposed body. None keeps the painted one."""
    x, z = abs(point[0]), point[2]
    up = 0. if hero == "Mio" else .057
    if part == "shoe":
        return look["sole"] if z < .034 else look["shoe"]
    if part == "sock":
        return look["sock"] if z < .200 else look["trim"]
    if part == "collar":
        return look["trim"]
    if part == "watch":
        return look["watch"]
    if part == "bottom":
        return look["trim"] if z < (.795 if hero == "Mio" else .728) else look["bottom"]
    if part == "top":
        if z > 1.405 + (.063 if hero == "Teo" else 0.) and x < .11 or hero == "Teo" and x + (1.41 - z) * .62 > CUFF:
            return look["trim"]
        return look["stripe"] if x < .20 and any(a < z - up < b for a, b in look["stripes"]) else look["top"]
    return None


def bake(name, body, parts):
    """Rest, clap and cheer on one mesh. Forward becomes +X, as everywhere else in the kit."""
    look, poser = body.look, Poser(body.rig)
    lean, arms = WAITS[look["wait"]]
    poses = [dict(lean=lean, arms=arms, apart=look["apart"]), dict(lean=3., arms=clap(.105), apart=look["apart"]),
             dict(lean=3., arms=clap(0.), apart=look["apart"]), dict(lean=-5., arms=cheer, lift=20., head=-8., apart=look["apart"])]
    shapes, neck = [], None
    for pose in poses:
        poser.sit(**pose)
        graph = bpy.context.evaluated_depsgraph_get()
        shapes.append([np.array([obj.evaluated_get(graph).data.vertices[i].co for i in range(len(obj.data.vertices))]) for obj in parts])
        neck = neck or poser.bones["neck_01"].head.copy()
    turn = lambda p: np.column_stack((-p[:, 1], p[:, 0], p[:, 2]))
    points, faces, slots, tints, looks, extra = [], [], [], [], [], []
    start = 0
    for n, obj in enumerate(parts):
        me = obj.data
        rest = np.array([v.co for v in me.vertices])
        dye = np.array([c.color[:3] for c in me.color_attributes["Tint"].data])
        names = [g.name for g in obj.vertex_groups]
        nod = np.array([min(1., sum(g.weight * {"head": 1., "neck_02": .62, "neck_01": .25}.get(names[g.group], 0.) for g in v.groups)) for v in me.vertices])
        slot = "GuestCloth" if obj.name == "Worn" else SLOTS[obj.name]
        if slot not in looks:
            looks.append(slot)
        at = [turn(s[n]) for s in shapes]
        points.append(at[0])
        extra.append(np.column_stack([a - at[0] for a in at[1:]] + [nod]))
        for p in me.polygons:
            mid = rest[list(p.vertices)].mean(axis=0)
            flat = None
            if slot == "GuestCloth":
                tags = [names[g.group][1:] for i in p.vertices for g in me.vertices[i].groups if g.weight > .5 and names[g.group][0] == "#"]
                flat = paint(mid, max(set(tags), key=tags.count) if tags else "", look, body.hero)
            faces.append(tuple(start + i for i in p.vertices))
            slots.append(looks.index(slot))
            for i in p.vertices:
                if flat is None:
                    tints.append((*dye[i], 1.))
                else:
                    # A little deeper toward the waist and the hem, so the forms read from far away.
                    z = rest[i][2]
                    deep = .86 + .14 * min(1., max(0., (z - 1.02) / .30)) if z > 1.02 else .88 + .12 * min(1., max(0., (z - .74) / .24)) if z > .5 else 1.
                    tints.append((*(c * deep for c in linear(flat)), 1.))
        start += len(rest)
    points, extra = np.vstack(points), np.vstack(extra)
    mesh = bpy.data.meshes.new("SM_" + name)
    mesh.from_pydata(points.tolist(), [], faces)
    for slot in looks:
        mesh.materials.append(geometry.surface(slot))
    mesh.polygons.foreach_set("material_index", np.asarray(slots, dtype=np.int32))
    mesh.polygons.foreach_set("use_smooth", np.ones(len(faces), dtype=np.bool_))
    tint = mesh.color_attributes.new(name="Tint", type="FLOAT_COLOR", domain="CORNER")
    tint.data.foreach_set("color", np.asarray(tints, dtype=np.float32).ravel())
    mesh.color_attributes.active_color_index = mesh.color_attributes.render_color_index = 0
    corner = np.fromiter((i for f in faces for i in f), dtype=np.int32)
    # Unreal's Y runs the other way. Thirteen numbers go in seven sets, read back in the guest material.
    d = extra * ((1, -1, 1) * 3 + (1,))
    table = np.column_stack((points[:, 1], points[:, 2], d, np.full(len(points), -neck.y), np.full(len(points), neck.z)))
    for i in range(0, table.shape[1], 2):
        uv = mesh.uv_layers.new(name=("Grain", "Open", "OpenShut", "Shut", "Raise", "RaiseNod", "Neck")[i // 2])
        uv.uv.foreach_set("vector", table[corner][:, i:i + 2].astype(np.float32).ravel())
    mesh.validate(verbose=False)
    mesh.update()
    return mesh


def person(name, hero, **look):
    base = dict(name=name, skin="fair", dye="3A2A22", hair="tail" if hero == "Mio" else "short", top="F7F2E6", bottom="2C4A63", trim="F7F2E6",
                shoe="F4F0E6", sole="D8D2C4", sock="F7F2E6", stripes=(), stripe=None, hat=None, peak=None, shades=None, watch=None,
                wait="knees", apart=.0)
    base.update(look)
    body = Body(hero, base)
    dress(body)
    # Eye height and the middle of the head, from the model itself.
    lens = body.points[[i for f, k in zip(body.faces, body.kind) if k == "Iris" for i in f]]
    eyes = V((0., lens[:, 1].min(), (lens[:, 2].min() + lens[:, 2].max()) / 2.))
    crown = V((0., eyes.y + .098, eyes.z + .072))
    if base["hair"] == "bun":
        bun(body, (0., crown.y + .098, crown.z + .010))
    if base["hat"]:
        hat(body, None, crown)
    if base["shades"]:
        glasses(body, eyes, base["shades"])
    parts = lighten(body)
    mesh = bake(name, body, parts)
    for obj in [*parts, body.mesh, body.rig]:
        bpy.data.objects.remove(obj, do_unlink=True)
    return mesh


# Resort colours, a notch quieter than the players. Nobody wears either player's kit.
BANDS = ((1.105, 1.135), (1.165, 1.195), (1.225, 1.255))
CHEST = ((1.215, 1.275),)
PEOPLE = [
    ("Teo", dict(skin="fair", dye="6B4128", top="F7F2E6", stripes=BANDS, stripe="2F7F97", bottom="C6A473", trim="2F7F97", wait="knees", apart=.045)),
    ("Mio", dict(skin="warm", dye="D9A04E", top="FFC94F", bottom="FFC94F", trim="FFF3D6", shades="22303E", wait="lap")),
    ("Teo", dict(skin="deep", dye="1E1718", top="F0714A", bottom="F1E7D3", trim="FFD9A0", watch="FFD24A", wait="leaning", apart=.05)),
    ("Mio", dict(skin="tan", dye="33221D", hair="bun", top="FBF6EA", stripes=CHEST, stripe="3AA79C", bottom="3AA79C", trim="3AA79C", wait="folded")),
    ("Teo", dict(skin="brown", dye="231A19", top="69C6B8", bottom="2A4258", trim="F7F2E6", hat=("cap", "F7F2E6"), peak="F0714A", wait="knees", apart=.03)),
    ("Teo", dict(skin="warm", dye="A9A6A3", top="7FB4DE", bottom="F1E7D3", trim="F7F2E6", hat=("sun", "2F6F93"), wait="folded")),
    ("Mio", dict(skin="fair", dye="C2502F", top="4B79C6", bottom="4B79C6", trim="F7F2E6", wait="chin")),
    ("Teo", dict(skin="tan", dye="8A5A34", top="F59C8E", bottom="F7F2E6", trim="FFF3D6", shades="22303E", watch="2C4A63", wait="lap", apart=.02)),
    ("Mio", dict(skin="brown", dye="2A1C1A", top="FBF6EA", bottom="E86F4C", trim="E86F4C", hat=("sun", "E86F4C"), wait="knees")),
    ("Mio", dict(skin="deep", dye="241A1E", hair="bun", top="2FA79B", bottom="F7F2E6", trim="FFD24A", wait="leaning")),
]


def layout():
    """The side stand, about half full. Nobody stands behind the ends of the table: that view stays open to the water."""
    rng = random.Random(77)
    seats = [(row, seat) for row in range(4) for seat in range(12) if seat not in (2, 3)]
    rng.shuffle(seats)
    out, before = [], []
    for row, seat in sorted(seats[:23]):
        # Not next to, or right in front of, someone who looks the same.
        near = {p for p, r, s in before if abs(r - row) <= 1 and abs(s - seat) <= 2}
        person = min((i for i in range(len(PEOPLE)) if i not in near), key=lambda i: (sum(p == i for p, _, _ in before), rng.random()))
        before.append((person, row, seat))
        along, back, deck = (seat - 5.5) * .51, row * .78 + .04, .35 + row * .377
        out.append(dict(mesh=f"SM_Guest{person}", at=[.18 - along, 5.23 + back, deck + .384], yaw=-90. + rng.uniform(-9., 9.),
                        scale=rng.uniform(.96, 1.03)))
    return out


def generate():
    import build
    if list(bpy.context.scene.objects):
        raise ValueError("Start with an empty modelling file.")
    index = {}
    for i, (hero, look) in enumerate(PEOPLE):
        mesh = person(f"Guest{i}", hero, **look)
        index[mesh.name] = build.export(mesh)
        low = index[mesh.name]["bounds"][0][2]
        if not FLOOR - .012 < low < FLOOR + .02:
            raise ValueError(f"{mesh.name} has its feet at {low:.3f}, not on the deck at {FLOOR:.3f}")
        print("Guest", mesh.name, len(mesh.polygons), "faces", index[mesh.name]["slots"])
    with (OUT / "guests.json").open("w") as handle:
        json.dump({"meshes": index, "surfaces": {k: v for k, v in geometry.SURFACES.items() if k.startswith("Guest")},
                   "placements": layout()}, handle, indent=2)
    return len(index)


def portrait(path, pose=0):
    """A contact sheet of everyone, waiting, clapping or cheering, for a look before they go into the game."""
    import park
    scene = bpy.context.scene
    seat = bpy.data.meshes.new("Seat")
    seat.from_pydata([(-.2, -.23, 0), (.2, -.23, 0), (.2, .23, 0), (-.2, .23, 0)], [], [(0, 1, 2, 3)])
    for i in range(len(PEOPLE)):
        mesh = bpy.data.meshes[f"SM_Guest{i}"].copy()
        if pose:
            sets = [np.empty(len(mesh.loops) * 2, dtype=np.float32) for _ in range(7)]
            for uv, layer in zip(sets, mesh.uv_layers):
                layer.uv.foreach_get("vector", uv)
            table = np.column_stack([s.reshape(-1, 2) for s in sets])
            where = np.empty(len(mesh.loops), dtype=np.int32)
            mesh.loops.foreach_get("vertex_index", where)
            move = np.zeros((len(mesh.vertices), 3))
            move[where] = table[:, 2 + 3 * (pose - 1):5 + 3 * (pose - 1)] * (1, -1, 1)
            for v, m in zip(mesh.vertices, move):
                v.co += V(m)
            mesh.update()
        for data in (mesh, seat):
            obj = bpy.data.objects.new(data.name, data)
            scene.collection.objects.link(obj)
            obj.location = (0., (i % 5 - 2.) * .86, -1.45 * (i // 5))
            obj.rotation_euler.z = math.radians(-28)
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy, sun.rotation_euler = 3.4, (.7, .5, .3)
    scene.collection.objects.link(sun)
    scene.world = bpy.data.worlds.new("Sky")
    scene.world.use_nodes = True
    scene.world.node_tree.nodes["Background"].inputs[0].default_value = (.45, .62, .85, 1.)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    camera.data.type, camera.data.ortho_scale = "ORTHO", 4.6
    camera.location, camera.rotation_euler = (8., 0., -.05 + .9), (math.pi / 2 - .16, 0., math.pi / 2)
    scene.collection.objects.link(camera)
    scene.camera = camera
    names = {e.identifier for e in bpy.types.RenderSettings.bl_rna.properties["engine"].enum_items}
    scene.render.engine = "BLENDER_EEVEE_NEXT" if "BLENDER_EEVEE_NEXT" in names else "BLENDER_EEVEE"
    scene.render.resolution_x, scene.render.resolution_y = 1900, 1180
    scene.view_settings.view_transform = "Standard"
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    for obj in list(scene.objects):
        bpy.data.objects.remove(obj, do_unlink=True)


if __name__ == "__main__":
    bpy.ops.wm.read_factory_settings(use_empty=True)
    print("Guests", generate())
    for i, path in enumerate(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else ()):
        portrait(path, i)
