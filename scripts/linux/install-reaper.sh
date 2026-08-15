#!/usr/bin/env bash
# Download official Linux REAPER into tools/reaper (portable, gitignored).
set -euo pipefail
# shellcheck source=env.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

REAPER_VERSION="${REAPER_VERSION:-7.78}"
REAPER_TAG="${REAPER_VERSION//./}"
ARCH="${REAPER_ARCH:-x86_64}"
URL="${REAPER_TARBALL_URL:-https://www.reaper.fm/files/7.x/reaper${REAPER_TAG}_linux_${ARCH}.tar.xz}"
TARBALL="$ROOT/tools/reaper-${REAPER_TAG}_linux_${ARCH}.tar.xz"
STAGE="$ROOT/tools/.reaper-extract"

mkdir -p "$ROOT/tools"

if [[ -x "$REAPER_RESOURCE_PATH/reaper" ]]; then
  echo "REAPER already at $REAPER_RESOURCE_PATH/reaper"
  exit 0
fi

if [[ ! -f "$TARBALL" ]]; then
  echo "Downloading $URL"
  curl -fL --retry 3 -o "$TARBALL" "$URL"
fi

rm -rf "$STAGE"
mkdir -p "$STAGE"
tar -C "$STAGE" -xf "$TARBALL"

# Official layout: reaper_linux_<arch>/REAPER/reaper
src=""
if [[ -x "$STAGE/reaper_linux_${ARCH}/REAPER/reaper" ]]; then
  src="$STAGE/reaper_linux_${ARCH}/REAPER"
else
  src="$(find "$STAGE" -type f -name reaper -perm -111 | head -n 1 || true)"
  if [[ -n "$src" ]]; then
    src="$(dirname "$src")"
  fi
fi
if [[ -z "$src" || ! -x "$src/reaper" ]]; then
  echo "Could not find reaper binary in tarball." >&2
  exit 1
fi

mkdir -p "$REAPER_RESOURCE_PATH"
cp -a "$src/." "$REAPER_RESOURCE_PATH/"
touch "$REAPER_RESOURCE_PATH/reaper.ini"
mkdir -p "$REAPER_RESOURCE_PATH/UserPlugins"
rm -rf "$STAGE"

if [[ -n "${REAPER_LICENSE_FILE:-}" && -f "$REAPER_LICENSE_FILE" ]]; then
  cp "$REAPER_LICENSE_FILE" "$REAPER_RESOURCE_PATH/reaper-license.rk"
  echo "Installed license from $REAPER_LICENSE_FILE"
fi

echo "Portable REAPER ready: $REAPER_RESOURCE_PATH/reaper"
echo "License: copy reaper-license.rk into that folder, or set REAPER_LICENSE_FILE."
