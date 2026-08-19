#!/usr/bin/env bash
# One-time Linux setup.
#
# Hermes / MCP remote control (default):
#   ./scripts/linux/bootstrap.sh
#   ./scripts/linux/bootstrap.sh --install-service
#
# Linux REAPER plugin build (unchanged from earlier phases):
#   ./scripts/linux/bootstrap.sh --plugin
#   ./scripts/linux/bootstrap.sh --plugin --e2e
set -euo pipefail

# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

INSTALL_DEPS=0
START_REAPER=0
RUN_E2E=0
SKIP_REAPER=0
DO_PLUGIN=0
DO_HERMES=1
INSTALL_SERVICE=0

for arg in "$@"; do
  case "$arg" in
    --install-deps) INSTALL_DEPS=1 ;;
    --start) START_REAPER=1; DO_PLUGIN=1 ;;
    --e2e) START_REAPER=1; RUN_E2E=1; DO_PLUGIN=1 ;;
    --no-reaper) SKIP_REAPER=1 ;;
    --plugin) DO_PLUGIN=1 ;;
    --hermes) DO_HERMES=1 ;;
    --no-hermes) DO_HERMES=0 ;;
    --install-service) INSTALL_SERVICE=1 ;;
    --all) DO_PLUGIN=1; DO_HERMES=1 ;;
    -h|--help)
      sed -n '2,12p' "$0"
      exit 0
      ;;
    *)
      echo "Unknown option: $arg" >&2
      exit 2
      ;;
  esac
done

need() {
  command -v "$1" >/dev/null 2>&1 || {
    echo "Missing command: $1" >&2
    return 1
  }
}

if (( INSTALL_DEPS )); then
  if command -v apt-get >/dev/null 2>&1; then
    pkgs=(git curl python3 python3-venv python3-pip)
    if (( DO_PLUGIN )); then
      pkgs+=(build-essential cmake xvfb libgtk-3-0 libasound2t64 libjack-jackd2-0)
    fi
    sudo apt-get update
    sudo apt-get install -y "${pkgs[@]}" \
      || sudo apt-get install -y git curl python3 python3-venv python3-pip \
        ${DO_PLUGIN:+build-essential cmake xvfb libgtk-3-0 libasound2 libjack-jackd2-0}
  else
    echo "--install-deps currently supports apt-get only." >&2
    exit 1
  fi
fi

bootstrap_hermes() {
  echo "==> Hermes / MCP (isolated reaper profile)"
  local missing=0
  for cmd in git curl python3; do
    if ! need "$cmd"; then
      missing=1
    fi
  done
  if (( missing )); then
    echo "Install git/curl/python3, then re-run. On Ubuntu:" >&2
    echo "  ./scripts/linux/bootstrap.sh --install-deps" >&2
    exit 1
  fi
  if ! python3 -c 'import venv' 2>/dev/null; then
    echo "python3-venv is required." >&2
    exit 1
  fi
  if ! need hermes; then
    echo "Hermes Agent is not installed (command 'hermes' not found)." >&2
    echo "Install Hermes first. This script will not replace your existing Telegram profile." >&2
    exit 1
  fi
  if ! tailscale_ok; then
    echo "Tailscale is not connected. Connect this Linux server to the tailnet first." >&2
    exit 1
  fi
  if default_hermes_mentions_reaper_mcp; then
    echo "Default Hermes config already mentions REAPER MCP. Aborting to protect Telegram/Todoist/Obsidian." >&2
    exit 1
  fi

  mkdir -p "$HOME/.config/reaper-ai" "$PROFILE_DIR" "$ROOT/.venv"
  if [[ ! -x "$VENV_DIR/bin/python" ]]; then
    python3 -m venv "$VENV_DIR"
  fi
  "$VENV_DIR/bin/pip" install -U pip
  "$VENV_DIR/bin/pip" install -r "$ROOT/requirements.txt"
  export REAPER_AI_PYTHON="$VENV_DIR/bin/python"
  export REAPER_AI_ROOT="$ROOT"

  "$VENV_DIR/bin/python" "$ROOT/hermes/reaper/install_profile.py"
  # Do not chmod tracked Linux scripts. Sourced helpers must stay 0644.
  if (( INSTALL_SERVICE )); then
    REAPER_AI_ROOT="$ROOT" "$VENV_DIR/bin/python" - <<'PY'
from pathlib import Path
import os
from hermes.reaper.install_profile import install_systemd_unit
install_systemd_unit(Path(os.environ["REAPER_AI_ROOT"]), enable=True)
print("systemd user unit: enabled")
PY
  else
    REAPER_AI_ROOT="$ROOT" "$VENV_DIR/bin/python" - <<'PY'
from pathlib import Path
import os
from hermes.reaper.install_profile import install_systemd_unit
print("systemd user unit:", install_systemd_unit(Path(os.environ["REAPER_AI_ROOT"]), enable=False))
PY
    echo "Start later with: systemctl --user enable --now hermes-reaper-desktop.service"
  fi

  echo "==> healthcheck"
  set +e
  "$ROOT/scripts/linux/healthcheck.sh"
  local hc=$?
  set -e
  if (( hc == 1 )); then
    exit 1
  fi
}

bootstrap_plugin() {
  echo "==> Linux REAPER plugin build"
  local missing=0
  for cmd in cmake g++ git curl python3; do
    if ! need "$cmd"; then
      missing=1
    fi
  done
  if (( missing )); then
    echo "Install compiler toolchain, then re-run. On Ubuntu:" >&2
    echo "  ./scripts/linux/bootstrap.sh --plugin --install-deps" >&2
    exit 1
  fi

  if (( ! SKIP_REAPER )); then
    "$ROOT/scripts/linux/install-reaper.sh"
  fi

  echo "==> cmake ($BUILD_DIR)"
  cmake -S "$ROOT" -B "$ROOT/$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
  cmake --build "$ROOT/$BUILD_DIR" -j"$(nproc)"

  local so="$ROOT/$BUILD_DIR/reaper_production_os.so"
  if [[ ! -f "$so" ]]; then
    echo "Build did not produce $so" >&2
    exit 1
  fi

  if (( ! SKIP_REAPER )); then
    mkdir -p "$REAPER_RESOURCE_PATH/UserPlugins"
    cp -f "$so" "$REAPER_RESOURCE_PATH/UserPlugins/reaper_production_os.so"
    echo "Installed plugin → $REAPER_RESOURCE_PATH/UserPlugins/reaper_production_os.so"
    mkdir -p "$REAPER_RESOURCE_PATH/Scripts/reaper_ai"
    cp -f "$ROOT/reascripts/reaper_ai/write_midi.lua" "$REAPER_RESOURCE_PATH/Scripts/reaper_ai/write_midi.lua"
    echo "Installed ReaScript → $REAPER_RESOURCE_PATH/Scripts/reaper_ai/write_midi.lua"
  fi

  echo "==> unit tests"
  ctest --test-dir "$ROOT/$BUILD_DIR" --output-on-failure
  "$PYTHON" "$ROOT/tests/unit/test_agent.py"
  "$PYTHON" "$ROOT/tests/unit/test_range.py"
  "$PYTHON" "$ROOT/tests/unit/test_targets.py"
  "$PYTHON" "$ROOT/tests/unit/test_macros.py"
  "$PYTHON" "$ROOT/tests/unit/test_advisor.py"
  "$PYTHON" "$ROOT/tests/unit/test_apply_advice.py"
  "$PYTHON" "$ROOT/tests/unit/test_versions.py"
  "$PYTHON" "$ROOT/tests/unit/test_frontend_api.py"
  "$PYTHON" "$ROOT/tests/unit/test_mcp.py"
  "$PYTHON" "$ROOT/tests/unit/test_workflow.py"
  "$PYTHON" "$ROOT/tests/unit/test_reliability.py"
  "$PYTHON" "$ROOT/tests/unit/test_prototype_melody.py"
  "$PYTHON" "$ROOT/tests/unit/test_hermes_profile.py"
  "$PYTHON" "$ROOT/tests/unit/test_linux_deploy.py"
  "$PYTHON" "$ROOT/tests/unit/test_windows_deploy.py"

  if (( START_REAPER )); then
    if ! need xvfb-run; then
      echo "xvfb-run is required for --start on a headless host." >&2
      echo "  ./scripts/linux/bootstrap.sh --plugin --install-deps" >&2
      exit 1
    fi
    local pid_file="$ROOT/tools/reaper.pid"
    if [[ -f "$pid_file" ]] && kill -0 "$(cat "$pid_file")" 2>/dev/null; then
      echo "REAPER already running (pid $(cat "$pid_file"))"
    else
      echo "==> starting REAPER"
      nohup "$ROOT/scripts/linux/run-reaper.sh" >/tmp/reaper-ai.log 2>&1 &
      echo $! >"$pid_file"
      sleep 2
    fi
    "$PYTHON" "$ROOT/clients/cli/reaper_cmd.py" ping
  fi

  if (( RUN_E2E )); then
    "$ROOT/scripts/linux/e2e.sh"
  fi

  echo
  echo "Plugin ready: $so"
}

if (( DO_HERMES )); then
  bootstrap_hermes
fi
if (( DO_PLUGIN )); then
  bootstrap_plugin
fi

echo
echo "Ready."
if (( DO_HERMES )); then
  echo "  profile: $PROFILE_DIR"
  echo "  deploy:  ./scripts/linux/deploy.sh"
  echo "  health:  ./scripts/linux/healthcheck.sh"
fi
if (( DO_PLUGIN )); then
  echo "  plugin:  $ROOT/$BUILD_DIR/reaper_production_os.so"
  echo "  e2e:     ./scripts/linux/e2e.sh"
fi
echo "  NEVER:   hermes gateway restart   (Telegram stays untouched)"
