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

# Connectivity belongs in ~/.config/reaper-ai/reaper.env.
# Dashboard auth belongs in ~/.hermes/profiles/reaper/.env.
# Empty/placeholder values in a non-owner file must not wipe owner values.
REAPER_CONNECTIVITY_KEYS=(
  REAPER_HOST
  REAPER_PORT
  HERMES_SERVE_HOST
  HERMES_SERVE_PORT
)
REAPER_DASHBOARD_AUTH_KEYS=(
  HERMES_DASHBOARD_BASIC_AUTH_USERNAME
  HERMES_DASHBOARD_BASIC_AUTH_PASSWORD
  HERMES_DASHBOARD_BASIC_AUTH_SECRET
)

_is_reaper_connectivity_key() {
  local key="$1" candidate
  for candidate in "${REAPER_CONNECTIVITY_KEYS[@]}"; do
    if [[ "$key" == "$candidate" ]]; then
      return 0
    fi
  done
  return 1
}

_is_reaper_dashboard_auth_key() {
  local key="$1" candidate
  for candidate in "${REAPER_DASHBOARD_AUTH_KEYS[@]}"; do
    if [[ "$key" == "$candidate" ]]; then
      return 0
    fi
  done
  return 1
}

_trim_env_text() {
  local s="$1"
  s="${s#"${s%%[![:space:]]*}"}"
  s="${s%"${s##*[![:space:]]}"}"
  printf '%s' "$s"
}

_apply_env_assignment() {
  local key="$1" value="$2" role="$3"
  if ! [[ "$key" =~ ^[A-Za-z_][A-Za-z0-9_]*$ ]]; then
    return 0
  fi
  if _is_reaper_dashboard_auth_key "$key"; then
    # Never apply empty auth. A later nonempty profile value wins.
    if [[ -z "$value" ]]; then
      return 0
    fi
    printf -v "$key" '%s' "$value"
    export "$key"
    return 0
  fi
  if [[ "$role" == "profile" ]] && _is_reaper_connectivity_key "$key"; then
    # reaper.env owns connectivity. Ignore profile copies, including empty HOST=.
    return 0
  fi
  if [[ "$role" == "connectivity" && "$key" == "HERMES_SERVE_HOST" && -z "$value" ]]; then
    unset HERMES_SERVE_HOST || true
    return 0
  fi
  if [[ -z "$value" && -n "${!key:-}" ]]; then
    return 0
  fi
  if [[ -z "$value" ]]; then
    return 0
  fi
  printf -v "$key" '%s' "$value"
  export "$key"
}

_apply_env_file() {
  local file="$1" role="$2"
  local line key value
  [[ -f "$file" ]] || return 0
  while IFS= read -r line || [[ -n "$line" ]]; do
    line="${line%$'\r'}"
    line="$(_trim_env_text "$line")"
    [[ -z "$line" || "$line" == \#* ]] && continue
    if [[ "$line" == export[[:space:]]* ]]; then
      line="$(_trim_env_text "${line#export}")"
    fi
    [[ "$line" == *"="* ]] || continue
    key="$(_trim_env_text "${line%%=*}")"
    value="${line#*=}"
    if [[ "$value" != \"* && "$value" != \'* ]]; then
      value="${value%%#*}"
    fi
    value="$(_trim_env_text "$value")"
    if [[ ${#value} -ge 2 ]]; then
      if [[ "$value" == \"*\" || "$value" == \'*\' ]]; then
        value="${value:1:$((${#value} - 2))}"
      fi
    fi
    _apply_env_assignment "$key" "$value" "$role"
  done <"$file"
}

load_reaper_env_files() {
  # Repo optional overrides, then connectivity owner, then profile auth owner.
  if [[ "${REAPER_AI_SKIP_ROOT_ENV:-}" != "1" ]]; then
    _apply_env_file "$ROOT/.env" "repo"
  fi
  _apply_env_file "$ENV_FILE" "connectivity"
  _apply_env_file "$PROFILE_ENV" "profile"
}

hermes_cli_supports_subcommand() {
  local sub="$1"
  hermes "$sub" --help >/dev/null 2>&1 && return 0
  hermes -p reaper "$sub" --help >/dev/null 2>&1
}

hermes_desktop_backend_kind() {
  if hermes_cli_supports_subcommand serve; then
    printf '%s\n' serve
    return 0
  fi
  if hermes_cli_supports_subcommand dashboard; then
    printf '%s\n' dashboard
    return 0
  fi
  printf '%s\n' missing
  return 1
}

hermes_cli_version() {
  local out="" line
  out="$(hermes --version 2>/dev/null || true)"
  if [[ -z "$out" ]]; then
    out="$(hermes version 2>/dev/null || true)"
  fi
  if [[ -z "$out" ]]; then
    out="$(hermes --help 2>/dev/null || true)"
  fi
  if [[ "$out" =~ (v[0-9]+(\.[0-9]+)*) ]]; then
    printf '%s\n' "${BASH_REMATCH[1]}"
    return 0
  fi
  if [[ "$out" =~ ([0-9]+\.[0-9]+\.[0-9]+) ]]; then
    printf 'v%s\n' "${BASH_REMATCH[1]}"
    return 0
  fi
  line="$(printf '%s\n' "$out" | head -n1 | tr -d '\r')"
  line="$(_trim_env_text "$line")"
  if [[ -n "$line" ]]; then
    printf '%s\n' "$line"
  else
    printf '%s\n' "unknown"
  fi
}

hermes_help_has_flag() {
  local sub="$1" flag="$2"
  hermes "$sub" --help 2>/dev/null | grep -F -q -- "$flag"
}

build_hermes_desktop_backend_argv() {
  local host="$1" port="$2"
  local kind
  kind="$(hermes_desktop_backend_kind)" || kind="missing"
  HERMES_DESKTOP_BACKEND_KIND="$kind"
  HERMES_DESKTOP_BACKEND_ARGV=()
  case "$kind" in
    serve)
      HERMES_DESKTOP_BACKEND_ARGV=(hermes -p reaper serve --host "$host" --port "$port")
      if hermes_help_has_flag serve --isolated; then
        HERMES_DESKTOP_BACKEND_ARGV+=(--isolated)
      fi
      if hermes_help_has_flag serve --no-open; then
        HERMES_DESKTOP_BACKEND_ARGV+=(--no-open)
      fi
      ;;
    dashboard)
      HERMES_DESKTOP_BACKEND_ARGV=(hermes -p reaper dashboard --host "$host" --port "$port" --no-open --isolated)
      ;;
    *)
      return 1
      ;;
  esac
}

dashboard_auth_status() {
  if [[ -n "${HERMES_DASHBOARD_BASIC_AUTH_USERNAME:-}" && -n "${HERMES_DASHBOARD_BASIC_AUTH_PASSWORD:-}" ]]; then
    printf '%s\n' CONFIGURED
    return 0
  fi
  printf '%s\n' MISSING
  return 1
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
