#!/usr/bin/env bash
# Health checks for Linux Hermes + thin MCP + private Tailscale REAPER path.
#
# Exit codes:
#   0  all checks passed, Windows REAPER reachable
#   2  Linux/Hermes/MCP/Tailscale OK, Windows REAPER endpoint offline
#   1  local configuration or process failure
set -euo pipefail

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

load_reaper_env_files

PASS=0
FAIL=0
WARN=0
WINDOWS_OFFLINE=0

ok() { echo "OK    $*"; PASS=$((PASS + 1)); }
bad() { echo "FAIL  $*" >&2; FAIL=$((FAIL + 1)); }
warn() { echo "WARN  $*"; WARN=$((WARN + 1)); }

echo "REAPER AI Healthcheck"
echo

if need_cmd hermes; then
  ok "Hermes installed ($(command -v hermes))"
else
  bad "Hermes installed"
fi

if [[ -d "$PROFILE_DIR" && -f "$PROFILE_DIR/config.yaml" ]]; then
  ok "reaper profile exists ($PROFILE_DIR)"
else
  bad "reaper profile exists ($PROFILE_DIR)"
fi

if default_hermes_mentions_reaper_mcp; then
  bad "default Hermes config must not contain REAPER MCP ($DEFAULT_HERMES_CONFIG)"
else
  ok "default Hermes profile has no REAPER MCP"
fi

if [[ -f "$PROFILE_DIR/config.yaml" ]] && grep -q 'agent.mcp' "$PROFILE_DIR/config.yaml"; then
  ok "MCP configuration present in reaper profile"
else
  bad "MCP configuration present in reaper profile"
fi

if command -v "$PYTHON" >/dev/null 2>&1 || [[ -x "$PYTHON" ]]; then
  if "$PYTHON" - "$ROOT" <<'PY'
import json, sys
from io import BytesIO
from pathlib import Path
sys.path.insert(0, sys.argv[1])
from agent.mcp.server import serve
body = json.dumps({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}).encode()
stdin = BytesIO(b"Content-Length: %d\r\n\r\n" % len(body) + body)
stdout = BytesIO()
serve(stdin, stdout)
text = stdout.getvalue().decode()
assert "reaper-ai" in text
PY
  then
    ok "MCP server starts"
  else
    bad "MCP server starts"
  fi
else
  bad "Python interpreter ($PYTHON)"
fi

if tailscale_ok; then
  ok "Tailscale connected ($(tailscale_ipv4 || echo unknown))"
else
  bad "Tailscale connected"
fi

HOST="${REAPER_HOST:-}"
PORT="${REAPER_PORT:-19847}"
if [[ -z "$HOST" || "$HOST" == "100.x.y.z" ]]; then
  echo "WINDOWS REAPER ENDPOINT: OFFLINE"
  WINDOWS_OFFLINE=1
  warn "Windows host DNS/IP (REAPER_HOST unset or placeholder)"
else
  if "$PYTHON" - "$HOST" <<'PY'
import socket, sys
host = sys.argv[1]
try:
    socket.getaddrinfo(host, None)
except OSError:
    sys.exit(1)
PY
  then
    ok "Windows host DNS/IP resolution ($HOST)"
  else
    echo "WINDOWS REAPER ENDPOINT: OFFLINE"
    WINDOWS_OFFLINE=1
    warn "Windows host DNS/IP resolution ($HOST)"
  fi
fi

if [[ -n "$HOST" && "$WINDOWS_OFFLINE" -eq 0 ]]; then
  if "$PYTHON" - "$HOST" "$PORT" <<'PY'
import socket, sys
host, port = sys.argv[1], int(sys.argv[2])
try:
    with socket.create_connection((host, port), timeout=3):
        sys.exit(0)
except OSError:
    sys.exit(1)
PY
  then
    ok "Windows REAPER endpoint reachable ($HOST:$PORT)"
    if REAPER_HOST="$HOST" REAPER_PORT="$PORT" "$PYTHON" - "$ROOT" <<'PY'
import json, os, sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
sys.path.insert(0, str(Path(sys.argv[1]) / "clients" / "cli"))
from agent.mcp.tools_read import call_read
from agent.mcp.reaper_client import request

first = call_read("get_project_snapshot", {"attachAnalysis": False}, request)
second = call_read("get_project_snapshot", {"attachAnalysis": False}, request)
assert first.get("kind") == "ProjectSnapshot"
assert first.get("readOnly") is True
assert first.get("undo") == second.get("undo")
ids = lambda snap: [t.get("id") for t in snap.get("tracks", [])]
assert ids(first) == ids(second)
print(json.dumps({"tracks": len(first.get("tracks", [])), "undo": first.get("undo")}))
PY
    then
      ok "ProjectSnapshot read (no mutation)"
    else
      bad "ProjectSnapshot read (no mutation)"
    fi
  else
    echo "WINDOWS REAPER ENDPOINT: OFFLINE"
    WINDOWS_OFFLINE=1
    warn "Windows REAPER endpoint reachable ($HOST:$PORT)"
  fi
fi

echo
echo "passed=$PASS failed=$FAIL warnings=$WARN"
if (( FAIL > 0 )); then
  exit 1
fi
if (( WINDOWS_OFFLINE )); then
  exit 2
fi
exit 0
