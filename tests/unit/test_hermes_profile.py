#!/usr/bin/env python3
"""Unit tests for isolated Hermes reaper-profile installer. No Hermes required."""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from hermes.reaper.install_profile import MCP_BEGIN, upsert_mcp_block  # noqa: E402


def fail(message: str) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    raise SystemExit(1)


def main() -> int:
    block = f"{MCP_BEGIN}\n  reaper-ai:\n    command: python3\n# END reaper-ai-managed-mcp"
    fresh = upsert_mcp_block("", block)
    if "mcp_servers:" not in fresh or "reaper-ai:" not in fresh:
        fail(f"fresh config\n{fresh}")

    existing = "model:\n  default: x\nmcp_servers:\n  other:\n    command: echo\n"
    merged = upsert_mcp_block(existing, block)
    if "other:" not in merged or "reaper-ai:" not in merged:
        fail(f"merge kept other MCP\n{merged}")

    updated = upsert_mcp_block(merged, block.replace("python3", "python3.12"))
    if "python3.12" not in updated or updated.count(MCP_BEGIN) != 1:
        fail(f"idempotent fence\n{updated}")

    print("PASS: Hermes reaper profile installer")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
