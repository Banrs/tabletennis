#!/bin/bash
# Build the editor target.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
if pgrep -f "UnrealEditor .*$root/TableTennis.uproject" > /dev/null; then
	echo "error: the editor is open on this project, so the tests and the game would go on using the old build. Close it first." >&2
	exit 1
fi
"${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine/Build/BatchFiles/Mac/Build.sh" TableTennisEditor Mac Development \
	-project="$root/TableTennis.uproject" -waitmutex "$@"
