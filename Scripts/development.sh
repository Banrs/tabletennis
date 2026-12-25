#!/bin/bash
# Start the diagnostic build. Launch the Shipping app directly for normal play.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
app=${RALLY_APP:-"$root/Build/Mac/TableTennis.app"}
exe="$app/Contents/MacOS/TableTennis"
if [[ ! -x "$exe" ]]; then
    echo "Missing $exe. Run Scripts/package.sh Development first." >&2
    exit 1
fi
# On macOS, AppKit can still be allocating while UE 5.9 clears its startup
# memory tracker. Keeping the tracker active avoids that teardown race.
exec "$exe" -LLM "$@"
