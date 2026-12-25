# Editing the players

Open the files in Blender 5.3. Each player has an editable scene and a separate game skin. **Edits do not sync between rigs.** For a change you want to see in Unreal, edit the game skin directly or transfer your changes to it before export.

| Player | Editable scene, 62 bones | Game skin, 89 bones | Reimport source | Credits |
| --- | --- | --- | --- | --- |
| Mio 10 | [Mio.blend](Heroes/Mio/Mio.blend) | [SKM_Mio.blend](Heroes/Mio/SKM_Mio.blend) | [SKM_Mio.fbx](Heroes/Mio/SKM_Mio.fbx) | [Mio](Heroes/Mio/Credits.txt) |
| Teo 04 | [Teo.blend](Heroes/Teo/Teo.blend) | [SKM_Teo.blend](Heroes/Teo/SKM_Teo.blend) | [SKM_Teo.fbx](Heroes/Teo/SKM_Teo.fbx) | [Teo](Heroes/Teo/Credits.txt) |

Use the editable scene for separate parts, clothing, hair and pose controls. At frame 1, select **Armature** and disable **Paddle grip** under Object Properties → Custom Properties to open both hands. Re-enable it to inspect the ready stance at frame 43 and forehand at frame 61.

## Update the game mesh

1. Edit and save the relevant `SKM_*.blend`. Keep its object name, rest pose, mannequin hierarchy, vertex colours and five material slots. Apply any new mesh modifiers you want exported. The right hand grips a separate paddle supplied by the game.
2. From the project root, run the matching command below. It replaces only the adjacent FBX. The [export script](Heroes/export_fbx.py) converts metres to centimetres in memory and leaves the Blender file unchanged.

   ```sh
   blender -b Art/Heroes/Mio/SKM_Mio.blend --python-exit-code 1 -P Art/Heroes/export_fbx.py
   blender -b Art/Heroes/Teo/SKM_Teo.blend --python-exit-code 1 -P Art/Heroes/export_fbx.py
   ```

3. In Unreal's Content Browser, right-click `Rally/Mio/SKM_Mio` or `Rally/Teo/SKM_Teo` and choose **Reimport**. Keep the existing mannequin skeleton and materials. Check the vertex colours, grip and bent elbows before saving. Mio uses `BP_Noa` and Teo uses `BP_Teo`.
4. Run [import_solis.py](../Scripts/Editor/import_solis.py) to rebuild the court bindings. `service_hand` makes a copy in `/Game/Rally/Solis/Players` and adjusts the grip weights on the throwing hand so the fingers can extend. It uses the saved source mesh's digest to reuse the copy. If the mesh changes, the new copy gets a digest suffix. Check both the open palm and the paddle grip on the Solis map.

## Court and motion

- [Solis](Solis/Solis.blend) is generated from [build.py](Solis/build.py) and [equipment.py](Solis/equipment.py). Change those sources to retain edits across exports.
- The [26 active sequences](Motion/Technique) use the mannequin rig. [technique.py](Motion/technique.py) defines the poses, foot contacts and grip. [import_motion.py](../Scripts/Editor/import_motion.py) imports them to [Moves](../Content/Rally/Moves).
- See [asset regeneration](../Docs/Art.md) for the build order and [in-game checks](../Docs/Research/PlayAndLight.md#replaying-the-animation-check) for shoe contact, pivot and palm tests.

## Arcade paddle

The game shows [the match paddle](Solis/equipment.py). The player Blueprints still name an earlier paddle as their default, so its sources stay. [Paddle.blend](Motion/Paddle.blend) holds the construction. [paddle.py](Motion/paddle.py) fits [SM_Paddle.glb](Exports/SM_Paddle.glb) to both hands as [SM_PaddleArcade.glb](Exports/SM_PaddleArcade.glb). [build_surfaces.py](../Scripts/Editor/build_surfaces.py) and [import_meshes.py](../Scripts/Editor/import_meshes.py) bring it into Unreal with its [textures](Shared/Textures).
