#!/usr/bin/env python3
"""Regression tests for Linux Hermes Desktop deployment compatibility.

No real Hermes, systemd, or Tailscale required. Bash tests run when bash is
available (required on POSIX).
"""

from __future__ import annotations

import os
import shutil
import stat
import subprocess
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from hermes.reaper.install_profile import (  # noqa: E402
    DASHBOARD_AUTH_KEYS,
    count_reaper_ai_mcp_keys,
    ensure_dashboard_auth,
    env_key_count,
    install_env_example,
    install_mcp,
    main as install_main,
    nonempty_env_values,
    profile_dir,
    upsert_env_keys,
)

SERVE_SCRIPT = ROOT / "scripts" / "linux" / "hermes-reaper-serve.sh"
COMMON_SH = ROOT / "scripts" / "linux" / "common.sh"
BOOTSTRAP_SH = ROOT / "scripts" / "linux" / "bootstrap.sh"
UNIT_FILE = ROOT / "hermes" / "reaper" / "hermes-reaper-desktop.service"
ENV_EXAMPLE = ROOT / "hermes" / "reaper" / "env.example"
HELPER_SCRIPTS = ("common.sh", "env.sh")


def fail(message: str) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str) -> None:
    if not cond:
        fail(message)


def find_bash() -> str | None:
    for candidate in (
        Path(r"C:\Program Files\Git\bin\bash.exe"),
        Path(r"C:\Program Files\Git\usr\bin\bash.exe"),
        Path(r"C:\Program Files (x86)\Git\bin\bash.exe"),
    ):
        if candidate.exists():
            return str(candidate)
    found = shutil.which("bash")
    if not found:
        return None
    lowered = found.replace("\\", "/").lower()
    if "windowsapps" in lowered or "system32" in lowered:
        return None
    return found


BASH = find_bash()


def require_bash() -> str:
    if BASH:
        return BASH
    if os.name == "posix":
        fail("bash is required on POSIX for Linux deploy tests")
    print("SKIP: bash not available for wrapper command-shape tests")
    return ""


def posix_path(path: Path) -> str:
    text = path.resolve().as_posix()
    if os.name == "nt" and len(text) >= 2 and text[1] == ":":
        return f"/{text[0].lower()}{text[2:]}"
    return text


@contextmanager
def isolated_home(tmp: Path):
    home = tmp / "home"
    home.mkdir(parents=True, exist_ok=True)
    keys = (
        "HOME",
        "USERPROFILE",
        "HERMES_ROOT",
        "REAPER_HOST",
        "REAPER_PORT",
        "REAPER_AI_ROOT",
        "REAPER_AI_PYTHON",
    )
    old = {key: os.environ.get(key) for key in keys}
    os.environ["HOME"] = str(home)
    os.environ["USERPROFILE"] = str(home)
    os.environ["HERMES_ROOT"] = str(home / ".hermes")
    os.environ.pop("REAPER_HOST", None)
    os.environ.pop("REAPER_PORT", None)
    try:
        yield home
    finally:
        for key, value in old.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value


def write_executable(path: Path, body: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(body.replace("\r\n", "\n"), encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IEXEC | stat.S_IXGRP | stat.S_IXOTH)


def fake_hermes_serve() -> str:
    return r"""#!/usr/bin/env bash
set -euo pipefail
if [[ "${1:-}" == "--version" || "${1:-}" == "version" ]]; then
  echo "Hermes Agent v1.2.3"
  exit 0
fi
if [[ "${1:-}" == "serve" ]]; then
  echo "usage: hermes serve --host HOST --port PORT --isolated --no-open"
  exit 0
fi
if [[ "${1:-}" == "-p" && "${3:-}" == "serve" ]]; then
  echo "usage: hermes serve --host HOST --port PORT --isolated --no-open"
  exit 0
fi
if [[ "${1:-}" == "dashboard" ]]; then
  echo "invalid choice: 'dashboard'" >&2
  exit 2
fi
if [[ "${1:-}" == "-p" && "${3:-}" == "dashboard" ]]; then
  echo "invalid choice: 'dashboard'" >&2
  exit 2
fi
echo "unexpected hermes args: $*" >&2
exit 1
"""


def fake_hermes_v017() -> str:
    return r"""#!/usr/bin/env bash
set -euo pipefail
if [[ "${1:-}" == "--version" || "${1:-}" == "version" ]]; then
  echo "Hermes Agent v0.17.0 (2026.6.19)"
  exit 0
fi
if [[ "${1:-}" == "serve" ]]; then
  echo "invalid choice: 'serve'" >&2
  exit 2
fi
if [[ "${1:-}" == "-p" && "${3:-}" == "serve" ]]; then
  echo "invalid choice: 'serve'" >&2
  exit 2
fi
if [[ "${1:-}" == "dashboard" ]]; then
  echo "usage: hermes dashboard --host --port --no-open --isolated --stop --status"
  exit 0
fi
if [[ "${1:-}" == "-p" && "${3:-}" == "dashboard" ]]; then
  echo "usage: hermes dashboard --host --port --no-open --isolated --stop --status"
  exit 0
fi
echo "unexpected hermes args: $*" >&2
exit 1
"""


def write_profile_auth(home: Path, password: str = "unit-test-password-value") -> Path:
    profile_env = home / ".hermes" / "profiles" / "reaper" / ".env"
    profile_env.parent.mkdir(parents=True, exist_ok=True)
    profile_env.write_text(
        "\n".join(
            [
                "HERMES_DASHBOARD_BASIC_AUTH_USERNAME=reaper",
                f"HERMES_DASHBOARD_BASIC_AUTH_PASSWORD={password}",
                "HERMES_DASHBOARD_BASIC_AUTH_SECRET=unit-test-secret-value",
                "",
            ]
        ),
        encoding="utf-8",
    )
    return profile_env


def write_connectivity_env(
    home: Path,
    host: str = "100.64.1.2",
    empty_auth: bool = True,
) -> Path:
    path = home / ".config" / "reaper-ai" / "reaper.env"
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        f"REAPER_HOST={host}",
        "REAPER_PORT=19847",
        f"HERMES_SERVE_HOST={host}",
        "HERMES_SERVE_PORT=9119",
    ]
    if empty_auth:
        lines.extend(
            [
                "HERMES_DASHBOARD_BASIC_AUTH_USERNAME=reaper",
                "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD=",
                "HERMES_DASHBOARD_BASIC_AUTH_SECRET=",
            ]
        )
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def run_wrapper(home: Path, hermes_body: str) -> subprocess.CompletedProcess[str]:
    bash = require_bash()
    if not bash:
        raise RuntimeError("skip")
    write_executable(home / ".local" / "bin" / "hermes", hermes_body)
    write_profile_auth(home)
    write_connectivity_env(home)
    env = os.environ.copy()
    env.update(
        {
            "HOME": posix_path(home),
            "USERPROFILE": str(home),
            "HERMES_REAPER_PRINT_COMMAND": "1",
            "REAPER_AI_SKIP_ROOT_ENV": "1",
            "PATH": posix_path(home / ".local" / "bin") + os.pathsep + env.get("PATH", ""),
        }
    )
    env.pop("HERMES_DASHBOARD_BASIC_AUTH_USERNAME", None)
    env.pop("HERMES_DASHBOARD_BASIC_AUTH_PASSWORD", None)
    env.pop("HERMES_DASHBOARD_BASIC_AUTH_SECRET", None)
    # Simulate systemd applying empty connectivity-file auth last, then the wrapper reloads.
    env["HERMES_DASHBOARD_BASIC_AUTH_USERNAME"] = ""
    env["HERMES_DASHBOARD_BASIC_AUTH_PASSWORD"] = ""
    env["HERMES_DASHBOARD_BASIC_AUTH_SECRET"] = ""
    return subprocess.run(
        [bash, posix_path(SERVE_SCRIPT)],
        check=False,
        capture_output=True,
        text=True,
        env=env,
    )


def test_env_example_has_no_auth_assignments() -> None:
    for line in ENV_EXAMPLE.read_text(encoding="utf-8").splitlines():
        stripped = line.strip()
        if stripped.startswith("#") or not stripped:
            continue
        for key in DASHBOARD_AUTH_KEYS:
            check(
                not stripped.startswith(key + "="),
                f"connectivity env.example must not assign {key}",
            )


def test_systemd_environmentfile_order() -> None:
    text = UNIT_FILE.read_text(encoding="utf-8")
    conn = text.find("EnvironmentFile=-%h/.config/reaper-ai/reaper.env")
    prof = text.find("EnvironmentFile=-%h/.hermes/profiles/reaper/.env")
    check(conn != -1, "systemd unit missing connectivity EnvironmentFile")
    check(prof != -1, "systemd unit missing profile EnvironmentFile")
    check(conn < prof, "profile EnvironmentFile must come after connectivity so auth wins")
    check("0.0.0.0" not in text, "systemd unit must not bind 0.0.0.0")
    check("--insecure" not in text, "systemd unit must not pass --insecure")


def test_bootstrap_does_not_chmod_helpers() -> None:
    text = BOOTSTRAP_SH.read_text(encoding="utf-8")
    check(
        "chmod +x" not in text,
        "bootstrap.sh must not chmod git-tracked Linux scripts",
    )
    check(
        'scripts/linux/"*.sh' not in text and "scripts/linux/*.sh" not in text.replace(" ", ""),
        "bootstrap.sh must not glob-chmod scripts/linux/*.sh",
    )


def test_bootstrap_does_not_touch_telegram() -> None:
    text = BOOTSTRAP_SH.read_text(encoding="utf-8")
    deploy = (ROOT / "scripts" / "linux" / "deploy.sh").read_text(encoding="utf-8")
    for blob in (text, deploy):
        check("hermes-gateway" not in blob or "NOT TOUCHED" in blob or "never" in blob.lower(), "telegram isolation")
        check("systemctl --user restart hermes-gateway" not in blob, "must not restart telegram gateway")
        check("hermes profile use" not in blob, "must not switch default Hermes profile")


def test_upsert_auth_is_idempotent() -> None:
    duplicated = "\n".join(
        [
            "HERMES_DASHBOARD_BASIC_AUTH_USERNAME=reaper",
            "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD=",
            "HERMES_DASHBOARD_BASIC_AUTH_SECRET=",
            "HERMES_DASHBOARD_BASIC_AUTH_USERNAME=reaper",
            "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD=keep-me-password",
            "HERMES_DASHBOARD_BASIC_AUTH_SECRET=keep-me-secret",
            "",
        ]
    )
    values = nonempty_env_values(duplicated, DASHBOARD_AUTH_KEYS)
    check(values["HERMES_DASHBOARD_BASIC_AUTH_PASSWORD"] == "keep-me-password", "last nonempty password")
    rewritten = upsert_env_keys(duplicated, values)
    for key in DASHBOARD_AUTH_KEYS:
        check(env_key_count(rewritten, key) == 1, f"{key} must appear once after upsert")
    check("keep-me-password" in rewritten, "must preserve existing password")
    check("keep-me-secret" in rewritten, "must preserve existing secret")


def test_install_env_twice_does_not_duplicate_or_rotate(tmp: Path) -> None:
    with isolated_home(tmp) as home:
        (home / ".hermes" / "profiles" / "reaper").mkdir(parents=True)
        (home / ".hermes" / "profiles" / "reaper" / "config.yaml").write_text(
            "# isolated reaper profile\n", encoding="utf-8"
        )
        first = install_env_example(home / ".hermes" / "profiles" / "reaper")
        profile_env = home / ".hermes" / "profiles" / "reaper" / ".env"
        text1 = profile_env.read_text(encoding="utf-8")
        values1 = nonempty_env_values(text1, DASHBOARD_AUTH_KEYS)
        second = install_env_example(home / ".hermes" / "profiles" / "reaper")
        text2 = profile_env.read_text(encoding="utf-8")
        values2 = nonempty_env_values(text2, DASHBOARD_AUTH_KEYS)
        for key in DASHBOARD_AUTH_KEYS:
            check(env_key_count(text2, key) == 1, f"{key} duplicated after second install ({second})")
            check(values1[key] == values2[key], f"{key} rotated on second install")
        connectivity = (home / ".config" / "reaper-ai" / "reaper.env").read_text(encoding="utf-8")
        for key in DASHBOARD_AUTH_KEYS:
            check(env_key_count(connectivity, key) == 0, f"empty {key} must not remain in reaper.env")
        check("created" in first or "profile=" in first, f"unexpected first status {first}")


def test_ensure_auth_fills_empty_without_appending(tmp: Path) -> None:
    with isolated_home(tmp) as home:
        profile_env = write_profile_auth(home)
        profile_env.write_text(
            "REAPER_HOST=100.64.9.9\nHERMES_DASHBOARD_BASIC_AUTH_USERNAME=reaper\n"
            "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD=\nHERMES_DASHBOARD_BASIC_AUTH_SECRET=\n",
            encoding="utf-8",
        )
        status = ensure_dashboard_auth(profile_env)
        text = profile_env.read_text(encoding="utf-8")
        values = nonempty_env_values(text, DASHBOARD_AUTH_KEYS)
        check(status == "created", f"expected created, got {status}")
        check(values["HERMES_DASHBOARD_BASIC_AUTH_PASSWORD"], "password not generated")
        for key in DASHBOARD_AUTH_KEYS:
            check(env_key_count(text, key) == 1, f"{key} appended instead of replaced")
        check("REAPER_HOST=100.64.9.9" in text, "must preserve unrelated keys")


def test_default_hermes_profile_untouched(tmp: Path) -> None:
    with isolated_home(tmp) as home:
        default = home / ".hermes" / "config.yaml"
        default.parent.mkdir(parents=True)
        original = "model:\n  default: telegram\n# personal todoist/obsidian\n"
        default.write_text(original, encoding="utf-8")
        reaper = home / ".hermes" / "profiles" / "reaper"
        reaper.mkdir(parents=True)
        (reaper / "config.yaml").write_text(
            "mcp_servers:\n  reaper-ai:\n    command: leftover\n  reaper-ai:\n    command: leftover2\n",
            encoding="utf-8",
        )
        write_connectivity_env(home, host="100.64.77.77")
        os.environ["REAPER_AI_ROOT"] = str(ROOT)
        rc = install_main()
        check(rc == 0, f"install_main returned {rc}")
        check(default.read_text(encoding="utf-8") == original, "default Hermes config was modified")
        check("agent.mcp" not in default.read_text(encoding="utf-8"), "default profile gained MCP")
        reaper_cfg = (reaper / "config.yaml").read_text(encoding="utf-8")
        check("reaper-ai" in reaper_cfg, "reaper profile missing MCP")
        check(count_reaper_ai_mcp_keys(reaper_cfg) == 1, f"duplicate reaper-ai MCP keys:\n{reaper_cfg}")
        check("PYTHONPATH:" in reaper_cfg, "MCP env missing PYTHONPATH")
        check("REAPER_HOST:" in reaper_cfg and "100.64.77.77" in reaper_cfg, "MCP env missing REAPER_HOST")
        check("REAPER_PORT:" in reaper_cfg, "MCP env missing REAPER_PORT")
        check("100.112.190.70" not in reaper_cfg, "hardcoded live host written into profile")
        leftover = reaper / "config.yaml"
        install_mcp(reaper, ROOT, None)
        again = leftover.read_text(encoding="utf-8")
        check(count_reaper_ai_mcp_keys(again) == 1, f"second install_mcp duplicated MCP:\n{again}")


def test_git_worktree_stays_clean(tmp: Path) -> None:
    git = shutil.which("git")
    if not git:
        if os.name == "posix":
            fail("git is required to verify bootstrap does not dirty the worktree")
        print("SKIP: git not available for worktree cleanliness test")
        return
    repo = tmp / "worktree"
    shutil.copytree(ROOT / "scripts" / "linux", repo / "scripts" / "linux")
    shutil.copytree(ROOT / "hermes", repo / "hermes")
    for helper in HELPER_SCRIPTS:
        os.chmod(repo / "scripts" / "linux" / helper, 0o644)
    env = os.environ.copy()
    env.update(
        {
            "GIT_AUTHOR_NAME": "reaper-ai-test",
            "GIT_AUTHOR_EMAIL": "test@example.invalid",
            "GIT_COMMITTER_NAME": "reaper-ai-test",
            "GIT_COMMITTER_EMAIL": "test@example.invalid",
        }
    )
    subprocess.run([git, "init"], cwd=repo, check=True, capture_output=True, env=env)
    subprocess.run([git, "add", "scripts", "hermes"], cwd=repo, check=True, capture_output=True, env=env)
    subprocess.run(
        [git, "commit", "-m", "test tree"],
        cwd=repo,
        check=True,
        capture_output=True,
        env=env,
    )
    with isolated_home(tmp / "install-home") as home:
        (home / ".hermes" / "profiles" / "reaper").mkdir(parents=True)
        (home / ".hermes" / "profiles" / "reaper" / "config.yaml").write_text(
            "# isolated reaper profile\n", encoding="utf-8"
        )
        os.environ["REAPER_AI_ROOT"] = str(ROOT)
        install_env_example(home / ".hermes" / "profiles" / "reaper")
        install_env_example(home / ".hermes" / "profiles" / "reaper")
    porcelain = subprocess.run(
        [git, "status", "--porcelain"],
        cwd=repo,
        check=True,
        capture_output=True,
        text=True,
        env=env,
    ).stdout
    check(porcelain == "", f"git worktree became dirty:\n{porcelain}")
    if os.name == "posix":
        for helper in HELPER_SCRIPTS:
            mode = stat.S_IMODE((repo / "scripts" / "linux" / helper).stat().st_mode)
            check(mode & stat.S_IXUSR == 0, f"{helper} became executable ({oct(mode)})")


def test_empty_connectivity_env_does_not_erase_auth() -> None:
    bash = require_bash()
    if not bash:
        return
    with tempfile.TemporaryDirectory() as raw:
        home = Path(raw) / "home"
        home.mkdir()
        write_profile_auth(home, password="profile-owned-password")
        write_connectivity_env(home, host="100.64.7.7", empty_auth=True)
        script = f"""
set -euo pipefail
export HOME='{posix_path(home)}'
export USERPROFILE="$HOME"
export REAPER_AI_SKIP_ROOT_ENV=1
export HERMES_DASHBOARD_BASIC_AUTH_USERNAME=
export HERMES_DASHBOARD_BASIC_AUTH_PASSWORD=
export HERMES_DASHBOARD_BASIC_AUTH_SECRET=
source '{posix_path(COMMON_SH)}'
load_reaper_env_files
if [[ "$HERMES_DASHBOARD_BASIC_AUTH_PASSWORD" != "profile-owned-password" ]]; then
  echo AUTH_EMPTY
  exit 1
fi
if [[ "$HERMES_SERVE_HOST" != "100.64.7.7" ]]; then
  echo "HOST=$HERMES_SERVE_HOST"
  exit 1
fi
echo AUTH_OK
echo "HOST=$HERMES_SERVE_HOST"
"""
        proc = subprocess.run(
            [bash, "-c", script],
            check=False,
            capture_output=True,
            text=True,
        )
        combined = proc.stdout + proc.stderr
        check(proc.returncode == 0, f"env precedence failed: {combined}")
        check("AUTH_OK" in proc.stdout, f"missing AUTH_OK: {combined}")
        check("profile-owned-password" not in combined, "password leaked into logs")
        check("HOST=100.64.7.7" in proc.stdout, f"connectivity host lost: {combined}")


def test_command_shapes() -> None:
    bash = require_bash()
    if not bash:
        return
    with tempfile.TemporaryDirectory() as raw:
        tmp = Path(raw)
        serve_home = tmp / "serve"
        dash_home = tmp / "dash"
        serve_home.mkdir()
        dash_home.mkdir()
        serve = run_wrapper(serve_home, fake_hermes_serve())
        dash = run_wrapper(dash_home, fake_hermes_v017())
        check(
            serve.returncode == 0,
            f"serve wrapper failed: {serve.stdout}\n{serve.stderr}",
        )
        check(
            dash.returncode == 0,
            f"dashboard wrapper failed: {dash.stdout}\n{dash.stderr}",
        )
        serve_cmd = serve.stdout.strip()
        dash_cmd = dash.stdout.strip()
        check(serve_cmd.startswith("hermes -p reaper serve "), f"Case A command: {serve_cmd}")
        check(" dashboard " not in f" {serve_cmd} ", f"Case A used dashboard: {serve_cmd}")
        check(
            dash_cmd == "hermes -p reaper dashboard --host 100.64.1.2 --port 9119 --no-open --isolated",
            f"Case B command: {dash_cmd}",
        )
        for cmd in (serve_cmd, dash_cmd):
            check("--insecure" not in cmd, f"must not use --insecure: {cmd}")
            check("0.0.0.0" not in cmd, f"must not bind 0.0.0.0: {cmd}")
        check("unit-test-password-value" not in serve.stdout + serve.stderr, "password leaked")
        check("unit-test-password-value" not in dash.stdout + dash.stderr, "password leaked")
        check("invalid choice" not in dash.stderr, f"wrapper treated missing serve as fatal: {dash.stderr}")


def test_wrapper_missing_auth_mentions_profile_not_secret() -> None:
    bash = require_bash()
    if not bash:
        return
    with tempfile.TemporaryDirectory() as raw:
        home = Path(raw) / "home"
        home.mkdir()
        write_executable(home / ".local" / "bin" / "hermes", fake_hermes_v017())
        write_connectivity_env(home)
        # No profile auth file.
        env = os.environ.copy()
        env.update(
            {
                "HOME": posix_path(home),
                "USERPROFILE": str(home),
                "HERMES_REAPER_PRINT_COMMAND": "1",
                "REAPER_AI_SKIP_ROOT_ENV": "1",
                "PATH": posix_path(home / ".local" / "bin") + os.pathsep + env.get("PATH", ""),
                "HERMES_DASHBOARD_BASIC_AUTH_USERNAME": "",
                "HERMES_DASHBOARD_BASIC_AUTH_PASSWORD": "",
            }
        )
        proc = subprocess.run(
            [bash, posix_path(SERVE_SCRIPT)],
            check=False,
            capture_output=True,
            text=True,
            env=env,
        )
        check(proc.returncode != 0, "wrapper must fail without auth")
        combined = proc.stdout + proc.stderr
        check("HERMES_DASHBOARD_BASIC_AUTH_PASSWORD" in combined, "should name the missing variables")
        check("unit-test-password-value" not in combined, "must not print secrets")


def test_healthcheck_requires_mcp_handshake() -> None:
    text = (ROOT / "scripts" / "linux" / "healthcheck.sh").read_text(encoding="utf-8")
    check("Content-Length" not in text, "healthcheck still uses Content-Length MCP framing")
    check("mcp_stdio_handshake.py" in text, "healthcheck must run the NDJSON handshake probe")
    check("hermes -p reaper mcp test reaper-ai" in text, "healthcheck must run hermes mcp test reaper-ai")
    check("exactly one reaper-ai" in text or "reaper-ai MCP server entry" in text, "healthcheck must reject duplicate reaper-ai keys")


def test_source_does_not_hardcode_live_reaper_host() -> None:
    needle = "100.112.190.70"
    tracked = [
        ROOT / "hermes" / "reaper" / "install_profile.py",
        ROOT / "hermes" / "reaper" / "mcp-server.yaml",
        ROOT / "agent" / "mcp" / "server.py",
        ROOT / "agent" / "mcp" / "reaper_client.py",
    ]
    for path in tracked:
        blob = path.read_text(encoding="utf-8")
        check(needle not in blob, f"{path.name} hardcodes live REAPER_HOST")


def main() -> int:
    test_env_example_has_no_auth_assignments()
    test_systemd_environmentfile_order()
    test_bootstrap_does_not_chmod_helpers()
    test_bootstrap_does_not_touch_telegram()
    test_upsert_auth_is_idempotent()
    test_healthcheck_requires_mcp_handshake()
    test_source_does_not_hardcode_live_reaper_host()
    with tempfile.TemporaryDirectory() as raw:
        tmp = Path(raw)
        test_install_env_twice_does_not_duplicate_or_rotate(tmp / "twice")
        test_ensure_auth_fills_empty_without_appending(tmp / "fill")
        test_default_hermes_profile_untouched(tmp / "default")
        test_git_worktree_stays_clean(tmp / "git")
    test_empty_connectivity_env_does_not_erase_auth()
    test_command_shapes()
    test_wrapper_missing_auth_mentions_profile_not_secret()
    print("PASS: Linux Hermes deploy compatibility")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
