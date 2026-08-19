#!/usr/bin/env python3
"""Send one structured command to the REAPER production OS extension."""

from __future__ import annotations

import argparse
import json
import socket
import sys
import time
import uuid

HOST = "127.0.0.1"
PORT = 19847
MAX_MESSAGE = 1024 * 1024


class ReaperClient:
    def __init__(self, host: str = HOST, port: int = PORT, timeout: float = 6.0) -> None:
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self._buf = b""

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass

    def __enter__(self) -> "ReaperClient":
        return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def request(self, command_type: str, parameters: dict | None = None, request_id: str | None = None) -> dict:
        envelope = {
            "requestId": request_id or f"req_{uuid.uuid4().hex[:12]}",
            "command": {"type": command_type},
        }
        if parameters is not None:
            envelope["command"]["parameters"] = parameters
        payload = (json.dumps(envelope, ensure_ascii=False) + "\n").encode("utf-8")
        self.sock.sendall(payload)
        return self._recv_json()

    def _recv_json(self) -> dict:
        while b"\n" not in self._buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("connection closed before a complete response")
            self._buf += chunk
            if len(self._buf) > MAX_MESSAGE:
                raise ValueError("response exceeded 1 MiB")
        line, _, self._buf = self._buf.partition(b"\n")
        return json.loads(line.decode("utf-8"))


def wait_for_server(host: str, port: int, seconds: float = 10.0) -> None:
    deadline = time.time() + seconds
    last_error: Exception | None = None
    while time.time() < deadline:
        try:
            with ReaperClient(host, port, timeout=1.0) as client:
                response = client.request("ping")
                if response.get("success") and response.get("result", {}).get("ok"):
                    return
                last_error = RuntimeError(f"unexpected ping response: {response}")
        except OSError as exc:
            last_error = exc
            time.sleep(0.2)
    raise ConnectionError(
        "could not reach reaper_production_os on "
        f"{host}:{port}. Is REAPER running with the extension loaded? ({last_error})"
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Send a command to reaper_production_os")
    parser.add_argument(
        "type",
        choices=[
            "ping",
            "create_track",
            "get_project_state",
            "get_project_snapshot",
            "get_selected_context",
            "get_section_context",
            "undo",
            "redo",
            "rename_track",
            "delete_track",
            "set_track_volume",
            "set_track_pan",
            "play",
            "stop",
            "create_marker",
            "delete_marker",
            "create_region",
            "delete_region",
            "create_midi_item",
            "insert_midi_note",
            "get_midi_notes",
            "delete_midi_note",
            "move_midi_note",
            "set_midi_velocity",
            "create_section",
            "update_section",
            "delete_section",
            "execute_transaction",
            "get_history",
            "create_chord_progression",
            "create_midi_part",
            "set_tempo",
            "analyze_source",
            "select_item",
            "create_audio_item",
            "create_accompaniment",
            "transform_section",
            "apply_mix",
            "apply_sound",
            "apply_effect_automation",
            "get_automation",
            "add_automation_point",
            "get_installed_plugins",
            "get_fx_chain",
            "get_fx_parameters",
            "insert_fx",
            "remove_fx",
            "enable_fx",
            "disable_fx",
            "set_fx_parameter",
            "analyze_mix",
            "compare_mix",
            "apply_master",
            "validate_dsp_graph",
            "insert_generated_fx",
            "set_effect_macro",
            "insert_reactive_fx",
            "get_plugin_allowlist",
            "install_plugin",
        ],
    )
    parser.add_argument("args", nargs="*", help="command arguments (name, trackId, values)")
    parser.add_argument("--host", default=HOST)
    parser.add_argument("--port", type=int, default=PORT)
    parsed = parser.parse_args(argv)

    parameters = None
    extra = parsed.args
    if parsed.type == "create_track":
        if len(extra) != 1:
            parser.error("create_track requires a track name")
        parameters = {"name": extra[0]}
    elif parsed.type == "rename_track":
        if len(extra) != 2:
            parser.error("rename_track requires trackId and name")
        parameters = {"trackId": extra[0], "name": extra[1]}
    elif parsed.type == "delete_track":
        if len(extra) != 1:
            parser.error("delete_track requires trackId")
        parameters = {"trackId": extra[0]}
    elif parsed.type == "set_track_volume":
        if len(extra) != 2:
            parser.error("set_track_volume requires trackId and volume")
        parameters = {"trackId": extra[0], "volume": float(extra[1])}
    elif parsed.type == "set_track_pan":
        if len(extra) != 2:
            parser.error("set_track_pan requires trackId and pan")
        parameters = {"trackId": extra[0], "pan": float(extra[1])}
    elif parsed.type == "create_marker":
        if len(extra) != 2:
            parser.error("create_marker requires name and positionSeconds")
        parameters = {"name": extra[0], "positionSeconds": float(extra[1])}
    elif parsed.type == "delete_marker":
        if len(extra) != 1:
            parser.error("delete_marker requires markerId")
        parameters = {"markerId": extra[0]}
    elif parsed.type == "create_region":
        if len(extra) != 3:
            parser.error("create_region requires name, startSeconds, and endSeconds")
        parameters = {
            "name": extra[0],
            "startSeconds": float(extra[1]),
            "endSeconds": float(extra[2]),
        }
    elif parsed.type == "delete_region":
        if len(extra) != 1:
            parser.error("delete_region requires regionId")
        parameters = {"regionId": extra[0]}
    elif parsed.type == "create_midi_item":
        if len(extra) != 3:
            parser.error("create_midi_item requires trackId, startSeconds, and lengthSeconds")
        parameters = {
            "trackId": extra[0],
            "startSeconds": float(extra[1]),
            "lengthSeconds": float(extra[2]),
        }
    elif parsed.type == "insert_midi_note":
        if len(extra) < 5:
            parser.error("insert_midi_note requires itemId pitch bar beat lengthBeats")
        parameters = {
            "itemId": extra[0],
            "pitch": int(extra[1]),
            "start": {"bar": int(extra[2]), "beat": int(extra[3])},
            "lengthBeats": float(extra[4]),
        }
        if len(extra) >= 6:
            parameters["velocity"] = int(extra[5])
    elif parsed.type == "get_midi_notes":
        if len(extra) != 1:
            parser.error("get_midi_notes requires itemId")
        parameters = {"itemId": extra[0]}
    elif parsed.type == "delete_midi_note":
        if len(extra) != 2:
            parser.error("delete_midi_note requires itemId and noteId")
        parameters = {"itemId": extra[0], "noteId": extra[1]}
    elif parsed.type == "move_midi_note":
        if len(extra) < 4:
            parser.error("move_midi_note requires itemId noteId bar beat")
        parameters = {
            "itemId": extra[0],
            "noteId": extra[1],
            "start": {"bar": int(extra[2]), "beat": int(extra[3])},
        }
        if len(extra) >= 5:
            parameters["lengthBeats"] = float(extra[4])
    elif parsed.type == "set_midi_velocity":
        if len(extra) != 3:
            parser.error("set_midi_velocity requires itemId noteId velocity")
        parameters = {"itemId": extra[0], "noteId": extra[1], "velocity": int(extra[2])}
    elif parsed.type == "create_section":
        if len(extra) != 4:
            parser.error("create_section requires name type bar lengthBars")
        parameters = {
            "name": extra[0],
            "type": extra[1],
            "start": {"bar": int(extra[2])},
            "lengthBars": float(extra[3]),
        }
    elif parsed.type == "update_section":
        if not extra:
            parser.error("update_section requires sectionId [name] [lengthBars]")
        parameters = {"sectionId": extra[0]}
        if len(extra) >= 2:
            try:
                parameters["lengthBars"] = float(extra[1])
            except ValueError:
                parameters["name"] = extra[1]
        if len(extra) >= 3:
            parameters["lengthBars"] = float(extra[2])
    elif parsed.type == "delete_section":
        if len(extra) != 1:
            parser.error("delete_section requires sectionId")
        parameters = {"sectionId": extra[0]}
    elif parsed.type == "execute_transaction":
        if len(extra) != 2:
            parser.error("execute_transaction requires instruction and a JSON commands array")
        parameters = {"instruction": extra[0], "commands": json.loads(extra[1])}
    elif parsed.type == "create_chord_progression":
        if len(extra) < 4:
            parser.error("create_chord_progression requires key mode I,V,vi,IV bars")
        parameters = {
            "key": extra[0],
            "mode": extra[1],
            "progression": [part.strip() for part in extra[2].split(",") if part.strip()],
            "bars": float(extra[3]),
        }
        if len(extra) >= 5:
            parameters["trackName"] = extra[4]
    elif parsed.type == "create_midi_part":
        if not extra:
            parser.error("create_midi_part requires role [bars] [key] [mode] [style]")
        parameters = {"role": extra[0]}
        if len(extra) >= 2:
            parameters["bars"] = float(extra[1])
        if len(extra) >= 3:
            parameters["key"] = extra[2]
        if len(extra) >= 4:
            parameters["mode"] = extra[3]
        if len(extra) >= 5:
            parameters["style"] = extra[4]
    elif parsed.type == "set_tempo":
        if len(extra) != 1:
            parser.error("set_tempo requires bpm")
        parameters = {"bpm": float(extra[0])}
    elif parsed.type == "analyze_source":
        parameters = {}
        if len(extra) == 1:
            if extra[0].startswith("track_"):
                parameters["trackId"] = extra[0]
            else:
                parameters["itemId"] = extra[0]
        elif len(extra) > 1:
            parser.error("analyze_source takes optional itemId or trackId")
    elif parsed.type == "select_item":
        if len(extra) != 1:
            parser.error("select_item requires itemId")
        parameters = {"itemId": extra[0]}
    elif parsed.type == "create_audio_item":
        if len(extra) < 2:
            parser.error("create_audio_item requires trackId and wav path")
        parameters = {"trackId": extra[0], "path": extra[1]}
        if len(extra) >= 3:
            parameters["startSeconds"] = float(extra[2])
    elif parsed.type == "create_accompaniment":
        parameters = {"roles": ["drums"]}
        if extra:
            if extra[0].startswith("item_"):
                parameters["itemId"] = extra[0]
            elif extra[0].startswith("track_"):
                parameters["trackId"] = extra[0]
            else:
                parameters["roles"] = [part.strip() for part in extra[0].split(",") if part.strip()]
        if len(extra) >= 2:
            if extra[1].startswith("item_"):
                parameters["itemId"] = extra[1]
            elif extra[1].startswith("track_"):
                parameters["trackId"] = extra[1]
    elif parsed.type == "get_installed_plugins":
        parameters = {}
        if extra:
            parameters["query"] = extra[0]
        if len(extra) >= 2:
            parameters["limit"] = int(extra[1])
    elif parsed.type == "get_fx_chain":
        if len(extra) != 1:
            parser.error("get_fx_chain requires trackId")
        parameters = {"trackId": extra[0]}
    elif parsed.type == "get_fx_parameters":
        if len(extra) != 2:
            parser.error("get_fx_parameters requires trackId and fxId or index")
        parameters = {"trackId": extra[0]}
        if extra[1].startswith("fx_"):
            parameters["fxId"] = extra[1]
        else:
            parameters["index"] = int(extra[1])
    elif parsed.type == "insert_fx":
        if len(extra) < 2:
            parser.error("insert_fx requires trackId and name or pluginId")
        parameters = {"trackId": extra[0]}
        if extra[1].startswith("plugin_"):
            parameters["pluginId"] = extra[1]
        else:
            parameters["name"] = extra[1]
    elif parsed.type == "remove_fx":
        if len(extra) != 2:
            parser.error("remove_fx requires trackId and fxId or index")
        parameters = {"trackId": extra[0]}
        if extra[1].startswith("fx_"):
            parameters["fxId"] = extra[1]
        else:
            parameters["index"] = int(extra[1])
    elif parsed.type in {"enable_fx", "disable_fx"}:
        if len(extra) != 2:
            parser.error(f"{parsed.type} requires trackId and fxId or index")
        parameters = {"trackId": extra[0]}
        if extra[1].startswith("fx_"):
            parameters["fxId"] = extra[1]
        else:
            parameters["index"] = int(extra[1])
    elif parsed.type == "set_fx_parameter":
        if len(extra) != 4:
            parser.error("set_fx_parameter requires trackId fxId paramIndex value")
        parameters = {
            "trackId": extra[0],
            "fxId": extra[1],
            "paramIndex": int(extra[2]),
            "value": float(extra[3]),
        }
    elif parsed.type == "get_project_snapshot":
        parameters = {}
        if extra:
            parameters["attachAnalysis"] = extra[0].lower() not in {"0", "false", "no"}
        if len(extra) >= 2:
            parameters["pluginLimit"] = int(extra[1])
    elif parsed.type == "get_section_context":
        if not extra:
            parser.error("get_section_context requires sectionId or sectionType")
        if extra[0].startswith("section_"):
            parameters = {"sectionId": extra[0]}
        else:
            parameters = {"sectionType": extra[0]}
        if len(extra) >= 2:
            parameters["occurrence"] = int(extra[1])
    elif parsed.type == "analyze_mix":
        if extra and extra[0].startswith("{"):
            parameters = json.loads(extra[0])
        else:
            parameters = {}
            if extra:
                parameters["scope"] = extra[0]
            if len(extra) >= 2:
                parameters["sectionType"] = extra[1]
            if len(extra) >= 3:
                parameters["occurrence"] = int(extra[2])
    elif parsed.type == "compare_mix":
        if extra and extra[0].startswith("{"):
            parameters = json.loads(extra[0])
        elif len(extra) >= 2:
            parameters = {
                "a": {"scope": "section", "sectionType": extra[0]},
                "b": {"scope": "section", "sectionType": extra[1]},
            }
            if len(extra) >= 3:
                parameters["intent"] = extra[2]
        else:
            parser.error("compare_mix requires JSON or aType bType [intent]")
    elif parsed.type == "apply_master":
        if extra and extra[0].startswith("{"):
            parameters = json.loads(extra[0])
        elif extra:
            parameters = {"intent": extra[0]}
        else:
            parameters = {"intent": "streaming"}
    elif parsed.type == "validate_dsp_graph":
        if not extra:
            parser.error("validate_dsp_graph requires JSON or a graph file path")
        raw = extra[0]
        if raw.startswith("{"):
            loaded = json.loads(raw)
        else:
            with open(raw, encoding="utf-8") as handle:
                loaded = json.load(handle)
        if isinstance(loaded, dict) and isinstance(loaded.get("graph"), dict):
            parameters = {"graph": loaded["graph"]}
        elif isinstance(loaded, dict):
            parameters = {"graph": loaded}
        else:
            parser.error("validate_dsp_graph JSON must be an object")
    elif parsed.type == "insert_generated_fx":
        if extra and extra[0].startswith("{"):
            parameters = json.loads(extra[0])
        elif len(extra) >= 3:
            parameters = {"trackId": extra[0], "intent": extra[1], "sourceTrackId": extra[2]}
        elif len(extra) >= 2:
            parameters = {"trackId": extra[0], "intent": extra[1]}
        elif extra:
            parameters = {"trackId": extra[0], "intent": "dark_tape_delay"}
        else:
            parser.error("insert_generated_fx requires JSON or trackId [intent] [sourceTrackId]")
    elif parsed.type == "insert_reactive_fx":
        if extra and extra[0].startswith("{"):
            parameters = json.loads(extra[0])
        elif len(extra) >= 2:
            parameters = {
                "trackId": extra[0],
                "sourceTrackId": extra[1],
                "intent": extra[2] if len(extra) > 2 else "darken_on_kick",
            }
        else:
            parser.error("insert_reactive_fx requires JSON or trackId sourceTrackId [intent]")
        parsed.type = "insert_generated_fx"
    elif parsed.type == "set_effect_macro":
        if extra and extra[0].startswith("{"):
            parameters = json.loads(extra[0])
        elif len(extra) >= 3:
            parameters = {"trackId": extra[0], "macro": extra[1], "amount": float(extra[2])}
        elif len(extra) == 2:
            parameters = {"trackId": extra[0], "macro": extra[1]}
        else:
            parser.error("set_effect_macro requires JSON or trackId macro [amount]")
    elif parsed.type == "get_plugin_allowlist":
        parameters = None
    elif parsed.type == "install_plugin":
        if extra and extra[0].startswith("{"):
            parameters = json.loads(extra[0])
        elif extra:
            parameters = {"id": extra[0]}
            if len(extra) > 1:
                parameters["fileName"] = extra[1]
        else:
            parser.error("install_plugin requires id or JSON")

    timeout = 25.0 if parsed.type in {
        "analyze_source",
        "create_accompaniment",
        "get_installed_plugins",
        "insert_fx",
        "apply_effect_automation",
        "get_automation",
        "get_project_snapshot",
        "get_selected_context",
        "get_section_context",
        "analyze_mix",
        "compare_mix",
        "apply_master",
        "insert_generated_fx",
        "set_effect_macro",
        "insert_reactive_fx",
        "get_plugin_allowlist",
        "install_plugin",
    } else 6.0
    if parsed.type == "analyze_mix":
        timeout = 130.0
    elif parsed.type == "compare_mix":
        timeout = 190.0
    elif parsed.type == "apply_master":
        timeout = 190.0
    elif parsed.type == "install_plugin":
        timeout = 120.0
    with ReaperClient(parsed.host, parsed.port, timeout=timeout) as client:
        response = client.request(parsed.type, parameters)
    json.dump(response, sys.stdout, indent=2, ensure_ascii=False)
    sys.stdout.write("\n")
    return 0 if response.get("success") else 1


if __name__ == "__main__":
    raise SystemExit(main())
