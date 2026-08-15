# Shared paths for Linux bootstrap. Sourced, not executed.
# shellcheck shell=bash

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"

if [[ -z "${BUILD_DIR:-}" ]]; then
  BUILD_DIR=build
  if [[ -f "$ROOT/build/CMakeCache.txt" ]] && grep -Eqi "NMake|Visual Studio|MSVC" "$ROOT/build/CMakeCache.txt"; then
    BUILD_DIR=build-linux
  fi
fi

REAPER_RESOURCE_PATH="${REAPER_RESOURCE_PATH:-$ROOT/tools/reaper}"
export REAPER_RESOURCE_PATH

reaper_bin() {
  local candidates=(
    "$REAPER_RESOURCE_PATH/reaper"
    "$REAPER_RESOURCE_PATH/REAPER/reaper"
  )
  local c
  for c in "${candidates[@]}"; do
    if [[ -x "$c" ]]; then
      printf '%s\n' "$c"
      return 0
    fi
  done
  if command -v reaper >/dev/null 2>&1; then
    command -v reaper
    return 0
  fi
  return 1
}
