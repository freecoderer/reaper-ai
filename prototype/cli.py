"""Canonical dogfood CLI: python -m prototype \"Create a sparse...\" """

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "clients" / "cli"
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
if str(CLI) not in sys.path:
    sys.path.insert(0, str(CLI))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

from prototype.engine import PrototypeError, run_prototype  # noqa: E402
from prototype.parse import match_prototype_utterance  # noqa: E402
from prototype.session import log_path  # noqa: E402


def _print(message: str) -> None:
    print(message, flush=True)


def _run_one(client: ReaperClient, utterance: str, play: bool) -> int:
    def request_fn(command_type: str, parameters: dict[str, Any] | None = None) -> dict[str, Any]:
        return client.request(command_type, parameters)

    try:
        result = run_prototype(utterance, request_fn, progress=_print, play=play)
    except PrototypeError as exc:
        _print(f"FAILED ({exc.layer}): {exc}")
        _print(f"Log: {log_path()}")
        if os.environ.get("REAPER_AI_PROTOTYPE_DEBUG") and exc.payload is not None:
            print(json.dumps(exc.payload, indent=2, ensure_ascii=False), flush=True)
        return 1
    _print(
        f"Track '{result.get('trackName')}' / {result.get('noteCount')} notes / "
        f"{result.get('instrument')} / {result.get('tempoBpm')} BPM"
    )
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="First audible melody prototype for REAPER.")
    parser.add_argument("utterance", nargs="*", help="natural language; omit for a REPL")
    parser.add_argument("--host", default=os.environ.get("REAPER_HOST") or "127.0.0.1")
    parser.add_argument("--port", type=int, default=int(os.environ.get("REAPER_PORT") or 19847))
    parser.add_argument("--no-play", action="store_true", help="write MIDI/instrument but do not press Play")
    parsed = parser.parse_args(argv)

    try:
        wait_for_server(parsed.host, parsed.port, seconds=10)
    except Exception as exc:  # noqa: BLE001
        _print(f"FAILED (ipc): REAPER is not listening on {parsed.host}:{parsed.port} ({exc})")
        _print("Start REAPER with the production OS extension loaded, then retry.")
        return 1

    play = not parsed.no_play
    with ReaperClient(parsed.host, parsed.port, timeout=30.0) as client:
        if parsed.utterance:
            return _run_one(client, " ".join(parsed.utterance), play)
        _print("reaper-ai first-sound prototype. Type a musical request. quit to exit.")
        _print("Log: " + str(log_path()))
        while True:
            try:
                line = input("> ").strip()
            except (EOFError, KeyboardInterrupt):
                _print("")
                return 0
            if not line or line in {"quit", "exit"}:
                return 0
            if match_prototype_utterance(line) is None:
                _print("I only handle create / simplify / rewrite-tail for this prototype.")
                continue
            status = _run_one(client, line, play)
            if status != 0:
                return status
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
