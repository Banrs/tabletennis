"""Metre-scale Blender kit. Each asset is a single mesh with shared surface slots.

Use corner colours for paint, occlusion, leaf shade and variation. UV coordinates
are in metres for the tileable grain, weave, tread and saw marks in Unreal.
"""
from functools import lru_cache
from math import cos, sin, pi, tau, radians
from pathlib import Path
import os

import bpy
from mathutils import Vector as V, Matrix, noise

X, Y, Z = (V(v) for v in ((1, 0, 0), (0, 1, 0), (0, 0, 1)))
ROOT = Path(__file__).resolve().parent
OUT = ROOT.parent / "Exports" / "Solis"
UE_ROOT = Path(os.getenv("UE_ROOT", "/Users/Shared/Epic Games/UE_5.9"))

# Colour is stored on the surface, so every paint colour shares a draw call.
SURFACES = {
    "Paint": (.45, 0), "Anodised": (.29, 1.), "Glaze": (.15, 0),
    "Timber": (.59, 0), "Stone": (.83, 0), "Court": (.76, 0), "Playing": (.415, 0),
    "Cloth": (.72, 0), "Rubber": (.66, 0), "Foliage": (.81, 0), "Meadow": (.88, 0),
    "Sea": (.145, 0), "Pool": (.118, 0), "Mosaic": (.26, 0), "Glass": (.14, 0),
    "Pearl": (.47, 0), "Mesh": (.65, 0), "Lamp": (.2, 0),
    "Catamaran": (.36, 0), "Pennant": (.71, 0),
}

@lru_cache(None)
def linear(hex_colour):
    def channel(j):
        c = int(hex_colour[j:j + 2], 16) / 255
        return c / 12.92 if c < .04045 else ((c + .055) / 1.055) ** 2.4
    return tuple(channel(i) for i in (0, 2, 4))


def shade(colour, amount=1.):
    rgb = linear(colour) if isinstance(colour, str) else colour
    return tuple(min(1., max(0., s * amount)) for s in rgb)


def mix(a, b, alpha):
    return tuple((1 - alpha) * l + alpha * r for l, r in zip(shade(a), shade(b)))


def surface(name):
    key = "M_SP_" + name
    if key in bpy.data.materials:
        return bpy.data.materials[key]
    material = bpy.data.materials.new(key)
    material.use_nodes = True
    shader = material.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Roughness"].default_value, shader.inputs["Metallic"].default_value = SURFACES[name]
    attribute = material.node_tree.nodes.new("ShaderNodeVertexColor")
    attribute.layer_name = "Tint"
    attribute.location = (-460, 190)
    material.node_tree.links.new(attribute.outputs[0], shader.inputs["Base Color"])
    return material


@lru_cache(None)
def lettering(words, italic):
    # Bake the outlines. No font file is embedded in the asset.
    face = "Roboto-BlackItalic.ttf" if italic else "Roboto-BoldCondensed.ttf"
    font = bpy.data.fonts.load(str(UE_ROOT / "Engine/Content/Slate/Fonts" / face), check_existing=True)
    curves = bpy.data.curves.new("Layout", type="FONT")
    curves.body, curves.font, curves.resolution_u = words, font, 5
    curves.align_x, curves.align_y = "CENTER", "CENTER"
    obj = bpy.data.objects.new("Glyph outline", curves)
    bpy.context.scene.collection.objects.link(obj)
    bpy.context.view_layer.update()
    evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
    mesh = evaluated.to_mesh()
    pts = [p.co.copy() for p in mesh.vertices]
    low = V(tuple(min(p[i] for p in pts) for i in range(3)))
    high = V(tuple(max(p[i] for p in pts) for i in range(3)))
    mid = (high + low) * .5
    vertices = [tuple((p - mid) / (high.y - low.y)) for p in pts]
    faces = [tuple(p.vertices) for p in mesh.polygons]
    evaluated.to_mesh_clear()
    bpy.data.objects.remove(obj, do_unlink=True)
    bpy.data.curves.remove(curves)
    return vertices, faces


def plane(normal, up):
    n = V(normal).normalized()
    u = V(up).cross(n).normalized()
    return u, n.cross(u), n


class Mesh:
    def __init__(self, name):
        self.name = "SM_" + name
        self.points, self.faces, self.pigment, self.slots, self.smooth, self.facing = [], [], [], [], [], {}
        self.looks = []

    def add(self, vertices, indices, colour, layer="Paint", smooth=False, shades=None, normals=None):
        """Normals are optional. Leaves borrow the ones of the crown they sit on, so a bush shades as one soft form."""
        start = len(self.points)
        self.points.extend(vertices)
        if normals is not None:
            self.facing.update((start + i, V(n).normalized()) for i, n in enumerate(normals))
        tint = shade(colour)
        if layer not in self.looks:
            self.looks.append(layer)
        slot = self.looks.index(layer)
        if shades is not None:
            tints = [shade(v) for v in shades]
        for face in indices:
            self.faces.append(tuple(start + i for i in face))
            self.slots.append(slot)
            self.smooth.append(smooth)
            if shades is None:
                self.pigment.extend([(*tint, 1.)] * len(face))
            else:
                self.pigment.extend((*tints[i], 1.) for i in face)

    def blade(self, middle, across, normals, shades, layer="Foliage"):
        """A leaf or petal as one smooth ribbon. Points down the middle, half widths to each side, and what it faces."""
        points, facing, dyes, faces = [], [], [], []
        for c, w, n, dye in zip(middle, across, normals, shades):
            points += [c - w, c + w]
            tilt = w.normalized() * .34 if w.length > 1e-6 else V((0., 0., 0.))
            facing += [n.normalized() - tilt, n.normalized() + tilt]
            dyes += [dye, dye]
        for i in range(len(middle) - 1):
            a = 2 * i
            quad = (a, a + 1, a + 3, a + 2)
            turn = (points[a + 1] - points[a]).cross(points[a + 2] - points[a]) + (points[a + 3] - points[a + 1]).cross(points[a + 2] - points[a + 1])
            faces.append(quad if turn.dot(normals[i]) >= 0. else tuple(reversed(quad)))
        self.add(points, faces, shades[0], layer, True, dyes, facing)

    def quad(self, a, b, c, d, colour, layer="Paint", shades=None):
        self.add((a, b, c, d), [(0, 1, 2, 3)], colour, layer, shades=shades)

    def panel(self, center, normal, up, w, h, colour, layer="Paint"):
        u, v, _ = plane(normal, up)
        u *= w * .5
        v *= h * .5
        a = V(center)
        self.quad(a - u - v, a + u - v, a + u + v, a - u + v, colour, layer)

    def label(self, text, center, normal, up, height, colour, italic=False, layer="Paint"):
        u, v, _ = plane(normal, up)
        pts, faces = lettering(text, italic)
        self.add([V(center) + height * (x * u + y * v) for x, y, _ in pts], faces, colour, layer)

    def crest(self, center, normal, up, width, colour, layer="Paint"):
        u, v, _ = plane(normal, up)
        def vertices(points):
            return [V(center) + width * (u * x + v * y) for x, y in points]
        # Half sun over two swift cutbacks. The same mark appears on the score bug.
        arc = [(cos(pi * i / 24) * .345, .008 + sin(pi * i / 24) * .345) for i in range(25)]
        self.add(vertices(arc), [tuple(range(25))], colour, layer)
        for dx, dy, span in ((0., -.123, 1.), (-.064, -.264, .64)):
            self.add(vertices([(dx + u * span, dy + v) for u, v in
                               ((-.52, -.044), (.444, -.044), (.519, .044), (-.445, .044))]),
                     [(0, 1, 2, 3)], colour, layer)

    def box(self, center, size, colour, layer="Paint", rot=None, radius=0.):
        x, y, z = (a * .5 for a in size)
        base = V(center)
        def world(v):
            return base + (rot @ v if rot is not None else v)
        if radius <= 0.:
            pts = [world(V((s * x, t * y, h * z))) for h in (-1, 1)
                   for s, t in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
            self.add(pts, [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5),
                           (2, 3, 7, 6), (3, 0, 4, 7)], colour, layer)
            return
        r = min(radius, .94 * min(x, y, z))
        def ring(h, inset):
            i, j = x - inset, y - inset
            a, b = x - r, y - r
            return [world(V((u, v, h))) for u, v in ((-a, -j), (a, -j), (i, -b), (i, b),
                                                      (a, j), (-a, j), (-i, b), (-i, -b))]
        self.loft([ring(-z, .68 * r), ring(r - z, 0.), ring(z - r, 0.), ring(z, .68 * r)], colour, layer)

    def loft(self, rings, colour, layer="Paint", smooth=False, shades=None, caps=True):
        n, rows = len(rings[0]), len(rings)
        polys = []
        for i in range(rows - 1):
            for j in range(n):
                a, b = i * n + j, i * n + (j + 1) % n
                polys.append((a, b, b + n, a + n))
        if caps:
            polys += [tuple(reversed(range(n))), tuple(range((rows - 1) * n, rows * n))]
        self.add([v for ring in rings for v in ring], polys, colour, layer, smooth, shades)

    def pipe(self, a, b, radius, colour, layer="Paint", n=10, top=None, smooth=True, caps=True):
        a, b = V(a), V(b)
        axis = (b - a).normalized()
        u, v, _ = plane(axis, Z if abs(axis.z) < .95 else Y)
        cross = [u * cos(tau * j / n) + v * sin(tau * j / n) for j in range(n)]
        top = radius if top is None else top
        self.loft([[a + d * radius for d in cross], [b + d * top for d in cross]], colour, layer, smooth, caps=caps)

    def beam(self, a, b, width, thick, colour, layer="Paint", ref=Z, radius=0.):
        a, b = V(a), V(b)
        n = (b - a).normalized()
        u, v, w = plane(n, ref if abs(n.dot(ref)) < .998 else Y)
        rot = Matrix((w, u, v)).transposed()
        self.box((a + b) * .5, ((a - b).length, width, thick), colour, layer, rot, radius)

    def oval(self, center, size, colour, layer="Paint", n=14, rows=8, tilt=None, variance=0., tint=None):
        c, scale = V(center), V(size)
        points, colours, faces = [], [], []
        # A pole per end. Thin cap polygons on noisy crowns can collapse when
        # tangents are built after import, especially on distant world-space UVs.
        for i in range(rows + 1):
            angle = pi * i / rows - .5 * pi
            for j in range(1 if i == 0 or i == rows else n):
                heading = (j + .17 * (i % 2)) * tau / n
                delta = V((cos(heading) * cos(angle), sin(heading) * cos(angle), sin(angle)))
                jitter = noise.noise(delta * 2.6 + c) if variance else 0.
                local = delta * scale * (1. + variance * jitter)
                points.append(c + (tilt @ local if tilt is not None else local))
                if tint:
                    colours.append(shade(mix(colour, tint, .5 + .5 * sin(angle)), 1. + jitter * .13))
        for j in range(n):
            a, b = j + 1, 1 + (j + 1) % n
            faces.append((0, b, a))
            for i in range(rows - 2):
                faces.append((a, b, b + n, a + n))
                a, b = a + n, b + n
            faces.append((a, b, len(points) - 1))
        self.add(points, faces, colour, layer, True, colours if tint else None)

    def finish(self):
        import numpy as np
        mesh = bpy.data.meshes.new(self.name)
        mesh.from_pydata(self.points, [], self.faces, shade_flat=False)
        for slot in self.looks:
            mesh.materials.append(surface(slot))
        mesh.polygons.foreach_set("material_index", np.asarray(self.slots, dtype=np.int32))
        mesh.polygons.foreach_set("use_smooth", np.asarray(self.smooth, dtype=np.bool_))
        mesh.update()
        tint = mesh.color_attributes.new(name="Tint", type="FLOAT_COLOR", domain="CORNER")
        tint.data.foreach_set("color", np.asarray(self.pigment, dtype=np.float32).ravel())
        mesh.color_attributes.active_color_index = mesh.color_attributes.render_color_index = 0
        # Box projection in metres. Grain follows the long horizontal axis on cladding.
        uv = mesh.uv_layers.new(name="Grain")
        face_n = np.empty(len(mesh.polygons) * 3, dtype=np.float32)
        mesh.polygons.foreach_get("normal", face_n)
        plane_ids = np.abs(face_n.reshape(-1, 3)).argmax(axis=1)
        corners = np.repeat(plane_ids, [len(p) for p in self.faces])
        verts = np.array(self.points, dtype=np.float32)[np.fromiter((j for f in self.faces for j in f), dtype=np.int32)]
        flat = np.column_stack((np.where(corners == 0, verts[:, 1], verts[:, 0]),
                                np.where(corners == 2, verts[:, 1], verts[:, 2]))).astype(np.float32)
        uv.uv.foreach_set("vector", flat.ravel())
        if self.facing:
            mesh.normals_split_custom_set([self.facing.get(i, (0., 0., 0.)) for f in self.faces for i in f])
        if mesh.validate(verbose=False):
            raise RuntimeError(f"Invalid topology in {self.name}")
        mesh.update()
        return mesh


def yaw(degrees):
    return Matrix.Rotation(radians(degrees), 3, "Z")
