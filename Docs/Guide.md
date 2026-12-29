# Playing and building

The full guide. For first-time setup, start with the [README](../README.md).

## Play

1. Choose **Single player** for a CPU match, **Two players** for local split screen or **Backspin practice** for repeated long serves. The first iPhone controls Noa, the second controls Teo.
2. Open **TT Paddle** on each iPhone on the same Wi-Fi as the Mac. Allow Local Network access, choose **Solis Table Tennis** and enter the four digits on the Mac. Already-installed controllers using protocol v1 can still pair. To install the app, follow the [README](../README.md#2-install-the-iphone-app).
3. Face the Mac and hold the phone upright, screen toward you. If the phone says **Lift your phone**, tilt it upright until the pad turns yellow. Tap **Set your grip**. Turn the screen toward the opponent for a forehand. Use the back of the phone for a backhand.
4. Use **Tap to toss**, then swing as the ball drops. Let an awkward toss fall for a retry. A short downward brush with an open face gives a short cut. Swing forward for a deep serve or brush across for sidespin. Drawing the phone back before the toss gives you more depth. A small reach forward moves the setup closer. Once the ball leaves the hand you control how far it drops by timing your swing.
5. Pause on the phone or press **Esc**. A lost controller pauses the match. Return to TT Paddle, rejoin the court, set the grip and resume. In the pause menu you can add a second player or choose to continue against the CPU.

The default game goes to seven, win by two. **Ball speed** changes the time you have to play the ball. Swing at your normal speed on every setting. The ball is hit at the fastest point of your swing, and a faster swing always gives a faster shot. Both players get the same automatic footwork and contact assistance. You control timing, placement, spin and how hard to hit.

Choose the CPU's level and style independently in Settings. **Club** is the default level. **Casual** gives you more time to recover. **Expert** reads the flight faster and looks for open space. Try **All-round** for a mix of returns, **Attacker** for more pressure, **Blocker** to practise changing direction or **Defender** for longer cuts and lobs.

**Step camera** is an optional extra in Settings. The Mac's camera sees you step to a side, back or in, and your player goes with you. It is off by default, small steps are enough, and the game still does the footwork when you stand still. The setup takes a few seconds: stand in the middle, step right, step left. Pictures stay in the Mac's memory. See [setup, limits and privacy](CameraTracking.md).

The return cue runs for the first two points and throughout practice. Settings can keep it on or turn it off. Change pace, match length, picture quality, display mode, music and sound on the Mac. **Paddle vibration** is a separate setting on each phone, available in the court list and while paused.

### Returning the ball

For a normal drive, try starting forward when the brackets turn gold. Timing matters: a swing that is over before the ball arrives still gets it back, but slower and with less spin, and **EARLY** appears where you hit it. Swing level for a fast, flat ball and upward for topspin. The brackets predict a comfortable contact. You can start sooner to take the ball on the rise after its first bounce, or wait for it to descend. A sustained backswing makes space behind the table. A quick wrist turn leaves the feet free to step in.

**Backspin practice** gives you one return per serve. Draw the phone down and back as **Get low** appears. When the cue turns gold, brush steeply up with some forward travel. Keep the face close to vertical or slightly closed. The player sinks through the knees and lifts the racket from below the ball.

Look for **Loop landed** to confirm the shot. The tally counts all successful returns. Each result shows the direction and rate of spin off the racket. Pause to restart or go back to the main menu.

For a short ball, reach in and brush forward under it with an open face for a push. To flick, turn the wrist up and forward. A short, slightly closed block redirects a hard drive. From farther back, brush down to chop or lift with an open face to lob. For a smash, hit forward through the high ball while it's still above the net.

The trail keeps its colour from one racket hit to the next, including through a bounce. Yellow means topspin, violet backspin, red sidespin and white a flat ball. A soft touch leaves separate dots. Shots of 60 km/h and up show their speed where you hit them. The results page shows each player's fastest shot that landed. These speeds are estimates from the phone's motion.

### Keyboard controls

Press **K** on the title screen for a keyboard match. For the drill, choose **Backspin practice** and then **Use keyboard**. Try holding **S** while you wait and tapping **I** during the gold cue.

| Action | Key | Action | Key |
| --- | --- | --- | --- |
| Toss | Space | Aim | ← or → |
| Step in / back | W / S | Backhand | Hold B when starting the stroke |
| Drive | ↑ | Push | ↓ |
| Loop | I | Chop | K |
| Flick | F | Block | H |
| Smash | J | Lob | L |
| Pause | P or Esc | | |

Set your depth before tossing. A short downward brush with **K** gives underspin. Use **S** with a faster swing for a deep delivery. Both wings use the same keys.

## Build on Mac

Use the project root. Set `UE_ROOT` if Unreal is outside `/Users/Shared/Epic Games/UE_5.9`. Close the project editor before compiling.

| Command | Result |
| --- | --- |
| `Scripts/build.sh` | Build the UE editor modules |
| `Scripts/editor.sh` | Open the project with editor MCP on localhost |
| `Scripts/package.sh Shipping` | Build the standalone game in Build/Mac |
| `Scripts/package.sh Development` | Build the diagnostic version in Build/Mac, or specify `RALLY_ARCHIVE` |
| `Scripts/development.sh` | Launch the Development build with any supplied Unreal arguments |
| `Scripts/record-motion.sh` | Open a solo Development match and print the new local recording folder |
| `Scripts/test.sh` | Run Rally automation with reports in Saved/TestReport |
| `Scripts/test-phones.sh local` or `solo` | Run live Swift clients against an editor game on loopback |
| `Scripts/camera-stills.sh near` or `far` | Check the step camera's poses with rendered pictures of the players. The camera stays off |
| `Scripts/speed.sh solo` or `split` | Profile the packaged Development app at 1440 × 900 |

The Development launcher and profiler pass `-LLM` to keep Unreal’s memory tracker running. On this Mac, launching the Development executable directly could crash while Unreal cleared the tracker during AppKit startup. Shipping excludes that tracker. Allow for the tracking overhead when comparing Development profiles.

Motion recording is opt-in. Each launch of `Scripts/record-motion.sh` saves player one's samples, delivery times, button presses and the game trace in a new folder under the Mac app's `Saved/Motion`. Quit the game to finish the recording. Keep raw recordings private.

Five tests replay the labelled strokes of the 20 December block session, which `Scripts/test.sh` finds under `Saved/Motion`. Without that private recording they skip. A new match cannot stand in for it, because the labels are tied to its timestamps. For the live Swift test, try `RALLY_TEST_SERVE_DELAY=0.60 Scripts/test-phones.sh solo` and repeat at `0.78` to compare an earlier swing with a longer wait. This controls when synthetic acceleration begins after the toss signal.
