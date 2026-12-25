"""Bring the club guests into the Solis level. Run in UE 5.9 after Art/Solis/guests.py.

Only replaces the actors this script placed itself. The rest of the level is left alone.
"""
import json
import runpy
from collections import defaultdict
from pathlib import Path

import unreal

HERE = Path(__file__).resolve().parent
KIT = runpy.run_path(str(HERE / "import_solis.py"), run_name="solis_kit")
LOOK = runpy.run_path(str(HERE / "solis_materials.py"), run_name="solis_look")
PLAN = json.loads((KIT["SOURCE"] / "guests.json").read_text())
LAND, ASSETS, ACTORS, LEVELS = (KIT[k] for k in ("LAND", "ASSETS", "ACTORS", "LEVELS"))
TAG = "SolisGuests"

# Art/Solis/guests.py bakes each guest sitting still, and keeps how far every corner moves to clap and to cheer in the
# spare UV sets. Everything here is in the guest's own space, in centimetres. The importer flips V.
MOVES = """
    float3 open = float3(A.x, 1. - A.y, B.x) * 100.;
    float3 shut = float3(1. - B.y, C.x, 1. - C.y) * 100.;
    float3 high = float3(D.x, 1. - D.y, E.x) * 100.;
    float nod = 1. - E.y;
    float3 neck = float3(N.x, 0., 1. - N.y) * 100.;
    float me = Rand * 6.2831853, other = frac(Rand * 17.31), third = frac(Rand * 43.7);
    // Some join in at once, others need a better point.
    float cheer = smoothstep(.55 * other, .55 * other + .35, Cheer);
    float clap = smoothstep(.5 * third, .5 * third + .4, Clap) * (1. - cheer);
    float wave = sin(Seconds * (8.5 + 2. * third) + me);
    float s, c;

    // Watch the ball.
    float3 p = Pos, d = Pos - neck, to = Ball - neck;
    sincos(nod * clamp(atan2(to.z, max(20., length(to.xy))), -.30, .40), s, c);
    d = float3(d.x * c - d.z * s, d.y, d.x * s + d.z * c);
    sincos(nod * clamp(atan2(to.y, max(20., to.x)), -1., 1.) * (.8 + .2 * other), s, c);
    p = neck + float3(d.x * c - d.y * s, d.x * s + d.y * c, d.z);

    // The hands swing up past the chest, the way a clap starts, so nothing cuts through the body.
    float3 beat = lerp(shut, open, .5 + .5 * sin(Seconds * (17. + 4. * other) + me));
    float t = cheer * (.95 + .05 * wave);
    p += lerp(beat * max(clap, saturate(3. * t)), lerp(beat, high, t), t);

    // Breathe and shift a little. The hips and feet stay where they are.
    float up = smoothstep(8., 70., p.z);
    p.y += up * (1.1 * sin(Seconds * .71 + me) + 2.8 * cheer * wave);
    p.x += up * .7 * sin(Seconds * .53 + 2. * me);
    p.z += up * (.25 * sin(Seconds * 1.7 + me) + 1.6 * cheer * abs(wave));
    return p - Pos;
"""


def movement(collection):
    space, points = unreal.MaterialVectorCoordTransformSource, unreal.MaterialPositionTransformSource

    def build(g):
        def shared(name):
            node = g.node("CollectionParameter", collection=collection, parameter_name=name)
            if str(node.get_editor_property("parameter_name")) != name:
                raise RuntimeError("Missing crowd parameter " + name)
            return node
        ball = g.node("ComponentMask", {"": shared("Ball")}, r=True, g=True, b=True, a=False)
        local = g.node("TransformPosition", {"": ball}, transform_source_type=points.TRANSFORMPOSSOURCE_WORLD,
                       transform_type=points.TRANSFORMPOSSOURCE_INSTANCE)
        sets = {name: g.node("TextureCoordinate", coordinate_index=i + 1) for i, name in enumerate("ABCDEN")}
        offset = g.custom("Watch, clap and cheer", MOVES, {
            "Pos": g.node("LocalPosition"), **sets, "Rand": g.node("PerInstanceRandom"), "Seconds": g.node("Time"),
            "Clap": shared("Clap"), "Cheer": shared("Cheer"), "Ball": local})
        return g.node("Transform", {"": offset}, transform_source_type=space.TRANSFORMSOURCE_INSTANCE,
                      transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    return build


def materials(collection):
    """The players' own shading, so guests catch the light the same way."""
    move = movement(collection)
    bases = {name: LOOK["sportswear"](name, move) for name in ("Player", "Skin", "Jersey")}
    for slot, base, part in (("Skin", "Skin", "Skin"), ("Cloth", "Jersey", "Satin"), ("Hair", "Player", "Hair"), ("Eyes", "Player", "Iris")):
        LOOK["tuned"]("M_SP_Guest" + slot, bases[base], LOOK["RESPONSE"][part])


def seat_everyone(collection):
    if not LEVELS.load_level(KIT["STAGE"]):
        raise RuntimeError("Unable to open the level")
    everyone = ACTORS.get_all_level_actors()
    before = [a for a in everyone if a.actor_has_tag(TAG)]
    if before and not ACTORS.destroy_actors(before):
        raise RuntimeError("Could not remove the previous guests")
    courts = [a for a in everyone if isinstance(a, unreal.RallyCourt)]
    if len(courts) != 1:
        raise RuntimeError(f"Expected one court, found {len(courts)}")
    courts[0].set_editor_property("crowd", collection)
    groups = defaultdict(list)
    for record in PLAN["placements"]:
        groups[record["mesh"]].append(KIT["place"](record))
    for name, group in sorted(groups.items()):
        actor = KIT["spawn"](unreal.RallyScenery, name[3:], "Guests")
        actor.set_editor_property("tags", [unreal.Name(TAG)])
        comp = actor.get_editor_property("instances")
        comp.set_static_mesh(KIT["require"](f"{LAND}/Meshes/{name}", unreal.StaticMesh))
        comp.add_instances(group, False, False, False)
        comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        # Small movements far away. Let their shadows stand still and stay cached.
        comp.set_editor_property("shadow_cache_invalidation_behavior", unreal.ShadowCacheInvalidationBehavior.STATIC)
        comp.set_editor_property("affect_distance_field_lighting", False)
        comp.set_editor_property("affect_dynamic_indirect_lighting", False)
        if comp.get_instance_count() != len(group):
            raise RuntimeError("Instance count mismatch " + name)
    if not LEVELS.save_current_level():
        raise RuntimeError("Could not save the level")
    return len(PLAN["placements"])


if __name__ == "__main__":
    crowd = LOOK["mood"]()
    materials(crowd)
    KIT["meshes"](PLAN)
    court = json.loads((KIT["SOURCE"] / "layout.json").read_text())["meshes"]
    KIT["meshes"]({"meshes": {name: court[name] for name in
                              ("SM_Bleachers", "SM_Oleander", "SM_Planter", "SM_Headland0", "SM_Headland1")}})
    unreal.log(f"Solis guests placed: {seat_everyone(crowd)}")
