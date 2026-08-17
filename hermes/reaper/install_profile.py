"""Idempotent installer for the isolated Hermes `reaper` profile.

Never modifies ~/.hermes/config.yaml (default/personal profile).
Never runs `hermes profile use`.
Never touches Telegram gateway configuration.
"""

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANAGED_SOUL = ROOT / "hermes" / "reaper" / "SOUL.md"
MANAGED_MARKER = "# reaper-ai-managed"
USER_SOUL_MARKER = "# reaper-ai-user-soul"
MCP_BEGIN = "# BEGIN reaper-ai-managed-mcp"
MCP_END = "# END reaper-ai-managed-mcp"


def hermes_root() -> Path:
    return Path(os.environ.get("HERMES_ROOT", Path.home() / ".hermes"))


def profile_dir() -> Path:
    return hermes_root() / "profiles" / "reaper"


def default_config() -> Path:
    return hermes_root() / "config.yaml"


def run(cmd: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, check=False, capture_output=True, text=True)


def assert_default_untouched() -> None:
    cfg = default_config()
    if not cfg.exists():
        return
    text = cfg.read_text(encoding="utf-8")
    if MCP_BEGIN in text or "agent.mcp" in text:
        raise RuntimeError(
            f"Refusing to continue: default Hermes config {cfg} already contains "
            "reaper-ai MCP. The personal Telegram profile must stay isolated."
        )


def ensure_profile() -> Path:
    path = profile_dir()
    if path.is_dir() and (path / "config.yaml").exists():
        return path
    created = run(
        [
            "hermes",
            "profile",
            "create",
            "reaper",
            "--no-alias",
            "--no-skills",
            "--description",
            "REAPER AI Producer. Isolated from Telegram/Todoist/Obsidian.",
        ]
    )
    if created.returncode != 0:
        created = run(["hermes", "profile", "create", "reaper", "--no-alias", "--no-skills"])
    if created.returncode != 0:
        created = run(["hermes", "profile", "create", "reaper"])
    path.mkdir(parents=True, exist_ok=True)
    if not (path / "config.yaml").exists():
        (path / "config.yaml").write_text("# isolated reaper profile\n", encoding="utf-8")
    return path


def install_soul(path: Path) -> str:
    dest = path / "SOUL.md"
    source = MANAGED_SOUL.read_text(encoding="utf-8")
    if dest.exists():
        current = dest.read_text(encoding="utf-8")
        if USER_SOUL_MARKER in current.splitlines()[:5]:
            return "preserved"
        if MANAGED_MARKER in current.splitlines()[:5] or "REAPER ProjectSnapshot" in current:
            dest.write_text(source, encoding="utf-8")
            return "updated"
        dest.write_text(source, encoding="utf-8")
        return "replaced-default"
    dest.write_text(source, encoding="utf-8")
    return "created"


def install_env_example(path: Path) -> str:
    dest = path / ".env"
    example = ROOT / "hermes" / "reaper" / "env.example"
    shared = Path.home() / ".config" / "reaper-ai" / "reaper.env"
    shared.parent.mkdir(parents=True, exist_ok=True)
    if not shared.exists():
        shared.write_text(example.read_text(encoding="utf-8"), encoding="utf-8")
        try:
            os.chmod(shared, 0o600)
        except OSError:
            pass
    if dest.exists():
        return "preserved"
    dest.write_text(example.read_text(encoding="utf-8"), encoding="utf-8")
    try:
        os.chmod(dest, 0o600)
    except OSError:
        pass
    return "created"


def mcp_server_block(repo_root: Path, venv_python: str | None) -> str:
    python = venv_python or str(repo_root / ".venv" / "bin" / "python")
    if not Path(python).exists():
        python = shutil.which("python3") or "python3"
    return "\n".join(
        [
            f"{MCP_BEGIN}",
            "  reaper-ai:",
            f'    command: "{python}"',
            '    args: ["-m", "agent.mcp"]',
            f'    cwd: "{repo_root.as_posix()}"',
            "    env:",
            f'      PYTHONPATH: "{repo_root.as_posix()}"',
            "    timeout: 180",
            "    connect_timeout: 30",
            "    enabled: true",
            f"{MCP_END}",
        ]
    )


def upsert_mcp_block(text: str, block: str) -> str:
    if MCP_BEGIN in text and MCP_END in text:
        pre, rest = text.split(MCP_BEGIN, 1)
        _, post = rest.split(MCP_END, 1)
        return pre.rstrip() + "\n" + block + post
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if line.strip() == "mcp_servers:" or line.startswith("mcp_servers:"):
            if "{}" in line:
                lines[i] = "mcp_servers:"
                lines[i + 1 : i + 1] = block.splitlines()
                return "\n".join(lines).rstrip() + "\n"
            lines[i + 1 : i + 1] = block.splitlines()
            return "\n".join(lines).rstrip() + "\n"
    body = text.rstrip()
    prefix = (body + "\n\n") if body else ""
    return prefix + "mcp_servers:\n" + block + "\n"


def install_mcp(path: Path, repo_root: Path, venv_python: str | None) -> str:
    config = path / "config.yaml"
    current = config.read_text(encoding="utf-8") if config.exists() else ""
    updated = upsert_mcp_block(current, mcp_server_block(repo_root, venv_python))
    if updated == current:
        return "unchanged"
    config.write_text(updated, encoding="utf-8")
    return "updated"


def install_systemd_unit(repo_root: Path, enable: bool) -> str:
    template = ROOT / "hermes" / "reaper" / "hermes-reaper-desktop.service"
    dest_dir = Path.home() / ".config" / "systemd" / "user"
    dest_dir.mkdir(parents=True, exist_ok=True)
    dest = dest_dir / "hermes-reaper-desktop.service"
    text = template.read_text(encoding="utf-8")
    text = text.replace("__REAPER_AI_ROOT__", repo_root.as_posix())
    dest.write_text(text, encoding="utf-8")
    run(["systemctl", "--user", "daemon-reload"])
    if enable:
        run(["systemctl", "--user", "enable", "--now", "hermes-reaper-desktop.service"])
        return "enabled"
    return "installed"


def main() -> int:
    assert_default_untouched()
    repo_root = Path(os.environ.get("REAPER_AI_ROOT", str(ROOT))).resolve()
    path = ensure_profile()
    soul = install_soul(path)
    env = install_env_example(path)
    mcp = install_mcp(path, repo_root, os.environ.get("REAPER_AI_PYTHON"))
    print(f"reaper profile: {path}")
    print(f"SOUL.md: {soul}")
    print(f".env: {env}")
    print(f"MCP: {mcp}")
    print("default profile: untouched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
