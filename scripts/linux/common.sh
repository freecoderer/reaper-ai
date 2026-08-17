# Shared helpers for Linux REAPER-AI / Hermes scripts.
# shellcheck shell=bash

linux_scripts_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=env.sh
source "$linux_scripts_dir/env.sh"

PYTHON="${PYTHON:-python3}"
VENV_DIR="${REAPER_AI_VENV:-$ROOT/.venv}"
if [[ -x "$VENV_DIR/bin/python" ]]; then
  PYTHON="$VENV_DIR/bin/python"
fi
export REAPER_AI_ROOT="$ROOT"
export REAPER_AI_PYTHON="$PYTHON"
export PYTHONPATH="$ROOT${PYTHONPATH:+:$PYTHONPATH}"

PROFILE_DIR="${HERMES_REAPER_HOME:-$HOME/.hermes/profiles/reaper}"
DEFAULT_HERMES_CONFIG="${HERMES_ROOT:-$HOME/.hermes}/config.yaml"
ENV_FILE="${REAPER_AI_ENV:-$HOME/.config/reaper-ai/reaper.env}"
PROFILE_ENV="$PROFILE_DIR/.env"
SERVICE_NAME="hermes-reaper-desktop.service"
TELEGRAM_UNIT_GLOBS=(
  "hermes-gateway.service"
  "hermes-gateway-default.service"
  "hermes.service"
)

load_reaper_env_files() {
  local file
  for file in "$PROFILE_ENV" "$ENV_FILE" "$ROOT/.env"; do
    if [[ -f "$file" ]]; then
      set -a
      # shellcheck disable=SC1090
      source "$file"
      set +a
    fi
  done
}

need_cmd() {
  command -v "$1" >/dev/null 2>&1
}

sha256_file() {
  if need_cmd sha256sum; then
    sha256sum "$1" | awk '{print $1}'
  elif need_cmd shasum; then
    shasum -a 256 "$1" | awk '{print $1}'
  else
    "$PYTHON" -c "import hashlib,sys; print(hashlib.sha256(open(sys.argv[1],'rb').read()).hexdigest())" "$1"
  fi
}

tailscale_ok() {
  need_cmd tailscale || return 1
  tailscale status >/dev/null 2>&1
}

tailscale_ipv4() {
  need_cmd tailscale || return 1
  tailscale ip -4 2>/dev/null | head -n1
}

default_hermes_mentions_reaper_mcp() {
  [[ -f "$DEFAULT_HERMES_CONFIG" ]] || return 1
  grep -Eq 'agent\.mcp|reaper-ai-managed-mcp' "$DEFAULT_HERMES_CONFIG"
}

telegram_units_active() {
  local unit
  for unit in "${TELEGRAM_UNIT_GLOBS[@]}"; do
    if systemctl --user is-active --quiet "$unit" 2>/dev/null; then
      printf '%s\n' "$unit"
    fi
    if systemctl is-active --quiet "$unit" 2>/dev/null; then
      printf '%s\n' "$unit"
    fi
  done
}

never_touch_telegram() {
  # Intentionally a no-op guard used by deploy comments / reviews.
  return 0
}
