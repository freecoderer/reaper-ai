# Architecture — Phase 0–16 freeze

**Version:** 0.16.0 freeze; implemented surface C++ 0.18.0 / MCP 0.24.0  
**Checkpoint date:** 2026-08-17  
**Status:** Phase 0–16 frozen. Do not rewrite completed Phase 0–16. Record new work as later phases, CB milestones, or items in [debt.md](debt.md).

This document describes the **implemented** system, not the full PLAN.md target. PLAN.md remains the product roadmap. `docs/protocol.md` remains the Command IR wire contract.

---

## 1. What this repository owns

`reaper-ai` is a Natural-Language Music Production OS on REAPER. REAPER is the execution engine. This repository owns deterministic control, inspection, analysis, production planners, FX/automation, validation, transactions/undo, and a local Production IR compiler + chat UI.

It does **not** own a high-capability conversational agent runtime. External agents (Codex / Hermes / similar) may reason later through a thin MCP adapter (Phase 18). The in-repo `agent/` package is a Production IR compiler and local loop. Do not grow it into a second execution stack.

---

## 2. Runtime path

Implemented path:

```text
Utterance
  → agent/ (matcher and/or replaceable LLM)
  → Production IR JSON (allowlisted intents only)
  → Python compiler (allowlisted Command IR only)
  → TCP 127.0.0.1:19847 NDJSON
  → C++ parse
  → Validator
  → main-thread executor
  → REAPER
  → inspect / verify
```

High-level musical/sonic operations do **not** stop at Python. Mix, sound, accompaniment, arrangement, and effect automation compile again inside C++ from an intent + live project state (plugin capabilities, sections, envelopes). Python never emits raw REAPER API names, C++, or JSFX.

CLI and tests may send Command IR directly, skipping Production IR. That is supported. Unknown `command.type` values are rejected.

Local frontend adds one HTTP hop. It does not talk to REAPER itself:

```text
Chat UI (127.0.0.1:19848)
  → agent HTTP (agent/server.py)
  → same agent loop
  → Command IR TCP 19847
  → REAPER
```

Personal-use remote path (Phase 17–18):

```text
Hermes Desktop (Windows)
  → Linux Hermes Desktop backend (`serve` if present, else `dashboard`) on Tailscale IP :9119 (`reaper` profile only)
  → stdio MCP `python -m agent.mcp`
  → Command IR over Tailscale to Windows
  → Tailscale Serve → 127.0.0.1:19847
  → C++ extension → REAPER
```

MCP must not contain a second compiler, validator, executor, undo stack, or REAPER API layer.

---

## 3. Processes and ports

| Process | Role |
|---|---|
| REAPER + `reaper_production_os` (`dll` / `so`) | Load the extension, bind IPC, run commands on the REAPER main thread via a timer |
| Python `clients/cli/reaper_cmd.py` | One-shot Command IR client |
| Python `python -m agent` | Production IR CLI |
| Python `python -m agent.mcp` | Thin stdio MCP adapter (Linux Hermes `reaper` profile) |
| Linux `hermes -p reaper serve` or `dashboard` | Hermes Desktop remote backend, Tailscale IP :9119 |

| Endpoint | Binding | Framing |
|---|---|---|
| Command IR | `127.0.0.1:19847` | UTF-8 JSON + newline, max 1 MiB |
| Agent HTTP | `127.0.0.1:19848` | JSON API + static UI |

The socket is loopback-only. Default executor wait is 5 s; `analyze_source`, `create_accompaniment`, `create_midi_part`, `apply_sound`, `apply_mix`, `apply_effect_automation`, `get_project_snapshot`, `get_selected_context`, `get_section_context`, `run_reascript`, and related heavy commands use 20 s.

Remote Linux MCP must not bind this socket. Windows Tailscale Serve forwards tailnet TCP 19847 to `127.0.0.1:19847`.

---

## 4. Layer ownership

| Layer | Location | Responsibility |
|---|---|---|
| Extension entry / API load | `src/extension/` | REAPER plugin entry, timer → `dispatch_pending` |
| IPC | `src/ipc/` | Accept NDJSON, parse, validate, submit, write response |
| Protocol / Command IR | `src/protocol/`, `src/commands/` | Types, JSON codec, validator, `$N.field` result refs |
| Executor | `src/executor/` | Queue to main thread; handlers mutate REAPER |
| REAPER adapters | `src/reaper/` | Tracks, items, MIDI, markers, sections, FX, sends, envelopes, undo |
| Timeline | `src/timeline/` | Bar/beat/tick ↔ QN ↔ seconds (PPQ = 960) |
| Inspector | `src/state/inspector.cpp` | `get_project_state` (now includes `selection`) |
| Snapshot / context | `src/state/snapshot.cpp`, `src/state/context.cpp` | `get_project_snapshot`, compact `ProjectContext` |
| Thin MCP adapter | `agent/mcp/` | stdio MCP → existing Command IR only |
| Analysis attach | `src/state/analyze.cpp` | Resolve selected/id item, run analysis, JSON |
| MIR (no REAPER) | `src/analysis/` | MIDI/audio onset, groove, harmony heuristics |
| Music theory (no REAPER) | `src/music/` | Pitch, scale, chord, rhythm, progression |
| Production planners (no REAPER) | `src/production/` | Accompaniment, arrangement, mix, sound, automation |
| Plugin capabilities (no REAPER) | `src/plugins/` | Name/ident → type/vendor/capability tags |
| Transactions | `src/transactions/` | In-process history of logical undo groups |
| Production IR agent | `agent/` | Plan, compile, context, HTTP, prompts |
| Frontend V1 | `frontend/` | Chat UI; not a DAW |

`reaper_os_protocol` is a static library: Command IR + planners + analysis + music. Unit tests link it without REAPER. The shared extension links it and adds REAPER-facing files.

---

## 5. Command IR (C++)

Allowlisted types (`src/commands/types.h`):

**Session / project:** `ping`, `set_tempo`, `get_project_state`, `get_project_snapshot`, `get_selected_context`, `get_section_context`, `undo`, `redo`, `play`, `stop`, `run_reascript`

**Tracks:** `create_track`, `rename_track`, `delete_track`, `set_track_volume`, `set_track_pan`

**Markers / regions / sections:** `create_marker`, `delete_marker`, `create_region`, `delete_region`, `create_section`, `update_section`, `delete_section`

**Items / MIDI:** `create_midi_item`, `create_audio_item`, `insert_midi_note`, `get_midi_notes`, `delete_midi_note`, `move_midi_note`, `set_midi_velocity`, `select_item`

**Transactions:** `execute_transaction`, `get_history`

**Music / analysis / parts:** `create_chord_progression`, `analyze_source`, `create_accompaniment`, `create_midi_part`, `transform_section`

**Mix / FX / sound / automation:** `apply_mix`, `get_installed_plugins`, `get_fx_chain`, `get_fx_parameters`, `insert_fx`, `remove_fx`, `enable_fx`, `disable_fx`, `set_fx_parameter`, `apply_sound`, `get_automation`, `add_automation_point`, `apply_effect_automation`

Rules:

- Unknown types → `UNKNOWN_COMMAND`.
- Nested `execute_transaction` may not contain `undo`, `redo`, or another `execute_transaction`.
- Nested commands may use `$0.trackId`-style refs resolved after earlier results.
- Mutations wrap REAPER undo blocks (`AI: …`). One logical transaction is one undo.
- IDs are stable prefixes (`track_`, `item_`, `section_`, `note_`, …) derived from REAPER GUIDs where available, not list indices.
- Envelope values are 0–1 normalized. FX envelopes use `GetFXEnvelope` (this SDK has no `TrackFX_GetEnvelope`).

---

## 6. Production IR (Python)

Allowlisted intents (`agent/schemas.py`) compile only to this Command IR subset (`agent/compiler.py`):

`set_tempo`, `create_track`, `rename_track`, `create_section`, `update_section`, `create_chord_progression`, `create_accompaniment`, `create_midi_part`, `transform_section`, `apply_mix`, `apply_sound`, `apply_effect_automation`, `set_track_volume`, `undo`, `redo`

Planning order:

1. Deterministic phrase matcher (`agent/planner.py`)
2. Optional LLM (`RPOS_LLM_API_KEY`) or `--mock` canned plans
3. Reject Command IR type names, shell, and unknown intents

The LLM must emit Production IR JSON only.

Effect / mix / sound planners pick plugins **by capability** (reverb, delay, eq, …), not vendor knob tables.

---

## 7. Inspector and ProjectSnapshot (Phase 17)

`get_project_state` remains the inspector export. Phase 17 composes it; it does **not** walk REAPER a second time for the same track/item/FX trees.

Inspector payload:

- `tempo`, `timeSignature`, `lengthSeconds`
- `transport` (`playing` / `paused` / `recording`)
- `selection` (`trackIds`, `itemIds`, optional `primaryItemId` / `primaryTrackId`)
- `tracks[]`: id, index, name, volume, pan, mute, solo, items (with MIDI notes), fx, sends, automation envelopes/points
- `markers`, `regions`, `sections`

`get_project_snapshot` adds metadata, plugins, `get_history`, undo labels, mix/arrangement summaries, optional `analyze_source`, and compact `context` (`ProjectContext`). Compact context strips full MIDI notes. Snapshot creation opens no undo block.

| Concern | Entry |
|---|---|
| Source MIR | `analyze_source` + `src/analysis/` + `src/state/analyze.cpp` |
| Plugin registry | `get_installed_plugins` + `src/plugins/capabilities.*` |
| FX chain / params | `get_fx_chain`, `get_fx_parameters` |
| Automation | `get_automation` + track `automation` in inspector |
| Sections | `create_section` / `update_section` / inspector `sections` |
| Transaction context | `get_history` |
| Compact LLM context | `src/state/context.cpp` |
| Compact UI summary | `agent/summary.py` `summarize_project` (not a snapshot) |

Full note lists stay on the snapshot / `get_midi_notes`. Compact `ProjectContext` is the LLM/MCP default. `get_project_state` still embeds MIDI notes for verification.

---

## 8. Production engines (C++, REAPER-free compile)

| Command | Planner | Live inputs |
|---|---|---|
| `create_accompaniment` | `src/production/accompaniment.*` | `analyze_source` groove/harmony |
| `create_midi_part` | `src/production/midi_part.*` | key/mode/style policy; no source item |
| `transform_section` | `src/production/arrangement.*` | section range + live MIDI |
| `apply_mix` | `src/production/mixing.*` | tracks, stock EQ/comp/reverb/send |
| `apply_sound` | `src/production/sound_design.*` | installed plugins by capability + param roles |
| `apply_effect_automation` | `src/production/automation.*` | section/time range + wet/feedback roles |

`src/reaper/*` performs the REAPER writes. Planners must stay unit-testable without REAPER.

Effect automation intents: `increase_reverb`, `rise_feedback`, `only_in_section`. Phrase-local FX (“last word of the vocal”) is out of scope.

---

## 9. Agent loop

`ConversationAgent.say`:

1. `get_project_state`
2. prune stale ids in `ConversationContext`
3. plan utterance
4. compile to Command IR
5. execute (single command, or `execute_transaction` for a list)
6. inspect again
7. remember created/modified ids

Context is process-local. It is not persisted in the REAPER project. `last_track` / “it” fail closed if nothing is in context.

---

## 10. Frontend V1

- Static UI: `frontend/static/` (no Node required)
- Optional Vite app: `frontend/app/`
- API: `/api/status`, chat/undo/redo/retry — see `agent/http_api.py`
- Not a mixer, arrange view, or waveform editor

---

## 11. Tests

| Kind | How | REAPER |
|---|---|---|
| Protocol + C++ unit | `ctest --test-dir build` | No |
| Agent / frontend / MCP unit | `python tests/unit/test_agent.py`, `test_range.py`, `test_targets.py`, `test_macros.py`, `test_advisor.py`, `test_apply_advice.py`, `test_versions.py`, `test_frontend_api.py`, `test_mcp.py`, `test_hermes_profile.py`, `test_linux_deploy.py` | No |
| E2E | `tests/e2e/*.py` or `scripts/linux/e2e.sh` | Yes, extension loaded |

E2E mutates the **currently open** project and relies on undo for cleanup. Occurrence indexes (`chorus` #2) are global to that project.

---

## 12. Thin MCP adapter (Phase 18)

`agent/mcp/` is CONNECT, not a second backend. Host comes from `REAPER_HOST` (required); port from `REAPER_PORT` (default 19847). No localhost default in the external client.

**Read:** `get_project_snapshot`, `get_selected_context`, `get_section_context`, `analyze_selected_midi`, `analyze_selected_audio`, `resolve_target`, `resolve_musical_context`, `advise_project`  
**Action (Phase 18):** `apply_mix`, `apply_sound`, `apply_effect_automation`, `apply_arrangement` (`transform_section`), `create_accompaniment`, `undo`, `redo`  
**Action (CB-00):** `apply_project_settings` (`set_tempo`), `create_track`, `update_track`, `create_section`, `create_chord_progression`  
**Action (CB-01):** `create_midi_part` (source-free melody/bass/chords/arpeggio/pad/counter_melody, style `dream_pop`)  
**Action (checkpoint):** `melody_create`, `melody_simplify`, `melody_replace_range` (Music Engine + ReaScript + C++ verify)  
**Action (CB-02):** `update_section`; authoring ranges on create_section / create_midi_part / create_chord_progression  
**Action (CB-03):** named-track `target` on write tools; musical context fill when key/mode omitted  
**Action (CB-04):** `apply_production_plan` (`dream_pop_verse` / `dream_pop_chorus` or an intents array; one `execute_transaction`)  
**Read (Phase 19):** `advise_project` (FACT / INFERENCE / SUGGESTION; never mutates)  
**Action (Phase 20):** `apply_advice` (explicit Apply of a suggestion ProductionPlan; before/after snapshot verification; one undo)  
**Read (Phase 21):** `list_project_versions`, `diff_project_versions`  
**Action (Phase 21):** `capture_project_version` (sidecar only), `restore_project_version` (tempo/volume/pan; one undo; not Git)

`create_accompaniment` is source-conditioned drums/bass only. Time signature write, mute/solo write remain unimplemented; tools must report the gap rather than using GUI fallback.

Inventory: `docs/capability-matrix.md`. Most action tools compile through Production IR → Command IR → Validator → Executor. First-sound `melody_*` tools use Music Engine + `run_reascript` (Lua) + C++ verify. Read tools must not mutate REAPER.

The isolated Hermes profile is `reaper` (`~/.hermes/profiles/reaper`). The default Telegram/Todoist/Obsidian profile (`~/.hermes`) is never patched.

---

## 13. Frozen vs later phases

Frozen: Phases 0–16 (control path through effect automation).

Implemented after the freeze: Project Snapshot (17), thin MCP + Linux Hermes deploy (18), CB-00 MCP semantic wrappers (no C++ rewrite), CB-01 `create_midi_part`, CB-02 `update_section` and authoring ranges, CB-03 TargetResolver + musical context, CB-04 production macros (`apply_production_plan`), Phase 19 read-only advisor (`advise_project`), Phase 20 advice apply/verify/undo (`apply_advice`), Phase 21 named logical versions (`capture_project_version` / `restore_project_version`). Architecture + dogfooding checkpoint (first audible melody via Music Engine + ReaScript + C++ verify) is the current pause point. It is not a numbered phase.

Not started: render/mix analysis (22), mastering (23), DSP graph / JSFX (24–26).

Do not implement those as hidden refactors of Phase 0–16.

---

## 14. First-sound cocktail (checkpoint, not Phase 22)

Phase 0–21 remains the Production IR / Command IR stack. The checkpoint adds a **narrow parallel path** for one conversational melody workflow. It is not a generic router framework.

```text
Hermes
  → melody_create / melody_simplify / melody_replace_range
  → Python music engine (prototype/compose.py)
  → C++ inspect (get_project_state) + set_tempo
  → C++ run_reascript (job payload over IPC)
  → Lua Scripts/reaper_ai/write_midi.lua
  → C++ verify (get_project_state / get_midi_notes)
  → C++ play (OnPlayButton / native transport)
```

C++ does not compose the melody and does not insert those notes on the happy path. ReaScript mutates MIDI. If `run_reascript` is missing (old DLL), Python may fall back to `insert_midi_note` (documented debt). JSFX and OSC are not used.

Canonical dogfood: [docs/first-sound.md](first-sound.md).

