#!/usr/bin/env bash
# Isolated Hermes Desktop backend for the `reaper` profile.
# Binds Tailscale (or another explicitly configured private address) only.
#
# Hermes CLI compatibility:
#   prefer `hermes serve` when that subcommand exists
#   otherwise use `hermes dashboard` (Hermes Agent v0.17.0)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# shellcheck source=common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/common.sh"

load_reaper_env_files
export PATH="${HOME}/.local/bin:/usr/local/bin:${PATH}"

if ! need_cmd hermes; then
  echo "hermes is not on PATH. Install Hermes Agent before starting the Desktop backend." >&2
  exit 1
fi

HOST="${HERMES_SERVE_HOST:-}"
PORT="${HERMES_SERVE_PORT:-9119}"
if [[ -z "$HOST" ]]; then
  HOST="$(tailscale_ipv4 || true)"
fi
if [[ -z "$HOST" ]]; then
  echo "HERMES_SERVE_HOST is empty and Tailscale IPv4 was not found." >&2
  echo "Set HERMES_SERVE_HOST to this machine's Tailscale IP." >&2
  exit 1
fi

case "$HOST" in
  0.0.0.0|::|::0|*'*'*)
    echo "Refusing to bind Hermes Desktop to $HOST (public/unspecified)." >&2
    echo "Bind the Tailscale IP only." >&2
    exit 1
    ;;
esac

if [[ "$HOST" != "127.0.0.1" && "$HOST" != "::1" ]]; then
  if [[ -z "${HERMES_DASHBOARD_BASIC_AUTH_USERNAME:-}" || -z "${HERMES_DASHBOARD_BASIC_AUTH_PASSWORD:-}" ]]; then
    echo "Non-loopback Hermes Desktop backend requires HERMES_DASHBOARD_BASIC_AUTH_USERNAME and HERMES_DASHBOARD_BASIC_AUTH_PASSWORD in the reaper profile .env." >&2
    exit 1
  fi
fi

export HERMES_HOME="${HERMES_HOME:-$HOME/.hermes/profiles/reaper}"
cd "$ROOT"

if ! build_hermes_desktop_backend_argv "$HOST" "$PORT"; then
  echo "This Hermes CLI supports neither 'serve' nor 'dashboard'." >&2
  exit 1
fi

if [[ "${HERMES_REAPER_PRINT_COMMAND:-}" == "1" ]]; then
  printf '%s\n' "${HERMES_DESKTOP_BACKEND_ARGV[*]}"
  exit 0
fi

exec "${HERMES_DESKTOP_BACKEND_ARGV[@]}"
