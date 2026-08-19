# Technical debt — recorded at the Phase 0–16 checkpoint

Do **not** “clean these up” as a hidden rewrite of working phases. Promote an item into a later phase when it is in scope.

## Isolation and tests

1. E2E runs against the currently open REAPER project. Leftover sections/tracks shift `sectionType` + `occurrence` indexes. Arrangement e2e now computes occurrence from the fixture id; it still cannot assume a blank project.
2. E2E cleanup is undo-based. A failed test can leave fixture tracks, sections, FX, and envelopes.
3. There is no isolated REAPER project fixture / temp RPP for tests.
4. Linux e2e (`scripts/linux/e2e.sh`) is the documented server gate. Windows has no equivalent script; tests are invoked one-by-one from README.

## Inspector vs snapshot

5. `get_project_state` still embeds every MIDI note. Compact `ProjectContext` (`get_project_snapshot.context`, `get_selected_context`, `get_section_context`) strips notes to `noteCount`. Full notes remain on the snapshot / `get_midi_notes`.
6. Inspector now reports selection (`trackIds` / `itemIds`). Take lanes, item fades, and a full tempo map are still missing.
7. Snapshot composes plugin registry, source analysis, mix/arrangement summaries, and `get_history`. It does not duplicate those REAPER walks.
8. `agent/summary.py` is a UI summary, not a Project Snapshot.

## Agent / Production IR

9. Python compiles only a subset of Command IR. Low-level MIDI/FX/marker commands are CLI/e2e-only unless wrapped by a high-level intent.
10. `last_track` / “it” is process-local `ConversationContext`. Command IR setup in e2e does not populate it unless the test seeds ids (automation NL requires this).
11. Phrase matcher coverage is the MVP utterance list. Unmatched speech depends on optional LLM quality; `--mock` is canned JSON, not a model.
12. `add_automation_point` is a valid Command IR type and appears in the CLI type list, but `reaper_cmd.py` has no dedicated argv parser for it. Tests use `ReaperClient.request`.
13. Agent HTTP sets `Access-Control-Allow-Origin: *` on loopback. Fine for V1; tighten if the UI is ever non-loopback.

## Plugins, mix, sound, automation

14. Plugin capabilities are heuristics from name/ident, not inspected parameter metadata or vendor tables. That is intentional, and it mis-tags unknown plugins.
15. Mix/sound assume stock-style ReaEQ / ReaComp / ReaVerbate (or name-matched equivalents). Third-party FX may be inserted by capability and still fail param-role matching (`PARAM_NOT_FOUND`).
16. Effect automation writes **FX parameter envelopes** (wet / feedback roles). Track volume/pan envelopes and send-level envelopes are not implemented. PLAN §10.4 mentions wet/send; send automation is unpaid debt.
17. Phrase-local FX (“last word of the vocal”) is explicitly out of scope.
18. Envelope API: use `GetFXEnvelope` only. `TrackFX_GetEnvelope` is not in this REAPER SDK.
19. Some stock reverbs expose Mix rather than Wet. Role matching tries wet/mix; it can still miss.

## Analysis and music

20. Audio analysis is onset / BPM / dynamics heuristics on the item buffer. No embeddings, structure, vocal-to-MIDI, or high-quality pitch tracker.
21. Harmony on audio is weaker than MIDI (MIDI uses note pitch classes). Confidence is not a substitute for a real key detector.
22. Accompaniment roles are drums + bass (plus limited extras in the planner). Source-free melody/bass/chords/pad/arpeggio/counter_melody is `create_midi_part` (CB-01, dream_pop policy). Additional styles are later work.
23. PLAN’s `audio_analysis/` tree does not exist; analysis lives in `src/analysis/`. Do not split it solely to match the target tree.

## Persistence and identity

24. Section records live in project ext state (`reaper_production_os` / `sections`) while regions live in REAPER’s marker list. Undo restores regions more reliably than the JSON store, so stale store rows can rematch a later region with the same name/time. `list_sections` / `create_section` drop unmatched and duplicate-region rows in memory (inspect is not a write). Full undo integration for ext state is still unpaid.
25. `get_history` is in-process. Restarting REAPER drops the extension’s transaction list. REAPER’s own undo remains.
26. Python conversation context is not stored in the RPP.
27. Note ids are derived from start PPQ + pitch + channel and can collide across edits more easily than GUID-backed track/item ids.

## Frontend and repo shape

28. Frontend is V1 chat. No waveform, mixer, section map, or dockable REAPER UI (V2/V3).
29. PLAN target files `docs/command-ir.md` and `docs/decisions/` were not created. Command IR is documented in `docs/protocol.md`.
30. PLAN target dirs `mcp/`, `dsp/`, `examples/` are absent until those phases.
31. `agent/` is flat modules, not `planner/` / `schemas/` subpackages. Do not reshuffle as a drive-by.

## Runtime limits

32. `execute_transaction` caps nested commands at 32.
33. IPC message size cap is 1 MiB. Large inspect payloads (many notes) can approach this.
34. Default 5 s / heavy 20 s main-thread waits. Long analyzes or huge MIDI items can still time out.
35. Building copies the plugin into UserPlugins; REAPER must be closed or restarted to load a new binary. `scripts/windows/deploy.ps1 -QuitReaper` is the endpoint helper (not Linux `deploy.sh`, not Command IR). A copy also sitting in the resource-folder root (if present) is leftover, not the load path.

36. MCP subset vs Command IR is recorded in `docs/capability-matrix.md`. CB-00 exposed tempo/track/section/chords through semantic MCP tools without changing C++. Remaining B/E items stay there until later CB phases.

## First-sound checkpoint (expected debt)

37. `run_reascript` is allowlisted to `write_midi.lua` only. Not a plugin host.
38. Melody job/result is a line-oriented text protocol, not JSON, so Lua needs no JSON library.
39. If the loaded DLL has no `run_reascript`, Python may fall back to C++ `insert_midi_note`. E2E requires the Lua path.
40. First-sound session sidecar (`prototype_melody.json`) is process-adjacent, not stored in the RPP.
41. Melancholic/funky phrases are authored templates, not a learned model.
42. `play` is still not an MCP tool; `melody_create` invokes Command IR `play` internally (`startSeconds` seek is supported).
43. DSP Graph IR validates offline (`validate_dsp_graph`). Generated JSFX files under `Effects/reaper_production_os/generated/` remain on disk after undo. OSC is still unused.
44. `audibleOutputConfirmed` uses instantaneous `Track_GetPeakInfo`, not a Phase 22 render. Headless hosts can skip it with `REAPER_AI_SKIP_AUDIBLE=1`.
45. Mix LUFS/true-peak in `src/analysis/mix.cpp` is an estimate (K-weighting at 48 kHz, 4× linear true-peak), not a certified BS.1770/ITU meter.
46. `analyze_mix` / `compare_mix` leave sidecar WAVs in `<resource>/reaper-ai/renders/`. No retention policy yet.
47. Native render uses action 42230 and temporarily overwrites (then restores) the user's render settings. A modal render dialog would hang until timeout.
48. Mastering LUFS/true-peak targets use the Phase 22 estimate, not a certified meter. `apply_master` is one plan + one execute + verify, not an infinite auto-loop. ReaLimit/ReaComp parameter names are matched by substring, not a vendor table.
49. `validate_dsp_graph` never returns JSFX source. `insert_generated_fx` writes the compiler output to the Effects folder; undo removes the FX instance (and Phase 26 sidechain send) but not the `.jsfx` / `.graph.json` sidecar. Expanding dest `I_NCHAN` for the sidechain send may persist after undo.
50. Phase 27 workflows compile existing Command IR only. Inspect of an unready project returns the envelope with `ready: false` and skips Command IR compile. E2E still mutates the open REAPER project; leftover Guitar tracks are reused rather than duplicated.
51. Phase 28 observation is process-local (deque of 8) and dies with the MCP/agent process. Confirm is on MCP `apply_master` / `restore_project_version` / `install_plugin`; the local loop restore utterance is already an explicit apply. `check_reaper` wraps Command IR `ping` and does not expose ping as an MCP tool.
52. Plugin install downloads only allowlisted https+sha256 URLs on the Windows host. Open web VST search, ReaPack install-by-id, `.exe` installers, and FX-browser clicking remain out of this OS. Install is not REAPER-undoable.

## What is not debt

- Loopback-only IPC.
- LLM forbidden from emitting C++ / JSFX / raw REAPER APIs.
- Capability-based plugin pick instead of per-vendor knob tables.
- Keeping Production IR and Command IR as two layers.
- Deferring MCP until snapshot exists.
