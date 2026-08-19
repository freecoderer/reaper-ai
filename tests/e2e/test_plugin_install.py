#!/usr/bin/env python3
"""Allowlisted plugin install on the REAPER host. No web search, no FX-browser clicks."""

from __future__ import annotations

import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

FIXTURE = ROOT / "tests" / "fixtures" / "plugins" / "allowlist_passthrough.jsfx"
EXAMPLE = ROOT / "config" / "plugin-allowlist.example.json"


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def require(response: dict, label: str) -> dict:
    if not response.get("success"):
        fail(f"{label} failed", response)
    return response["result"]


def main() -> int:
    if not wait_for_server():
        fail("REAPER production OS is not listening on 127.0.0.1:19847")
    with ReaperClient() as client:
        ping = require(client.request("ping", None), "ping")
        if ping.get("version") != "0.19.0":
            fail("extension version should be 0.19.0", ping)
        resource = ping.get("resourcePath")
        if not isinstance(resource, str) or not Path(resource).is_dir():
            print("SKIP: plugin install e2e writes the REAPER resource path; run it on the Windows host.")
            return 0
        if not FIXTURE.is_file():
            fail("missing fixture", str(FIXTURE))

        listed = require(client.request("get_plugin_allowlist", None), "list allowlist")
        inbox = Path(listed["inboxDir"])
        allowlist_path = Path(listed["allowlistPath"])
        inbox.mkdir(parents=True, exist_ok=True)
        shutil.copy2(EXAMPLE, allowlist_path)
        shutil.copy2(FIXTURE, inbox / "allowlist_passthrough.jsfx")

        listed = require(client.request("get_plugin_allowlist", None), "list after staging")
        ids = {row.get("id") for row in listed.get("plugins") or []}
        if "allowlist_passthrough" not in ids:
            fail("staged allowlist should include allowlist_passthrough", listed)

        dry = require(
            client.request("install_plugin", {"id": "allowlist_passthrough", "dryRun": True}),
            "install dryRun",
        )
        if dry.get("copied") is True:
            fail("dryRun must not copy", dry)

        bad_url = client.request(
            "install_plugin",
            {"id": "allowlist_passthrough", "url": "https://example.com/a.jsfx"},
        )
        if bad_url.get("success"):
            fail("Command IR url must be rejected", bad_url)

        installed = require(
            client.request("install_plugin", {"id": "allowlist_passthrough"}),
            "install",
        )
        dest = Path(installed["destPath"])
        if not dest.is_file():
            fail("destination JSFX missing", installed)
        if installed.get("undoable") is not False:
            fail("install is not REAPER-undoable", installed)

        plugins = require(client.request("get_installed_plugins", {"query": "allowlist_passthrough", "limit": 32}), "registry")
        rows = plugins.get("plugins") or plugins.get("items") or []
        visible = installed.get("visible") is True or any(
            "allowlist_passthrough" in str(row.get("name") or "") or "allowlist_passthrough" in str(row.get("ident") or "")
            for row in rows
        )
        if not visible and not installed.get("needsRestart"):
            fail("plugin must be visible or honestly need a restart", {"install": installed, "registry": plugins})

    print("PASS: allowlisted plugin install (inbox copy + rescan, no web search)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
