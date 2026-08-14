"""CLI: python -m agent "Create a piano track." """

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "clients" / "cli"
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
if str(CLI) not in sys.path:
    sys.path.insert(0, str(CLI))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

from agent.loop import AgentError, ConversationAgent  # noqa: E402
from agent.providers import MockLlmProvider, OpenAICompatProvider  # noqa: E402


def _provider(use_llm: bool, use_mock: bool):
    if use_mock:
        return MockLlmProvider()
    if use_llm or os.environ.get("RPOS_LLM_API_KEY"):
        return OpenAICompatProvider()
    return None


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Send a natural-language utterance through the Production IR agent."
    )
    parser.add_argument("utterance", nargs="*", help="utterance; omit for a simple REPL")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=19847)
    parser.add_argument("--llm", action="store_true", help="use RPOS_LLM_* OpenAI-compatible provider")
    parser.add_argument("--mock", action="store_true", help="use canned Phase 7 Production IR fixtures")
    parsed = parser.parse_args(argv)

    wait_for_server(parsed.host, parsed.port, seconds=10)
    provider = _provider(parsed.llm, parsed.mock)

    with ReaperClient(parsed.host, parsed.port, timeout=25.0) as client:
        agent = ConversationAgent(client, provider=provider)
        if parsed.utterance:
            return _run(agent, " ".join(parsed.utterance))
        print("reaper-ai agent. Ctrl-C to exit.")
        while True:
            try:
                line = input("> ").strip()
            except (EOFError, KeyboardInterrupt):
                print()
                return 0
            if not line or line in {"quit", "exit"}:
                if line in {"quit", "exit"}:
                    return 0
                continue
            status = _run(agent, line)
            if status != 0:
                return status
    return 0


def _run(agent: ConversationAgent, utterance: str) -> int:
    try:
        result = agent.say(utterance)
    except AgentError as exc:
        json.dump({"success": False, "error": {"code": exc.code, "message": str(exc)}}, sys.stdout, indent=2)
        sys.stdout.write("\n")
        return 1
    json.dump({"success": True, **result}, sys.stdout, indent=2, ensure_ascii=False)
    sys.stdout.write("\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
