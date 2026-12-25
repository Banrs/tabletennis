#!/bin/bash
# Run the development tests without a renderer. Several can run side by side.
# The recorded strokes come from the block session in Saved/Motion when it is there, or from RALLY_RECORDING.
# They are private and stay on the Mac.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$root/Saved/TestReport"
report=$(mktemp -d "$root/Saved/TestReport/run.XXXXXX")
editor="${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine/Binaries/Mac/UnrealEditor-Cmd"
filter=${1:-Rally.}
blocks="$root/Saved/Motion/Blocks-20261220-230546-04CA0A0D/capture.csv"
if [[ -z "${RALLY_RECORDING:-}" && -r "$blocks" ]]; then
    export RALLY_RECORDING="$blocks"
fi
if [[ -n "${RALLY_RECORDING:-}" && ! -r "$RALLY_RECORDING" ]]; then
    echo "RALLY_RECORDING must point to a readable copy of the block session" >&2
    exit 1
fi
status=0
perl -e 'alarm shift; exec @ARGV' "${TEST_TIMEOUT:-300}" "$editor" "$root/TableTennis.uproject" \
    -ExecCmds="Automation RunTests $filter" -TestExit="Automation Test Queue Empty" -ReportExportPath="$report" \
    "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False" \
    "-ini:EditorSettings:[/Script/UnrealEd.CrashReportsPrivacySettings]:bSendUnattendedBugReports=False" \
    -unattended -nullrhi -nosound -nosplash -stdout -NoAnalytics -NoDeviceDiscovery -NoAssetRegistryCacheWrite > "$report/engine.log" 2>&1 || status=$?
if [[ ! -s "$report/index.json" ]]; then
    tail -30 "$report/engine.log" >&2
    echo "No test report. See $report/engine.log" >&2
    exit 1
fi
cp "$report/index.json" "$root/Saved/TestReport/index.json"
python3 - "$report/index.json" "$status" <<'PY'
import json
import sys
from pathlib import Path

path = Path(sys.argv[1])
data = json.loads(path.read_text(encoding="utf-8-sig"))
tests = data["tests"]
for test in tests:
    print(test["state"].upper(), test["fullTestPath"])
    for entry in test["entries"]:
        print("   ", entry["event"]["type"], entry["event"]["message"])
failed = [test for test in tests if test["state"] not in ("Success", "SuccessWithWarnings")]
print(f"{len(tests) - len(failed)} passed, {len(failed)} failed or incomplete, "
      f"{data.get('succeededWithWarnings', 0)} with warnings. Report in {path.parent}")
if int(sys.argv[2]) != 0:
    print("Engine exit status", sys.argv[2], file=sys.stderr)
sys.exit(bool(int(sys.argv[2]) or not tests or failed or data.get("failed") or data.get("notRun") or data.get("inProcess")))
PY
