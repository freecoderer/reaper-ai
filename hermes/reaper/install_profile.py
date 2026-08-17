"""Idempotent installer for the isolated Hermes `reaper` profile.

Never modifies ~/.hermes/config.yaml (default/personal profile).
Never runs `hermes profile use`.
Never touches Telegram gateway configuration.
"""

from __future__ import annotations

import os
import re
import secrets
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANAGED_SOUL = ROOT / "hermes" / "reaper" / "SOUL.md"
MANAGED_MARKER = "# reaper-ai-managed"
USER_SOUL_MARKER = "# reaper-ai-user-soul"
MCP_BEGIN = "# BEGIN reaper-ai-managed-mcp"
MCP_END = "# END reaper-ai-managed-mcp"
ENV_KEY_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
DASHBOARD_AUTH_KEYS = (
    "HERMES_DASHBOARD_BASIC_AUTH_USERNAME",
    "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD",
    "HERMES_DASHBOARD_BASIC_AUTH_SECRET",
)
PROFILE_ENV_HEADER = (
    "# Isolated Hermes reaper profile.\n"
    "# Dashboard Basic Auth is stored here.\n"
    "# Connectivity (REAPER_HOST, HERMES_SERVE_*) belongs in "
    "~/.config/reaper-ai/reaper.env\n"
)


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


def _chmod_private(path: Path) -> None:
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass


def parse_env_key(line: str) -> str | None:
    raw = line.strip()
    if not raw or raw.startswith("#"):
        return None
    if raw.startswith("export "):
        raw = raw[7:].strip()
    if "=" not in raw:
        return None
    key = raw.split("=", 1)[0].strip()
    if ENV_KEY_RE.fullmatch(key):
        return key
    return None


def parse_env_value(line: str) -> str:
    raw = line.strip()
    if raw.startswith("export "):
        raw = raw[7:].strip()
    value = raw.split("=", 1)[1].strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in {'"', "'"}:
        return value[1:-1]
    if " #" in value and not value.startswith(('"', "'")):
        value = value.split(" #", 1)[0].rstrip()
    return value


def env_key_count(text: str, key: str) -> int:
    return sum(1 for line in text.splitlines() if parse_env_key(line) == key)


def nonempty_env_values(text: str, keys: tuple[str, ...]) -> dict[str, str]:
    found: dict[str, str] = {}
    wanted = set(keys)
    for line in text.splitlines():
        key = parse_env_key(line)
        if key in wanted:
            value = parse_env_value(line)
            if value:
                found[key] = value
    return found


def strip_empty_keys(text: str, keys: tuple[str, ...]) -> str:
    wanted = set(keys)
    lines: list[str] = []
    for line in text.splitlines():
        key = parse_env_key(line)
        if key in wanted and not parse_env_value(line):
            continue
        lines.append(line)
    if not lines:
        return ""
    result = "\n".join(lines)
    if text.endswith("\n"):
        result += "\n"
    return result


def upsert_env_keys(text: str, values: dict[str, str]) -> str:
    """Rewrite so each managed key exists at most once, preserving file order."""
    seen: set[str] = set()
    lines: list[str] = []
    for line in text.splitlines():
        key = parse_env_key(line)
        if key in values:
            if key in seen:
                continue
            lines.append(f"{key}={values[key]}")
            seen.add(key)
            continue
        lines.append(line)
    missing = [key for key in values if key not in seen]
    if missing:
        if lines and lines[-1].strip():
            lines.append("")
        if not any("generated by reaper-ai" in line for line in lines):
            lines.append("# generated by reaper-ai — do not commit")
        for key in missing:
            lines.append(f"{key}={values[key]}")
    result = "\n".join(lines)
    if result and not result.endswith("\n"):
        result += "\n"
    return result


def ensure_dashboard_auth(profile_env: Path, connectivity_env: Path | None = None) -> str:
    """Idempotently write dashboard auth keys once. Never regenerate existing secrets."""
    text = profile_env.read_text(encoding="utf-8") if profile_env.exists() else ""
    existing = nonempty_env_values(text, DASHBOARD_AUTH_KEYS)
    if connectivity_env is not None and connectivity_env.exists():
        fallback = nonempty_env_values(
            connectivity_env.read_text(encoding="utf-8"), DASHBOARD_AUTH_KEYS
        )
        for key, value in fallback.items():
            existing.setdefault(key, value)
    generated_new = False
    values = {
        "HERMES_DASHBOARD_BASIC_AUTH_USERNAME": existing.get(
            "HERMES_DASHBOARD_BASIC_AUTH_USERNAME", "reaper"
        ),
        "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD": existing.get(
            "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD", ""
        ),
        "HERMES_DASHBOARD_BASIC_AUTH_SECRET": existing.get(
            "HERMES_DASHBOARD_BASIC_AUTH_SECRET", ""
        ),
    }
    if not values["HERMES_DASHBOARD_BASIC_AUTH_PASSWORD"]:
        values["HERMES_DASHBOARD_BASIC_AUTH_PASSWORD"] = secrets.token_urlsafe(24)
        generated_new = True
    if not values["HERMES_DASHBOARD_BASIC_AUTH_SECRET"]:
        values["HERMES_DASHBOARD_BASIC_AUTH_SECRET"] = secrets.token_urlsafe(32)
        generated_new = True
    updated = upsert_env_keys(text or PROFILE_ENV_HEADER, values)
    profile_env.parent.mkdir(parents=True, exist_ok=True)
    if updated != text:
        profile_env.write_text(updated, encoding="utf-8")
        _chmod_private(profile_env)
        if generated_new:
            print(f"Wrote Desktop Basic Auth credentials to {profile_env}")
            return "created"
        return "deduped"
    return "preserved"


def _write_connectivity_env(shared: Path, example: Path) -> str:
    shared.parent.mkdir(parents=True, exist_ok=True)
    if not shared.exists():
        shared.write_text(example.read_text(encoding="utf-8"), encoding="utf-8")
        _chmod_private(shared)
        return "created"
    original = shared.read_text(encoding="utf-8")
    cleaned = strip_empty_keys(original, DASHBOARD_AUTH_KEYS)
    if cleaned != original:
        shared.write_text(cleaned, encoding="utf-8")
        _chmod_private(shared)
        return "cleaned"
    return "preserved"


def install_env_example(path: Path) -> str:
    example = ROOT / "hermes" / "reaper" / "env.example"
    shared = Path.home() / ".config" / "reaper-ai" / "reaper.env"
    shared_status = _write_connectivity_env(shared, example)
    dest = path / ".env"
    if dest.exists():
        profile_status = "preserved"
    else:
        dest.write_text(PROFILE_ENV_HEADER, encoding="utf-8")
        _chmod_private(dest)
        profile_status = "created"
    auth_status = ensure_dashboard_auth(dest, shared)
    return f"profile={profile_status}/{auth_status} connectivity={shared_status}"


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
