# Command protocol (Phase 13 mixing MVP)

External clients talk to the REAPER extension over **TCP `127.0.0.1:19847`**.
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
  "version": "0.12.0"
}
```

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
      "fx": [],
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

`get_project_state` tracks include `fx` (`index`, `name`, `enabled`) and `sends` (`index`, `destTrackId`, `destName`, `volume`, `pan`, `mute`) so mix results can be verified. This is not the Phase 14 plugin registry.

Result includes `intent`, `trackId`, `volume`, `pan`, `actions`, `affectedIds`, and `busTrackId` when a reverb bus is used.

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

Parameters: none. These do not create an undo block.

Result:

```json
{
  "playing": true,
  "paused": false,
  "recording": false
}
```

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

## Natural-language client (Phase 7–13)

The C++ core still accepts only Command IR. Natural language is compiled **outside** REAPER:

```text
utterance
→ inspect get_project_state
→ Production IR (LLM or Phase 7 matcher)
→ Command compiler
→ registered Command IR over TCP
→ verify
```

The planner may emit only these Production IR types: `SetTempo`, `CreateTrack`, `CreateChordProgression`, `CreateAccompaniment`, `IncreaseSectionEnergy`, `DecreaseSectionEnergy`, `DuplicateWithVariation`, `AddLayer`, `RemoveLayer`, `AddTransition`, `MakeQuieter`, `BalanceTracks`, `AdjustEQ`, `CompressTrack`, `SetPan`, `CreateSend`, `SetReverb`, `ReduceMasking`, `MoveInstrumentBackward`, `MoveInstrumentForward`, `IncreaseClarity`, `Undo`, `Redo`. Unknown types, shell, C++, JSFX, and raw Command IR names are rejected before anything is sent.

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
"Undo that."
```

`python -m agent --mock "..."` uses canned Production IR JSON (the same path a live LLM would take). Set `RPOS_LLM_API_KEY` (optional `RPOS_LLM_BASE_URL`, `RPOS_LLM_MODEL`) for an OpenAI-compatible provider. The LLM never talks to REAPER APIs.

"Make it quieter" resolves `it` from conversational context (`lastTrackId`), then compiles to `set_track_volume`. Chord progressions use the last created track when one exists (default I–V–vi–IV). `"Make drums that fit this."` compiles to `create_accompaniment` with `roles: ["drums"]`. `"Add a simple bass that follows this but stays out of the way."` uses `roles: ["bass"]`. `"Give me drums and bass for this."` uses `roles: ["drums", "bass"]`. Accompaniment targets the last source item, or REAPER selection if context has no item. `"Make the second chorus bigger."` compiles to `transform_section` with `increase_energy` on chorus occurrence 2 and must not modify other sections. `"The guitar is too forward. Move it back slightly."` compiles to `apply_mix` with `move_backward` on the guitar track (volume + stock FX/send, not a vendor parameter table).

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
  "version": "0.12.0",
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
