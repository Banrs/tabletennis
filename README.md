# Table Tennis

A table tennis game for the Mac where your iPhone is the paddle. You swing the phone like a real bat, and the game uses its motion sensors to work out how fast you hit the ball, where it goes and how much spin it has.

You can play against the computer, or against a friend in split screen with a phone each. There's also a practice mode for returning backspin, and keyboard controls if you don't want to use a phone.

Your player moves to the ball automatically, so you only have to think about the swing. If you'd like to move yourself, you can turn on camera tracking and the Mac's camera will follow your steps. It doesn't save or send any images.

## How to play

1. Connect your Mac and iPhone to the same Wi-Fi network. Use one you trust, because the connection between them isn't encrypted.
2. Start a match on the Mac.
3. Open the TT Paddle app on your iPhone, pick the game and type in the four-digit code shown on the Mac.
4. Hold the phone upright with the screen facing you, then tap **Set your grip**.
5. Tap to toss the ball, and swing as it drops.

When the ball comes back, start your swing as the brackets around it turn gold. The first to seven points wins, but you need to be two ahead.

The colour of the ball's trail shows its spin: yellow is topspin, violet is backspin, red is sidespin and white is flat.

To play with the keyboard, press **K** on the title screen. The [guide](Docs/Guide.md) lists the keys and explains the different shots.

## Installing it

There's no download yet, so you'll need to build the game yourself. You'll need:

- a Mac with Unreal Engine 5.9 and Xcode
- an iPhone with iOS 18 or later, and [XcodeGen](https://github.com/yonaskolb/XcodeGen), if you want to use a phone as the paddle

### 1. Build the game

The players are built on a character skeleton that comes with Unreal Engine. I can't include Epic's files here, so copy them from your own installation first. In Terminal, from the project folder, run:

```bash
mkdir -p Content/Characters && cp -R "${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Templates/TemplateResources/High/Characters/Content/Mannequins" Content/Characters/
```

Then build the game:

```bash
Scripts/package.sh Shipping
```

When it finishes, the game is in the `Build/Mac` folder.

If you installed Unreal somewhere other than `/Users/Shared/Epic Games/UE_5.9`, set `UE_ROOT` to that folder before running these commands.

### 2. Install the iPhone app

Create the Xcode project and open it:

```bash
cd Paddle && xcodegen generate && open Paddle.xcodeproj
```

In Xcode, go to **Signing & Capabilities**, choose your own team and change the bundle identifier to something unique. Then select your iPhone and press Run.

## About the code

The game is written in C++ with Unreal Engine, and the iPhone app is written in Swift. If you want to look around, start with [how a match works](Docs/Design.md) or [how the phone talks to the Mac](Docs/PhoneProtocol.md).

## Credits

The two player models are partly based on ["Hatsune Miku Fornite"](https://sketchfab.com/3d-models/hatsune-miku-fornite-b26cb87710ca4428aee320a5be399b44) by [雨宮レン](https://sketchfab.com/oscar3dmodel), used under [CC BY 4.0](http://creativecommons.org/licenses/by/4.0/). The credits for [Mio](Art/Heroes/Mio/Credits.txt) and [Teo](Art/Heroes/Teo/Credits.txt) list what was changed.
