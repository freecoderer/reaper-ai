#!/usr/bin/env bash
# Start portable REAPER on a virtual display (headless-safe).
set -euo pipefail
# shellcheck source=env.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

bin="$(reaper_bin)" || {
  echo "REAPER not found. Run scripts/linux/install-reaper.sh first." >&2
  exit 1
}

mkdir -p "$REAPER_RESOURCE_PATH/UserPlugins"
if [[ ! -f "$REAPER_RESOURCE_PATH/reaper.ini" ]]; then
  touch "$REAPER_RESOURCE_PATH/reaper.ini"
fi

if command -v xvfb-run >/dev/null 2>&1; then
  exec xvfb-run -a "$bin" "$@"
fi
exec "$bin" "$@"
