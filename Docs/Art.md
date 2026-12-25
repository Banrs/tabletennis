# Solis Racquet Club

A contemporary outdoor sports resort. Bright, readable courts and open leisure spaces draw on Switch Sports. Fortnite informs the shaped foliage, bold silhouettes, saturated accents and separation of materials. The layout, scenery, graphics and sound are original.

The blue table sits against turquoise surfacing, a dark windbreak and pale deck. The stands, pool, striped sails, palms, hotel terraces and distant headlands frame the play area. Coral identifies Noa, seafoam identifies Teo, and a gold half-sun ties the court, Mac menus and iPhone controller together.

## Assets

- [Solis.blend](../Art/Solis/Solis.blend) is the assembled scene. [build.py](../Art/Solis/build.py) is the reproducible source for meshes, procedural surface maps and placement data. [equipment.py](../Art/Solis/equipment.py) defines the table, net, blade and ball.
- [Solis.umap](../Content/Rally/Maps/Solis.umap) loads native meshes under [Content/Rally/Solis](../Content/Rally/Solis). Repeated scenery is instanced. [solis_materials.py](../Scripts/Editor/solis_materials.py) builds the materials, including the ball, water, net weave and filtered centre stripe. During play, [RallyPlayer](../Source/TableTennis/World/RallyPlayer.cpp) shares a pose between the solid player and the translucent copy visible in that player’s camera. The map supplies the material overrides. The character source files retain their original bindings.
- [guests.py](../Art/Solis/guests.py) seats 23 club guests in the side stand. The ten of them share the bodies, faces and hands of Mio and Teo, thinned to about 11,000 triangles each, with their own hair, skin, clothes and way of sitting. Nobody wears a player's kit or badge. The pose is baked from the players' skeleton. The spare UV sets hold the way to clapping hands and raised arms, and the `M_SP_Guest…` materials follow them and turn heads after the ball. They use the players' own shading. [import_guests.py](../Scripts/Editor/import_guests.py) places them. [RallyCrowd](../Source/TableTennis/World/RallyCrowd.h) sets the mood: quiet from the toss, applause for a point, arms up for a smash, an ace or a long rally, whoever won it.
- **Nobody stands behind either end of the table.** That view stays open to the water, so the ball and the opponent are easy to read.
- [garden.py](../Art/Solis/garden.py) builds the planting from smooth leaves. Each leaf borrows the normal of the crown it sits on, so a bush shades as one soft form. Keep hard-edged shards out of it.
- A player's own body is see-through all over while the ball is live (`M_Solis_Clear`), so it never hides the table. It is solid again between points.
- Mio's ponytail follows [two light springs](../Source/TableTennis/World/HairSwing.h). It trails a step, swings on when she stops and falls onto her back when she bends. It is only drawn and never touches the ball or a hit.
- Mio's skirt and the hem of Teo's shorts follow [one light spring](../Source/TableTennis/World/ClothEdge.h) and settle in about half a second. Teo's sleeve tapers by 0.9 cm to a snug cuff. Where the arm rests on the body it presses flat, its front edge eases in so the line down the chest stays clean, and the shirt beside it gives up to 1 cm. Any more and the chest looks pinched. The arms themselves are never moved for the clothes. `clothes` in [solis_materials.py](../Scripts/Editor/solis_materials.py) draws it, so rebuild `M_Solis_Jersey` and `M_Solis_Clear` after a change.
- [Technique](../Art/Motion/Technique) supplies 26 sets of joint curves for the two existing characters. Solis binds a [generated copy of each skin](../Content/Rally/Solis/Players) with a looser grip on the left hand for the toss. The source meshes, skeleton and rig Blueprints are maintained separately. See the [editing guide](../Art/MODELLING.md).
- [DA_Solis](../Content/Rally/Solis/Effects/DA_Solis.uasset) binds the music, sound families, ball trail material and three Niagara systems. [audio.py](../Art/Solis/audio.py) produces 48 kHz PCM source files from scratch, including the applause, cheers, gasps and distant talk.

See [Play and light](Research/PlayAndLight.md) for the reference studies, lighting decisions and movement checks.

## Regenerating the authored content

The Unreal assets are already in the project. To regenerate source exports from the project root, use Blender 5.3 and Python with NumPy.

```sh
blender -b --factory-startup --python-exit-code 1 --python Art/Solis/build.py
blender -b --factory-startup --python-exit-code 1 --python Art/Solis/guests.py
blender -b --factory-startup --python-exit-code 1 --python Art/Motion/technique.py
python3 Art/Solis/audio.py
```

In the UE 5.9 editor, run the Python scripts under Scripts/Editor. Use `import_motion.py` for the movement library and `build_effects.py` for sound and effect bindings. The initial creation of the Niagara systems uses the editor MCP Python toolset's `call_tool` through `await runpy.run_path(path)["build"](call_tool)`. Then run `import_solis.py` to generate the map and `import_guests.py` to fill it with guests. The level script replaces actors tagged SolisGenerated, and the guest script those tagged SolisGuests. Separate authored actors are retained. `build_rig.py` makes the shared rig and the player Blueprints.
