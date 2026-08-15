#!/usr/bin/env bash
# Clone/pull 이후 한 번에: deps 안내, portable REAPER, 플러그인 빌드, 단위 테스트.
# 사용:
#   ./scripts/linux/bootstrap.sh
#   ./scripts/linux/bootstrap.sh --install-deps   # Debian/Ubuntu apt
#   ./scripts/linux/bootstrap.sh --start          # REAPER를 백그라운드로 띄우고 ping
#   ./scripts/linux/bootstrap.sh --e2e            # --start 후 e2e까지
set -euo pipefail
# shellcheck source=env.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

PYTHON="${PYTHON:-python3}"
INSTALL_DEPS=0
START_REAPER=0
RUN_E2E=0
SKIP_REAPER=0

for arg in "$@"; do
  case "$arg" in
    --install-deps) INSTALL_DEPS=1 ;;
    --start) START_REAPER=1 ;;
    --e2e) START_REAPER=1; RUN_E2E=1 ;;
    --no-reaper) SKIP_REAPER=1 ;;
    -h|--help)
      sed -n '2,10p' "$0"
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
    sudo apt-get update
    sudo apt-get install -y \
      build-essential cmake git curl python3 xvfb \
      libgtk-3-0 libasound2t64 libjack-jackd2-0 \
      || sudo apt-get install -y \
        build-essential cmake git curl python3 xvfb \
        libgtk-3-0 libasound2 libjack-jackd2-0
  else
    echo "--install-deps currently supports apt-get only." >&2
    exit 1
  fi
fi

missing=0
for cmd in cmake g++ git curl "$PYTHON"; do
  if ! need "$cmd"; then
    missing=1
  fi
done
if (( missing )); then
  echo "Install compiler toolchain, then re-run. On Ubuntu:" >&2
  echo "  ./scripts/linux/bootstrap.sh --install-deps" >&2
  exit 1
fi

if (( ! SKIP_REAPER )); then
  "$ROOT/scripts/linux/install-reaper.sh"
fi

echo "==> cmake ($BUILD_DIR)"
cmake -S "$ROOT" -B "$ROOT/$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$ROOT/$BUILD_DIR" -j"$(nproc)"

so="$ROOT/$BUILD_DIR/reaper_production_os.so"
if [[ ! -f "$so" ]]; then
  echo "Build did not produce $so" >&2
  exit 1
fi

if (( ! SKIP_REAPER )); then
  mkdir -p "$REAPER_RESOURCE_PATH/UserPlugins"
  cp -f "$so" "$REAPER_RESOURCE_PATH/UserPlugins/reaper_production_os.so"
  echo "Installed plugin → $REAPER_RESOURCE_PATH/UserPlugins/reaper_production_os.so"
fi

echo "==> unit tests"
ctest --test-dir "$ROOT/$BUILD_DIR" --output-on-failure
"$PYTHON" "$ROOT/tests/unit/test_agent.py"
"$PYTHON" "$ROOT/tests/unit/test_frontend_api.py"

if (( START_REAPER )); then
  if ! need xvfb-run; then
    echo "xvfb-run is required for --start on a headless host." >&2
    echo "  ./scripts/linux/bootstrap.sh --install-deps" >&2
    exit 1
  fi
  pid_file="$ROOT/tools/reaper.pid"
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
echo "Ready."
echo "  plugin: $so"
if (( ! SKIP_REAPER )); then
  echo "  REAPER: $REAPER_RESOURCE_PATH"
  echo "  start:  ./scripts/linux/run-reaper.sh"
  echo "  e2e:    ./scripts/linux/e2e.sh"
fi
echo "  agent:  python3 -m agent.server"
echo "  worker: agent worker start --name reaper-linux"
