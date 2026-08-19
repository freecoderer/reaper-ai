# Command protocol (Phase 16 effect automation)

External clients talk to the REAPER extension over **TCP `127.0.0.1:19847`**.
The C++ server binds loopback only. A Linux MCP adapter must set `REAPER_HOST` /
`REAPER_PORT` and reach this port over a private Tailscale forwarder, not by
rebinding the extension to a public interface.
Each request and response is one UTF-8 JSON object terminated by a newline (NDJSON).
Maximum message size is 1 MiB. The socket is bound to loopback only.

The C++ core accepts only this envelope. Unknown `command.type` values are rejected.
Arbitrary REAPER API names or generated C++ are never executed.

## Request

```json
{
  "requestId": "req_001",
  "command": {
    "type": "create_track",
    "parameters": {
      "name": "AI Test Track"
    }
  }
}
```

`requestId` is a non-empty string. `parameters` may be omitted for commands that take none.
Unknown fields are ignored.

## Response

Success:

```json
{
  "requestId": "req_001",
  "success": true,
  "result": {}
}
```

Failure:

```json
{
  "requestId": "req_002",
  "success": false,
  "error": {
    "code": "VALIDATION_ERROR",
    "message": "create_track.name must be 1–256 characters."
  }
}
```

## Commands

### `ping`

Parameters: none.

Result:

```json
{
  "ok": true,
  "extension": "reaper_production_os",
  "version": "0.19.0"
}
```

Command IR only. Agents must call MCP `check_reaper` (Phase 28), not a raw `ping` tool. If the extension is unreachable, `check_reaper` returns `connected: false` with `error.code` `REAPER_DISCONNECTED` and does not invent a project.

### `set_tempo`

Parameters:

| field | type | rules |
|---|---|---|
| `bpm` | number | required, 1.0–960.0 |

Result: `{ "tempo": 92.0 }`

Undo block: `AI: Set tempo`. Inspector `tempo` is the project tempo after the change.

### `create_track`

Parameters:

| field | type | rules |
|---|---|---|
| `name` | string | required, 1–256 bytes, no NUL |

Result:

```json
{
  "trackId": "track_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
  "index": 0,
  "name": "AI Test Track",
  "volume": 1.0,
  "pan": 0.0,
  "mute": false,
  "solo": false
}
```

`trackId` is derived from REAPER's track GUID, not the track index.
The mutation is wrapped in one REAPER undo block (`AI: Create track`).
`volume` is linear gain (`1.0` = 0 dB). `pan` is `-1.0` (left) to `1.0` (right).

### `rename_track`

Parameters:

| field | type | rules |
|---|---|---|
| `trackId` | string | required, `track_...` |
| `name` | string | required, 1–256 bytes, no NUL |

Result: same track object as `create_track`. Missing id → `TRACK_NOT_FOUND`.

### `delete_track`

Parameters: `{ "trackId": "track_..." }`

Result: `{ "deleted": true, "trackId": "track_..." }`

### `set_track_volume`

Parameters: `{ "trackId": "track_...", "volume": 0.5 }` where `volume` is 0.0–4.0.

### `set_track_pan`

Parameters: `{ "trackId": "track_...", "pan": -0.25 }` where `pan` is -1.0–1.0.

### `get_project_state`

Parameters: none.

Result:

```json
{
  "tempo": 120.0,
  "timeSignature": {
    "numerator": 4,
    "denominator": 4
  },
  "lengthSeconds": 8.0,
  "master": {
    "mute": false,
    "volume": 1.0,
    "peakL": 0.0,
    "peakR": 0.0
  },
  "transport": {
    "playing": false,
    "paused": false,
    "recording": false
  },
  "tracks": [
    {
      "id": "track_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
      "index": 0,
      "name": "AI Test Track",
      "volume": 1.0,
      "pan": 0.0,
      "mute": false,
      "solo": false,
      "peakL": 0.0,
      "peakR": 0.0,
      "items": [
        {
          "id": "item_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
          "name": "",
          "type": "midi",
          "startSeconds": 0.0,
          "lengthSeconds": 8.0,
          "notes": [
            {
              "id": "note_0_62_0",
              "pitch": 62,
              "velocity": 96,
              "channel": 0,
              "startSeconds": 0.0,
              "lengthSeconds": 2.0,
              "startQn": 0.0,
              "lengthQn": 4.0,
              "startPpq": 0.0,
              "endPpq": 3840.0,
              "start": { "bar": 1, "beat": 1, "tick": 0 },
              "end": { "bar": 2, "beat": 1, "tick": 0 }
            }
          ]
        }
      ],
      "fx": [
        {
          "id": "fx_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
          "index": 0,
          "name": "VST: ReaEQ (Cockos)",
          "ident": "vst:reaeq.dll",
          "pluginId": "plugin_xxxxxxxxxxxxxxxx",
          "type": "vst",
          "vendor": "Cockos",
          "enabled": true
        }
      ],
      "sends": []
    }
  ],
  "markers": [
    {
      "id": "marker_1",
      "index": 1,
      "name": "AI Intro",
      "positionSeconds": 0.0
    }
  ],
  "regions": [
    {
      "id": "region_1",
      "index": 1,
      "name": "Chorus",
      "startSeconds": 0.0,
      "endSeconds": 16.0
    }
  ],
  "sections": [
    {
      "id": "section_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
      "regionId": "region_1",
      "name": "Chorus",
      "type": "chorus",
      "startBar": 1,
      "lengthBars": 8,
      "startSeconds": 0.0,
      "endSeconds": 16.0,
      "start": { "bar": 1, "beat": 1, "tick": 0 },
      "end": { "bar": 9, "beat": 1, "tick": 0 }
    }
  ]
}
```

Item ids are media-item GUIDs (`item_...`). Marker and region ids use REAPER displayed indexes (`marker_1`, `region_1`). Section ids are stable (`section_<uuid>`) and currently map to a region. `lengthSeconds` is the project length. Item `type` is `midi`, `audio`, or `empty`. MIDI items include `notes`. Musical positions are 1-based `bar` / `beat` and 0-based `tick` at 960 PPQ per quarter note. `startQn` is quarter notes from project start.

### `get_project_snapshot`

Read-only ProjectSnapshot. Composes `get_project_state` with metadata, selection, installed plugins, transaction history, undo labels, mix/arrangement summaries, optional source analysis, and a compact `context` (`ProjectContext`). Does **not** open an undo block. Repeating the command must not change undo history or project state.

Parameters:

| field | type | rules |
|---|---|---|
| `attachAnalysis` | bool | optional, default `true`. Analyze the selected or first resolvable item. |
| `pluginLimit` | int | optional, 1–4096, default 256 |

Result includes inspector fields plus:

```json
{
  "kind": "ProjectSnapshot",
  "readOnly": true,
  "project": {
    "extension": "reaper_production_os",
    "extensionVersion": "0.19.0"
  },
  "selection": {
    "trackIds": [],
    "itemIds": [],
    "primaryItemId": "item_...",
    "primaryTrackId": "track_...",
    "timeStartSeconds": 0.0,
    "timeEndSeconds": 0.0,
    "hasTimeSelection": false
  },
  "plugins": [],
  "history": { "transactions": [] },
  "undo": {
    "canUndo": true,
    "undoLabel": "AI: Set track volume",
    "canRedo": false,
    "redoLabel": ""
  },
  "mix": { "tracks": [] },
  "arrangement": { "layerTracks": [] },
  "context": { "kind": "ProjectContext", "readOnly": true }
}
```

Compact `context` strips full MIDI `notes` (keeps `noteCount`), caps listed plugins, and keeps only recent history rows. Full notes remain on snapshot tracks / `get_midi_notes`.

### `get_selected_context`

Parameters: none. Read-only compact `SelectedContext` for the current selection. Empty selection returns `emptySelection: true` with compact project context.

### `get_section_context`

Parameters:

| field | type | rules |
|---|---|---|
| `sectionId` | string | `section_...` identifier, or |
| `sectionType` | string | known section type |
| `occurrence` | int | optional, `-1` last or `1–32` |

One of `sectionId` / `sectionType` is required. Missing section → `SECTION_NOT_FOUND`. Read-only.

### `create_marker`

Parameters:

| field | type | rules |
|---|---|---|
| `name` | string | required, 1–256 bytes, no NUL |
| `positionSeconds` | number | required, 0.0–86400.0 |

Result: `{ "markerId": "marker_1", "index": 1, "name": "AI Intro", "positionSeconds": 0.0 }`

`markerId` uses REAPER's displayed marker index (`marker_<index>`), not a GUID.
Undo block: `AI: Create marker`.

### `delete_marker`

Parameters: `{ "markerId": "marker_1" }`

Result: `{ "deleted": true, "markerId": "marker_1" }`

Missing id → `MARKER_NOT_FOUND`.

### `create_region`

Parameters:

| field | type | rules |
|---|---|---|
| `name` | string | required, 1–256 bytes, no NUL |
| `startSeconds` | number | required, 0.0–86400.0 |
| `endSeconds` | number | required, 0.0–86400.0, greater than `startSeconds` |

Result: `{ "regionId": "region_1", "index": 1, "name": "AI Verse", "startSeconds": 0.0, "endSeconds": 8.0 }`

`regionId` uses the displayed region index (`region_<index>`).
Undo block: `AI: Create region`.

### `delete_region`

Parameters: `{ "regionId": "region_1" }`

Result: `{ "deleted": true, "regionId": "region_1" }`

Missing id → `REGION_NOT_FOUND`.

### `create_midi_item`

Creates an empty MIDI item (notes are inserted separately).

Start: provide **either** `startSeconds` **or** `start` `{ bar, beat, tick }`.
Length: provide **exactly one** of `lengthSeconds`, `lengthBeats`, `lengthQn`, `lengthBars`.

Parameters:

| field | type | rules |
|---|---|---|
| `trackId` | string | required, `track_...` |
| `startSeconds` | number | 0.0–86400.0; mutually exclusive with `start` |
| `start.bar` | integer | 1-based measure; required if `start` is used |
| `start.beat` | integer | 1-based beat in the bar; default 1 |
| `start.tick` | integer | 0-based; 960 PPQ per quarter note; default 0 |
| `lengthSeconds` | number | 0.001–86400.0 |
| `lengthBeats` | number | time-signature beats |
| `lengthQn` | number | quarter notes |
| `lengthBars` | number | measures at the start time signature |

Result:

```json
{
  "itemId": "item_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
  "trackId": "track_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
  "name": "",
  "type": "midi",
  "startSeconds": 0.0,
  "lengthSeconds": 8.0
}
```

`itemId` is derived from the media item GUID.
`type` is `midi`, `audio`, or `empty`.
Missing track → `TRACK_NOT_FOUND`.
Undo block: `AI: Create MIDI item`.

At 120 BPM 4/4, `start.bar=1` + `lengthBars=4` is an 8-second item.

### `insert_midi_note`

Inserts one MIDI note. Same start/length rules as `create_midi_item`.

Parameters:

| field | type | rules |
|---|---|---|
| `itemId` | string | required, `item_...` |
| `pitch` | integer | required, 0–127 |
| `velocity` | integer | 1–127, default 96 |
| `channel` | integer | 0–15, default 0 |
| start / length | | same as `create_midi_item` |

Result:

```json
{
  "noteId": "note_0_62_0",
  "itemId": "item_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
  "pitch": 62,
  "velocity": 96,
  "channel": 0,
  "muted": false,
  "selected": false,
  "startSeconds": 0.0,
  "lengthSeconds": 2.0,
  "startQn": 0.0,
  "lengthQn": 4.0,
  "startPpq": 0.0,
  "endPpq": 3840.0,
  "start": { "bar": 1, "beat": 1, "tick": 0 },
  "end": { "bar": 2, "beat": 1, "tick": 0 }
}
```

`noteId` is `note_<startPpq>_<pitch>_<channel>` (duplicate same-pitch/start notes append `_2`, `_3`, …).
Missing item → `ITEM_NOT_FOUND`. Non-MIDI item → `NOT_MIDI_ITEM`.
Undo block: `AI: Insert MIDI note`.

### `get_midi_notes`

Parameters: `{ "itemId": "item_..." }`

Result: `{ "itemId": "item_...", "notes": [ ... ] }` with the same note objects as `insert_midi_note`.

### `delete_midi_note`

Parameters: `{ "itemId": "item_...", "noteId": "note_0_62_0" }`

Result: `{ "deleted": true, "itemId": "...", "noteId": "..." }`

Missing note → `NOTE_NOT_FOUND`.
Undo block: `AI: Delete MIDI note`.

### `move_midi_note`

Parameters: `itemId`, `noteId`, plus a new `start` and/or length (same fields as insert). Omitted start keeps the current start; omitted length keeps the current duration in quarter notes.

Result: the moved note object (`noteId` changes if the start PPQ changed).
Undo block: `AI: Move MIDI note`.

### `set_midi_velocity`

Parameters: `{ "itemId": "item_...", "noteId": "note_0_62_0", "velocity": 64 }`

Result: the updated note object.
Undo block: `AI: Set MIDI velocity`.

### `select_item`

Parameters: `{ "itemId": "item_..." }`

Unselects other items, then selects this one. Not an undoable project edit.

Result: `{ "itemId": "item_...", "selected": true }`

Missing id → `ITEM_NOT_FOUND`.

### `create_audio_item`

Inserts a local `.wav` file onto a track.

| field | type | rules |
|---|---|---|
| `trackId` | string | required, `track_...` |
| `path` | string | required, 1–512 bytes, must end in `.wav` |
| `startSeconds` | number | optional, default 0.0, 0.0–86400.0 |

Result: same item object shape as `create_midi_item`, with `type` `audio`.
Missing file → `FILE_NOT_FOUND`. Missing track → `TRACK_NOT_FOUND`.
Undo block: `AI: Create audio item`.

### `analyze_source`

Returns a `SourceAnalysisResult`. MIDI takes are read as events (not bounced to audio). Audio takes are resampled to mono PCM and estimated.

Parameters (all optional):

| field | type | rules |
|---|---|---|
| `itemId` | string | `item_...` |
| `trackId` | string | `track_...`; first item on the track if `itemId` is omitted |

If both are omitted, uses the first selected media item, else the first item on the selected track.

Result:

```json
{
  "sourceKind": "midi",
  "itemId": "item_...",
  "trackId": "track_...",
  "name": "",
  "startSeconds": 0.0,
  "lengthSeconds": 8.0,
  "tempo": {
    "bpm": 120.0,
    "confidence": 1.0,
    "source": "project_tempo_map",
    "projectBpm": 120.0
  },
  "timeSignature": { "numerator": 4, "denominator": 4 },
  "beats": [
    { "seconds": 0.0, "qn": 0.0, "bar": 1, "beat": 1, "tick": 0, "downbeat": true, "confidence": 1.0 }
  ],
  "onsets": [
    { "seconds": 0.0, "qn": 0.0, "start": { "bar": 1, "beat": 1, "tick": 0 }, "strength": 0.75, "confidence": 1.0 }
  ],
  "dynamics": [
    { "seconds": 0.0, "qn": 0.0, "start": { "bar": 1, "beat": 1, "tick": 0 }, "value": 0.75 }
  ],
  "groove": {
    "noteCount": 4,
    "onsetCount": 4,
    "meanIoiSeconds": 0.5,
    "ioiStdSeconds": 0.0,
    "densityPerBar": 4.0
  },
  "harmony": {
    "key": { "root": "C", "mode": "major", "pitchClass": 0, "confidence": 0.9 },
    "chords": [
      {
        "startSeconds": 0.0,
        "lengthSeconds": 2.0,
        "root": "C",
        "rootPc": 0,
        "quality": "major",
        "symbol": "C",
        "confidence": 0.9,
        "pitchClasses": [0, 4, 7]
      }
    ]
  },
  "notes": [
    { "pitch": 60, "velocity": 96, "startSeconds": 0.0, "lengthSeconds": 0.5, "confidence": 1.0 }
  ]
}
```

MIDI: `tempo.source` is `project_tempo_map` with confidence `1.0`. Onsets are unique note-start times; dynamics follow velocity. `notes` are exact events. `harmony` is derived from those notes (high confidence).

Audio: `tempo.source` is `estimated` when a pulse is found; confidence is capped below 1.0. Beat times are the estimated grid; `bar`/`beat`/`qn` still come from the REAPER tempo map at those times. `notes` is empty. `harmony` is a chroma approximation (confidence < 1.0). `spectral` is omitted.

No source → `NO_SOURCE`. Empty take → `EMPTY_ITEM`. Audio read failure → `AUDIO_READ_ERROR`.
Not an undoable edit. Main-thread timeout for this command is 20s.

### `create_accompaniment`

Analyzes the source (same resolution as `analyze_source`), then compiles a role-based accompaniment and inserts MIDI. Phase 10 ships `drums` and `bass`. `keys` / `harmony` / `melody` return `VALIDATION_ERROR`.

Drums are rule-based from the groove profile (onsets, accents, density, beat grid). Bass follows implied harmony (chord roots), locks to downbeats / kicks, and stays sparse so it leaves space. MIDI is not bounced to audio. One undo reverses every generated track / item / note.

Parameters:

| field | type | rules |
|---|---|---|
| `roles` | string[] | required, 1–8. `drums` (aliases `drum`, `percussion`), `bass`. Other known roles are reserved. |
| `itemId` | string | optional `item_...` |
| `trackId` | string | optional `track_...`; first item on the track if `itemId` is omitted |
| `density` | number | optional, 0.0–1.0, default 0.55. Higher → denser hats / more bass attacks |
| `trackName` | string | optional name when a **single** role is requested; ignored for multi-role |

If `itemId` and `trackId` are omitted, uses the first selected media item, else the first item on the selected track.

Result:

```json
{
  "sourceItemId": "item_...",
  "sourceTrackId": "track_...",
  "sourceKind": "midi",
  "roles": ["drums", "bass"],
  "density": 0.55,
  "startSeconds": 0.0,
  "lengthSeconds": 8.0,
  "trackId": "track_...",
  "itemId": "item_...",
  "parts": [
    {
      "role": "drums",
      "trackId": "track_...",
      "itemId": "item_...",
      "trackName": "Drums",
      "noteCount": 48,
      "notes": []
    },
    {
      "role": "bass",
      "trackId": "track_...",
      "itemId": "item_...",
      "trackName": "Bass",
      "noteCount": 8,
      "notes": []
    }
  ],
  "groove": {
    "noteCount": 4,
    "onsetCount": 4,
    "meanIoiSeconds": 0.5,
    "ioiStdSeconds": 0.0,
    "densityPerBar": 4.0
  },
  "harmony": {
    "key": { "root": "C", "mode": "major", "pitchClass": 0, "confidence": 0.9 },
    "chords": []
  },
  "phrase": {
    "start": { "bar": 1, "beat": 1, "tick": 0 },
    "lengthBars": 4,
    "motif": "source_fit_drums_bass",
    "energy": 0.5
  }
}
```

`trackId` / `itemId` at the top level are the first generated part (request order).

Drum MIDI uses GM percussion pitches (kick 36, snare 38, closed hat 42) on channel 9. Bass MIDI uses chord roots in C2–E3 (36–52) on channel 0. Generated items start and end with the source. Notes snap to a 16th-note (drums) or 8th-note (bass) grid.

No source → `NO_SOURCE`. Empty take → `EMPTY_ITEM`. Audio read failure → `AUDIO_READ_ERROR`.
Undo block: `AI: Create accompaniment`. Main-thread timeout is 20s.

### `create_midi_part`

Source-free generative MIDI. Compiles a style policy into notes, then inserts them with the existing Phase 4 MIDI item/note Command IR. Empty tracks are valid. This is not `create_accompaniment` (which still requires an analyzable source and only drums/bass).

First style preset: `dream_pop` (low-medium density, high motif repetition, low-medium rhythmic complexity, chord extensions, soft velocity, medium/high register, smooth voice leading). Style is a parameter/policy set, not a hardcoded clip.

Roles: `melody`, `bass`, `chords`, `arpeggio`, `pad`, `counter_melody`. Aliases: `synth`/`lead` → melody, `arp` → arpeggio, `harmony`/`chord` → chords, `countermelody` → counter_melody.

Parameters:

| field | type | rules |
|---|---|---|
| `role` | string | required. One of the roles above. |
| `style` | string | optional, default `dream_pop`. Unknown styles fail validation. |
| `key` | string | optional pitch class, default `C` |
| `mode` | string | optional, default `major` |
| `progression` | string[] | optional. Default I–V–vi–IV (major) or i–VI–III–VII (minor) |
| `bars` | number | optional, default 8, 0.001–10000 |
| `trackId` | string | optional `track_...`. If omitted, a track is created |
| `trackName` | string | optional name for a new track |
| `octave` | int | optional 1–7 |
| `density` | number | optional 0–1, overrides style density |
| `start` | object | optional musical start; default bar 1 |

Result includes `role`, `style`, `trackId`, `itemId`, `noteCount`, `harmony`, `notes`. Undo block: `AI: Create MIDI part`. Main-thread timeout is 20s.

### `transform_section`

Applies a section-scoped arrangement transform. MIDI notes whose **start** is outside the section are left unchanged. Track volume is never used (it would leak across sections).

`transform` values:

| transform | effect |
|---|---|
| `increase_energy` | raise velocities in the section; add octave doubles (pitched) or extra hats (channel 9) |
| `decrease_energy` | lower velocities; may delete off-beat notes when `amount` ≥ 0.5 |
| `duplicate_with_variation` | copy the section immediately after itself with deterministic velocity variation |
| `add_layer` | new `AI Layer` track with octave doubles (`layerRole: double`) or pad holds (`pad`) only in the section |
| `remove_layer` | remove `AI Layer` content in the section, or octave doubles if no layer track exists |
| `add_transition` | new `AI Transition` track with a snare crescendo in the N bars *before* the section |

Parameters:

| field | type | rules |
|---|---|---|
| `transform` | string | required; one of the values above (`bigger` / `smaller` / `duplicate` aliases allowed) |
| `sectionId` | string | optional `section_...` |
| `sectionType` | string | optional: `intro`, `verse`, `pre_chorus`, `chorus`, `bridge`, `outro`, `custom`. Required if `sectionId` is omitted |
| `occurrence` | integer | optional. 1-based index among sections of that type, or `-1` for last. Default `-1` when resolving by type |
| `amount` | number | optional, 0.01–1.0, default 0.6 |
| `layerRole` | string | optional `double` or `pad` (alias `role`) |
| `bars` | number | optional, 0.25–8.0, default 1.0; used by `add_transition` |
| `trackId` | string | optional `track_...`; limits `remove_layer` to that track |

One of `sectionId` or `sectionType` is required. Missing section → `SECTION_NOT_FOUND`. No MIDI in range for energy/duplicate/layer → `EMPTY_ITEM`. Transition with no time before the section → `VALIDATION_ERROR`.

Result includes `sectionId`, `transform`, `notesUpdated` / `notesInserted` / `notesDeleted`, and `affectedIds`. `add_layer` / `add_transition` also return `trackId` / `layerTrackId`. Duplicate returns `copiedSectionId` and `sourceSectionId`.

Undo blocks: `AI: Increase section energy`, `AI: Decrease section energy`, `AI: Duplicate section`, `AI: Add section layer`, `AI: Remove section layer`, `AI: Add transition`. Main-thread timeout is 20s.

### `apply_mix`

Compiles a high-level mix intent into volume / pan / send / stock-FX actions. The LLM never names plugin parameters. The Mixing Engine may insert Cockos stock FX (`ReaEQ`, `ReaComp`, `ReaVerbate`) as an implementation detail.

`intent` values:

| intent | effect |
|---|---|
| `move_backward` | lower target volume, slight HF EQ, send to an `AI Reverb` bus with ReaVerbate |
| `move_forward` | raise target volume |
| `set_pan` | set target pan (`pan` required, -1.0–1.0) |
| `increase_clarity` | ReaEQ presence boost plus a small volume lift |
| `adjust_eq` | ReaEQ band (`band`: `low` / `mud` / `presence` / `high`) |
| `compress` | insert ReaComp |
| `set_reverb` | send to `AI Reverb` (created if missing) |
| `create_send` | send from target to `destTrackId` / `destName` |
| `reduce_masking` | opposite pan on target vs other, ReaEQ dip on the bass-like track |
| `balance` | pull track volumes toward role defaults (skips reverb/return/bus tracks) |

Parameters:

| field | type | rules |
|---|---|---|
| `intent` | string | required; one of the values above |
| `trackId` | string | optional `track_...` |
| `target` | string | optional track name or role (`guitar`, `vocal`, `bass`, …). Required with `trackId` omitted except for `balance` |
| `otherTrackId` / `other` | string | second track for `reduce_masking` |
| `destTrackId` / `destName` | string | destination for `create_send` / reverb bus override |
| `amount` | number | optional, 0.01–1.0, default 0.6 |
| `pan` | number | required for `set_pan`, -1.0–1.0 |
| `gainDb` | number | optional, -24–24, EQ gain override |
| `band` | string | optional EQ band name |

Missing target → `TRACK_NOT_FOUND` or `VALIDATION_ERROR`. One undo block restores the whole mix (`AI: Mix move backward`, …). Main-thread timeout is 20s.

`get_project_state` tracks include `fx` (`id`, `index`, `name`, `ident`, `pluginId`, `type`, `vendor`, `enabled`), `sends` (`index`, `destTrackId`, `destName`, `destChannel`, `volume`, `pan`, `mute`), and `automation` (`id`, `kind`, `fxId`, `paramIndex`, `paramName`, `points`) so mix, FX, and envelope results can be verified. Full parameter dumps use `get_fx_parameters`. Full envelopes for one slot use `get_automation`.

Result includes `intent`, `trackId`, `volume`, `pan`, `actions`, `affectedIds`, and `busTrackId` when a reverb bus is used.

### `apply_sound`

Compiles a high-level sound / effect intent into an FX chain plan. The planner picks installed plugins **by capability** (prefer FX already on the track, then Cockos / Rea*). It does not map English adjectives onto a hard-coded vendor parameter table.

`intent` values:

| intent | effect |
|---|---|
| `make_dreamier` | ensure on-track reverb (wet/decay), optional delay, optional darkening EQ |
| `move_backward` | lower track volume and ensure on-track reverb (not a mix send) |
| `increase_reverb` | ensure on-track reverb and raise wet/decay |
| `increase_distortion` | ensure a distortion-capable FX and bind drive |
| `create_telephone_effect` | ensure EQ/filter and band-pass ~400 Hz–3.4 kHz when ReaEQ is chosen |
| `copy_fx_chain` | copy every FX from `sourceTrackId` / `source` onto the target track |

Parameters:

| field | type | rules |
|---|---|---|
| `intent` | string | required; one of the values above |
| `trackId` | string | optional `track_...` |
| `target` | string | optional track name or role. Required with `trackId` omitted |
| `sourceTrackId` / `source` | string | source track for `copy_fx_chain` |
| `amount` | number | optional, 0.01–1.0, default 0.6 |
| `plugin` | string | optional name / ident / pluginId constraint on the picker |

Missing target → `TRACK_NOT_FOUND` or `VALIDATION_ERROR`. No plugin for the needed capability → `CAPABILITY_NOT_FOUND`. Constraint that matches nothing → `PLUGIN_NOT_FOUND`. Bound parameters search wet/mix, decay/size, drive/dist at execute time and are skipped if the plugin has no matching knob. One undo block restores the whole change (`AI: Sound dreamier`, …). Main-thread timeout is 20s.

Result includes `intent`, `trackId`, `fxChainPlan` (`targetTrackId`, `slots` with `pluginId` / `capability` / `reuse`), `actions`, and `affectedIds`.

### `get_installed_plugins`

Enumerates FX installed in this REAPER. Capability tags are a small stock/keyword map (ReaEQ, ReaComp, ReaVerbate, …), not a universal plugin encyclopedia.

Parameters:

| field | type | rules |
|---|---|---|
| `query` | string | optional, 1–256 bytes. Case-insensitive match on name / ident / vendor / type / capability / pluginId |
| `limit` | integer | optional, 1–4096, default 4096 |

Result:

```json
{
  "plugins": [
    {
      "pluginId": "plugin_xxxxxxxxxxxxxxxx",
      "name": "VST: ReaEQ (Cockos)",
      "shortName": "ReaEQ",
      "ident": "vst:reaeq.dll",
      "vendor": "Cockos",
      "type": "vst",
      "capabilities": ["eq", "filtering", "tone_shaping", "masking_reduction"]
    }
  ],
  "count": 1,
  "truncated": false
}
```

`pluginId` is a stable hash of `ident` (or `name` if ident is empty). `type` is `vst`, `vst3`, `js`, `au`, `clap`, `lv2`, `dx`, `builtin`, `video`, `container`, or `unknown`. Main-thread timeout is 20s.

### `get_fx_chain`

Parameters: `{ "trackId": "track_..." }`

Result: `{ "trackId": "...", "fx": [ { "id", "fxId", "index", "name", "ident", "pluginId", "type", "vendor", "enabled" } ] }`

Missing track → `TRACK_NOT_FOUND`.

### `get_fx_parameters`

Parameters: `{ "trackId": "track_...", "fxId": "fx_..." }` or `{ "trackId": "...", "index": 0 }`

One of `fxId` or `index` is required. Missing FX → `FX_NOT_FOUND`.

Result includes the FX object plus `parameters`: `{ "index", "name", "ident", "value", "min", "max", "formatted", "automatable" }`. `value` is the plugin-native range from REAPER, not a 0–1 abstraction.

### `insert_fx`

Inserts an installed FX on a track. Prefers `ident`, then `pluginId` (looked up in the registry), then `name` (`TrackFX_AddByName`).

Parameters:

| field | type | rules |
|---|---|---|
| `trackId` | string | required `track_...` |
| `name` | string | optional, 1–256 bytes. One of `name` / `pluginId` / `ident` is required |
| `pluginId` | string | optional `plugin_...` |
| `ident` | string | optional, 1–512 bytes |
| `index` | integer | optional, 0–512 insert position |

Result is the inserted FX object plus `trackId`. Unknown plugin → `PLUGIN_NOT_FOUND`. Missing track → `TRACK_NOT_FOUND`.
Undo block: `AI: Insert FX`. Main-thread timeout is 20s.

### `remove_fx`

Parameters: `{ "trackId": "track_...", "fxId": "fx_..." }` or `index`.

Result: `{ "deleted": true, "trackId", "fxId", "index" }`
Undo block: `AI: Remove FX`.

### `enable_fx` / `disable_fx`

Parameters: same FX slot as `remove_fx`.

Result: FX object with `enabled` true/false.
Undo blocks: `AI: Enable FX` / `AI: Disable FX`.

### `set_fx_parameter`

Parameters:

| field | type | rules |
|---|---|---|
| `trackId` | string | required `track_...` |
| `fxId` | string | optional `fx_...`. One of `fxId` / `index` is required |
| `index` | integer | optional FX slot 0–512 |
| `paramIndex` | integer | optional, 0–4095. One of `paramIndex` / `paramName` is required |
| `paramName` | string | optional; exact match, then substring |
| `value` | number | required, finite, -1e9–1e9. Clamped to the parameter min/max |

Result includes `fxId`, `paramIndex`, `paramName`, `value`, `min`, `max`, `formatted`.
Missing parameter → `PARAM_NOT_FOUND`.
Undo block: `AI: Set FX parameter`.

No natural-language layer in this phase. The LLM still must not name vendor knobs as Production IR.

### `apply_effect_automation`

Compiles a section- or timeline-scoped FX automation plan. The planner reuses the plugin capability picker (prefer FX already on the track, then Cockos / Rea*). It writes inspectable envelope points; it does not map English onto a vendor parameter table.

`intent` values:

| intent | effect |
|---|---|
| `increase_reverb` | ensure on-track reverb and rise wet/mix across a range, optionally holding through a section |
| `rise_feedback` | ensure a delay-capable FX and rise feedback over the last N bars (or a given range) |
| `only_in_section` | ensure the effect and gate wet/mix so it is on only inside the range |

Range is one of: explicit `start` + length, `sectionId` / `sectionType` (+ `occurrence`), or `bars` for `rise_feedback` (last N bars of the project). For `increase_reverb` + section, `bars` is the lead-in (default 4) before the section start.

Parameters:

| field | type | rules |
|---|---|---|
| `intent` | string | required; one of the values above |
| `trackId` | string | optional `track_...` |
| `target` | string | optional track name or role. Required with `trackId` omitted |
| `sectionId` / `sectionType` / `occurrence` | | same section targeting as `transform_section` |
| start / length | | same musical-or-seconds rules as `create_midi_item` |
| `amount` | number | optional, 0.01–1.0, default 0.6 |
| `bars` | number | optional, 0.25–32. Lead-in or last-N bars depending on intent |
| `plugin` | string | optional capability-picker constraint |
| `fxId` | string | optional `fx_...` |
| `policy` | string | optional `replace` (default) or `overlay` |

Missing target → `TRACK_NOT_FOUND` or `VALIDATION_ERROR`. Missing section → `SECTION_NOT_FOUND`. No plugin for the needed capability → `CAPABILITY_NOT_FOUND`. No matching automatable parameter → `PARAM_NOT_FOUND`. One undo block restores FX + envelopes (`AI: Automate reverb`, …). Main-thread timeout is 20s.

Result includes `intent`, `trackId`, `startSeconds`, `endSeconds`, `automationPlan`, `actions`, `affectedIds`, and `envelope` (`id`, `fxId`, `paramName`, `points[]` with `timeSeconds` / `value` 0–1 / `shape`).

`get_project_state` tracks include `automation` with the same envelope objects so points can be verified.

Phrase-local requests ("only the last word") are not supported.

### `get_automation`

Parameters: `{ "trackId": "track_..." }` plus optional `fxId` / `index` and `paramIndex` / `paramName`.

Result: `{ "trackId", "envelopes": [ { "id", "kind": "fx_param", "fxId", "paramIndex", "paramName", "points" } ] }`.

Omitting the parameter lists envelopes on the track that already have points. Asking for a specific parameter returns that envelope even if it has no points yet (empty `points`).

### `add_automation_point`

Low-level point write. Creates the FX parameter envelope if needed.

Parameters:

| field | type | rules |
|---|---|---|
| `trackId` | string | required `track_...` |
| `fxId` / `index` | | one required |
| `paramIndex` / `paramName` | | one required |
| start | | `startSeconds` or `start {bar,beat,tick}` |
| `value` | number | required, 0.0–1.0 normalized |
| `shape` | string | optional `linear` (default), `square`, `slow`, `fast_start`, `fast_end`, `bezier` |

Undo block: `AI: Add automation point`.

### `create_section`

Creates a logical section backed by a REAPER region. Start/length use the same musical-or-seconds rules as `create_midi_item`.

Parameters:

| field | type | rules |
|---|---|---|
| `name` | string | required, 1–256 bytes, no NUL |
| `type` | string | optional: `intro`, `verse`, `pre_chorus`, `chorus`, `bridge`, `outro`, `custom`. Inferred from `name` if omitted |
| start / length | | same as `create_midi_item` |

Result:

```json
{
  "sectionId": "section_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
  "regionId": "region_1",
  "name": "Chorus",
  "type": "chorus",
  "startSeconds": 0.0,
  "endSeconds": 16.0,
  "startBar": 1,
  "lengthBars": 8,
  "start": { "bar": 1, "beat": 1, "tick": 0 },
  "end": { "bar": 9, "beat": 1, "tick": 0 }
}
```

Missing/invalid type → `VALIDATION_ERROR`.
Undo block: `AI: Create section`.

### `update_section`

Rename and/or resize an existing logical section (region + ext state). Provide `sectionId` plus at least one of `name`, `type`, or a time range. Omitted start keeps the current start; omitted length keeps the current length.

Parameters:

| field | type | rules |
|---|---|---|
| `sectionId` | string | required, `section_...` |
| `name` | string | optional, 1–256 bytes, no NUL |
| `type` | string | optional: same enum as `create_section` |
| start / length | | same TimeSpec as `create_midi_item`; both optional independently |

Result: same shape as `create_section`.

Missing id → `SECTION_NOT_FOUND`. No fields to change → `VALIDATION_ERROR`.
Undo block: `AI: Update section`.

### `delete_section`

Parameters: `{ "sectionId": "section_..." }`

Result: `{ "deleted": true, "sectionId": "..." }`

Missing id → `SECTION_NOT_FOUND`.
Undo block: `AI: Delete section`.

### `execute_transaction`

Runs several already-registered commands as one agent transaction and one REAPER undo block.

Parameters:

| field | type | rules |
|---|---|---|
| `instruction` | string | required, 1–512 bytes, no NUL |
| `commands` | array | required, 1–32 command objects `{ "type", "parameters" }` |

Nested `execute_transaction`, `undo`, and `redo` are rejected.
Later commands may refer to earlier results with `$N.field`, for example `"trackId": "$0.trackId"`.

Result:

```json
{
  "transactionId": "txn_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
  "instruction": "Create a chorus",
  "undoLabel": "AI: Create a chorus",
  "results": [
    { "type": "create_track", "result": { "trackId": "track_..." } },
    { "type": "create_section", "result": { "sectionId": "section_..." } }
  ],
  "affectedIds": ["track_...", "section_..."]
}
```

If a nested command fails, already-applied edits in that transaction are undone. The error `code` is the nested failure; `message` is prefixed with `commands[N]:`.
One subsequent `undo` reverses the whole transaction.

### `get_history`

Parameters: none.

Result:

```json
{
  "transactions": [
    {
      "transactionId": "txn_...",
      "instruction": "Create a chorus",
      "undoLabel": "AI: Create a chorus",
      "status": "committed",
      "commandTypes": ["create_track", "create_midi_item", "create_section"],
      "affectedIds": ["track_...", "item_...", "section_..."]
    }
  ]
}
```

`status` is `committed` or `undone`. History is in-memory for the current REAPER session.

### `create_chord_progression`

Compiles a high-level chord progression into a MIDI item. One undo reverses the track (if created), the item, and the notes.

Parameters:

| field | type | rules |
|---|---|---|
| `key` | string | required pitch class: `C`, `D`, `F#`, `Bb`, … |
| `mode` | string | optional, default `major`. `major`/`minor` plus church modes, `harmonic_minor`, `melodic_minor` |
| `progression` | string[] | required, 1–32 roman numerals (`I`, `V`, `vi`, `bVII`) or chord symbols (`D`, `Bm`) |
| `bars` | number | required, 0.001–10000. Total length; chords divide it evenly |
| `start` / `startSeconds` | | optional musical or seconds start; default bar 1 |
| `trackId` | string | optional existing `track_...`. If omitted, a track is created |
| `trackName` | string | used when creating a track; default `AI Chords` |
| `octave` | integer | 1–7, default 4 (triad around C4=60) |
| `voicing` | string | `close` (default) or `open` |
| `inversion` | integer | 0–3 for the first chord; default 0 |
| `voiceLeading` | bool | default `true` |
| `includeBass` | bool | default `false`; adds the root one octave below |
| `velocity` | integer | 1–127, default 96 |
| `channel` | integer | 0–15, default 0 |

Do not also send `lengthSeconds` / `lengthBeats` / `lengthQn` / `lengthBars`; length comes from `bars`.

Result:

```json
{
  "trackId": "track_...",
  "itemId": "item_...",
  "key": "D",
  "mode": "major",
  "bars": 8,
  "voicing": "close",
  "progression": ["I", "V", "vi", "IV"],
  "chords": [
    {
      "symbol": "I",
      "root": "D",
      "quality": "major",
      "startBar": 1,
      "lengthBars": 2.0,
      "startQn": 0.0,
      "lengthQn": 8.0,
      "pitches": [62, 66, 69]
    }
  ],
  "notes": [],
  "phrase": {
    "start": { "bar": 1, "beat": 1, "tick": 0 },
    "lengthBars": 8,
    "motif": "chord_progression",
    "energy": 0.5
  },
  "section": {
    "type": "custom",
    "start": { "bar": 1, "beat": 1, "tick": 0 },
    "lengthBars": 8,
    "harmony": ["I", "V", "vi", "IV"],
    "instrumentation": ["piano"]
  }
}
```

`notes` uses the same objects as `insert_midi_note`. Missing track → `TRACK_NOT_FOUND`.
Undo block: `AI: Create chord progression`.

Acceptance example: D major `I V vi IV` over 8 bars writes four 2-bar triads as playable MIDI.

### `undo`

Parameters: none.

Result:

```json
{
  "undone": true,
  "label": "AI: Create track"
}
```

If REAPER has nothing to undo: `NOTHING_TO_UNDO`.

### `redo`

Parameters: none.

Result: `{ "redone": true, "label": "AI: Set track pan" }`

If REAPER has nothing to redo: `NOTHING_TO_REDO`.

### `play` / `stop`

`stop` has no parameters. `play` may include:

| field | type | rules |
|---|---|---|
| `startSeconds` | number | optional; seek the edit cursor here (0–86400) before `OnPlayButton` |

These do not create an undo block.

Result:

```json
{
  "playing": true,
  "paused": false,
  "recording": false,
  "startSeconds": 0.0
}
```

`startSeconds` is omitted from the result when the command did not request a seek. `play` calls REAPER's native play button (`OnPlayButton`), not a reimplemented transport. First-sound melody always seeks to 0 so playback is not silent from a late cursor.

### `run_reascript` (dogfooding checkpoint)

Not a generic plugin host. The first-sound router sends a melody job; the extension writes it under the REAPER resource folder and invokes `Scripts/reaper_ai/write_midi.lua` on the main thread (`AddRemoveReaScript` + `Main_OnCommand`).

Parameters:

| field | type | rules |
|---|---|---|
| `script` | string | optional; currently must be `write_midi.lua` |
| `jobText` | string | required, 1–100000 bytes, no NUL |

Result includes `ran`, `ok`, `commandId`, `script`, `jobPath`, `resultPath`, `resultText`.

This command exists so Linux MCP can deliver a job over TCP 19847 without sharing a filesystem with Windows REAPER. MIDI mutation itself is ReaScript, not C++.

### `analyze_mix`

Native master-mix render of a scope, then offline mix analysis. Does **not** mutate the RPP. Sidecar WAV files land under the REAPER resource folder `reaper-ai/renders/`. Failed or silent renders return an error, never `success: true`.

Parameters:

| field | type | rules |
|---|---|---|
| `scope` | string | optional; `entire` (default), `range`, `section`, or `selection`. Inferred from section/time fields if omitted |
| `sectionId` | string | `section_...` when `scope` is `section` |
| `sectionType` | string | intro / verse / pre_chorus / chorus / bridge / outro / custom |
| `occurrence` | int | optional; `-1` last or `1–32` |
| `startSeconds` / `start` | number / object | required for `range` |
| `endSeconds` | number | optional range end; not combined with a length field |
| `lengthSeconds` / `lengthBars` / `lengthBeats` / `lengthQn` | number | range length if `endSeconds` is omitted |

Result includes nested `loudness` (integrated / short-term LUFS, LRA), `peak`, `dynamics`, `spectrum` (low/mid/high energy), `stereo`, plus `scope`, `startSeconds`, `endSeconds`, `renderPath`. Executor timeout is 120s.

### `compare_mix`

Renders two scopes and compares measurements. Canonical: chorus bigger than verse.

Parameters:

| field | type | rules |
|---|---|---|
| `a` | object | required; same fields as `analyze_mix` |
| `b` | object | required; same fields as `analyze_mix` |
| `intent` | string | optional; currently only `bigger` |

Result includes `a` / `b` (also `before` / `after`), `delta`, `intentPassed`, `evidence`, `failures`. A successful comparison with `intentPassed: false` means the render was audible but the intent was not met. Silent/failed analysis is `SILENT_RENDER` / `RENDER_FAILED` / `AUDIO_READ_ERROR`. Executor timeout is 180s. Forbidden inside `execute_transaction`.

This is measurement, not auto-mixing or mastering.

### `apply_master`

Render → analyze → deterministic master plan → execute on the **master track** (stock ReaLimit, optional ReaComp, optional master volume) → render again → verify. One undo restores the chain. Does not insert creative FX on mixer tracks.

Parameters:

| field | type | rules |
|---|---|---|
| `intent` | string | optional; `streaming` (default), `dynamic`, or `loud` |
| `keepDynamic` | bool | optional; default true unless `intent` is `loud` |
| `dryRun` | bool | optional; render + plan only, no master-chain mutation |
| scope / section / range fields | | same as `analyze_mix`; default `entire` |

Streaming+dynamic targets about **-14 LUFS** and **-1 dBTP** with a gain cap of 8 dB and no heavy compressor. `loud` aims nearer -9 LUFS with ReaComp. LUFS is the Phase 22 estimate, not a certified BS.1770 meter.

Result includes `before` / `after` (same nested analysis as `analyze_mix`), `delta`, `intentPassed` / `verified`, `evidence`, `failures`, `plan` fields (`gainDb`, `targets`, `actions`), `masterFxBefore` / `masterFxAfter`, `undoLabel`. A successful execute with `intentPassed: false` means the chain was applied but the measured target was not met. Silent/failed first render is `SILENT_RENDER` / `RENDER_FAILED`. Missing ReaLimit is `PLUGIN_NOT_FOUND`. Executor timeout is 180s. Forbidden inside `execute_transaction`.

Canonical utterance: “Master this for streaming but keep it dynamic.”

### `validate_dsp_graph`

Offline DSP Graph IR validation. Does not insert FX, does not compile JSFX, and never returns executable source.

Parameters:

| field | type | rules |
|---|---|---|
| `graph` | object | required; `effect_graph` / `dsp_graph` with `nodes`, `connections`, optional `macros` / `modulations` / `sidechains`. The graph object may also be sent as the whole `parameters` object if it contains `nodes`. Max 64KiB |

Whitelist node types: `gain`, `pan`, `delay`, `feedback`, `lowpass`, `highpass`, `peaking`, `saturation`, `waveshape`, `clip`, `compressor`, `limiter`, `gate`, `lfo`, `envelope_follower`, `pitch_modulation`, `chorus`. Caps: 32 nodes, 64 connections, 16 macros, feedback ≤ 0.95, delay 0.1–2000 ms. Audio cycles require an explicit delay/feedback/chorus/pitch_modulation node. Fields `jsfx`, `eel`, `cpp`, `source`, `code`, and similar executable keys are rejected at parse.

Result: `{ "ok": true, "emittedJsfx": false, "errors": [], "warnings": [], "nodeCount", "connectionCount", "cpuWeight", "graphId", "name" }`. Invalid graphs are `DSP_GRAPH_INVALID`. Default executor timeout (5s). Allowed inside `execute_transaction` (read-only). Compile/insert is `insert_generated_fx`.

### `insert_generated_fx`

Compile a validated DSP Graph IR to namespaced JSFX, write it under `{resource}/Effects/reaper_production_os/generated/<slug>.jsfx`, and insert it on a track. The LLM / client never sends JSFX, EEL, or C++. One undo restores the FX instance (the files may remain on disk). Sidechain graphs also create a send from `sourceTrackId` onto dest channels 3/4 (`I_DSTCHAN=2`) in the same undo.

Parameters:

| field | type | rules |
|---|---|---|
| `trackId` | string | required; `track_...` |
| `intent` | string | optional; `dark_tape_delay` / `melting_echo` / `tape_delay` / `darken_on_kick` when `graph` is omitted |
| `graph` | object | optional; same typed `effect_graph` as `validate_dsp_graph`. Max 64KiB |
| `index` | int | optional; 0–512 insert slot |
| `sourceTrackId` | string | optional `track_...`; **required** when the compiled graph has sidechains. Must differ from `trackId` |

Either `graph` or a known `intent` is required. Missing `sourceTrackId` on a sidechain graph is `VALIDATION_ERROR`. Insert failure after a write deletes the generated files and returns `PLUGIN_NOT_FOUND`.

Result includes `fxId`, `slug`, `sourceHash`, `emittedJsfx: true`, `macros`, `undoLabel`, and for sidechain graphs `reactive: true`, `sidechainCount`, `sourceTrackId`, `sendIndex`, `destChannel` (2). The JSON must not contain `desc:` or `@sample` source text. Executor timeout is 20s. Allowed inside `execute_transaction`. Undo label is `AI: Insert generated FX` or `AI: Insert reactive FX`.

Canonical utterances: “Create a dark unstable tape delay.” / “Whenever the kick hits, make the guitar temporarily darker.” MCP `insert_reactive_fx` maps to this command.

### `get_plugin_allowlist`

Read `{GetResourcePath()}/reaper-ai/plugin-allowlist.json` and inbox/install/visibility status. Creates the inbox directory. Missing allowlist is success with `exists: false` and `plugins: []` — it does not invent entries.

Result: `allowlistPath`, `inboxDir`, `exists`, `plugins[]` with `id`, `fileName`, `kind`, `hasUrl`, `inboxPresent`, `installed`, `visible`.

### `install_plugin`

Copy an allowlisted plugin from the inbox onto a REAPER-visible folder, or download the allowlist's pinned `https` URL (sha256 required) when the inbox file is missing. Then refresh `EnumInstalledFX`. Forbidden inside `execute_transaction`. Not REAPER-undoable.

Parameters:

| field | type | rules |
|---|---|---|
| `id` | string | allowlist id; required if `fileName` omitted |
| `fileName` | string | basename only (`.jsfx` / `.vst3` / `.dll`) |
| `source` | string | optional `inbox` or `url`; `reapack` is `CAPABILITY_GAP` |
| `dryRun` | bool | plan without copy/download |
| `url` / `query` / `search` | string | rejected — pin URL on the Windows allowlist instead |

Timeout 120s. MCP `install_plugin` requires `confirm=true` (or `dryRun`).


### `set_effect_macro`

Set a generated-effect macro slider. One undo.

Parameters:

| field | type | rules |
|---|---|---|
| `trackId` | string | required; `track_...` |
| `fxId` | string | optional; `fx_...`. If omitted, last matching generated FX on the track |
| `index` | int | optional; 0–512 |
| `macro` | string | required; 1–32 characters (e.g. `Instability`, `Melt`) |
| `value` | number | optional; absolute slider value |
| `delta` | number | optional; −1..1 fraction of the slider range |
| `amount` | number | optional; 0.01–1.0 increase (default 0.15 when value/delta omitted) |

Exactly one of `value` / `delta` / `amount` may be sent. If all are omitted, amount 0.15 is used. Missing FX/param is `FX_NOT_FOUND` / `PARAM_NOT_FOUND`. Executor timeout is 20s.

Canonical utterance: “Increase instability.”

## Error codes

| code | meaning |
|---|---|
| `INVALID_JSON` | line is not JSON |
| `INVALID_REQUEST` | envelope missing `requestId` or `command` |
| `UNKNOWN_COMMAND` | `command.type` is not registered |
| `VALIDATION_ERROR` | typed command failed field checks |
| `NOTHING_TO_UNDO` | `undo` with empty undo history |
| `NOTHING_TO_REDO` | `redo` with empty redo history |
| `TRACK_NOT_FOUND` | `trackId` does not match a current track |
| `MARKER_NOT_FOUND` | `markerId` does not match a current marker |
| `REGION_NOT_FOUND` | `regionId` does not match a current region |
| `ITEM_NOT_FOUND` | `itemId` does not match a current media item |
| `NOTE_NOT_FOUND` | `noteId` does not match a note on that item |
| `NOT_MIDI_ITEM` | command requires a MIDI item |
| `SECTION_NOT_FOUND` | `sectionId` does not match a current section |
| `TIMEOUT` | main-thread executor did not finish in time |
| `REAPER_API_ERROR` | REAPER call failed after validation |
| `INTERNAL_ERROR` | unexpected failure |
| `NO_SOURCE` | nothing selected / no item on the given track |
| `EMPTY_ITEM` | item has no take |
| `AUDIO_READ_ERROR` | could not read PCM from an audio item |
| `FILE_NOT_FOUND` | `create_audio_item` path does not exist |
| `FX_NOT_FOUND` | `fxId` / FX `index` does not match a track FX |
| `PLUGIN_NOT_FOUND` | `insert_fx` / `insert_generated_fx` target is not installed / could not be added, or `apply_sound.plugin` matches nothing |
| `CAPABILITY_NOT_FOUND` | `apply_sound` / `apply_effect_automation` found no installed plugin for the required capability |
| `PARAM_NOT_FOUND` | FX parameter name or index does not exist, or no automatable role parameter was found |
| `RENDER_FAILED` | native mix render did not produce a readable WAV |
| `SILENT_RENDER` | rendered (or empty) mix has no audible signal |
| `DSP_GRAPH_INVALID` | DSP Graph IR failed schema/safety validation or JSFX compile; no source is returned |

## Natural-language client (Phase 7–16)

The C++ core still accepts only Command IR. Natural language is compiled **outside** REAPER:

```text
utterance
→ inspect get_project_state
→ Production IR (LLM or Phase 7 matcher)
→ Command compiler
→ registered Command IR over TCP
→ verify
```

The planner may emit only these Production IR types: `SetTempo`, `CreateTrack`, `CreateChordProgression`, `CreateAccompaniment`, `IncreaseSectionEnergy`, `DecreaseSectionEnergy`, `DuplicateWithVariation`, `AddLayer`, `RemoveLayer`, `AddTransition`, `MakeQuieter`, `BalanceTracks`, `AdjustEQ`, `CompressTrack`, `SetPan`, `CreateSend`, `SetReverb`, `ReduceMasking`, `MoveInstrumentBackward`, `MoveInstrumentForward`, `IncreaseClarity`, `MakeDreamier`, `MoveBackward`, `IncreaseReverb`, `IncreaseDistortion`, `CreateTelephoneEffect`, `CopyFxChain`, `IncreaseReverbIntoSection`, `RiseDelayFeedback`, `RestrictEffectToSection`, `InsertGeneratedFX`, `SetEffectMacro`, `Undo`, `Redo`. Unknown types, shell, C++, JSFX, and raw Command IR names are rejected before anything is sent.

Default CLI uses the deterministic matcher for the first conversation:

```text
"Set tempo to 92."
"Create a piano track."
"Create an 8-bar D major chord progression."
"Make it quieter."
"Make drums that fit this."
"Add a simple bass that follows this but stays out of the way."
"Give me drums and bass for this."
"Make the second chorus bigger."
"Duplicate the verse with variation."
"Add a layer in the chorus."
"Remove the extra layer from the chorus."
"Add a transition into the chorus."
"The guitar is too forward. Move it back slightly."
"Push this guitar backward."
"The vocal needs more clarity."
"The bass and kick are fighting."
"Make the guitar quieter."
"Make this guitar more dreamy and washed out."
"Make this guitar dreamy and distant."
"Increase reverb on the guitar."
"Add more distortion to the guitar."
"Make this guitar sound like a telephone."
"Copy the effect chain from Guitar 1 to Guitar 2."
"Increase reverb into the chorus."
"Increase the reverb gradually during the last 4 bars before the chorus."
"Make the delay feedback rise during the final two bars."
"Only use the effect in the bridge."
"Create a dark unstable tape delay."
"Increase instability."
"Whenever the kick hits, make the guitar temporarily darker."
"Darken the guitar briefly whenever the kick hits."
"Show me a plan to work this up."
"Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
"Check whether REAPER is connected."
"Undo that."
```

`python -m agent --mock "..."` uses canned Production IR JSON (the same path a live LLM would take). Set `RPOS_LLM_API_KEY` (optional `RPOS_LLM_BASE_URL`, `RPOS_LLM_MODEL`) for an OpenAI-compatible provider. The LLM never talks to REAPER APIs.

"Make it quieter" resolves `it` from conversational context (`lastTrackId`), then compiles to `set_track_volume`. Chord progressions use the last created track when one exists (default I–V–vi–IV). `"Make drums that fit this."` compiles to `create_accompaniment` with `roles: ["drums"]`. `"Add a simple bass that follows this but stays out of the way."` uses `roles: ["bass"]`. `"Give me drums and bass for this."` uses `roles: ["drums", "bass"]`. Accompaniment targets the last source item, or REAPER selection if context has no item. `"Make the second chorus bigger."` compiles to `transform_section` with `increase_energy` on chorus occurrence 2 and must not modify other sections. `"The guitar is too forward. Move it back slightly."` compiles to `apply_mix` with `move_backward` on the guitar track (volume + stock FX/send, not a vendor parameter table). `"Make this guitar more dreamy and washed out."` compiles to `apply_sound` with `make_dreamier` (capability-picked on-track FX). `"Make this guitar dreamy and distant."` is `MakeDreamier` + `MoveInstrumentBackward` in one undoable transaction. `"Add reverb to the guitar."` remains mix `SetReverb`; `"Increase reverb on the guitar."` is on-track `IncreaseReverb`. `"Increase reverb into the chorus."` compiles to `apply_effect_automation` with `increase_reverb` on the chorus range. `"Only use the effect in the bridge."` gates the effect to that section. Phrase-local FX ("the last word") is not implemented. `"Create a dark unstable tape delay."` compiles to `insert_generated_fx` with intent `dark_tape_delay` (compiler-written JSFX, never LLM source). `"Increase instability."` compiles to `set_effect_macro`. `"Whenever the kick hits, make the guitar temporarily darker."` / `"Darken the guitar briefly whenever the kick hits."` compile to `insert_generated_fx` with intent `darken_on_kick` plus `sourceTrackId` (MCP `insert_reactive_fx`). `"Show me a plan to work this up."` inspects a named production workflow (MCP `plan_production_workflow`, read-only). `"Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."` applies that workflow as existing Command IR in one undo (MCP `apply_production_workflow`). Missing source is `NO_SOURCE`; missing guitar is `TRACK_NOT_FOUND`. This is not a new C++ command type. `"Make drums that fit this."` / `"Make this guitar dreamy and distant."` / `"create an 8-bar dream pop verse"` keep their existing compilers. `"Check whether REAPER is connected."` is MCP `check_reaper` (Command IR `ping` internally). If REAPER is down, `connected` is false with `REAPER_DISCONNECTED` — never invent a session. `ping` itself is not an MCP tool. `apply_master` / `restore_project_version` MCP writes require `confirm=true` (or `dryRun`). `get_last_observation` is process-local.

## Threading

JSON parse and validation run on the IPC thread.
Only a typed, validated command is queued.
REAPER API calls run on the REAPER main thread via `plugin_register("timer")`.

## Agent HTTP (Phase 12)

The local frontend does **not** talk to REAPER Command IR directly.

```text
Browser
→ HTTP 127.0.0.1:19848
→ Agent session (plan / compile / execute)
→ TCP 127.0.0.1:19847 Command IR
→ C++ extension
```

Bind loopback only. Start with `python -m agent.server`. Optional `--mock` / `--llm` match `python -m agent`. The UI is served from `frontend/static` (no Node), or `frontend/app/dist` after `npm run build`.

Each request/response is JSON. CORS is open for the Vite dev server on localhost.

### `GET /api/status`

Connection + compact project summary (no MIDI note dumps).

```json
{
  "success": true,
  "connected": true,
  "executing": false,
  "extension": "reaper_production_os",
  "version": "0.19.0",
  "provider": "matcher",
  "project": {
    "tempo": 92.0,
    "timeSignature": "4/4",
    "trackCount": 1,
    "tracks": [{ "id": "track_...", "name": "Piano", "itemCount": 1 }],
    "sections": []
  },
  "lastPlan": { "plan": "Set the project tempo to 92 BPM.", "intents": [{ "type": "SetTempo", "bpm": 92 }] },
  "lastResults": [{ "tempo": 92.0 }],
  "lastError": null
}
```

Disconnected: `connected: false` and `error.code` `REAPER_DISCONNECTED`.

### `GET /api/project`

`{ "success", "connected", "project" }` using the same summary object.

### `GET /api/turns`

Chat history for the current agent-server process (`role`: `user` | `assistant`).

### `POST /api/chat`

Body: `{ "utterance": "Create a piano track." }`

Success includes `plan` (Production IR), `commands` (Command IR), `results`, `project`, `executionStatus: "ok"`. Failure is still HTTP 200 with `success: false` and `error: { "code", "message" }` unless the body is invalid (HTTP 400).

### `POST /api/undo` / `POST /api/redo` / `POST /api/retry`

Undo/redo call the registered Command IR directly and append a chat turn. Retry repeats `lastUtterance`. Nothing to retry → HTTP 400 `NOTHING_TO_RETRY`.

The React/TypeScript app in `frontend/app` uses the same API (`npm run dev` proxies `/api` to port 19848).
