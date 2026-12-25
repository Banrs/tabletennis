"""Generate Solis and a reproducible Unreal exchange. Run in a blank Blender scene."""
import json
import math
import random
import sys
from pathlib import Path

import bpy

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

import bay
import equipment
import garden
import grain
import park
import terrace
from geometry import OUT, ROOT, SURFACES, V

SUN = V((-.645, -.791, 1.095)).normalized()


def layout(add):
    add("Competition")
    add("Net")
    add("Hardcourt")
    add("PoolDeck")
    add("Pool")
    for s, turn in ((1, 0.), (-1, 180.)):
        add("Windbreak", s * 6.65, 0., 0., turn)
        for i, x in enumerate((-4.46, -1.486, 1.486, 4.46)):
            add("SidelineSun" if (s > 0) == (i % 2 == 0) else "Sideline", x, s * 3.83, 0., 90 * s)
        for x in (-6.26, 6.26):
            add("Floodlight", x, s * 5.162, .0, 90 * s - 40 * s * (-1 if x < 0 else 1))
        add("ClubFlag0", s * 7.286, s * 3.528, 0., turn - 13)
        add("ClubFlag1", s * 7.314, s * 4.65, 0., turn - 13)
    add("Bleachers", .18, 5.23, 0., 90.)
    add("SunSail", .18, 8.22, 0., 90.)
    add("Lounge", 14.78, 12.67, 0., 37.)
    add("Hotel", -23.438, 1.71, -.02, 169.)
    add("Hotel", -11., -45., -3.8, -95., .75)
    add("SunSail", -.312, -14.111, -.01, -90.)
    for x in (-4.321, .113, 4.353):
        add("Parasol", x, -8.242, 0.)
        for y in (-1., 1.):
            add("Lounger", x + y, -8.024, 0., -89. + y * 6)
    for y in (-6.183, -10.317, -14.388):
        add("Parasol", 8.717, y, 0.)
        for s in (-1., 1.):
            add("Lounger", 8.898, y + s, 0., 180. - s * 5.63)
    for x in (-7.88, -3.15, 1.58):
        add("Parasol", x, 14.648)
        for s in (-1., 1.):
            add("Lounger", x + s * .91, 14.428, 0., 91.6)
    for x, y, angle in [(5.256, 7.095, -7.), (-5.249, 7.28, 5.),
                         (-4.18, -5.538, 90.), (-.075, -5.538, 90.), (4.006, -5.573, 90.)]:
        add("Planter", x, y, 0., angle, .895)
    rng = random.Random(124)
    for i, (x, y, angle, scale) in enumerate([
        (9.182, 3.281, 4., .88), (8.86, -3.72, 337., .79), (10.011, -3.148, 315., .847),
        (6.71, 9.031, 17., .89), (-8.561, -2.788, 75., .947), (-8.61, 3.115, 154., 1.075),
        (-11.96, -4.89, -37., .883), (-6.63, 9.36, 151., 1.07), (-5.78, -10.027, -125., .943),
        (9.89, -16.52, -77., .94), (6.38, -16.29, -143., .94), (13.288, 2.683, -13., 1.04),
        (18.192, 3.02, -128., .93), (20.249, 4.07, -47., .97), (-8.85, -16.92, -17., .85),
    ]):
        add("Palm" + str(i % 3), x, y, -.03, angle, scale)
    for x in range(-22, 21, 4):
        for s in (-1, 1):
            add("Palm" + str(rng.randrange(3)), x + rng.uniform(-1., 1.), s * rng.uniform(20., 24.),
                -.06, rng.uniform(0, 360), rng.uniform(.77, 1.268))
            add("Oleander", x, s * rng.uniform(19., 22.), -.08, 90., rng.uniform(1.24, 1.795))
    for x, y, angle, scale in [(9.258, 5.82, 0, .878), (9.157, 2.67, 98., .591), (18.98, 2.89, 85., 1.141),
                               (-10.36, -4.52, 28., 1.37), (-10.48, 4.291, -5., 1.18), (-7.3, 9.046, 5., 1.1),
                               (6.86, 9.818, 8., .74), (-8., -12.37, 11., 1.28), (-12.249, -11.58, 49., .94)]:
        add("Oleander", x, y, -.18, angle, scale)
    add("Lagoon", 0., 0., -3.14)
    add("Sandbank", 0., 0., -3.14)
    for x in range(-24, 23, 6):
        for s in (-1., 1.):
            add("Shore", x, s * 27.949, -3.121, 90. + rng.uniform(-16., 16.), rng.uniform(1.04, 1.99))
    for y in range(-23, 24, 6):
        add("Shore", 23.79, y, -3.36, 0., 1.26)
    for x, y, angle, s in ((59., -9.71, 72., .514), (48.4, 28.6, 22., .86), (81., -54.41, 114., .82)):
        add("Catamaran", x, y, -3.18, angle, s)
    add("Beacon", 112.6, -59.2, -3.12, -16., .86)
    for i, (x, y, a, size) in enumerate([(164., 102., 65., .716), (211., -140., 71., .61),
                                        (304., -20., 31., .688), (95., -214., -132., .851),
                                        (33., 179., -23., .936), (-199., 144., -38., 1.25),
                                        (-91., -184., -33., 1.4)]):
        add("Headland" + str(i % 2), x, y, -3.209, a, size)


def assets():
    for make in (equipment.table, equipment.net, equipment.paddle, equipment.ball,
                 park.hardcourt, park.scrim, park.side_barrier, lambda: park.side_barrier(True), park.stands, park.mast,
                 terrace.hotel, terrace.pavilion, terrace.shade_sail, terrace.sunbed, terrace.umbrella,
                 garden.planter, garden.hedge, garden.coastal_rock, bay.deck, bay.pool, bay.sea, bay.seabed, bay.yacht, bay.beacon):
        yield make().finish()
    for i in range(3):
        yield garden.palm(i).finish()
    for i, colour in enumerate((park.APRICOT, park.POOL)):
        yield park.banner(colour, i).finish()
        yield bay.island(i).finish()


def export(mesh):
    if mesh.name in {"SM_PoolDeck", "SM_Competition", "SM_Net"}:
        from mathutils.bvhtree import BVHTree
        tree = BVHTree.FromPolygons([p.co for p in mesh.vertices], [f.vertices for f in mesh.polygons])
    if mesh.name == "SM_Competition":
        for side in (-1, 1):
            for x in (-1.061, -.422, .422, 1.061):
                tyre, *_ = tree.ray_cast(V((x, side * .544, -.1)), V((0, 0, 1)))
                if tyre is None or abs(tyre.z) > .0001:
                    raise ValueError(f"Castor misses the floor at {x}, {side}: {tyre}")
    if mesh.name in {"SM_Competition", "SM_Net"}:
        # Sample inside the pressure pad on both sides of each clamp.
        for side in (-1, 1):
            for dy in (-.009, 0., .009):
                tabletop = mesh.name == "SM_Competition"
                start = V((0., side * (.7495 + dy), .710 if tabletop else .745))
                contact, *_ = tree.ray_cast(start, V((0, 0, 1 if tabletop else -1)))
                if contact is None or not .7299 < contact.z < .731:
                    raise ValueError(f"Unseated clamp at {start} on {mesh.name}: {contact}")
    if mesh.name == "SM_PoolDeck":
        for x in (11.2, 12.6, 15.75, 20.65):
            for y in (-14.4, -8., -3., .9):
                hit, _, _, _ = tree.ray_cast(V((x, y, 1.)), V((0., 0., -1.)))
                if hit is None or not -1.45 <= hit.z < -.25:
                    raise ValueError(f"Pool is open or covered at {x}, {y}: {hit}")
    obj = bpy.data.objects.new(mesh.name, mesh)
    scene = bpy.context.scene
    scene.collection.objects.link(obj)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    status = bpy.ops.export_scene.gltf(
        filepath=str(OUT / (mesh.name + ".glb")), export_format="GLB", use_selection=True,
        use_active_scene=True, export_yup=True, export_apply=True, export_animations=False,
        export_skins=False, export_materials="EXPORT", export_image_format="NONE", export_vertex_color="ACTIVE")
    if "FINISHED" not in status:
        raise RuntimeError("Failed to export " + mesh.name)
    bounds = [[func(p.co[i] for p in mesh.vertices) for i in range(3)] for func in (min, max)]
    if mesh.name in {"SM_MatchBall", "SM_MatchPaddle", "SM_Competition", "SM_Net"}:
        wanted = {"SM_MatchBall": (.054, .054, .054), "SM_MatchPaddle": (.028, .188, .299),
                  "SM_Competition": (2.742, 1.526, .7605), "SM_Net": (.054, 1.87, .304)}
        for axis, expected in enumerate(wanted[mesh.name]):
            value = bounds[1][axis] - bounds[0][axis]
            if abs(value - expected) > .001:
                raise ValueError(f"{mesh.name} axis {axis} spans {value} m, expected {expected}")
    bpy.data.objects.remove(obj, do_unlink=True)
    return {"bounds": bounds, "slots": [slot.name for slot in mesh.materials]}


def light_and_camera(scene):
    sun = bpy.data.lights.new("Afternoon", "SUN")
    sun.energy = 5.4
    sun.angle = math.radians(2.09)
    key = bpy.data.objects.new("Solis summer", sun)
    scene.collection.objects.link(key)
    key.location = SUN * 36
    key.rotation_euler = SUN.to_track_quat("Z", "Y").to_euler()
    scene.world = bpy.data.worlds.new("Gulf sky")
    scene.world.use_nodes = True
    scene.world.node_tree.nodes["Background"].inputs[0].default_value = (.399, .621, .915, 1.)
    cam_data = bpy.data.cameras.new("Courtside")
    camera = bpy.data.objects.new("Courtside", cam_data)
    scene.collection.objects.link(camera)
    camera.location = (-6.42, -2.613, 2.75)
    camera.rotation_euler = (V((.125, .067, .96)) - camera.location).to_track_quat("-Z", "Y").to_euler()
    cam_data.lens = 30
    cam_data.clip_end = 1100
    scene.camera = camera
    for area in bpy.context.screen.areas:
        if area.type == "VIEW_3D":
            area.spaces.active.clip_end = 1100
            area.spaces.active.shading.color_type = "VERTEX"
            area.spaces.active.region_3d.view_perspective = "CAMERA"


def generate():
    scene = bpy.context.scene
    if list(scene.objects):
        raise ValueError("Start with an empty modelling file.")
    grain.build()
    scene.name = "Solis • Court 01"
    index, stocks, groups, entries = {}, {}, {}, []
    for mesh in assets():
        stocks[mesh.name] = mesh
        index[mesh.name] = export(mesh)

    def add(name, x=0., y=0., z=0., angle=0., size=1., *, kit=False):
        mesh = stocks["SM_" + name]
        group = "Equipment" if kit else name.rstrip("0123456789")
        if group not in groups:
            groups[group] = bpy.data.collections.new(group)
            scene.collection.children.link(groups[group])
        obj = bpy.data.objects.new(name, mesh)
        groups[group].objects.link(obj)
        obj.location = (x, y, z)
        obj.rotation_euler.z = math.radians(angle)
        obj.scale = (size,) * 3
        if not kit:
            entries.append(dict(mesh=mesh.name, at=[x, y, z], yaw=angle, scale=size))

    layout(add)
    add("MatchPaddle", -.971, .411, .774, 27, kit=True)
    bpy.data.objects["MatchPaddle"].rotation_euler.y = math.pi * .5
    add("MatchBall", -.85, .29, .787, kit=True)
    for font in list(bpy.data.fonts):
        if font.users == 0 and font.filepath != "<builtin>":
            bpy.data.fonts.remove(font)
    light_and_camera(scene)
    with (OUT / "layout.json").open("w") as handle:
        json.dump({"meshes": index, "to_sun": list(SUN), "surfaces": SURFACES, "placements": entries,
                   "apron_z": park.APRON}, handle, indent=2)
    bpy.ops.wm.save_as_mainfile(filepath=str(ROOT / "Solis.blend"), compress=True)
    return dict(meshes=len(index), placements=len(entries), surfaces=len(SURFACES))


if __name__ == "__main__":
    bpy.ops.wm.read_factory_settings(use_empty=True)
    print(generate())
