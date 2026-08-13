# Command protocol (Milestone A–D)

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
  "version": "0.1.0"
}
```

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
  "name": "AI Test Track"
}
```

`trackId` is derived from REAPER's track GUID, not the track index.
The mutation is wrapped in one REAPER undo block (`AI: Create track`).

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
  "tracks": [
    {
      "id": "track_xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx",
      "index": 0,
      "name": "AI Test Track"
    }
  ]
}
```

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

## Error codes

| code | meaning |
|---|---|
| `INVALID_JSON` | line is not JSON |
| `INVALID_REQUEST` | envelope missing `requestId` or `command` |
| `UNKNOWN_COMMAND` | `command.type` is not registered |
| `VALIDATION_ERROR` | typed command failed field checks |
| `NOTHING_TO_UNDO` | `undo` with empty undo history |
| `TIMEOUT` | main-thread executor did not finish in time |
| `REAPER_API_ERROR` | REAPER call failed after validation |
| `INTERNAL_ERROR` | unexpected failure |

## Threading

JSON parse and validation run on the IPC thread.
Only a typed, validated command is queued.
REAPER API calls run on the REAPER main thread via `plugin_register("timer")`.
