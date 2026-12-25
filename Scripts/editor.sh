#!/bin/bash
# Open the project in the editor with its MCP server on http://127.0.0.1:8765/mcp.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
port=${RALLY_MCP_PORT:-8765}
if lsof -nP -iTCP:"$port" -sTCP:LISTEN >/dev/null; then echo "already running on port $port"; exit; fi
# The editor gives up if the port is still closing from the last run. No grep -q here: it stops
# reading early, which fails the pipe and would end the wait too soon.
for _ in {1..60}; do netstat -an -p tcp | grep "[.]$port .*\(WAIT\|CLOS\)" > /dev/null || break; sleep 1; done
mkdir -p "$root/Saved"
nohup "${UE_ROOT:-/Users/Shared/Epic Games/UE_5.9}/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$root/TableTennis.uproject" \
	"-ModelContextProtocolPort=$port" "-ini:Engine:[HTTPServer.Listeners]:DefaultBindAddress=127.0.0.1" \
	-ExecCmds="ModelContextProtocol.StartServer" -nosplash "$@" \
	"-ini:EditorSettings:[/Script/UnrealEd.EditorPerformanceSettings]:bThrottleCPUWhenNotForeground=False" \
	> "$root/Saved/editor.out" 2>&1 < /dev/null &
echo "started on port $port"
