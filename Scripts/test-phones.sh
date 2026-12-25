#!/bin/bash
# End-to-end smoke test with the Swift controller, Bonjour and a running game.
# No phones or signed binaries are needed. Gameplay uses real time.
# Try RALLY_TEST_SERVE_DELAY=0.60 or 0.78 to swing earlier or later after the toss.
set -euo pipefail
cd "$(dirname "$0")/.."
editor="${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
mkdir -p Saved/TestReport
out=$(mktemp -d "$PWD/Saved/TestReport/controllers.XXXXXX")
printf 'Controller report %s\n' "$out"
mode=${1:-local}
case "$mode" in
    local) review=2; duration=34 ;;
    solo) review=3; duration=15 ;;
    *) echo "Expected local or solo" >&2; exit 2 ;;
esac
xcrun swiftc -D RALLY_LINK_DIAGNOSTICS -swift-version 6 -parse-as-library Paddle/Shared/Protocol.swift Paddle/App/PaddleLink.swift \
    Tools/ControllerCheck.swift -o "$out/controller"
RALLY_TEST_ID=$(uuidgen | tr -d '-' | cut -c 1-12)
RALLY_TEST_DIGITS=$(printf '%04d' "$((RANDOM % 10000))")
export RALLY_TEST_ID RALLY_TEST_DIGITS
"$editor" "$PWD/TableTennis.uproject" -game -windowed -ResX=1440 -ResY=900 -ForceRes \
    -RenderOffscreen -NoScreenMessages -nosound -NoAnalytics -NoDeviceDiscovery -unattended -nosplash \
    "-UserDir=$out/User" \
    "-ini:EditorSettings:[/Script/UnrealEd.CrashReportsPrivacySettings]:bSendUnattendedBugReports=False" \
    "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False" \
    -RallyLoopback -RallySeed=7 -seconds="$duration" -stdout \
    -ExecCmds="Rally.Trace 1,Rally.ReviewUI $review,Rally.Points 2,Rally.BallSpeed 0.62,t.MaxFPS 60" > "$out/game.log" 2>&1 &
game=$!
ready=0
for _ in {1..180}; do
    if grep -q "phones can join" "$out/game.log"; then ready=1; break; fi
    if ! kill -0 "$game" 2>/dev/null; then break; fi
    sleep 0.5
done
status=0
if [[ "$ready" == 1 ]]; then
    "$out/controller" "$mode" | tee "$out/phones.txt" || status=$?
else
    echo "The test court never opened." >&2
    status=1
fi
wait "$game" || status=$?
if [[ -s "$out/User/Saved/Trace.csv" ]]; then
    cp "$out/User/Saved/Trace.csv" "$out/Trace.csv"
else
    echo "The test court didn't produce a trace." >&2
    status=1
fi
if grep -E 'Error:|Fatal error|Ensure condition failed|Assertion failed' "$out/game.log"; then status=1; fi
exit "$status"
