# First-sound dogfooding (architecture checkpoint)

Temporary checkpoint. Not a numbered PLAN.md phase. First-sound is dogfooded. Phase 22 (render + mix analysis) and Phase 23 (mastering MVP) are separate.

Canonical path: **Hermes `reaper` profile → Windows REAPER**. Same backend as `python -m prototype`.

## One-time setup

On the Windows music PC, from `D:\reaper-ai`:

```powershell
.\scripts\windows\deploy.ps1 -QuitReaper
```

That rebuilds `reaper_production_os.dll` (adds `run_reascript`), copies `reascripts/reaper_ai/write_midi.lua` to `%APPDATA%\REAPER\Scripts\reaper_ai\write_midi.lua`, and restarts REAPER.

On the Linux Hermes host (after git pull of this tree):

```bash
./scripts/linux/deploy.sh
```

That refreshes the isolated `reaper` profile SOUL and MCP (`melody_create` / `analyze_mix` / `compare_mix` / `apply_master` / `validate_dsp_graph` / `insert_generated_fx` / `set_effect_macro` / `insert_reactive_fx` / `plan_production_workflow` / `apply_production_workflow` / `check_reaper` / `get_last_observation`). Do not patch `~/.hermes`.

Confirm:

1. REAPER is open with a project (empty is fine). Speakers/headphones on. Master not muted.
2. Console shows `reaper_production_os: loaded`.
3. `python clients/cli/reaper_cmd.py ping` on Windows returns version `0.19.0`.
4. Hermes is using the **`reaper` profile**, not the Telegram personal profile.

## Where to type

Type in **Hermes** (the isolated `reaper` profile chat).

## Prompt A — generate

```text
Create a sparse, melancholic 8-bar melody in A minor at 92 BPM.
```

Hermes must call `melody_create` (not `create_accompaniment`, not a dream-pop `create_midi_part` unless you asked for dream pop).

**In REAPER you should see**

- Project tempo **92 BPM**
- Track **Prototype Melody**
- One MIDI item covering **8 bars**
- A sparse A-minor melody (motif in bars 1–2, landing on A)
- **ReaSynth** (or another synth) on that track

**You should hear** a slow, slightly sad lead: long notes, rests, a small peak around bars 5–6, tonic ending. Not random scale noise. Not silence.

**Inspect MIDI:** select the item → open the MIDI editor (double-click). Notes sit mostly E4–C5 with an A3 ending.

## Prompt B — simplify

```text
Make it simpler and more repetitive.
```

Hermes calls `melody_simplify`. Density drops; a 2-note motif repeats. Still audible. Same track.

## Prompt C — rewrite bars 3–8

```text
Keep the first two bars, but rewrite bars 3–8.
```

Hermes calls `melody_replace_range`. Bars 1–2 stay. Bars 3–8 change. Timing stays on the 92 BPM grid.

## Verification

Do not trust “Done.” The tool result includes `certification`, `debug`, and `debugText`.

The checkpoint is complete only when all of these are true:

```text
midiCreated = true
instrumentAssigned = true
projectStateValid = true
cppVerificationPassed = true
playbackStarted = true
audibleOutputConfirmed = true
```

`audibleOutputConfirmed` is true only when C++ `Track_GetPeakInfo` sees a non-zero peak on the melody track or master while transport is playing. MIDI on the timeline without meter movement is structural success only (`STRUCTURALLY_VERIFIED`), not first sound.

Also required:

- track **Prototype Melody** exists
- MIDI item exists
- notes exist
- for Prompt C, `bars1to2Unchanged = true` and `bars3to8Changed = true`

If verification fails, the tool errors with the actual failure.

## If something fails

| Symptom | Where to look |
|---|---|
| Hermes cannot see `melody_create` | Linux `deploy.sh` not run; MCP still 0.23.0 |
| `Unknown command type: run_reascript` | Windows DLL not rebuilt; mutation may fall back to C++ MIDI |
| `ReaScript not installed` | `write_midi.lua` missing under `%APPDATA%\REAPER\Scripts\reaper_ai\` |
| Track exists, no sound | Track/master muted, no FX, ReaSynth failed, or cursor not at bar 1 — check `certification` and `instrumentBackend` |
| `audibleOutputConfirmed = false` | Transport playing but peak meters stayed at 0: speakers/interface, master mute, or audio device. `debugText` shows `peak`. |
| Wrong notes / random clip | You hit `create_midi_part` (dream_pop) instead of `melody_create` |

Logs:

- Router: `%APPDATA%\REAPER\reaper-ai\prototype.log`
- Extension: `%APPDATA%\REAPER\reaper_production_os.log`
- Job/result: `%APPDATA%\REAPER\reaper-ai\melody_job.txt` and `melody_result.txt`

Ask Hermes to paste `debugText` if routing is unclear.

## Fallback only if Hermes MCP is down

Same three sentences work locally on Windows:

```powershell
python -m prototype "Create a sparse, melancholic 8-bar melody in A minor at 92 BPM."
python -m prototype "Make it simpler and more repetitive."
python -m prototype "Keep the first two bars, but rewrite bars 3–8."
```

Use this only when the Hermes path cannot run. Do not treat it as a second architecture.
