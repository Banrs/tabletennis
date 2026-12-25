#!/bin/bash
# Build the game as a Mac app that runs without the editor. Shipping is the one to play,
# Build/Mac/TableTennis-Mac-Shipping.app; Development adds the console, as Build/Mac/TableTennis.app.
# Usage: Scripts/package.sh [Shipping|Development]
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$root/Saved"
archive=${RALLY_ARCHIVE:-"$root/Build"}
# Large Apple clang jobs compete with the live game's graphics memory.
jobs=${RALLY_BUILD_JOBS:-4}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "RALLY_BUILD_JOBS must be a positive integer" >&2; exit 1; }
"${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine/Build/BatchFiles/RunUAT.sh" BuildCookRun -project="$root/TableTennis.uproject" -noP4 -utf8output \
	-platform=Mac -clientconfig="${1:-Development}" -ubtargs="-MaxParallelActions=$jobs" -build -cook -stage -pak -iostore -package -archive -archivedirectory="$archive" \
	-additionalcookeroptions="-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False" > "$root/Saved/package.log" 2>&1 \
	|| { echo "Packaging failed. See $root/Saved/package.log" >&2; grep -iE "error|failed" "$root/Saved/package.log" | tail -20; exit 1; }
find "$archive" -maxdepth 3 -name "*.app"
