# Capability matrix — Phase 0–16 vs MCP / Hermes

**Version:** 0.18.0 C++ / MCP 0.24.0  
**Audit date:** 2026-08-19  
**Scope:** implemented code, not PLAN/README claims.  
**CB-00:** MCP exposure of selected existing Command IR. Frozen Phase 0–16 C++ was not rewritten.  
**CB-01:** `create_midi_part` source-free MIDI (dream_pop policy) through existing Phase 4 MIDI insert.  
**CB-02:** `update_section`; authoring ranges (`startBar`/`endBar`, `lastBars`, `useSelection`, `sectionName`).  
**CB-03:** TargetResolver + musical context (`resolve_target`, `resolve_musical_context`). C++ stays 0.18.0.  
**CB-04:** Production macros (`apply_production_plan`). C++ stays 0.18.0.  
**Phase 19:** Read-only advisor (`advise_project`). C++ stays 0.18.0.  
**Phase 20:** Advice → Apply → Verify → Undo (`apply_advice`). C++ stays 0.18.0.  
**Phase 21:** Named logical versions (`capture_project_version` / `restore_project_version`). C++ stays 0.18.0.  
**Dogfood checkpoint:** first audible melody via `melody_create` (Music Engine + ReaScript + C++ verify). C++ 0.18.0 + `run_reascript`. MCP 0.24.0. Phase 22 is paused.

Classes:

| Class | Meaning |
|---|---|
| **A** | Core + MCP available (Hermes can call a semantic tool) |
| **B** | Core implemented, MCP missing |
| **C** | Partial (read without write, subset of roles, or only via another tool) |
| **D** | Intentionally internal (raw Command IR for planners/tests; not an MCP surface) |
| **E** | Genuinely missing from core |

Hermes reachable = tool is listed by `python -m agent.mcp` and described in `hermes/reaper/SOUL.md`. After Linux `deploy.sh`, the isolated `reaper` profile copies that SOUL.

Do not expose `execute_raw_reaper_api`, `execute_any_command`, or `execute_arbitrary_command_ir`.

---

## Summary

| Capability | Class | Command IR | MCP (after CB-00) | Notes |
|---|---|---|---|---|
| Tempo write | **A** | `set_tempo` | `apply_project_settings` | Undo: `AI: Set tempo` |
| Tempo / meter read | **A** | inspector / snapshot | `get_project_snapshot` | `tempo`, `timeSignature` |
| Time signature write | **E** | none | none | Read-only today |
| Transport play/stop | **B** | `play`, `stop` | none | No undo; not a production write |
| Loop / punch range | **E** | none | none | TimeSpec is per-command, not project loop |
| Track create | **A** | `create_track` | `create_track` | |
| Track rename | **A** | `rename_track` | `update_track` | |
| Track volume | **A** | `set_track_volume` | `update_track` | Linear gain 0–4 |
| Track pan | **A** | `set_track_pan` | `update_track` / `apply_mix` | |
| Track mute / solo write | **E** | none | none | Inspector reports mute/solo |
| Track delete | **B** | `delete_track` | none | Destructive; keep off MCP for now |
| Sends | **A** | `apply_mix` `create_send` | `apply_mix` | No standalone send Command IR |
| Generic routing matrix | **E** | none | none | |
| Section create | **A** | `create_section` | `create_section` | |
| Section delete | **B** | `delete_section` | none | |
| Section rename / resize | **A** | `update_section` | `update_section` | CB-02 |
| Range targeting (NL) | **A** | TimeSpec + MCP range fields + TargetResolver | startBar/endBar/lastBars/useSelection/sectionName + `resolve_target` / `update_track.target` | Ask when ambiguous |
| MIDI item / notes (raw) | **D** | `create_midi_item`, `insert_midi_note`, … | none | Used by planners |
| MIDI quantize | **E** | none | none | |
| Chord progression | **A** | `create_chord_progression` | `create_chord_progression` | |
| Key / scale as project setting | **E** | none | none | Inputs to progression / analysis only |
| Source analysis | **A** | `analyze_source` | `analyze_selected_midi` / `_audio` | |
| Source-fit drums / bass | **A** | `create_accompaniment` | `create_accompaniment` | Requires analyzable source |
| Source-fit keys / harmony / melody | **C** | rejected in C++ accompaniment | rejected in accompaniment MCP | Use CB-01 `create_midi_part` |
| Source-free MIDI composition | **A** | `create_midi_part` | `create_midi_part` | Roles: melody/bass/chords/arpeggio/pad/counter_melody. Style: `dream_pop` |
| First-sound conversational melody | **A** | `run_reascript` + inspect | `melody_create` / `melody_simplify` / `melody_replace_range` | Music Engine + Lua; C++ verifies. Not create_midi_part. |
| Arrangement transforms | **A** | `transform_section` | `apply_arrangement` | Needs an existing section |
| Mix intents | **A** | `apply_mix` | `apply_mix` | |
| Sound design intents | **A** | `apply_sound` | `apply_sound` | |
| Raw FX insert / param | **D** | `insert_fx`, `set_fx_parameter`, … | none | |
| Effect automation | **A** | `apply_effect_automation` | `apply_effect_automation` | |
| Production macros | **A** | existing types via `execute_transaction` | `apply_production_plan` | CB-04; not a new C++ type |
| Personal advisor | **A** | none (read snapshot/analysis) | `advise_project` | Phase 19; never mutates |
| Advice apply / verify | **A** | existing types via `execute_transaction` | `apply_advice` | Phase 20; not a new C++ type |
| Undo / redo | **A** | `undo`, `redo` | `undo`, `redo` | |
| Markers / regions (raw) | **D** | `create_marker`, `create_region`, … | none | Sections wrap regions |
| Plugin registry read | **C** | `get_installed_plugins` | snapshot `plugins` | No dedicated MCP tool |
| Render / mastering / DSP | **E** | none | none | Phases 22–26 |

CB-00 newly moved **B → A**: tempo write, track create, track rename/volume/pan, section create, chord progression.  
CB-01 newly moved **E → A**: source-free MIDI (`create_midi_part`).  
CB-02 newly moved **C → A**: section rename/resize.  
CB-03 newly moved **C → A**: named-track targeting (`resolve_target`) and labeled musical context (`resolve_musical_context`).  
CB-04 newly moved **E → A**: ProductionPlan macros (`apply_production_plan`).  
Phase 19 newly moved **E → A**: read-only personal advisor (`advise_project`).  
Phase 20 newly moved **E → A**: explicit advice apply + snapshot verify (`apply_advice`).

---

## Project

### Tempo

- **Class:** A
- **Implementation:** `src/reaper/project.cpp` `set_project_tempo`; handler `src/executor/handlers.cpp` `handle_set_tempo`
- **Production IR:** `SetTempo` (`agent/schemas.py`) → `set_tempo` (`agent/compiler.py`)
- **Command IR:** `set_tempo` `{ bpm }` 1.0–960.0
- **Validator:** `src/commands/validator.cpp`
- **Executor:** yes; undo block `AI: Set tempo`
- **MCP:** `apply_project_settings` `{ tempo_bpm }` → `set_tempo`
- **Hermes:** yes
- **Preconditions:** REAPER reachable
- **Read/write:** write; read via snapshot `tempo`
- **Tests:** `tests/e2e/test_nl.py`, `tests/e2e/test_mcp.py`, `tests/unit/test_mcp.py`
- **Limitations:** project tempo only, not a full tempo map (debt.md item 6)

### Time signature

- **Class:** C (read) / E (write)
- **Implementation:** inspector `timeSignature` `{ numerator, denominator }`; `project_time_signature_at` in `src/timeline/reaper_map.cpp`
- **Production IR:** none
- **Command IR:** none for write (`SetTimeSignature` exists only in PLAN.md)
- **MCP:** not writable. `apply_project_settings` rejects `time_signature` with a capability-gap error (no GUI fallback)
- **Hermes:** read via snapshot
- **Tests:** inspector/snapshot e2e; music e2e reads meter for bar length
- **Limitations:** CB-00 does not add a C++ setter

### Transport

- **Class:** B
- **Implementation:** `play` / `stop` in executor; inspector `transport` `{ playing, paused, recording }`
- **Production IR:** none
- **Command IR:** `play`, `stop` (no undo block)
- **MCP:** none (not added in CB-00)
- **Hermes:** read-only via snapshot
- **Limitations:** no seek/record Command IR

### Loop / range

- **Class:** E for project loop; C for per-command TimeSpec
- **Implementation:** `TimeSpec` (`start` bar/beat/tick or `startSeconds`, plus one length field) on MIDI/section/automation commands. Inspector `selection.hasTimeSelection` / `timeStartSeconds` / `timeEndSeconds` (REAPER time selection).
- **Command IR:** no loop/punch setter
- **MCP:** `create_section` / `create_chord_progression` / `create_midi_part` / `update_section` accept `startBar`+`endBar`/`lengthBars`, `lastBars`, `useSelection`, or a section name/type. Named tracks: `resolve_target`, `update_track.target`
- **Limitations:** not a REAPER loop/punch setter. Duplicate names without occurrence fail instead of guessing.

---

## Tracks

### Create

- **Class:** A
- **Implementation:** `src/reaper/project.cpp` insert; `create_track`
- **Production IR:** `CreateTrack`
- **Command IR:** `create_track` `{ name }`
- **MCP:** `create_track`
- **Hermes:** yes
- **Undo:** `AI: Create track`
- **Tests:** `tests/e2e/test_create_track_undo.py`, `tests/e2e/test_mcp.py`

### Rename / volume / pan

- **Class:** A
- **Implementation:** `rename_track`, `set_track_volume` (0–4 linear), `set_track_pan` (−1…1)
- **Production IR:** rename none; volume via `MakeQuieter`; pan via `SetPan` → `apply_mix`
- **MCP:** `update_track` `{ trackId?, target?, name?, volume?, pan? }`. Multiple fields → one `execute_transaction` undo. `target` is a TargetResolver query.
- **Hermes:** yes
- **Tests:** `tests/e2e/test_track_ops.py`, `tests/e2e/test_mcp.py`

### Mute / solo

- **Class:** C read / E write
- **Implementation:** inspector fields `mute`, `solo` (`src/reaper/project.cpp` `fill_track_info`)
- **Command IR:** none (`SetTrackMute` / `SetTrackSolo` are PLAN-only)
- **MCP:** `update_track` rejects `mute` / `solo` with a capability-gap error

### Delete

- **Class:** B
- **Command IR:** `delete_track`
- **MCP:** not exposed (destructive)

### Routing / sends

- **Class:** A for mix sends; E for a generic routing matrix
- **Implementation:** `apply_mix` intent `create_send`; inspector `tracks[].sends`
- **Production IR:** `CreateSend`
- **MCP:** `apply_mix` `{ intent: "create_send", trackId, destName/destTrackId }`
- **Tests:** `tests/e2e/test_mixing.py`

---

## Timeline / sections

### Section create

- **Class:** A
- **Implementation:** `src/reaper/sections.cpp` (region + ext state)
- **Production IR:** `CreateSection`
- **Command IR:** `create_section` `{ name, type?, start, lengthBars|… }`
- **MCP:** `create_section`
- **Hermes:** yes
- **Undo:** `AI: Create section`
- **Limitations:** omitted start appends after the last section. Ext-state vs region undo mismatch is debt.md item 24.

### Section rename / resize

- **Class:** A
- **Implementation:** `src/reaper/sections.cpp` `update_section`; `SetProjectMarker3` for the region
- **Production IR:** `UpdateSection`
- **Command IR:** `update_section` `{ sectionId, name?, type?, start?, lengthBars|… }`
- **MCP:** `update_section` (sectionId or sectionName/sectionType + occurrence)
- **Hermes:** yes
- **Undo:** `AI: Update section`
- **Tests:** `tests/e2e/test_authoring.py`, `tests/unit/test_mcp.py`, `tests/unit/test_agent.py`

### Section delete

- **Class:** B
- **Command IR:** `delete_section`
- **MCP:** none

### Arrangement (existing section)

- **Class:** A
- **Implementation:** `src/production/arrangement.cpp`; `transform_section`
- **Production IR:** `IncreaseSectionEnergy`, `DecreaseSectionEnergy`, `DuplicateWithVariation`, `AddLayer`, `RemoveLayer`, `AddTransition`
- **MCP:** `apply_arrangement`
- **Preconditions:** a resolvable section
- **Tests:** `tests/e2e/test_arrangement.py`, `tests/e2e/test_mcp.py` (tool mapping)

### Range targeting

- **Class:** A
- **Implementation:** TimeSpec + section occurrence on arrangement/automation; `agent/targets.py` TargetResolver for track names
- **MCP:** sectionId / sectionType / occurrence / startBar / endBar / lastBars / useSelection / sectionName on authoring and some production tools; `resolve_target`; write tools accept `target`
- **Tests:** `tests/unit/test_targets.py`, `tests/e2e/test_targets.py`

---

## MIDI (raw)

| Operation | Command IR | Class for MCP |
|---|---|---|
| Create MIDI item | `create_midi_item` | D |
| Insert note | `insert_midi_note` | D |
| Get notes | `get_midi_notes` (also inspector) | D / read via snapshot |
| Delete / move / velocity | `delete_midi_note`, `move_midi_note`, `set_midi_velocity` | D |
| Quantize | none | E |

Planners (`create_chord_progression`, `create_accompaniment`, arrangement) use these internally. Hermes must not emit raw MIDI PPQ.

---

## Music

### Key / scale

- **Class:** C as inputs; E as project properties
- **Implementation:** `src/music/` (pitch, scale, chord, progression)
- **Write:** only as `create_chord_progression.key` / `.mode`
- **Read:** source analysis `harmony` when `attachAnalysis` is on; MCP `resolve_musical_context` labels FACT / INFERENCE / DEFAULT. Not a stored project key

### Chord / chord progression

- **Class:** A
- **Implementation:** `src/music/progression.cpp`; `handle_create_chord_progression`
- **Production IR:** `CreateChordProgression`
- **Command IR:** `create_chord_progression`
- **MCP:** `create_chord_progression` (defaults progression to I–V–vi–IV like the Python compiler)
- **Hermes:** yes
- **Undo:** `AI: Create chord progression` (track + item + notes)
- **Tests:** `tests/e2e/test_music.py`
- **Limitations:** writes block chords, not melody/arp/pad voicings (`create_midi_part` covers those)

### Source-free MIDI part

- **Class:** A
- **Implementation:** `src/production/midi_part.cpp`; handler `handle_create_midi_part`
- **Production IR:** `CreateMidiPart`
- **Command IR:** `create_midi_part` `{ role, style?, key?, mode?, progression?, bars?, trackId?, trackName? }`
- **Roles:** `melody`, `bass`, `chords`, `arpeggio`, `pad`, `counter_melody` (aliases: synth/lead → melody, arp → arpeggio)
- **Style:** `dream_pop` policy (density / motif repetition / complexity / extensions / soft velocity). Not a hardcoded clip. Other styles fail with a capability message.
- **MCP:** `create_midi_part`
- **Hermes:** yes
- **Undo:** `AI: Create MIDI part`
- **Preconditions:** none. Empty tracks are valid; omitted trackId creates `AI Melody` / `AI Bass` / …
- **Tests:** `tests/unit/test_midi_part.cpp`, `tests/e2e/test_midi_part.py`, `tests/e2e/test_mcp.py`
- **Limitations:** first style preset only; named tracks use TargetResolver (`second asdf`, `last synth`)

---

## Production

### Source analysis

- **Class:** A
- **Implementation:** `src/state/analyze.cpp`, `src/analysis/`
- **Command IR:** `analyze_source`
- **MCP:** `analyze_selected_midi`, `analyze_selected_audio` (reject wrong `sourceKind`)
- **Preconditions:** selected (or resolvable) MIDI/audio item
- **Read/write:** read-only
- **Tests:** `tests/e2e/test_analysis.py`, `tests/e2e/test_snapshot.py`

### Source-fit accompaniment

- **Class:** A for drums/bass; C/E for other roles
- **Implementation:** `src/production/accompaniment.cpp`
- **Supported roles:** `drums`, `bass` only (`accompaniment_role_supported`)
- **Rejected in C++:** `keys`, `harmony`, `melody` (“not implemented yet”)
- **Production IR:** `CreateAccompaniment` (Python still lists keys/harmony/melody; C++ rejects)
- **MCP:** `create_accompaniment` — **source-conditioned only**; MCP rejects melody/pad/synth/keys/harmony/arpeggio
- **Preconditions:** analyzable MIDI or audio source (`itemId` / `trackId` / selection). Empty-track bass without a source fails (`NO_SOURCE`). Not general MIDI composition.
- **Tests:** `tests/e2e/test_accompaniment.py`, `tests/unit/test_mcp.py`
- **Source-free composition:** `create_midi_part` (CB-01, class A) — **implemented** (0.17.0)

### Mix

- **Class:** A
- **Implementation:** `src/production/mixing.cpp`
- **Intents:** `balance`, `adjust_eq`, `compress`, `set_pan`, `create_send`, `set_reverb`, `reduce_masking`, `move_backward`, `move_forward`, `increase_clarity`
- **MCP:** `apply_mix`
- **Tests:** `tests/e2e/test_mixing.py`, `tests/e2e/test_mcp.py`

### Sound design / FX

- **Class:** A for high-level intents; D for raw FX Command IR
- **Implementation:** `src/production/sound_design.cpp`, `src/plugins/capabilities.*`, `src/reaper/fx.cpp`
- **Intents:** `make_dreamier`, `move_backward`, `increase_reverb`, `increase_distortion`, `create_telephone_effect`, `copy_fx_chain`
- **Raw Command IR (D):** `get_installed_plugins`, `get_fx_chain`, `get_fx_parameters`, `insert_fx`, `remove_fx`, `enable_fx`, `disable_fx`, `set_fx_parameter`
- **MCP:** `apply_sound` only
- **Tests:** `tests/e2e/test_sound_design.py`, `tests/e2e/test_fx.py`

### Effect automation

- **Class:** A
- **Implementation:** `src/production/automation.cpp`
- **Intents:** `increase_reverb`, `rise_feedback`, `only_in_section`
- **MCP:** `apply_effect_automation`
- **Preconditions:** track + section or time range; matching automatable wet/feedback param
- **Limitations:** no phrase-local “last word”; send envelopes unpaid (debt.md 16)
- **Tests:** `tests/e2e/test_automation.py`

### Production macros

- **Class:** A
- **Implementation:** `agent/macros.py`, `agent/production.py`; MCP `apply_production_plan`
- **Macros:** `dream_pop_verse`, `dream_pop_chorus` (Verse/Chorus + pad + melody + `MakeDreamier` + `MoveInstrumentBackward`)
- **Command IR:** existing types only (`create_section`, `create_midi_part`, `apply_sound`, `apply_mix`, optional `set_tempo`) inside `execute_transaction` (cap 32, not an MCP tool)
- **MCP:** `apply_production_plan` `{ macro? | intents?, bars?, startBar?, key?, mode?, tempo_bpm?, dryRun? }`
- **Hermes:** yes. “8-bar dream pop verse” / “8마디 드림팝 버스 만들어줘”. “create an 8-bar verse” without dream pop stays `create_section`
- **Undo:** one nested transaction
- **Tests:** `tests/unit/test_macros.py`, `tests/e2e/test_macros.py`, `tests/unit/test_mcp.py`
- **Limitations:** not a new C++ Command IR type; mix/sound resolve pending track names at execute time

### Personal advisor

- **Class:** A
- **Implementation:** `agent/advisor.py`; MCP `advise_project`
- **Command IR:** none. Reads `get_project_snapshot` (optional analysis). Never writes.
- **MCP:** `advise_project` `{ question?, focus?, perspective?, attachAnalysis? }`
- **Labels:** FACT / INFERENCE / SUGGESTION. DEFAULT musical context is not reported as FACT. Suggestions have `apply: false`. Applyable rows include `plan` + `applyable: true`.
- **Hermes:** yes. Diagnosis phrases; do not apply unless the user asks, then `apply_advice`.
- **Undo:** n/a (no mutation)
- **Tests:** `tests/unit/test_advisor.py`, `tests/e2e/test_advisor.py`, `tests/unit/test_mcp.py`
- **Limitations:** not an LLM runtime; named versions are sidecar captures, not Git/undo history

### Advice apply / verify

- **Class:** A
- **Implementation:** `agent/apply_advice.py`, `agent/verify.py`; MCP `apply_advice`
- **Command IR:** existing types only, via `run_production_plan` / `execute_transaction` (cap 32, not an MCP tool)
- **MCP:** `apply_advice` `{ intents? | plan?, question?, topic?, index?, dryRun? }` XOR intents/plan vs question
- **Hermes:** yes. “apply that” / “그 제안 적용해” after `advise_project`
- **Undo:** one nested transaction (or one command); verification is a snapshot digest diff
- **Tests:** `tests/unit/test_apply_advice.py`, `tests/e2e/test_apply_advice.py`, `tests/unit/test_mcp.py`
- **Limitations:** not named version history; phrase-local “only the last word” still missing; bass-in-verse is track-level MakeQuieter, not note thinning

---

### Named logical versions

- **Class:** A (mix-level restore)
- **Implementation:** `agent/versions.py`; MCP `capture_project_version`, `list_project_versions`, `diff_project_versions`, `restore_project_version`
- **Command IR:** `set_tempo` / `set_track_volume` / `set_track_pan` (one undo via `execute_transaction` when needed). Not Git. Not Phase 5 `get_history`.
- **Store:** sidecar JSON (`REAPER_AI_VERSIONS_PATH` or `%APPDATA%/REAPER/reaper-ai/versions.json`)
- **Hermes:** yes. “save this as A”, “Give me three versions”, “I like B. Use that.”
- **Undo:** restore is one undo; capture does not mutate REAPER
- **Tests:** `tests/unit/test_versions.py`, `tests/e2e/test_versions.py`, `tests/unit/test_mcp.py`
- **Limitations:** restore cannot rebuild MIDI, FX, or missing tracks; balance comparison is INFERENCE

## Snapshot / history (Phase 17–21)

| Tool | Class | Mutates? |
|---|---|---|
| `get_project_snapshot` | A | no |
| `get_selected_context` | A | no |
| `get_section_context` | A | no |
| `advise_project` | A | no |
| `list_project_versions` / `diff_project_versions` | A | no |
| `capture_project_version` | A | no (sidecar only) |
| `restore_project_version` | A | yes (tempo/volume/pan) |
| `undo` / `redo` | A | yes (REAPER undo) |
| `get_history` | D | no (in-process; not MCP) |

---

## Intentionally not MCP (D)

Keep these off the Hermes tool list:

- `ping`, `get_project_state` (snapshot supersedes for agents)
- `execute_transaction` (MCP may *use* it internally for one undo; it is not a tool)
- raw MIDI, markers, regions, FX parameter writes
- `select_item`, `create_audio_item`
- `add_automation_point`, `get_automation`

---

## Genuinely missing (E) — not a PLAN claim

Confirmed absent from `src/commands/types.h` and planners:

- `set_time_signature`
- track mute/solo write
- project loop / punch
- MIDI quantize
- accompaniment roles other than drums/bass (source-conditioned)
- project-level key/scale store
- render, mix-bus analysis, mastering
- DSP graph / JSFX / audio-reactive FX

---

## CB-00 MCP surface

Read: `get_project_snapshot`, `get_selected_context`, `get_section_context`, `analyze_selected_midi`, `analyze_selected_audio`, `resolve_target`, `resolve_musical_context`, `advise_project`, `list_project_versions`, `diff_project_versions`

Write: `apply_project_settings`, `create_track`, `update_track`, `create_section`, `update_section`, `create_chord_progression`, `create_midi_part`, `melody_create`, `melody_simplify`, `melody_replace_range`, `apply_mix`, `apply_sound`, `apply_effect_automation`, `apply_arrangement`, `create_accompaniment`, `apply_production_plan`, `apply_advice`, `capture_project_version`, `restore_project_version`, `undo`, `redo`

Most writes:

```text
MCP tool → existing Command IR → Validator → Executor → REAPER
```

First-sound melody writes:

```text
melody_* → Music Engine → run_reascript (Lua MIDI) → C++ inspect/verify → play
```

C++ `insert_midi_note` is only the fallback if `run_reascript` is missing. No raw API from Hermes. Missing capability → error string, never computer-use.

---

## Layer inventory (dogfood checkpoint)

Classified from implementation, not filenames.

| Layer | Class | Notes |
|---|---|---|
| Hermes integration | **Existing and usable** | Isolated `reaper` profile + stdio MCP. First-sound tools: `melody_create` / `melody_simplify` / `melody_replace_range`. |
| C++ Extension | **Existing and usable** | Inspect, tempo, play/stop, verify, `run_reascript` invoke. Happy-path melody notes are not inserted in C++. |
| ReaScript | **Existing and usable** (checkpoint) | `reascripts/reaper_ai/write_midi.lua` creates/updates MIDI + ReaSynth. |
| REAPER Actions | **Existing and usable** (narrow) | Transport play uses `OnPlayButton` (native play). Undo still Command IR. |
| OSC | **Not currently necessary** | No OSC client/server in this repo. |
| JSFX | **Not currently necessary** | Recognized for future realtime MIDI/DSP. Not used for first melody. |
| Music generation | **Existing and usable** (checkpoint) | `prototype/compose.py` procedural melancholic/funky templates. C++ `create_midi_part` remains dream_pop. |
| IPC | **Existing and usable** | TCP 127.0.0.1:19847 NDJSON. |
| MIDI manipulation | **Existing and usable** | Lua first-sound; C++ Command IR still used by planners. |
| Track manipulation | **Existing and usable** | C++ Command IR + Lua ensure-track. |
| FX/instrument | **Existing and usable** | Lua `TrackFX_AddByName(ReaSynth)`; C++ `insert_fx` fallback. |
| Transport control | **Existing but incomplete** | C++ `play`/`stop` exist; not standalone MCP tools. Used internally after melody_create. |
| Project inspection | **Existing and usable** | `get_project_state` / snapshot. |
| Verification | **Existing and usable** (checkpoint) | `prototype/verify.py` after mutation; fails closed. |
