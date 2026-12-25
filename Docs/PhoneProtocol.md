# Paddle protocol, version 1

The Mac runs the match. An iPhone sends motion and shows the match state. Both sit on the same local network. Two phones can be connected at once.

## Discovery

The Mac opens one UDP socket on an automatic port and advertises it with Bonjour as `_rallypaddle._udp`. The phone browses for that type. The Mac shows a four digit code. The player types it on the phone.

Use a trusted local network. Traffic travels unencrypted and includes motion, buttons, scores, feedback and a temporary paddle alias. The four digits help avoid pairing by mistake. The Mac allows five different wrong codes per address per minute. Repeats of one code count once.

## Datagrams

Little endian, packed, no padding beyond what is listed. One message per datagram, at most 256 bytes. Drop anything with a wrong magic, version, length, session or a non-finite number.

Header, 12 bytes:

| Field | Type | Note |
| --- | --- | --- |
| magic | u16 | 0x5450 |
| version | u8 | 1 |
| type | u8 | below |
| session | u32 | 0 until welcomed |
| sequence | u32 | per sender, starts at 1, increases by 1 |

Phone to Mac:

| Type | Name | Payload |
| --- | --- | --- |
| 1 | Hello | code u16 (0 to 9999), nameLength u8 (0 to 24), name UTF-8. Every 250 ms until answered |
| 2 | Motion | count u8 (1 to 4), hand u8 (0 right, 1 left), reserved u16, then count samples, oldest first. Each datagram repeats the three samples before the new one |
| 3 | Button | eventId u32, button u8 (1 main, 2 recentre, 3 pause). Every 50 ms until acknowledged, for at most 1 s |
| 4 | Ping | phoneTime f64. Every 500 ms |
| 5 | Goodbye | none. Sent three times |

Motion sample, 48 bytes: time f64 (seconds, the CMDeviceMotion timestamp), attitude x y z w 4 f32, rotationRate x y z 3 f32 (rad/s, device axes), userAcceleration x y z 3 f32 (g, device axes). Attitude uses the reference frame `xArbitraryZVertical`.

Mac to phone:

| Type | Name | Payload |
| --- | --- | --- |
| 16 | Welcome | newSession u32, slot u8 (0 or 1) |
| 17 | Refused | reason u8 (1 wrong code, 2 full, 3 too many attempts, 4 wrong version) |
| 18 | Pong | phoneTime f64 echoed, macTime f64 |
| 19 | Feedback | eventId u32, kind u8 (1 contact, 2 bounce, 3 miss, 4 point won, 5 point lost, 6 your serve), reserved 3 bytes, strength f32 (0 to 1), sharpness f32 (0 to 1). Sent three times, 8 ms apart. The phone plays each eventId once |
| 20 | State | state u8 (0 waiting, 1 recentre, 2 serve, 3 rally, 4 paused, 5 result), ownScore u8, otherScore u8, slot u8. On change and four times a second |
| 21 | ButtonAck | eventId u32 |

A side that hears nothing for 3 s treats the link as lost. The phone then returns to Hello with the same code. A Hello from the address and port of a connected phone gets the same Welcome again.

## Motion convention

Send Core Motion's raw, gravity-removed userAcceleration unchanged. The host negates those three components once at the sensor boundary to recover acceleration of the phone in its own axes. The rotation rate is already in the correct direction. This was checked against successive attitudes and against the direction of the forward stroke in a labelled iPhone session. A simulator deriving motion from a known path must send minus the second derivative of that path in device axes, divided by g.

## Solis sessions

The app advertises no personal device name. A random, temporary alias lets the Mac match returning controllers to empty seats in a split game. The app keeps the rejoin code in memory for up to two minutes after backgrounding. Leaving explicitly clears it. Rejoining requires a fresh grip.

State datagrams use sequence numbers to reject late scores. Button acknowledgements and feedback have their own event IDs. Each Welcome starts a fresh motion stream. The Mac stops using swings after 100 ms of stale input and pauses after 250 ms without current motion. A gap in sensor timestamps longer than 250 ms also clears calibration. A three-second link timeout is separate from this gameplay pause.

## Grip and feedback

The phone prompts the player to lift a nearly horizontal device before setting the grip. The host checks the same attitude independently. During a toss the main pad changes state immediately. Rapid taps on that pad cannot start a second action. The separate pause button stays available.

The two contact fields carry different information. Closing speed drives the strength of the impact. Sliding across the rubber softens the sharpness of the transient. The controller selects among ten strengths and four sharpnesses. Muting vibration affects playback on that phone only. The payload and acknowledgements remain compatible with version 1.
