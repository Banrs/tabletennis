#!/bin/bash
# Record only this solo session. Each launch creates a new Saved/Motion folder.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
app="$root/Build/Mac/TableTennis.app"
dir="$HOME/Library/Containers/com.danielho.TableTennis/Data/Library/Application Support/Epic/TableTennis/Saved/Motion"
stamp=$(mktemp)
trap 'unlink "$stamp"' EXIT
open -n "$app" --args -LLM -RallyRecordMotion -ExecCmds="Rally.ReviewUI 3"
for _ in {1..120}; do
    if [[ -d "$dir" ]]; then
        trace=$(find "$dir" -name Trace.csv -newer "$stamp" -print -quit)
        if [[ -s "$trace" && -s "${trace%/*}/samples.csv" && -s "${trace%/*}/timing.csv" ]]; then
            printf 'Recording player 1 in %s\n' "${trace%/*}"
            exit 0
        fi
    fi
    sleep .25
done
echo "Could not verify a new recording in $dir" >&2
exit 1
