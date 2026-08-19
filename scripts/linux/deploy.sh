#!/usr/bin/env bash
# Normal Linux update after Windows development pushes code.
#
#   cd ~/reaper-ai
#   ./scripts/linux/deploy.sh
#
# Never restarts the Telegram Hermes gateway.
set -euo pipefail

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

load_reaper_env_files

BRANCH="${REAPER_AI_BRANCH:-}"
PYTHON_BIN="${VENV_DIR}/bin/python"

echo "REAPER AI Deploy"
echo

if ! git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
  echo "Not a git repository. Clone the repo on Linux before deploy." >&2
  exit 1
fi

if default_hermes_mentions_reaper_mcp; then
  echo "Default Hermes config contains REAPER MCP. Aborting to protect the personal profile." >&2
  exit 1
fi

default_before=""
if [[ -f "$DEFAULT_HERMES_CONFIG" ]]; then
  default_before="$(sha256_file "$DEFAULT_HERMES_CONFIG")"
fi

unexpected=0
while IFS= read -r line; do
  [[ -z "$line" ]] && continue
  path="${line:3}"
  case "$path" in
    .venv|.venv/*|.env|.env.*|*.log|__pycache__/*|*.pyc)
      continue
      ;;
  esac
  echo "Unexpected working-tree change: $line" >&2
  unexpected=1
done < <(git status --porcelain)

if (( unexpected )); then
  echo "Refuse to pull over unexpected local modifications." >&2
  exit 1
fi

old="$(git rev-parse --short HEAD)"
if [[ -z "$BRANCH" ]]; then
  BRANCH="$(git rev-parse --abbrev-ref HEAD)"
fi
if git remote get-url origin >/dev/null 2>&1; then
  git fetch origin
  if git show-ref --verify --quiet "refs/remotes/origin/$BRANCH"; then
    git pull --ff-only origin "$BRANCH"
  else
    git pull --ff-only
  fi
else
  echo "No git remote 'origin'; skipping fetch/pull." >&2
fi
new="$(git rev-parse --short HEAD)"

echo "Repo:"
echo "old: $old"
echo "new: $new"
echo

if [[ ! -x "$PYTHON_BIN" ]]; then
  python3 -m venv "$VENV_DIR"
  PYTHON_BIN="$VENV_DIR/bin/python"
fi

req_hash="$(sha256_file "$ROOT/requirements.txt")"
stamp="$VENV_DIR/.requirements.sha256"
if [[ ! -f "$stamp" || "$(cat "$stamp")" != "$req_hash" ]]; then
  "$VENV_DIR/bin/pip" install -U pip
  "$VENV_DIR/bin/pip" install -r "$ROOT/requirements.txt"
  printf '%s\n' "$req_hash" >"$stamp"
  echo "Python dependencies: UPDATED"
else
  echo "Python dependencies: OK"
fi

export REAPER_AI_PYTHON="$PYTHON_BIN"
export REAPER_AI_ROOT="$ROOT"
"$PYTHON_BIN" "$ROOT/hermes/reaper/install_profile.py"

echo "REAPER profile: OK"

if [[ -f "$PROFILE_DIR/config.yaml" ]] && grep -q 'agent.mcp' "$PROFILE_DIR/config.yaml"; then
  echo "MCP configuration: OK"
else
  echo "MCP configuration: FAIL" >&2
  exit 1
fi

echo "==> unit tests (Linux / MCP)"
"$PYTHON_BIN" "$ROOT/tests/unit/test_mcp.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_workflow.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_reliability.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_prototype_melody.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_hermes_profile.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_linux_deploy.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_windows_deploy.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_agent.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_range.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_targets.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_macros.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_advisor.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_apply_advice.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_versions.py"
"$PYTHON_BIN" "$ROOT/tests/unit/test_frontend_api.py"

if [[ -f "$DEFAULT_HERMES_CONFIG" ]]; then
  default_after="$(sha256_file "$DEFAULT_HERMES_CONFIG")"
  if [[ "$default_before" != "$default_after" ]]; then
    echo "Default Hermes config changed during deploy. This is a bug; Telegram must stay untouched." >&2
    exit 1
  fi
fi
echo "Personal Hermes config: UNCHANGED"

if systemctl --user list-unit-files "$SERVICE_NAME" >/dev/null 2>&1; then
  "$PYTHON_BIN" - <<'PY'
from pathlib import Path
import os
from hermes.reaper.install_profile import install_systemd_unit
install_systemd_unit(Path(os.environ["REAPER_AI_ROOT"]), enable=False)
PY
  if systemctl --user is-enabled --quiet "$SERVICE_NAME" 2>/dev/null \
     || systemctl --user is-active --quiet "$SERVICE_NAME" 2>/dev/null; then
    systemctl --user daemon-reload
    systemctl --user restart "$SERVICE_NAME"
    echo "Hermes remote backend: RESTARTED ($SERVICE_NAME)"
  else
    echo "Hermes remote backend: unit installed, not enabled"
  fi
else
  echo "Hermes remote backend: no systemd user unit (run bootstrap --install-service)"
fi

echo "Telegram gateway: NOT TOUCHED"

if tailscale_ok; then
  echo "Tailscale: OK"
else
  echo "Tailscale: FAIL" >&2
  exit 1
fi

set +e
"$ROOT/scripts/linux/healthcheck.sh"
hc=$?
set -e

windows="REACHABLE"
mcp_read="SKIPPED"
if (( hc == 0 )); then
  mcp_read="OK"
elif (( hc == 2 )); then
  windows="OFFLINE"
  echo "WINDOWS REAPER ENDPOINT: OFFLINE"
else
  echo "Healthcheck failed." >&2
  exit 1
fi

echo
echo "Python dependencies: OK"
echo "REAPER profile: OK"
echo "MCP configuration: OK"
echo "Hermes remote backend: OK"
echo "Tailscale: OK"
echo "Windows REAPER endpoint: $windows"
echo "MCP read tools: $mcp_read"
echo
echo "DEPLOYMENT SUCCESSFUL"
if [[ "$windows" == "OFFLINE" ]]; then
  echo "(repository deploy succeeded; Windows REAPER is offline)"
fi
