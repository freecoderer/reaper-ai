# Linux Hermes + Windows REAPER (private Tailscale)

Personal-use path:

```text
Windows: edit in Cursor
         → .\scripts\windows\deploy.ps1 -QuitReaper   (C++ DLL into REAPER)
         → git push
Linux:   ./scripts/linux/deploy.sh                    (Hermes MCP / SOUL only)
Windows: Hermes Desktop → Linux hermes serve or dashboard (Tailscale) → reaper profile
         → MCP → Tailscale → Windows 127.0.0.1:19847 → C++ extension → REAPER
```

This does **not** replace the existing Hermes Telegram / Todoist / Obsidian setup. That remains the default profile at `~/.hermes`. REAPER uses an isolated profile named `reaper` at `~/.hermes/profiles/reaper`.

Do not run `hermes profile use reaper`. That would steal the sticky default and can send Telegram traffic to the wrong agent. Always use `hermes -p reaper …`.

Do not clone the default profile (`--clone` / `--clone-all`). Cloning copies Telegram tokens and skills.

## Architecture rules

- MCP is a thin adapter: Hermes → `python -m agent.mcp` → existing Command IR → C++ extension.
- The C++ Command IR socket stays **localhost-only** (`127.0.0.1:19847`) on Windows.
- Linux never talks to REAPER APIs and never performs realtime mutations locally.
- Remote connectivity is Tailscale (or another private network). Not Funnel. Not the public Internet.
- `REAPER_HOST` is required on Linux. There is no localhost default in `agent/mcp/reaper_client.py`.

## One-time Linux setup

On the personal Linux server (Hermes + Tailscale already working):

```bash
git clone <repo> ~/reaper-ai && cd ~/reaper-ai
# Git already tracks executable bits. Do not chmod sourced helpers
# (scripts/linux/common.sh, scripts/linux/env.sh).
# Optional Ubuntu packages (python3-venv, git, curl):
./scripts/linux/bootstrap.sh --install-deps
./scripts/linux/bootstrap.sh --install-service
```

Default `bootstrap.sh` configures the isolated `reaper` profile, a repo `.venv`, MCP, and a **user** systemd unit `hermes-reaper-desktop.service`. It does not build the C++ plugin and does not start Linux REAPER.

Linux REAPER plugin development is separate:

```bash
./scripts/linux/bootstrap.sh --plugin
./scripts/linux/bootstrap.sh --plugin --e2e
```

`--plugin` does not modify Hermes.

### After bootstrap, edit secrets locally

Files (never commit):

- `~/.hermes/profiles/reaper/.env`
- `~/.config/reaper-ai/reaper.env`
- repo `.env` (optional; see `.env.example`)

Set in `~/.config/reaper-ai/reaper.env`:

```bash
REAPER_HOST=<windows-tailscale-ip-or-magicdns>
REAPER_PORT=19847
HERMES_SERVE_HOST=<linux-tailscale-ip>   # or leave empty to use `tailscale ip -4`
HERMES_SERVE_PORT=9119
```

Set in `~/.hermes/profiles/reaper/.env` (owned by the Hermes profile):

```bash
HERMES_DASHBOARD_BASIC_AUTH_USERNAME=reaper
HERMES_DASHBOARD_BASIC_AUTH_PASSWORD=<long secret>
HERMES_DASHBOARD_BASIC_AUTH_SECRET=<long secret>
```

Do not put empty `HERMES_DASHBOARD_BASIC_AUTH_*` placeholders in `reaper.env`. Empty values would override the profile. Bootstrap generates Basic Auth values if they are missing. Non-loopback Desktop backends require them.

`hermes-reaper-serve.sh` refuses `0.0.0.0` / `::`. It does not assume `hermes serve` exists. If `hermes serve --help` succeeds, it uses `serve`. On Hermes Agent v0.17.0, `serve` is absent and the wrapper uses:

```bash
hermes -p reaper dashboard --host <TAILSCALE_IP> --port 9119 --no-open --isolated
```

### systemd

```bash
systemctl --user enable --now hermes-reaper-desktop.service
loginctl enable-linger "$USER"   # keep the user service after SSH logout
```

This unit sets `HERMES_HOME=~/.hermes/profiles/reaper` and runs `hermes-reaper-serve.sh` (Hermes `serve` or `dashboard` depending on the installed CLI). It never starts or restarts `hermes-gateway*.service`.

If you already use `hermes gateway` for Telegram, leave it alone.

## Normal deploy (after Windows git push)

```bash
cd ~/reaper-ai
./scripts/linux/deploy.sh
```

Deploy:

1. Refuses unexpected dirty tracked files
2. `git fetch` / `git pull --ff-only`
3. Prints old/new SHA
4. Updates `.venv` only when `requirements.txt` changes
5. Runs Linux/MCP unit tests (not Windows REAPER e2e)
6. Refreshes only managed MCP/SOUL fences in the `reaper` profile
7. Restarts `hermes-reaper-desktop.service` if it is enabled/active
8. Never restarts the Telegram gateway
9. Runs `healthcheck.sh`
10. Succeeds even if Windows REAPER is offline (prints `WINDOWS REAPER ENDPOINT: OFFLINE`)

This does **not** copy `reaper_production_os.dll`. On the music PC run `.\scripts\windows\deploy.ps1 -QuitReaper` (see below).

Preserve user-owned `reaper` profile `.env`. Add `# reaper-ai-user-soul` at the top of `SOUL.md` to stop managed SOUL updates.

## Healthcheck

```bash
./scripts/linux/healthcheck.sh
```

Exit codes: `0` all green including Windows REAPER, `2` Linux OK but Windows offline, `1` local failure.

## Windows plugin deploy (endpoint)

Linux `deploy.sh` does **not** rebuild the Windows REAPER plugin. The music PC installs the DLL itself:

```powershell
cd D:\reaper-ai
.\scripts\windows\deploy.ps1 -QuitReaper
```

That quits REAPER (required: the DLL is locked while loaded), configures/builds with NMake, copies `reaper_production_os.dll` to UserPlugins, restarts REAPER if it was running, and pings `127.0.0.1:19847` for the version in `src/utility/version.h`.

- Default does **not** `git pull` (this PC is usually the editor). Consume-only box: add `-Pull`.
- Does not touch Tailscale, Hermes, or Telegram.
- Does not expose rebuild through Command IR / MCP.
- Optional: `ssh <windows-tailscale-name> powershell -File D:\reaper-ai\scripts\windows\deploy.ps1 -QuitReaper`

Save the REAPER project before `-QuitReaper`.

## Windows Tailscale bridge

Keep the extension on `127.0.0.1:19847`. On the music PC (PowerShell):

```powershell
# dry-run
.\scripts\windows\setup_reaper_remote.ps1 -ExplainFirewall
# configure Tailscale Serve (tailnet only, not Funnel)
.\scripts\windows\setup_reaper_remote.ps1 -Apply
.\scripts\windows\test_reaper_remote.ps1
```

Preferred forwarder:

```text
tailscale serve --bg --tcp 19847 tcp://127.0.0.1:19847
```

Do **not** run `tailscale funnel`. Funnel is public.

`netsh portproxy` is a fallback (`-UsePortProxy`). It may need a firewall rule; the script will not add one unless you pass `-AllowFirewall` after reading `-ExplainFirewall`.

## Hermes Desktop (Windows)

1. Open REAPER and the target `.RPP`.
2. Confirm `scripts/windows/test_reaper_remote.ps1` passes.
3. Open Hermes Desktop.
4. Add a remote backend: `http://<linux-tailscale-ip>:9119`
5. Sign in with the reaper profile Basic Auth credentials.
6. Select the `reaper` profile (not the Telegram default).

Then:

- "Check whether REAPER is connected."
- "Analyze the current project."
- "What key and chords are being used?"
- "Make the guitar slightly more distant."
- "Show me a plan to work this up."
- "Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
- "Undo that."

Read-only questions must use snapshot/context tools only. If REAPER is unreachable, the agent should say so rather than invent tracks.

## MCP tools (small surface)

Read: `get_project_snapshot`, `get_selected_context`, `get_section_context`, `analyze_selected_midi`, `analyze_selected_audio`, `resolve_target`, `resolve_musical_context`, `advise_project`, `list_project_versions`, `diff_project_versions`, `analyze_mix`, `compare_mix`, `validate_dsp_graph`, `plan_production_workflow`, `check_reaper`, `get_last_observation`

Action: `apply_project_settings`, `create_track`, `update_track`, `create_section`, `update_section`, `create_chord_progression`, `create_midi_part`, `apply_mix`, `apply_master`, `insert_generated_fx`, `set_effect_macro`, `insert_reactive_fx`, `apply_sound`, `apply_effect_automation`, `apply_arrangement`, `create_accompaniment`, `apply_production_plan`, `apply_production_workflow`, `apply_advice`, `capture_project_version`, `restore_project_version`, `undo`, `redo`

`create_accompaniment` is source-conditioned drums/bass from an analyzable item. It is not general MIDI composition. Source-free melody/bass/pad uses `create_midi_part`. Missing writes (time signature, mute/solo) must be reported as capability gaps. Do not use REAPER GUI/computer-use as a fallback.

Inventory: `docs/capability-matrix.md`.

Stdio server: `python -m agent.mcp` (official MCP Python SDK, newline-delimited JSON-RPC). Hermes launches it with `PYTHONPATH`, `REAPER_HOST`, and `REAPER_PORT` taken from the managed REAPER configuration. Do not use Content-Length / LSP framing on this stdio socket.

`healthcheck.sh` requires a real MCP `initialize` + `tools/list` handshake, then `hermes -p reaper mcp test reaper-ai`.

## Prove Telegram isolation

After deploy:

```bash
sha256sum ~/.hermes/config.yaml    # unchanged vs pre-deploy
# Telegram gateway still running; do not restart it from deploy.sh
hermes -p reaper tools             # REAPER MCP listed here
# default profile still has Todoist/Obsidian, not reaper-ai
```

`healthcheck.sh` fails if the default `~/.hermes/config.yaml` contains `agent.mcp`.

## Distributed acceptance (manual)

Windows: REAPER running, test project open, extension loaded, Tailscale Serve up.

Linux: `reaper` profile, MCP, Tailscale, Hermes Desktop backend (`serve` or `dashboard`) on Tailscale IP.

Then from Hermes Desktop on the `reaper` profile:

1. `get_project_snapshot` returns the real track list / BPM.
2. Repeat the snapshot; undo labels / tracks are unchanged.
3. `"BPM을 105로 바꿔"` → `apply_project_settings` → snapshot tempo is 105.
4. `undo` restores the previous BPM.
5. One safe track-level write (`create_track` / `update_track`).
6. One existing mix / sound / automation write still works.
7. Missing capabilities (time signature write, mute/solo write) are reported as gaps — no GUI fallback.
8. `"멜로디 만들어줘"` → `create_midi_part` role=melody → snapshot has an AI Melody (or named) MIDI track with notes.
9. `"8마디 드림팝 버스 만들어줘"` / `"create an 8-bar dream pop verse"` → `apply_production_plan` → Verse + Dream Pad + AI Melody; one undo restores. Do not chain raw create/apply tools for that request.
10. `"키가 뭐야"` / `"analyze this project"` → `advise_project` → FACT/INFERENCE/SUGGESTION; snapshot undo/tracks unchanged.
11. After advice, `"그 제안 적용해"` / `"apply that"` → `apply_advice` → snapshot differs in the intended way; verification reports before/after; one undo restores. Do not chain raw write tools for that request.
12. `"이 버전 저장"` / `"save this as A"` → `capture_project_version`; after a mix change, `"Give me three versions"` lists stored names; `"I like A. Use that."` → `restore_project_version` with `confirm=true` returns tempo/volume/pan. Not Git; missing tracks are not recreated. Without confirm the tool returns `CONFIRM_REQUIRED` and does not write.
13. `"Check whether REAPER is connected."` / `"리퍼 연결 확인"` → `check_reaper`. If `connected` is false, say REAPER unreachable — do not invent tracks.
14. After a write, `get_last_observation` shows tool / Command IR / verification / error / `latencyMs` / `mutated`. `apply_master` also needs `confirm=true` (or `dryRun`).

Phase 0–16 tests remain the Windows/Linux REAPER e2e suite (`tests/e2e/*.py`, including `test_snapshot.py` and `test_mcp.py`).
