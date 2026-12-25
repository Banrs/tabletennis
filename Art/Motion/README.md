# Solis movement library

[technique.py](technique.py) authors 26 sequences in [Technique](Technique) at 60 Hz. The ready stance and the result salute loop. The two rigs use the same blade path. Each arm keeps its authored length. The sweet spot is 149 mm from the grip, with a 94 mm blade radius. Runtime movement plants the forefeet and solves the hands against the actual swing and service toss. Each skin supplies its limb lengths and sole heights. The free hand releases the ball at frame 32 of the source serve. The game controls how long the player stays loaded. See [movement references](../../Docs/Research/PlayAndLight.md).

Each wing has a drive, loop, opening loop against underspin, block, push, chop, flick, lob and smash. The other eight sequences are a reaching forehand, serve, ready stance, four reactions and a salute. The service uses frames 66, 75 and 86 for the end of preparation, contact and finish. The planted left toe points into the court while the right heel turns. Step timing and the size of the actual swing depend on the match.

[motion.py](motion.py) holds the rig and the pose solver, and [arcade.py](arcade.py) the fitted hand on the paddle. Running technique.py again gives the same files to the last byte.

Run the [asset build steps](../../Docs/Art.md) to generate this set and import it through the UE 5.9 Python toolset. See [what each stroke is based on](../../Docs/Research/StrokeAnatomy.md).
