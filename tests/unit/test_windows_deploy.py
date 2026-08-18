#!/usr/bin/env python3
"""Static checks for Windows endpoint deploy.ps1. No REAPER or MSVC required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "windows" / "deploy.ps1"
VERSION_H = ROOT / "src" / "utility" / "version.h"


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(payload if isinstance(payload, str) else json.dumps(payload, indent=2), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def main() -> int:
    check(SCRIPT.is_file(), "scripts/windows/deploy.ps1 must exist")
    text = SCRIPT.read_text(encoding="utf-8")
    header = VERSION_H.read_text(encoding="utf-8")

    check("kExtensionVersion" in text, "must read expected version from version.h")
    check("127.0.0.1" in text, "Command IR must stay on localhost")
    check("19847" in text, "default Command IR port")
    check("tailscale funnel" not in text.lower(), "must not enable Funnel")
    check("hermes profile use" not in text, "must not switch the default Hermes profile")
    check("hermes-gateway" not in text, "must not touch the Telegram gateway")
    check("0.0.0.0" not in text, "must not bind 0.0.0.0")
    check("execute_raw_reaper_api" not in text, "must not invent a second REAPER API stack")
    check("Stop-Process" in text, "must be able to close REAPER when asked")
    check("QuitReaper" in text, "killing REAPER must be an explicit switch")
    check("-not $QuitReaper" in text or "if (-not $QuitReaper)" in text, "running REAPER must abort without -QuitReaper")
    check("[switch]$Pull" in text, "git pull must be opt-in")
    check("SKIPPED" in text and "-Pull" in text, "default path should skip git pull")
    check("git pull --ff-only" in text, "-Pull must be fast-forward only")
    check("NMake Makefiles" in text, "must use the documented Windows CMake generator")
    check("cmake --build build" in text, "must build the C++ plugin")
    check("NOT TOUCHED" in text, "must leave Tailscale/Hermes/Telegram alone")
    check("win_deploy_ping" in text, "must ping Command IR after install")
    check("reaper_production_os.dll" in text, "must install the Windows plugin DLL")
    check("UserPlugins" in text, "install path is REAPER UserPlugins")

    check("kExtensionVersion" in header, "version.h still defines kExtensionVersion")
    check("tailscale serve" not in text, "plugin deploy must not reconfigure Tailscale Serve")
    check("netsh" not in text, "plugin deploy must not change portproxy")
    check("New-NetFirewallRule" not in text, "plugin deploy must not change the firewall")

    readme = (ROOT / "README.md").read_text(encoding="utf-8")
    check("scripts\\windows\\deploy.ps1" in readme or "scripts/windows/deploy.ps1" in readme, "README must mention Windows deploy")

    docs = (ROOT / "docs" / "linux-hermes-deployment.md").read_text(encoding="utf-8")
    check("deploy.ps1" in docs, "linux-hermes-deployment.md must mention Windows deploy.ps1")
    check("deploy.sh" in docs, "Linux deploy.sh remains the Hermes path")

    print("PASS: Windows endpoint deploy script")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
