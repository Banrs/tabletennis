#!/bin/bash
# Check the body tracking with pictures of the game's own players. The camera stays off.
# Renders a match seen from a laptop on the table at 30 pictures a second, then compares
# the poses Apple's Vision finds with where the players really stood.
# Usage: Scripts/camera-stills.sh [near|far] [seconds]
set -euo pipefail
cd "$(dirname "$0")/.."
case "${1:-near}" in
    near) view=28; player=0 ;;
    far) view=29; player=1 ;;
    *) echo "Expected near or far" >&2; exit 2 ;;
esac
editor="${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
mkdir -p Saved/TestReport
out=$(mktemp -d "$PWD/Saved/TestReport/stills.XXXXXX")
"$editor" "$PWD/TableTennis.uproject" -game -windowed -ResX=1280 -ResY=720 -ForceRes \
    -RenderOffscreen -NoScreenMessages -nosound -NoAnalytics -NoDeviceDiscovery -unattended -nosplash \
    "-UserDir=$out/User" \
    "-ini:EditorSettings:[/Script/UnrealEd.CrashReportsPrivacySettings]:bSendUnattendedBugReports=False" \
    "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False" \
    -RallyLoopback -RallySeed="${RALLY_SEED:-7}" -benchmark -fps=60 -seconds="${2:-24}" -stdout \
    -ExecCmds="Rally.Autoplay 1,Rally.Inspect $view,Rally.TraceSkip 60,Rally.Trace 2" > "$out/game.log" 2>&1 \
    || { echo "The game failed. See $out/game.log" >&2; exit 1; }
RALLY_STILLS="$out/User/Saved" RALLY_STILLS_PLAYER=$player Scripts/test.sh Rally.Camera.Stills
echo "Pictures and positions in $out/User/Saved"
