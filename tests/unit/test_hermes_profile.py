#!/usr/bin/env python3
"""Unit tests for isolated Hermes reaper-profile installer. No Hermes required."""

from __future__ import annotations

import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from hermes.reaper.install_profile import (  # noqa: E402
    MCP_BEGIN,
    count_reaper_ai_mcp_keys,
    mcp_server_block,
    upsert_mcp_block,
)


def fail(message: str) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str) -> None:
    if not cond:
        fail(message)


def main() -> int:
    block = f"{MCP_BEGIN}\n  reaper-ai:\n    command: python3\n# END reaper-ai-managed-mcp"
    fresh = upsert_mcp_block("", block)
    if "mcp_servers:" not in fresh or "reaper-ai:" not in fresh:
        fail(f"fresh config\n{fresh}")
    check(count_reaper_ai_mcp_keys(fresh) == 1, f"fresh duplicate keys\n{fresh}")

    existing = "model:\n  default: x\nmcp_servers:\n  other:\n    command: echo\n"
    merged = upsert_mcp_block(existing, block)
    if "other:" not in merged or "reaper-ai:" not in merged:
        fail(f"merge kept other MCP\n{merged}")
    check(count_reaper_ai_mcp_keys(merged) == 1, f"merged duplicate keys\n{merged}")

    updated = upsert_mcp_block(merged, block.replace("python3", "python3.12"))
    if "python3.12" not in updated or updated.count(MCP_BEGIN) != 1:
        fail(f"idempotent fence\n{updated}")
    check(count_reaper_ai_mcp_keys(updated) == 1, f"updated duplicate keys\n{updated}")

    duplicated = (
        "mcp_servers:\n"
        "  reaper-ai:\n"
        "    command: first\n"
        "    args: [\"-m\", \"agent.mcp\"]\n"
        f"{MCP_BEGIN}\n"
        "  reaper-ai:\n"
        "    command: second\n"
        "# END reaper-ai-managed-mcp\n"
        "  other:\n"
        "    command: echo\n"
    )
    cleaned = upsert_mcp_block(duplicated, block)
    check(count_reaper_ai_mcp_keys(cleaned) == 1, f"did not collapse duplicates\n{cleaned}")
    check(cleaned.count(MCP_BEGIN) == 1, f"duplicate fences remain\n{cleaned}")
    check("other:" in cleaned, f"lost user MCP server\n{cleaned}")
    check("command: first" not in cleaned, f"left unmanaged duplicate\n{cleaned}")
    twice = upsert_mcp_block(cleaned, block)
    check(count_reaper_ai_mcp_keys(twice) == 1, f"second upsert duplicated\n{twice}")
    check(twice.count(MCP_BEGIN) == 1, f"second upsert duplicated fences\n{twice}")

    saved_host = os.environ.get("REAPER_HOST")
    saved_port = os.environ.get("REAPER_PORT")
    os.environ["REAPER_HOST"] = "100.64.9.9"
    os.environ["REAPER_PORT"] = "19847"
    try:
        generated = mcp_server_block(ROOT, None)
    finally:
        if saved_host is None:
            os.environ.pop("REAPER_HOST", None)
        else:
            os.environ["REAPER_HOST"] = saved_host
        if saved_port is None:
            os.environ.pop("REAPER_PORT", None)
        else:
            os.environ["REAPER_PORT"] = saved_port
    check("PYTHONPATH:" in generated, f"missing PYTHONPATH\n{generated}")
    check("REAPER_HOST:" in generated, f"missing REAPER_HOST\n{generated}")
    check("REAPER_PORT:" in generated, f"missing REAPER_PORT\n{generated}")
    check("100.112.190.70" not in generated, f"hardcoded live host leaked into generator\n{generated}")
    check("100.64.9.9" in generated, f"did not use runtime REAPER_HOST\n{generated}")

    print("PASS: Hermes reaper profile installer")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
