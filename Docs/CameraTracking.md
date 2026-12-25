# Step camera

An optional camera on the Mac sees where each player stands, and their own steps move their character. It is off until you turn it on. Without it, or when it loses you, the footwork is automatic as before.

## Setting it up

1. Put the Mac at about table height, facing you. Stand 2 to 3 metres away with your head and hips in view, and light in front of you.
2. Open **Settings**, **Step camera**. For two people set **Players** to 2 first. In a match the game already knows. Then turn on **Use the camera**. macOS asks for permission once.
3. Walk back and follow the three parts on the page. A line on the floor shows the middle, a zone on each side, and a dot for you. The part to do now is gold.
   1. **Stand in the middle.** Stand still where you want to play. This only counts in a good view with room for a step on both sides.
   2. **Step to your right**, into the gold zone, and stay there.
   3. **Now to your left**, past the middle into the zone on the other side, and stay there. Coming back to the middle does not count.
4. Tap your phone to finish, or press Esc on the Mac. A tap before that does nothing, so you cannot leave halfway by accident.

The steps find how long your step is and whether the picture is mirrored. Afterwards, setting your grip or waiting at one side moves the middle by at most 12 cm.

Two people stand side by side and do each part together. Noa's player stands on the left, Teo's on the right, as you see the screen. The setup is kept until the game closes. A new session, or a different number of players, only needs everybody to stand still for a moment. Use **Start again** after moving the Mac.

During play there is a small figure at the bottom left. Green means the camera is following you, and the figure moves along its line as you do. Gold means it is not, with a word on what to do.

## Privacy

Pictures are read in memory on this Mac and dropped at once. They are never saved, logged or sent. Only joint positions leave the camera code, and those are not saved either. The log gets one line at the end with pictures a second and delays. The settings file keeps the chosen camera, whether it mirrors, and the length of your step.

The camera runs only while the option is on and either its page is open or a match with phones is being played. It stops 12 seconds into a pause, on the title screen, and at once when you turn it off. Only the setup page can make macOS ask for permission. A match never does. Tests, scripts, headless and unattended runs cannot turn it on ([BodyCamera.cpp](../Source/RallyVision/Private/BodyCamera.cpp)).

## What it does in a match

Half a metre in the room covers about 0.6 m on the court.

- **While the ball goes away**, your character waits where you stand.
- **While it comes back**, the feet still go to the ball by themselves. If you step the right way, they push off at once and run up to 28% faster until just before the hit.
- **Standing still or stepping the wrong way** moves the stance by at most 11 cm. The arm covers that.
- **Before your own serve**, step to choose where along the end line you serve from. Standing still gives the usual backhand corner. A full step right reaches the forehand side, 0.56 m right of the middle, and a full step left goes a little wider than the corner. The tap for the toss fixes the place. While it is your serve the camera does not take your new place for your middle.
- **Standing back or in** moves the contact deeper or closer, like S and W on the keyboard. Small changes of distance do nothing.

It never touches the ball, the racket, the timing or the help with a shot, and adds no delay to them. The rules are in [BodySteer](../Source/TableTennis/Match/BodySteer.h). They run inside the fixed step through `FPlayerInput::Body`.

Both seats get the same help. The quicker push-off is for both people or neither: if only one of two players is in view, that player's steps still steer but give no extra speed. The keyboard player and the CPU are not steered.

## How it finds you

[MacBodyCamera](../Source/RallyVision/Private/Mac/MacBodyCamera.mm) uses AVFoundation and Apple's 2D body pose request on its own thread. There is no queue. A picture that arrives during the work on the last one is dropped. [BodyTracker](../Source/RallyVision/Public/BodyTracker.h) is plain C++ and turns joints into a position:

- **Side to side** is where the middle of the hips is, measured in the length of your own trunk. That needs neither the lens nor the distance. Swinging arms and turning shoulders hardly move it.
- **Front and back** comes from how large the trunk looks, corrected for bending. It is much coarser. macOS does not tell the angle of the lens, so the scale can be off by about 17% on an unusual one. During a swing it is mostly ignored.
- **Two people** are told apart by place, distance and shirt colour. Different shirts help if you cross.
- **Position and speed** go through a Kalman filter that looks ahead by most of the camera's delay. Livelier settings gained almost no time, so the calmest one stayed.
- **A lost player** keeps their place for a quarter of a second, then fades to automatic footwork over a third of a second, and back in over 0.6 seconds.

Apple's 3D pose request was not used. Its first version follows only the most prominent person, and without a depth camera it assumes a height of 1.8 m, so it would not improve the distance. Center Stage is turned off because it moves the picture to follow you.

## Measurements

No camera was used for any of these. All of them ran on an M4 Pro.

**Made-up people** with a noise of 0.3% of the picture height on every joint, the same again wandering slowly, 30 pictures a second, 85 ms old. The noise is an assumption, not a measurement of Vision on real people.

| | Side | Front and back |
| --- | --- | --- |
| Mean error, 1.8 m away | 2.9 cm | 4.7 cm |
| Mean error, 2.3 m | 3.0 cm | 5.4 cm |
| Mean error, 3.2 m | 3.1 cm | 7.5 cm |
| 95% of the time under | 12 cm, during steps | 17 to 20 cm |
| Standing still | 1.5 cm | |
| Turning, bending, leaning or swinging an arm on the spot | 0% of a step | 0% |
| Full forehands on the spot | 1% | 19% |

The reading passes the middle of a brisk step 67 ms after the player at 30 pictures a second, 54 ms at 60.

**The game's own characters**, rendered from where a laptop would stand and read by Vision from files. They crouch, lunge and turn far more than somebody in a living room, and half of each body is behind the table.

| | Noa | Teo |
| --- | --- | --- |
| Found | 685 of 689 pictures | 689 of 689 |
| Side, mean error | 4.7 cm | 1.4 cm |
| Side, 95% under | 23 cm, while turned sideways to serve | 3.4 cm |
| Front and back, mean error | 13.7 cm | 8.2 cm |
| Front and back, 95% under | 40 cm | 16 cm |

So Vision does recognise the stylised characters. Side to side is good enough to steer with. Front and back can tell a clear step from standing still, and little more. That is why it only acts on large changes.

**Cost.** Finding the poses takes about 5 ms a picture on the Neural Engine and 1 ms of processor time, off the game thread. The tracker takes less than a microsecond of a frame.

**Rallies** of a simulated phone player whose timing has a standard deviation of 0.16 s, 960 points each. The share won has a margin of about 3 points either way.

| | Against Club: balls returned in, points won | Against Expert |
| --- | --- | --- |
| Camera off | 95.4%, 64% | 93.6%, 43% |
| Standing still | 95.4%, 62% | 93.8%, 43% |
| Stepping to the ball | 95.4%, 64% | 93.5%, 42% |
| Stepping the wrong way | 95.3%, 62% | 93.6%, 41% |
| Standing back | 95.6%, 66% | 94.1%, 44% |

These were taken just before steps were made to count from a smaller movement. The shorter comparison in the test run was repeated after it. The camera decides no points. What a right step changes is on wide balls: the feet are in place 230 ms before the hit, against 185 ms when standing still and 167 ms with the camera off.

## Limits

- Nobody has stood in front of it yet. The numbers above cannot show how well Vision reads a real person holding a phone in a dim room.
- Long skirts, coats and a chair in front hide the hips. The neck stands in for them for a while.
- Two people in the same colour who cross close to the camera may be swapped. Step apart and choose **Start again**.
- Somebody standing beside a single player, closer to the camera, can be taken for them during the setup.

## Tests

`Scripts/test.sh Rally.Camera` covers the tracker: the setup, accuracy, moves on the spot, loss, two players, mirroring, delay, cost and the view. `Scripts/test.sh Rally.Steps` covers the game: identical without a player in view, hard balls, rallies, blending, fairness, when the camera runs, and the whole way from joints to the court. `RALLY_STEP_SEEDS=8 TEST_TIMEOUT=600 Scripts/test.sh Rally.Steps.Rallies` plays the long comparison.

`Scripts/camera-stills.sh near` or `far` renders the characters and reads them with Vision. It needs the graphics card. To see the pages without a camera, start a Development game with `Rally.CameraScript 1`, then `Rally.StepCamera 1` and `Rally.Page 7`.

## Live check, under ten minutes

You need a packaged game, your iPhone and a second person for the last step.

1. **Permission, 1 min.** Settings, Step camera, turn it on. macOS should ask once, with a text about steps and privacy. Choose Allow. The green camera light comes on and a stick figure appears.
2. **Setup, 1 min.** Follow the page. Your right must be right on the screen, and the dot must reach both zones. It should say **Ready** within about ten seconds. Tap the phone to leave.
3. **On the spot, 1 min.** On the same page swing hard, turn, and bend down without stepping. The figure's hips should stay put.
4. **Problems, 1 min.** Walk out of view, stand very close, cover the camera. Each should be named, and clear up by itself.
5. **Play standing still, 2 min.** Play some points against Club. It should feel like the game without the camera.
6. **Play with steps, 2 min.** Step half a metre to wide balls and back. Your character should go with you, without sliding or jitter. Then stand a big step back for a few points.
7. **Lose it, 30 s.** Walk out of view in a rally. The character should carry on without a jump. The mark turns gold.
8. **Turn it off, 30 s.** Pause and turn it off. The green light should go out at once. It should also go out about 12 seconds into a pause, and on the title screen.
9. **Two players, 1 min.** Players 2, do the setup again. Each should steer their own character, and both their rights should be right.

Quit and look for `Step camera:` in the log for pictures a second and delay. About 30 a second and under 100 ms is what the measurements assume.

## Sources

- Apple, [Explore 3D body pose and person segmentation in Vision](https://developer.apple.com/videos/play/wwdc2023/111241/): one skeleton for the most prominent person.
- Apple, [Detect Body and Hand Pose with Vision](https://developer.apple.com/videos/play/wwdc2020/10653/): several people, and what makes poses worse: bending over, loose clothing, people hiding each other, the edge of the picture.
- Apple, [VNDetectHumanBodyPoseRequest](https://developer.apple.com/documentation/vision/vndetecthumanbodyposerequest), [VNHumanBodyPose3DObservation](https://developer.apple.com/documentation/vision/vnhumanbodypose3dobservation), [Capture device formats](https://developer.apple.com/documentation/avfoundation/capture-device-formats).
- [MonoLoco](https://arxiv.org/pdf/1906.06059): distance from a single camera is limited by not knowing a person's height. Here standing still in the setup measures it.
- [Translation gains in redirected walking](https://arxiv.org/abs/2503.15505): people notice when steps are enlarged by about 1.4 if they look for it, 1.7 if they do not. The 0.6 m for a 0.45 m step stays below that.
- [Kinect Sports Rivals preview](https://www.videogamer.com/previews/kinect-sports-rivals-preview/): an earlier camera game that moved the players for you.

No published accuracy study of Vision's hip joints was found.
