#!/usr/bin/env bash
# Run the OS-agnostic e2e suite against localhost:19847.
set -euo pipefail
# shellcheck source=env.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"

PYTHON="${PYTHON:-python3}"
host="${RPOS_REAPER_HOST:-127.0.0.1}"
port="${RPOS_REAPER_PORT:-19847}"

wait_for_port() {
  local deadline=$((SECONDS + 30))
  while (( SECONDS < deadline )); do
    if "$PYTHON" - "$host" "$port" <<'PY'
import socket, sys
host, port = sys.argv[1], int(sys.argv[2])
try:
    with socket.create_connection((host, port), timeout=1):
        sys.exit(0)
except OSError:
    sys.exit(1)
PY
    then
      return 0
    fi
    sleep 0.5
  done
  echo "REAPER IPC not listening on $host:$port" >&2
  echo "Start it with: scripts/linux/run-reaper.sh" >&2
  return 1
}

wait_for_port

# Headless xvfb often has no audio device; structural first-sound still runs.
export REAPER_AI_SKIP_AUDIBLE="${REAPER_AI_SKIP_AUDIBLE:-1}"

tests=(
  tests/e2e/test_create_track_undo.py
  tests/e2e/test_track_ops.py
  tests/e2e/test_inspector.py
  tests/e2e/test_midi.py
  tests/e2e/test_transactions.py
  tests/e2e/test_music.py
  tests/e2e/test_midi_part.py
  tests/e2e/test_authoring.py
  tests/e2e/test_targets.py
  tests/e2e/test_macros.py
  tests/e2e/test_advisor.py
  tests/e2e/test_apply_advice.py
  tests/e2e/test_versions.py
  tests/e2e/test_nl.py
  tests/e2e/test_analysis.py
  tests/e2e/test_accompaniment.py
  tests/e2e/test_arrangement.py
  tests/e2e/test_frontend.py
  tests/e2e/test_mixing.py
  tests/e2e/test_fx.py
  tests/e2e/test_sound_design.py
  tests/e2e/test_automation.py
  tests/e2e/test_snapshot.py
  tests/e2e/test_mcp.py
  tests/e2e/test_prototype_melody.py
  tests/e2e/test_mix_analysis.py
  tests/e2e/test_mastering.py
  tests/e2e/test_dsp_graph.py
  tests/e2e/test_generated_fx.py
  tests/e2e/test_reactive_fx.py
  tests/e2e/test_workflow.py
  tests/e2e/test_reliability.py
  tests/e2e/test_plugin_install.py
)

failed=0
for test in "${tests[@]}"; do
  echo "==> $test"
  if ! "$PYTHON" "$test"; then
    failed=1
  fi
done
if (( failed )); then
  exit 1
fi
echo "All e2e tests passed."
