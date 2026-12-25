#!/bin/bash
# Profile a Development package with the game clock running freely. Each invocation
# owns one CSV and exits through the engine after collecting the requested frames.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
app=${RALLY_APP:-"$root/Build/Mac/TableTennis.app"}
exe="$app/Contents/MacOS/TableTennis"
case "${1:-solo}" in
    solo) players=1 ;;
    split) players=2 ;;
    *) echo "Choose solo or split." >&2; exit 2 ;;
esac
mkdir -p "$root/Saved/Profiles"
out=$(mktemp -d "$root/Saved/Profiles/players-$players.XXXXXX")
name="Solis-$players-$(uuidgen)"
echo "Profile $out"
RALLY_APP="$app" "$root/Scripts/development.sh" -RenderOffscreen -windowed -ResX=1440 -ResY=900 -ForceRes -nosound -nosplash \
    "-ini:EditorSettings:[/Script/UnrealEd.CrashReportsPrivacySettings]:bSendUnattendedBugReports=False" \
    -RallySeed=7 -NoAnalytics -NoScreenMessages -unattended -seconds=45 -stdout -csvGpuStats -ExitAfterCsvProfiling \
    -ExecCmds="Rally.Autoplay $players,r.VSync 0,t.MaxFPS 0,r.ScreenPercentage 100,r.DynamicRes.OperationMode 0,csv.CompressionMode 0,CsvProfile STARTFILE=$name,CsvProfile FRAMES=600" > "$out/game.log" 2>&1 \
    || { echo "The game failed. See $out/game.log" >&2; exit 1; }
python3 - "$out" "$name" "$exe" <<'PY' | tee "$out/summary.txt"
import csv
import shutil
import sys
from pathlib import Path

out, name, exe = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
log = (out / "game.log").read_text(errors="replace")
tag = "Writing CSV to file : "
files = [Path(line.split(tag, 1)[1].strip()) for line in log.splitlines() if tag in line]
sources = [base / file for file in files for base in (exe.parent, Path.cwd())]
for parent in [Path.home() / "Library/Application Support", out.parents[1]]:
    for subdir in ("TableTennis", "Epic/UnrealEngine/5.9", ""):
        sources.append(parent / subdir / "Saved/Profiling/CSV" / (name + ".csv"))
        sources.append(parent / subdir / "Profiling/CSV" / (name + ".csv"))
path = next((p for p in sources if p.name == name + ".csv" and p.is_file()), None)
if not path:
    raise SystemExit(f"No CSV for {name}. See {out / 'game.log'}")
shutil.copyfile(path, out / "timing.csv")
csv.field_size_limit(10**8)
with path.open(encoding="utf-8-sig", errors="replace") as file:
    rows = list(csv.reader(file))
head = max((row for row in rows if "FrameTime" in row), key=len)
index = head.index("FrameTime")
times = []
for row in rows:
    if not row or row[0].startswith("["):
        continue
    try:
        ms = float(row[index])
    except (ValueError, IndexError):
        continue
    if ms > 0:
        times.append(ms)
times = sorted(times[180:])
if len(times) < 100:
    raise SystemExit("Incomplete frame capture")
def percentile(fraction):
    return times[round(fraction * (len(times) - 1))]
print(f"{len(times)} frames after warmup at 1440x900. Median {percentile(.5):.2f} ms "
      f"({1000/percentile(.5):.1f} fps), p95 {percentile(.95):.2f} ms, p99 {percentile(.99):.2f} ms.")
PY
