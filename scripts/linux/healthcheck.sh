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

hermes_version="missing"
backend_kind="missing"
auth_state="MISSING"
backend_state="NOT ENABLED"
bind_host="${HERMES_SERVE_HOST:-}"
bind_port="${HERMES_SERVE_PORT:-9119}"
if [[ -z "$bind_host" ]]; then
  bind_host="$(tailscale_ipv4 || true)"
fi
if [[ -z "$bind_host" ]]; then
  bind_host="unset"
fi

if need_cmd hermes; then
  hermes_version="$(hermes_cli_version)"
  backend_kind="$(hermes_desktop_backend_kind || true)"
  ok "Hermes installed ($(command -v hermes))"
else
  bad "Hermes installed"
fi

auth_state="$(dashboard_auth_status || true)"
if [[ "$auth_state" == "CONFIGURED" ]]; then
  ok "REAPER profile dashboard auth"
else
  bad "REAPER profile dashboard auth"
fi

if [[ "$backend_kind" == "serve" || "$backend_kind" == "dashboard" ]]; then
  ok "Desktop backend command ($backend_kind)"
elif need_cmd hermes; then
  bad "Desktop backend command (need serve or dashboard)"
fi

if systemctl --user is-active --quiet "$SERVICE_NAME" 2>/dev/null; then
  backend_state="RUNNING"
  ok "Desktop backend running"
elif systemctl --user is-enabled --quiet "$SERVICE_NAME" 2>/dev/null; then
  backend_state="STOPPED"
  bad "Desktop backend running"
else
  backend_state="NOT ENABLED"
  warn "Desktop backend not enabled"
fi

echo "Hermes CLI: $hermes_version"
echo "Desktop backend command: $backend_kind"
echo "REAPER profile auth: $auth_state"
echo "Desktop backend: $backend_state"
echo "Desktop backend bind: $bind_host:$bind_port"
echo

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
  reaper_ai_keys="$(grep -cE '^[[:space:]]*reaper-ai:' "$PROFILE_DIR/config.yaml" || true)"
  if [[ "$reaper_ai_keys" -eq 1 ]]; then
    ok "exactly one reaper-ai MCP server entry"
  else
    bad "exactly one reaper-ai MCP server entry (found ${reaper_ai_keys:-0})"
  fi
else
  bad "MCP configuration present in reaper profile"
fi

if command -v "$PYTHON" >/dev/null 2>&1 || [[ -x "$PYTHON" ]]; then
  if "$PYTHON" "$ROOT/tests/unit/mcp_stdio_handshake.py"; then
    ok "MCP initialize + tools/list handshake"
  else
    bad "MCP initialize + tools/list handshake"
  fi
else
  bad "Python interpreter ($PYTHON)"
fi

if need_cmd hermes && [[ -f "$PROFILE_DIR/config.yaml" ]] && grep -q 'agent.mcp' "$PROFILE_DIR/config.yaml"; then
  if command -v timeout >/dev/null 2>&1; then
    if timeout 25 hermes -p reaper mcp test reaper-ai; then
      ok "hermes mcp test reaper-ai"
    else
      bad "hermes mcp test reaper-ai"
    fi
  else
    if hermes -p reaper mcp test reaper-ai; then
      ok "hermes mcp test reaper-ai"
    else
      bad "hermes mcp test reaper-ai"
    fi
  fi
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
