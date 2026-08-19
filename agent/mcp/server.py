"""stdio MCP server: Hermes adapter over existing Command IR.

Transport is the official MCP Python SDK stdio layer: one newline-delimited
JSON-RPC object per stdin/stdout line. This process never talks to raw
REAPER APIs. Tool bodies stay in tools_read / tools_write / reaper_client.
"""

from __future__ import annotations

import logging
import sys
from typing import Any

from agent.mcp.reaper_client import ReaperConfigError, request
from agent.mcp.tools_read import READ_TOOLS, call_read
from agent.mcp.tools_write import WRITE_TOOLS, call_write

SERVER_VERSION = "0.24.0"
READ_NAMES = {tool["name"] for tool in READ_TOOLS}
WRITE_NAMES = {tool["name"] for tool in WRITE_TOOLS}
INSTRUCTIONS = (
    "REAPER production tools. Read ProjectSnapshot before edits. "
    "Read-only tools must never mutate. Action tools compile through "
    "existing Command IR. apply_project_settings changes tempo only. "
    "create_accompaniment is source-conditioned drums/bass, not general MIDI. "
    "create_midi_part is source-free dream_pop role parts. "
    "First-sound conversational melody uses melody_create / melody_simplify / "
    "melody_replace_range. 'create a melody' without dream pop calls melody_create, "
    "not create_accompaniment. update_section renames/resizes sections. "
    "Range fields: startBar+endBar, lastBars, useSelection, sectionName/sectionType. "
    "resolve_target maps '두 번째 asdf' / 'chorus guitar' / 'last synth' to trackId; "
    "ask when ambiguous. resolve_musical_context labels FACT/INFERENCE/DEFAULT. "
    "For diagnosis ('analyze this project', 'what key is this?', chorus weak, "
    "production problems, producer/mix review) call advise_project. It is read-only "
    "and returns FACT/INFERENCE/SUGGESTION; do not apply suggestions unless the user "
    "explicitly asks, then call apply_advice with the suggestion plan (or question). "
    "apply_advice reports before/after snapshot diffs; one undo restores. "
    "Named mix versions: capture_project_version, list_project_versions, "
    "diff_project_versions, restore_project_version (tempo/volume/pan only; not Git). "
    "For an 8-bar dream pop verse/chorus call apply_production_plan "
    "(macro dream_pop_verse / dream_pop_chorus); do not chain create_section + "
    "create_midi_part + apply_sound + apply_mix. One user write is one undo. "
    "If a capability is missing, return the gap; never use REAPER GUI fallback."
)

log = logging.getLogger("agent.mcp")


def all_tools() -> list[dict[str, Any]]:
    return [*READ_TOOLS, *WRITE_TOOLS]


def dispatch_tool(name: str, arguments: dict[str, Any] | None) -> dict[str, Any]:
    arguments = arguments or {}
    if name in READ_NAMES:
        return call_read(name, arguments, request)
    if name in WRITE_NAMES:
        return call_write(name, arguments, request)
    raise RuntimeError(f"Unknown tool: {name}")


def create_server():
    """Build the official MCP Server. Tool handlers call dispatch_tool only."""
    import mcp.types as types
    from mcp.server.lowlevel import Server

    app = Server("reaper-ai", version=SERVER_VERSION, instructions=INSTRUCTIONS)

    @app.list_tools()
    async def list_tools() -> list[types.Tool]:
        return [
            types.Tool(
                name=str(spec["name"]),
                description=str(spec.get("description") or ""),
                inputSchema=spec.get("inputSchema") or {"type": "object"},
            )
            for spec in all_tools()
        ]

    @app.call_tool()
    async def call_tool(name: str, arguments: dict[str, Any]) -> Any:
        try:
            return dispatch_tool(name, arguments)
        except (ReaperConfigError, Exception) as exc:
            return types.CallToolResult(
                content=[types.TextContent(type="text", text=str(exc))],
                isError=True,
            )

    return app


async def run_stdio() -> None:
    from mcp.server.stdio import stdio_server

    app = create_server()
    async with stdio_server() as streams:
        await app.run(streams[0], streams[1], app.create_initialization_options())


def _configure_stdio_logging() -> None:
    """MCP stdio uses stdout as the wire. Logs must go to stderr only."""
    logging.basicConfig(
        level=logging.WARNING,
        stream=sys.stderr,
        format="%(levelname)s %(name)s: %(message)s",
        force=True,
    )


def main() -> int:
    _configure_stdio_logging()
    try:
        import anyio
    except ImportError as exc:
        print(
            "agent.mcp requires the official MCP Python SDK "
            "(pip install -r requirements.txt).",
            file=sys.stderr,
        )
        print(str(exc), file=sys.stderr)
        return 1
    anyio.run(run_stdio)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
