# Phone motion and match checks

## From the phone to the ball

[Core Motion](https://developer.apple.com/documentation/coremotion/getting-processed-device-motion-data) supplies the attitude, rotation rate and gravity-separated acceleration. Keep the device timestamps even when four readings arrive in one packet. The interval between callbacks on the Mac includes network and frame delays.

Use [g for acceleration](https://developer.apple.com/documentation/coremotion/cmacceleration?language=objc) and [radians per second for angular speed](https://developer.apple.com/documentation/coremotion/getting-raw-gyroscope-events). The iOS accelerometer sign convention matters. Compare [Sensor Logger's platform conventions](https://github.com/tszheichoi/awesome-sensor-logger/blob/main/CROSSPLATFORM.md). The phone adapter negates the reported user acceleration once. [SwingReader](../../Source/RallyPhysics/Private/SwingReader.cpp) rotates it into the reference frame, converts to SI units and integrates successive readings with a short decay. Gravity defines up. Setting the grip fixes the horizontal direction.

Two checks on the captures helped distinguish a real wrist snap from a coordinate error.

1. Differentiate successive attitudes and compare the resulting angular velocity to the gyro rotated into the same frame. The normalized agreement exceeded 0.999. Using the inverse attitude gave poor agreement. An independent [Core Motion coordinate conversion example](https://stackoverflow.com/questions/7950096/devicemotion-relative-to-world-multiplybyinverseofattitude/8003100) illustrates why the direction of the transformation matters.
2. Compare the acceleration of a turning phone with the direction of the tangential term from its angular acceleration. Add the rotational velocity of the rubber in that same right-handed frame before converting to court axes.

The estimate at the centre of the virtual rubber is `v_sensor + ω × r`. The game uses a fixed 149 mm lever in the direction of the handle. That distance is a model choice. The iPhone cannot measure the location of an actual bat, the user's grip pivot, the velocity before a recording began or a real ball's exit speed. A [motion-capture study of forehand topspin](https://www.mdpi.com/2076-3417/11/11/5178) gives useful context for the magnitude of racket speeds and the influence of the feed. It cannot calibrate an individual player.

The earlier Afterspin prototype integrated a short motion history and looked for a nearby peak. Here the reader keeps refining the same swing while the hand and wrist accelerate. A recovery can withdraw a provisional touch. [The match](../../Source/TableTennis/Match/Stroke.cpp) decides how much of that motion can still intercept a moving ball. The renderer has a separate predicted pose. No extra phone reading is required once the ball has reached the racket.

The grip can still be travelling forward while the player rolls the blade edge-on to prepare a loop. The [reader](../../Source/RallyPhysics/Private/SwingReader.cpp) remembers when useful pressure falls below half its peak after the refinement interval. The next acceleration can then start a fresh stroke even if the grip never came to rest. Continuing a single push through the same time interval cannot trigger a second hit on duration alone.

[RacketSpeed](../../Source/RallyPhysics/Private/PhoneStroke.cpp) turns the speed of the hand into the speed of the racket through one curve that keeps rising. It is a model. No recording here measured a real racket or ball. The relative velocity of the incoming ball and blade, the face normal and the spin at the contact patch determine the impulse. [Rubber coefficients](../../Source/RallyPhysics/Private/Rubber.h) use the inverted-rubber model from [Conti et al., table IV](https://arxiv.org/pdf/2606.28805#page=5) with lower bounds on the restitution terms. The [flight correction](../../Source/RallyPhysics/Private/ShotAssist.cpp) then trades changes in direction, elevation and pace against the net and table margins. These are game approximations. Pace scales the ball clock independently of the phone clock.

## One shot model, December 22

Every stroke now goes through the same three steps, whoever plays it: the hand sets the racket, the rubber sets the ball, and the assist forgives a small miss. The older sections below describe the model before it and are kept as a record.

| Separate session | Contacts | Landed before | Landed now |
| --- | ---: | ---: | ---: |
| First player | 162 | 147 | 154 |
| Second player, first session | 10 | 10 | 9 |
| Second player, last session | 61 | 61 | 58 |

- The rank correlation between hand speed and ball speed is 0.85, 0.88 and 0.75 in the three sessions. When one swing is played harder in small steps, the largest dip in ball speed along the way is 2.7%.
- The smash on the high lob now leaves at 28.4 m/s in ball time, about 102 km/h, instead of 20.1 m/s. It lands 1.10 m past the net. The speed is an estimate.
- The [early block](#remaining-timing-case) no longer happens on the feed that showed it. The game waits for the real swing, plays it at 4.79 m/s and lands it.
- The last session lands three fewer balls than before. One is a hard drive, 24.7 m/s, that goes 10 cm long. The other two are steep downward cuts that go into the net. In the second player's first session one steep lifting swing goes 35 cm long.

Generated players stand in for people who have never played. They swing late or early, with a loose face and uneven strength. Each pairing is 60 games. The recorded swings are lined up to each new ball, so these games test power and spin, not the real players' timing.

| Pairing | Points before → now | Games before → now |
| --- | ---: | ---: |
| Beginner v Casual CPU | 55 → 60% | 63 → 80% |
| Beginner v Club CPU | 28 → 40% | 2 → 25% |
| Beginner v Expert CPU | 18 → 22% | 0 → 2% |
| Beginner v first player's swings | 28 → 34% | 2 → 10% |
| Beginner v second player's swings | 37 → 37% | 10 → 10% |

Two changes made the difference. Most of what beginners lost went a few centimetres long: a gentle push at a fast, spinning ball, about 13° too high. The help charged a gentle block as much for facing that ball as it charged a full swing. Now it charges a block up to 60% less, fading out against balls that arrive at 10 to 13 m/s. A corrected shot is also aimed nearer the middle of the safe range the further off it was. The second change is the CPU's: it presses as a rally goes on, which also cut rallies of more than 20 hits.

The fade matters. Without it, shots of 72 to 86 km/h came back 48% of the time instead of 38%, and a smash should usually win the point. With it they come back 42% of the time. In the recordings the first player lands four more balls, 154 of 162, and the second player's results are unchanged.

### Direction comes just before the peak

A phone has no weight at the end of a handle, so the hand starts to wrap round before it is fastest. Taking the direction at the peak sent backhand slices far to the side and off the table. The [swing reader](../../Source/RallyPhysics/Public/SwingReader.h) now takes the line and the face at about 88% of the peak speed on the way up, and the power from the peak itself. No study was found that gives this share. [Bańkosz and Winiarski](https://pmc.ncbi.nlm.nih.gov/articles/PMC5950751/) report the highest racket speed at about the moment of impact with a real racket, with contact 0.01 s before it on average in most strokes.

| Simulated strokes that land | Before | Now |
| --- | ---: | ---: |
| Slice across the body on a plain deep ball, 4.5 to 10.5 m/s | 35 to 62% | 99 to 100% |
| The same on a deep low backspin ball | 28 to 66% | 94 to 100% |
| Hard loop, 10.5 m/s, on a deep low backspin ball | 54% | 80% |
| Gentle push on a short backspin ball | 76% | 95% |
| Flick on a short backspin ball, 1.2 m/s | 72% | 100% |
| Flick on a short backspin ball, 8 and 10.5 m/s | 44 and 11% | 69 and 34% |

In the recordings the first session lands 157 of 169 instead of 154, with two balls lost and five gained, and the latest one 60 of 66 instead of 58, including the missed backhand slice. Two weak spots are left: gentle loops on backspin still leave with little spin, and very hard flicks on short balls still go long.

### A poor choice costs the feet

Playing a ball with the wrong wing, or while caught or stretched, still puts it on the table. The weight goes further toward the ball, the recovery starts later and the push-off is weaker for up to a second and a half. In `Rally.Match.PoorChoiceCostsFeet` 97 to 98% of about 1,100 such strokes land, and the player is 0.43 m off the middle when the next ball is hit instead of 0.07 m. Braking stays at full strength, so nobody slides out of view.

### Serves

A ball struck 12 to 20 cm above the table without topspin can only be served legally at about 4 m/s or from about 6 m/s up. Topspin of 25 to 35 rev/s closes that gap from 20 cm up, and narrows it to between about 4 and 5 m/s at 13 cm. The solver used to choose between the two by where the ball would land, so 5 mm more or less toss could make the same swing's serve almost twice as fast. That happened in 112 of 3,528 simulated serves. The strength of the swing now decides alone and it no longer happens. `Rally.Physics.ServiceChoice` checks it.

### Side steps

The recordings do not support reading a player's footwork from the phone. While the hand was not turning, the phone drifted only a few centimetres (standard deviation 4 to 8 cm) on balls whose position varied by half a metre. The drift and the side the ball came to had a correlation of 0.28, −0.07 and −0.10 in the three sessions. In the latest one the clear drifts went the right way 5 times out of 12. Automatic footwork stays. A recording made while deliberately stepping could change this.

### The drawn paddle

Four 20-second games with recorded swings compare the drawn paddle with the phone. While waiting, the rubber was a median of 23° to 42° off and is now exact. The handle was 40° to 43° off and is now 23° to 32°, which is as far as the drawn wrist can bend. At contact the paddle turns a median of 26° away from the phone to meet the ball and is back within 9° after 0.15 seconds. When the peak of a swing arrives much earlier than forecast, the arm has a single frame to reach the ball. The arm now eases into every change of plan and all of that easing has run out by contact. On the same recordings the elbow leaves a smooth path by more than 1 cm 8.5 times a second instead of 18, its worst frame is 7.5 cm instead of 13, and the racket meets the ball within about 1 cm on all 36 hits.

## The racket decides, December 29

A review looked for places where the help or the presentation overruled the swing. All numbers here come from simulated swings and seeded games in a Linux build of the match and physics code. The recordings were not available, and nothing here has been run in Unreal or with a phone.

| Check | Before | Now |
| --- | ---: | ---: |
| Cuts that leave as topspin, incoming topspin of 60 to 210 rad/s | 8% | 0% |
| The same, 250 to 400 rad/s | 34% | 8% |
| The same, 400 to 550 rad/s | 68% | 29% |
| Random swings given more than 10 rev/s of topspin by the help | 17.6% | 10.0% |
| Drawn serve racket against the ball it served, mean difference | 5.0 m/s | 0.1 m/s |
| Gravity on a dead ball, share of real | 0.40 | 1.00 |
| Topspin of a swing 0.24 s early | 76 rev/s | 31 rev/s |
| Hand speed read from a 0.60 s stroke without a backswing, true 5.10 m/s | 3.77 m/s | 4.37 m/s |
| Random swings that land | 99.9% | 97.4% |

- What is left of the cuts turning to topspin comes from the rubber alone. A slow cut cannot reverse a heavy loop.
- The spin and the landing of an early swing come from the loss of racket speed after the peak. With only that loss turned off, a swing 0.24 s early leaves at 10.6 m/s with 51 rev/s and lands 84% of the time. With it, 9.7 m/s, 31 rev/s and 96%. Most of the drop in pace of a slightly early swing was there before and comes from the help spending itself on the timing. No study was found that gives the speed of a racket after contact, so the 0.055 and 0.22 s limits are choices.
- The feet push off at 10 m/s² instead of 15. Tennis players peak at [4.7 to 4.8 m/s² sideways](https://itpa-tennis.org/itpa-blog/lateral-acceleration-djokovic-nadal-and-on-court-training-part-1). No figure for table tennis was found. All 819 stretched balls in the check are still reached and returned.
- Beginners won fewer points than before. The [next section](#ordinary-swings-and-beginners-december-29) puts that right.

## Ordinary swings and beginners, December 29

A phone swing is weaker than the same intention with a racket. The phone is held in the palm, so the wrist turns it about its own middle, where a racket's rubber sits a hand's length outside the grip. It has no handle, and there is no ball to swing through. The curve in `RacketSpeed` used to help only the hardest swings. It now helps all of them: `.62 v^1.5` in place of `.35 v^1.7`.

Two ends hold that curve. Amateurs looping fed balls were measured at [9.8 m/s with 60 rev/s](https://www.sru.edu/news/043019a). Good players swing at about [13 to 15](https://pmc.ncbi.nlm.nih.gov/articles/PMC5950751/) and [20 m/s](https://pmc.ncbi.nlm.nih.gov/articles/PMC7039029/) in a topspin forehand, and the hardest recorded phone smash read 12 m/s. The line between them is a choice. No study was found that compares a phone swing with a racket swing. The papers were read only as search extracts.

Before is the build before the review, between is the section above.

| Check | Before | Between | Now |
| --- | ---: | ---: | ---: |
| Racket speed for a 4.5 m/s hand | 4.6 m/s | 4.6 m/s | 6.0 m/s |
| Loop with a 4.5 m/s hand | 8.8 m/s, 45 rev/s | 8.7 m/s, 45 rev/s | 9.8 m/s, 58 rev/s |
| Drive with a 4.5 m/s hand | 11.4 m/s, 23 rev/s | 11.4 m/s, 23 rev/s | 12.9 m/s, 35 rev/s |
| Random swings that land | 99.9% | 97.4% | 98.3% |
| The same above 7 m/s | 99.8% | 95.4% | 97.3% |
| Random swings given more than 10 rev/s by the help | 17.6% | 10.0% | 10.8% |
| Cuts leaving as topspin against 400 to 550 rad/s | 68% | 29% | 14% |
| Most speed lost by swinging harder | 16% | 12% | 10% |
| Slow pushes without a backswing, share of speed read | | 87% | 91% |
| Largest serve step for 0.1 m/s of hand, met at 26 cm | | 1.4 m/s | 0.4 m/s |
| The same, met at 17 cm | | 2.8 m/s | 2.8 m/s |

- Slowing a ball costs less of the help, so that a shot which had to be slowed still lands. Topspin above 150 rev/s no longer counts as useful. The [best players reach about 180](https://www.sru.edu/news/043019a), but on a ball below the tape it leaves less room at every speed, and a harder swing came out slower.
- A driven serve carries 15 to 25 rev/s of topspin instead of 5 to 12. Good players average [39 to 46 rev/s](https://www.researchgate.net/publication/261878178) on a serve. That closes the gap between soft and driven serves when the ball is met about 26 cm up. The median serve in simulated games is met at 17 cm, where the jump remains. See [Serves](#serves).
- At its fastest a hand neither speeds up nor slows down, and the swing reader took that for rest and started to forget it. It now stays alert for 0.15 s after the last hard push. A 0.90 s stroke at 5 m/s still reads wrong, but takes over 2 m of hand travel. At 1.5 m/s it reads 76% without a backswing.

### How often people win

The game's owner asked for the win rates from before the review, about 65, 50 and 35% for a beginner against Casual, Club and Expert, and for a skill gap that is no wider. The first boosted build missed that: it made every level easier, and Expert easiest of all for strong players.

"Win" is the share of points taken by a generated player: 1800 points a cell before, 800 after. 800 points can stray about 3.5 percentage points.

| Player | Before the review | First boosted build | Now |
| --- | ---: | ---: | ---: |
| Beginner v Casual, Club, Expert | 66, 51, 35% | 71, 59, 36% | 64, 52, 36% |
| Regular v Casual, Club, Expert | 82, 73, 56% | 87, 79, 65% | 87, 74, 55% |
| Very skilled v Casual, Club, Expert | 94, 91, 80% | 98, 95, 90% | 98, 95, 84% |
| Swings as hard as possible v Club | 55% | 73% | 66% |

- Beginners and regular players are back where they were, except that a regular player takes about 5 points more from Casual. The very skilled still take about 4 more at every level. Their lead over a beginner is 42 percentage points on average, from 38.
- Only a faster CPU closed that last gap, and the pace of the old game was right. A person typically has 0.65, 0.60 and 0.57 s to play a ball from Casual, Club and Expert, where it was 0.67, 0.60 and 0.58 s.
- The CPU no longer misses more as a rally goes on. Long rallies are mostly the better player's, so that gave them the most points. It makes more mistakes from the first ball instead. Fast balls hurry an Expert less.
- The help had become so willing to slow a wild shot down that hitting everything as hard as possible won as often as playing well. `SpeedLimit` is 1.1, from 1.3 in the first boosted build and 0.9 before.

## What changed in the recordings

The December 21 checks reconstructed each playable incoming ball separately, using the original samples, their arrival times, the frame cadence and the player's position. This keeps subsequent feeds comparable even when the previous point would have ended differently. Replaying a whole match would produce different opponent shots after the first changed return. Contact counts include returns that subsequently went out.

| Separate session | Incoming balls | Original contacts | New contacts | Original landed | New landed |
| --- | ---: | ---: | ---: | ---: | ---: |
| First player | 167 | 146 | 162 | 130 | 147 |
| Second player, first session | 11 | 8 | 10 | 7 | 10 |
| Second player, last session | 61 | 53 | 61 | 50 | 61 |

On the high lob the original game had taken a 6.4 m/s drive before the stronger part of the swing. The reconstructed virtual blade reached about 12.1 m/s. The new smash launched at 20.1 m/s in ball time, about 72 km/h. At 74% pace the initial speed on the real-time clock is about 14.9 m/s. The ball then slows under drag. In 125 seeded Expert responses to that launch, 55 came back in, with a median reply speed of 9.0 m/s. None was a countersmash.

The downward preparation against backspin gave way to a rising loop with 80 revolutions per second of topspin. A previously long flick landed near the sideline. Two missed backhands became chops. The early short push made contact roughly 200 ms before the last available instant. These are observations about particular feeds. The remaining unplayed ball in the second player's first session followed the original weak drive. There was no fresh qualifying stroke to play it.

## Coverage and limits

- A sweep of 8,640 simulated shots varied the direction of the hand, face and wrist across both wings. The ball moved in the expected direction in all 7,680 consecutive pairs. With those controls varied together, the median lateral range on the table was 1.22 m. This checks steering through the assist, including whether several different swings are being sent to the same spot.
- In 1,152 generated movements at 50–200 Hz, 768 sustained or accelerating pushes each registered once and 384 preparations followed by a new drive each registered twice in the motion reader. Recognition of two distinct gestures does not authorize two contacts with a ball.
- For each of 233 recorded strokes with a contact, resample the motion around its peak at seven speeds from 80% to 120%. Keep the peak aligned with the same feed, scale angular velocity with speed and acceleration with its square, and preserve the preceding sample history. The 100% runs reproduced the original inputs' results. Across all seven rates there were 1,621 contacts and 1,498 legal returns in 1,631 attempts. All seven smashes on the high lob landed, with launch speeds increasing from 17.93 to 22.54 m/s. The 80% opening against backspin became a drive, the 90% opening a loop. Both had missed before the last change to pressure tracking. Adjusting the rate this way probes sensitivity. It cannot recreate every change a real person makes when swinging harder.

- Shifting delivery by up to three frames, rotating the grip reference up to 18° either way and dropping samples in separate and combined runs gave 27 variants. The last session made contact on all 1,647 attempts and landed 1,628. The same sessions informed the changes. These variants test tolerance to disturbances. They reuse motion from just two people.
- A broader timing sweep included 134,196 non-service attempts whose reference peak lay between the first legal opportunity and the last reachable one. There were 15 misses and 133,604 legal returns. A separate deadline sweep deliberately sent inputs too late. Out of 13,139 motions applied at least 12 ms before the end in that check, all made contact and 12,827 landed. A packet that reaches the game after a second bounce cannot undo the point.
- A simulated season covered 32,886 points against different CPU styles and between two virtual players. These players know the forecast, which can make rallies much longer than human rallies. Win rates against them do not establish human difficulty.
- The in-project checks in [PlayabilityTests](../../Source/TableTennis/Tests/PlayabilityTests.cpp) include short balls, late brushes, both wings, both seats, three paces, 30–120 Hz updates and slow frames down to 10 Hz. Run `Scripts/build.sh` followed by `Scripts/test.sh`. The old labelled fixture is optional and its original absolute timestamps are specific to that recording.
- Run `Scripts/test-phones.sh solo` and `Scripts/test-phones.sh local` for the real Swift link with generated movement, reconnects and score checks. Use the [movement checks](../Design.md#opening-against-backspin) to inspect the animated mesh separately from the gameplay sweep. Recording paths, sample data and controller identifiers are kept out of this note.

## Mac build checks

The final Unreal run reported 79 clean passes and 10 passes with warnings, with no failed or incomplete entries. Five checks skipped recording-specific assertions because their old labelled session was unavailable. Unreal's bundled iPhone discovery tool also reported an incompatible CPU type on this Mac. The three recent recordings and the Swift controller link were checked separately.

The mesh checks used nine seeded traces with 1,750 strikes, covering solo, two-player, stroke cycling and opening against backspin. A slow frame used to skip the contact pose on some strokes. The arm now shows more of the physical impact as the time between frames grows, and the planted shoe releases with the arm. All nine traces passed [CheckMovement](../../Tools/CheckMovement.py), including 532 strikes at 10, 14 and 20 Hz. Impact times, points, velocities and spins matched the captures from before the last animation adjustments.

For a separate end-to-end check, a local client selected short clips of the captured motion for new incoming balls and sent them through the controller protocol at 100 Hz. With 22 ms of simulated network delay, ±5 ms of jitter and 3% packet loss, the packaged Development game registered 42 of 42 attempts against Expert. During tosses and rallies, the median time from the generated sample to the game reading it was 31.7 ms, including 8.2 ms from socket arrival. This excludes the display and the time it takes the player to finish a stroke. Clips spliced into new rallies can lead to a different shot. In this run one elbow turn and one service backswing were outside the animation checks.

An earlier Mac crash report identified a Metal command buffer that ran out of memory. It did not identify a specific 65,535 limit. The [picture settings](../../Source/TableTennis/World/RallyOptions.cpp) budget the two camera views together. While a match is active the Mac build requests accurate timers to reduce [timer coalescing](https://developer.apple.com/library/archive/documentation/Performance/Conceptual/power_efficiency_guidelines_osx/AppNap.html). The game releases the request on returning to a menu.

On the M4 Pro, two offscreen Development runs at the Quality setting each lasted over 20 minutes. Both solo and split screen passed 73,000 frames at a median of 60 fps with no GPU recovery reported. Median system-wide GPU memory in use was 5.78 GiB at both ends of the solo run and 6.31 to 6.30 GiB in split screen. Those runs preceded the last animation changes. They cannot rule out memory pressure from a different display or other applications.

A separate 772-second split-screen run used two simulated phone controllers sending clips through the same impaired link as the solo test. Before the final motion-reader change, 660 swings made contact and eight missed. The run ended during one further attempt. Median sample age at ingestion was 31.8 ms. Median live frame time was 16.67 ms, the 99th percentile was 26.18 ms and the worst was 400 ms. GPU memory across the system peaked at 11.8 GiB with no reported GPU reset. The game process's sampled physical footprint ranged from roughly 5.9 to 6.5 GiB.

The movement checker flagged 36 issues in this two-controller run. There were 29 service motion warnings, four abrupt elbow turns, one blade turn, one free hand clipping the tabletop and a 5.9 mm visual contact gap. Short clips against new feeds can change the approach and recovery. These warnings and the slow frames remain relevant to how the game feels.

### Remaining timing case

The shot model of December 22 plays the original feed correctly. The note is kept because it explains what to look for.

The signed Development build also completed a 43-second split-screen run after the pressure change. Both controllers made 16 contacts, one loop missed and three service animations were flagged. One return is a specific counterexample to treating contact rate as success. When a shortened excerpt of the smash motion was inserted into a different rally, the game committed to a 4.31 m/s backhand block at 19.012 seconds. The intended peak was at 19.199 seconds. The forecast still allowed contact until about 19.365 seconds. The original continuous motion on its own feed still produced a 20.10 m/s smash.

The inserted excerpt started 470 ms before the peak and blended from a neutral grip over 46 ms. This changes the history used for translation and face detection. The trace shows an early commitment but cannot establish how frequently a person sees it. Reproduce with the full approach on that incoming ball before tuning the response to this case. A global wait would also delay the short pushes and late flicks.

## Physical playtest

For a physical playtest, use one point each for a soft early push, a delayed flick, a high flat hit, a loop after a deliberate downward draw and a late backhand cut. Swap sides in two-player mode. Check whether changing contact time, direction and pressure changes the ball as expected. A legal landing by itself cannot tell us which stroke the player meant to play or how it felt.
