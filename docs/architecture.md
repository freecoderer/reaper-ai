# Architecture — Phase 0–16 freeze

**Version:** 0.16.0 freeze; implemented surface C++ 0.19.0 / MCP 0.32.0  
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

The socket is loopback-only. Default executor wait is 5 s; `analyze_source`, `create_accompaniment`, `create_midi_part`, `apply_sound`, `apply_mix`, `apply_effect_automation`, `get_project_snapshot`, `get_selected_context`, `get_section_context`, `run_reascript`, `insert_generated_fx`, `set_effect_macro`, and related heavy commands use 20 s. Native mix render (`analyze_mix`) waits 120 s; `compare_mix` / `apply_master` wait 180 s.

Remote Linux MCP must not bind this socket. Windows Tailscale Serve forwards tailnet TCP 19847 to `127.0.0.1:19847`.

---

## 4. Layer ownership

| Layer | Location | Responsibility |
|---|---|---|
| Extension entry / API load | `src/extension/` | REAPER plugin entry, timer → `dispatch_pending` |
| IPC | `src/ipc/` | Accept NDJSON, parse, validate, submit, write response |
| Protocol / Command IR | `src/protocol/`, `src/commands/` | Types, JSON codec, validator, `$N.field` result refs |
| Executor | `src/executor/` | Queue to main thread; handlers mutate REAPER |
| REAPER adapters | `src/reaper/` | Tracks, items, MIDI, markers, sections, FX, sends, envelopes, undo, native render |
| Timeline | `src/timeline/` | Bar/beat/tick ↔ QN ↔ seconds (PPQ = 960) |
| Inspector | `src/state/inspector.cpp` | `get_project_state` (now includes `selection`) |
| Snapshot / context | `src/state/snapshot.cpp`, `src/state/context.cpp` | `get_project_snapshot`, compact `ProjectContext` |
| Thin MCP adapter | `agent/mcp/` | stdio MCP → existing Command IR only |
| Analysis attach | `src/state/analyze.cpp` | Resolve selected/id item, run analysis, JSON |
| MIR (no REAPER) | `src/analysis/` | MIDI/audio onset, groove, harmony heuristics, mix WAV (LUFS/peak/spectrum/stereo) |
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

**Music / analysis / parts:** `create_chord_progression`, `analyze_source`, `create_accompaniment`, `create_midi_part`, `transform_section`, `analyze_mix`, `compare_mix`, `validate_dsp_graph`, `insert_generated_fx`, `set_effect_macro`

**Mix / FX / sound / automation:** `apply_mix`, `apply_master`, `get_installed_plugins`, `get_fx_chain`, `get_fx_parameters`, `insert_fx`, `remove_fx`, `enable_fx`, `disable_fx`, `set_fx_parameter`, `apply_sound`, `get_automation`, `add_automation_point`, `apply_effect_automation`

Rules:

- Unknown types → `UNKNOWN_COMMAND`.
- Nested `execute_transaction` may not contain `undo`, `redo`, another `execute_transaction`, `analyze_mix`, `compare_mix`, or `apply_master`.
- Nested commands may use `$0.trackId`-style refs resolved after earlier results.
- Mutations wrap REAPER undo blocks (`AI: …`). One logical transaction is one undo.
- IDs are stable prefixes (`track_`, `item_`, `section_`, `note_`, …) derived from REAPER GUIDs where available, not list indices.
- Envelope values are 0–1 normalized. FX envelopes use `GetFXEnvelope` (this SDK has no `TrackFX_GetEnvelope`).

---

## 6. Production IR (Python)

Allowlisted intents (`agent/schemas.py`) compile only to this Command IR subset (`agent/compiler.py`):

`set_tempo`, `create_track`, `rename_track`, `create_section`, `update_section`, `create_chord_progression`, `create_accompaniment`, `create_midi_part`, `transform_section`, `apply_mix`, `apply_sound`, `apply_effect_automation`, `insert_generated_fx`, `set_effect_macro`, `set_track_volume`, `undo`, `redo`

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
| `apply_master` | `src/production/mastering.*` | mix analysis + master-bus ReaLimit/ReaComp |
| `validate_dsp_graph` | `src/dsp/graph.*` | typed DSP Graph IR; reject invalid; never emit JSFX |
| `insert_generated_fx` | `src/dsp/jsfx.*` | graph/intent → namespaced JSFX file + TrackFX insert; sidechain graphs also create a send |
| `set_effect_macro` | generated sliders | Melt / Instability / Darkness / Feedback / Mix |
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
| Agent / frontend / MCP unit | `python tests/unit/test_agent.py`, `test_range.py`, `test_targets.py`, `test_macros.py`, `test_advisor.py`, `test_apply_advice.py`, `test_versions.py`, `test_frontend_api.py`, `test_mcp.py`, `test_workflow.py`, `test_reliability.py`, `test_hermes_profile.py`, `test_linux_deploy.py` | No |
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
**Read (Phase 22):** `analyze_mix`, `compare_mix`
**Action (Phase 23):** `apply_master` (master-bus streaming/dynamic/loud; one undo)
**Read (Phase 24):** `validate_dsp_graph` (offline DSP Graph IR; never emits JSFX)
**Action (Phase 25):** `insert_generated_fx`, `set_effect_macro` (compiler-written JSFX; never LLM source)  
**Action (Phase 26):** `insert_reactive_fx` (MCP wrapper) → Command IR `insert_generated_fx` with `sourceTrackId` (sidechain send + generated FX; one undo)
**Read (Phase 27):** `plan_production_workflow` (inspectable named workflow; never mutates)
**Action (Phase 27):** `apply_production_workflow` (analyze → section → parts → sound → mix → verify; one undo; not a new C++ type)
**Read (Phase 28):** `check_reaper` (Command IR `ping`; honest `REAPER_DISCONNECTED`), `get_last_observation` (process-local)
**Action (Phase 28):** `apply_master` / `restore_project_version` require `confirm=true` to mutate (`dryRun` exempt). Not a new C++ type.

`create_accompaniment` is source-conditioned drums/bass only. Time signature write, mute/solo write remain unimplemented; tools must report the gap rather than using GUI fallback.

Inventory: `docs/capability-matrix.md`. Most action tools compile through Production IR → Command IR → Validator → Executor. First-sound `melody_*` tools use Music Engine + `run_reascript` (Lua) + C++ verify. Read tools must not mutate REAPER.

The isolated Hermes profile is `reaper` (`~/.hermes/profiles/reaper`). The default Telegram/Todoist/Obsidian profile (`~/.hermes`) is never patched.

---

## 13. Frozen vs later phases

Frozen: Phases 0–16 (control path through effect automation).

Implemented after the freeze: Project Snapshot (17), thin MCP + Linux Hermes deploy (18), CB-00 MCP semantic wrappers (no C++ rewrite), CB-01 `create_midi_part`, CB-02 `update_section` and authoring ranges, CB-03 TargetResolver + musical context, CB-04 production macros (`apply_production_plan`), Phase 19 read-only advisor (`advise_project`), Phase 20 advice apply/verify/undo (`apply_advice`), Phase 21 named logical versions (`capture_project_version` / `restore_project_version`), first-sound dogfood, Phase 22 native render + mix analysis (`analyze_mix` / `compare_mix`), Phase 23 mastering MVP (`apply_master`), Phase 24 DSP Graph IR validation (`validate_dsp_graph`), Phase 25 generated JSFX insert (`insert_generated_fx` / `set_effect_macro`), Phase 26 audio-reactive generated FX (`insert_generated_fx` + sidechain send / MCP `insert_reactive_fx`), Phase 27 production workflows (`plan_production_workflow` / `apply_production_workflow`), Phase 28 reliability (`check_reaper` / confirm gates / `get_last_observation`).

Personal Production OS 1.0 is the current numbered surface. This PLAN has no Phase 29.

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
  → C++ play (SetEditCurPos + OnPlayButton)
  → C++ peak meters (Track_GetPeakInfo) while playing
```

C++ does not compose the melody and does not insert those notes on the happy path. ReaScript mutates MIDI and prepares the track for playback (unmute, volume, cursor). If `run_reascript` is missing (old DLL), Python may fall back to `insert_midi_note` (documented debt). JSFX and OSC are not used.

First-sound reports `certification` flags. `audibleOutputConfirmed` requires observed peak meters, not only MIDI presence.

Canonical dogfood: [docs/first-sound.md](first-sound.md).

## 15. Phase 22 — Render + Mix Analysis

Measurement loop: native REAPER render (`Main_OnCommand` 42230 with saved/restored render settings) → WAV under `reaper-ai/renders/` → C++ `src/analysis/mix.cpp` (LUFS estimate, peak, spectrum, stereo, dynamics) → `analyze_mix` / `compare_mix`.

Canonical: “Make the chorus feel bigger than the verse” is evaluated with `compare_mix` `a=verse` `b=chorus` `intent=bigger`. Failed/silent analysis is an error. This does not auto-mix or master.

MCP 0.25.0 exposes the two read tools. C++ stays 0.18.0.

## 16. Phase 23 — Mastering MVP

Loop: native render → mix analysis → deterministic `src/production/mastering.cpp` plan → master-track ReaLimit (optional ReaComp / master volume) in one undo → render again → verify.

Canonical: “Master this for streaming but keep it dynamic.” MCP `apply_master` (0.26.0). C++ stays 0.18.0. Not universal mastering intelligence; not Phase 24 DSP.

## 17. Phase 24 — DSP Graph IR + Validation

Offline typed graph in `src/dsp/graph.cpp`. Command IR / MCP `validate_dsp_graph` (0.27.0). C++ stays 0.18.0.

Whitelist, connections, cycles (delay/feedback/chorus/pitch_modulation may close a loop), feedback ≤ 0.95, delay ≤ 2 s, macro targets, no executable `jsfx`/`eel`/`cpp` fields. Result always has `emittedJsfx: false`. Invalid graphs are `DSP_GRAPH_INVALID`.

Does not insert FX into REAPER. Does not emit JSFX. Phase 25 compiles and inserts.

## 18. Phase 25 — JSFX Custom Effect Synthesis

Pipeline: Production IR `InsertGeneratedFX` / `SetEffectMacro` → Command IR `insert_generated_fx` / `set_effect_macro` → `src/dsp/jsfx.cpp` compiler → `{resource}/Effects/reaper_production_os/generated/<slug>.jsfx` + graph sidecar → `TrackFX_AddByName`.

Canonical: “Create a dark unstable tape delay.” Preset `dark_tape_delay` / `melting_echo`. Macros: Melt, Instability, Darkness, Feedback, Mix. “Increase instability” is `SetEffectMacro`. One undo restores FX/macro state. Command results include `emittedJsfx: true` and `sourceHash` but never JSFX source text. MCP 0.28.0. C++ stays 0.18.0.

## 19. Phase 26 — Audio-Reactive Generated Effects

Pipeline: Production IR `InsertReactiveFX` → Command IR `insert_generated_fx` with `sourceTrackId` → compiler extra `in_pin:sidechain` → `ensure_sidechain_send` (dest channels 3/4, `I_DSTCHAN=2`) + JSFX insert in one undo (`AI: Insert reactive FX`).

Canonical: “Whenever the kick hits, make the guitar temporarily darker.” / “Darken the guitar briefly whenever the kick hits.” Preset `darken_on_kick`. Envelope follower on the sidechain modulates lowpass cutoff (negative depth). MCP `insert_reactive_fx` (0.29.0). C++ stays 0.18.0. Results never include JSFX source. Missing `sourceTrackId` is `VALIDATION_ERROR`.

## 20. Phase 27 — Natural Language Production Workflows

Pipeline: named workflow `work_this_up` → inspectable envelope (goal / constraints / steps / expectedChanges / risk / verification) → existing Production IR (`CreateSection` if no Verse, `CreateAccompaniment` drums+bass, `MakeDreamier`, `MoveInstrumentBackward`) → one `execute_transaction` → snapshot digest verify.

Canonical: “Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify.” Inspect: “Show me a plan to work this up.” MCP `plan_production_workflow` then `apply_production_workflow` (0.30.0). C++ stays 0.18.0. Missing source is `NO_SOURCE`; missing guitar is `TRACK_NOT_FOUND`. Inspect may return `ready: false`. One undo restores writes. Not a new Command IR type.

## 21. Phase 28 — Reliability / Personal Production OS 1.0

Honest failure over fake success. MCP `check_reaper` wraps Command IR `ping` and returns `connected: false` + `REAPER_DISCONNECTED` when the extension is unreachable — it never invents tracks. Destructive bulk MCP writes `apply_master` and `restore_project_version` require `confirm=true` (or `dryRun`); otherwise `CONFIRM_REQUIRED` and no write. `get_last_observation` is process-local (tool, plan, Command IR, verification, error, `latencyMs`, `mutated`). Loop utterance “Check whether REAPER is connected.” / `리퍼 연결 확인` uses the same path. Local-loop “I like B. Use that.” stays an explicit restore without a second MCP confirm flag. Time-signature write remains `CAPABILITY_GAP`. MCP 0.31.0. C++ stays 0.18.0. Not a new Command IR type. `ping` / `get_project_state` / `execute_transaction` stay off the Hermes tool list.

## 22. Allowlisted plugin install

When a plugin is missing, the agent may install **only** what the Windows allowlist names. `list_plugin_allowlist` reads `{resource}/reaper-ai/plugin-allowlist.json`. `install_plugin` copies `{resource}/reaper-ai/plugin-inbox/<fileName>` into Effects or `reaper-ai/installed-vst`, or if the inbox file is missing and the entry pins `url` + `sha256`, the Windows host downloads that HTTPS URL and verifies the hash. Then it refreshes `EnumInstalledFX`. Confirm required. Not undoable. Agent-supplied `url`/`query`/`search` is rejected. Web VST search, ReaPack GUI, and FX-browser clicking are not this OS. MCP 0.32.0. C++ 0.19.0.

