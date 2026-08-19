"""Action MCP tools. They send existing high-level Command IR only."""

from __future__ import annotations

from typing import Any, Callable

from agent.apply_advice import apply_advice
from agent.mcp.reaper_client import APPLY_MASTER_TIMEOUT, INSTALL_PLUGIN_TIMEOUT, request
from agent.mcp.tools_read import _mix_target_args, _request_mix
from agent.macros import MACRO_NAMES, expand_macro
from agent.music_context import resolve_musical_context
from agent.production import run_production_plan
from agent.range import (
    RangeError,
    find_authoring_section,
    has_range_fields,
    next_section_start_bar,
    resolve_range,
    seconds_per_bar,
    snapshot_for_range,
)
from agent.schemas import UnsupportedIntent, parse_production_plan
from agent.targets import TargetError, parse_target, resolve_target
from agent.versions import capture_version, restore_version
from agent.workflow import run_workflow
from agent.observe import observe_call
from agent.reliability import require_confirm

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]

_ACCOMPANIMENT_ROLES = {"drums", "bass"}
_ACCOMPANIMENT_ALIASES = {"drum": "drums", "percussion": "drums"}
_COMPOSITION_ROLES = {
    "melody",
    "pad",
    "synth",
    "keys",
    "harmony",
    "arpeggio",
    "counter_melody",
    "countermelody",
}

_GAP_NO_GUI = (
    " Do not use REAPER computer-use, piano-roll clicking, or another musical role as a fallback."
)

_RANGE_PROPERTIES = {
    "startBar": {"type": "integer", "minimum": 1, "maximum": 100000},
    "endBar": {
        "type": "integer",
        "minimum": 1,
        "maximum": 100000,
        "description": "Inclusive last bar. bars 1–8 → startBar=1, endBar=8.",
    },
    "lengthBars": {"type": "number", "minimum": 0.001, "maximum": 10000},
    "lastBars": {
        "type": "number",
        "minimum": 0.001,
        "maximum": 10000,
        "description": "Last N bars of the project. Empty project starts at bar 1.",
    },
    "useSelection": {
        "type": "boolean",
        "description": "Use the current time selection, or the span of selected items.",
    },
    "sectionId": {"type": "string"},
    "sectionType": {"type": "string"},
    "sectionName": {
        "type": "string",
        "description": "Section display name such as Verse. Ambiguous names fail; pass occurrence.",
    },
    "occurrence": {
        "type": "integer",
        "minimum": -1,
        "maximum": 32,
        "description": "1-based, or -1 for last.",
    },
}

WRITE_TOOLS = [
    {
        "name": "apply_project_settings",
        "description": (
            "Apply project-level settings through existing Command IR. "
            "Currently supports tempo_bpm (maps to set_tempo, one undo block). "
            "Time signature write is not implemented; if requested, the tool fails "
            "with a capability gap instead of using the REAPER GUI."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "tempo_bpm": {
                    "type": "number",
                    "minimum": 1,
                    "maximum": 960,
                    "description": "Project tempo in BPM (1–960).",
                },
            },
        },
    },
    {
        "name": "create_track",
        "description": "Create a track through existing create_track Command IR. One undo block.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "minLength": 1, "maxLength": 256},
            },
            "required": ["name"],
        },
    },
    {
        "name": "update_track",
        "description": (
            "Update an existing track via rename_track / set_track_volume / set_track_pan. "
            "volume is linear gain (1.0 = 0 dB, range 0–4). pan is -1 (left) to 1 (right). "
            "Identify with trackId, or target ('두 번째 asdf', 'last synth', 'chorus guitar'). "
            "Ambiguous names fail; pass occurrence or trackId. "
            "Multiple fields run as one execute_transaction undo. "
            "Mute/solo write is not implemented."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "trackId": {"type": "string", "description": "Stable track_... id from ProjectSnapshot."},
                "target": {
                    "type": "string",
                    "description": "Track query such as '두 번째 asdf', 'chorus guitar', or 'last synth'.",
                },
                "occurrence": {
                    "type": "integer",
                    "minimum": -1,
                    "maximum": 32,
                    "description": "1-based mixer order among name matches, or -1 for last.",
                },
                "name": {"type": "string", "minLength": 1, "maxLength": 256},
                "volume": {"type": "number", "minimum": 0, "maximum": 4},
                "pan": {"type": "number", "minimum": -1, "maximum": 1},
            },
        },
    },
    {
        "name": "create_section",
        "description": (
            "Create a logical section (REAPER region) through existing create_section Command IR. "
            "Requires name plus a length (lengthBars preferred, default 8). "
            "If startBar is omitted, the section is appended after the last existing section (or bar 1). "
            "Range: startBar+lengthBars/endBar, lastBars, useSelection, or an existing section to copy time from."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "minLength": 1, "maxLength": 256},
                "type": {
                    "type": "string",
                    "enum": ["intro", "verse", "pre_chorus", "chorus", "bridge", "outro", "custom"],
                },
                "startSeconds": {"type": "number", "minimum": 0, "maximum": 86400},
                "lengthSeconds": {"type": "number", "minimum": 0.001, "maximum": 86400},
                **_RANGE_PROPERTIES,
            },
            "required": ["name"],
        },
    },
    {
        "name": "update_section",
        "description": (
            "Rename and/or resize an existing section (REAPER region) through update_section Command IR. "
            "Identify with sectionId, or sectionName / sectionType (+ occurrence if several match). "
            "One undo block."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "minLength": 1, "maxLength": 256},
                "type": {
                    "type": "string",
                    "enum": ["intro", "verse", "pre_chorus", "chorus", "bridge", "outro", "custom"],
                },
                "startSeconds": {"type": "number", "minimum": 0, "maximum": 86400},
                "lengthSeconds": {"type": "number", "minimum": 0.001, "maximum": 86400},
                **_RANGE_PROPERTIES,
            },
        },
    },
    {
        "name": "create_chord_progression",
        "description": (
            "Write a playable chord-progression MIDI item through existing "
            "create_chord_progression Command IR. Not a melody/pad generator. "
            "If trackId is omitted a track is created. Default progression is I V vi IV. "
            "key/mode may be omitted; they are filled from musical context (FACT/INFERENCE/DEFAULT). "
            "bars may be omitted when startBar+endBar, lastBars, or useSelection implies a length."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "key": {"type": "string"},
                "mode": {"type": "string"},
                "bars": {"type": "number", "minimum": 0.001, "maximum": 10000},
                "progression": {"type": "array", "items": {"type": "string"}},
                "trackId": {"type": "string"},
                "target": {
                    "type": "string",
                    "description": "Track query or last_track. Ambiguous matches fail.",
                },
                "trackName": {"type": "string"},
                "octave": {"type": "integer", "minimum": 1, "maximum": 7},
                "voicing": {"type": "string", "enum": ["close", "open"]},
                "includeBass": {"type": "boolean"},
                **_RANGE_PROPERTIES,
            },
        },
    },
    {
        "name": "apply_mix",
        "description": "Apply a high-level mix intent through existing apply_mix Command IR.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {
                    "type": "string",
                    "description": "Track query such as guitar, last synth, or 두 번째 asdf.",
                },
                "trackId": {"type": "string"},
                "amount": {"type": "number"},
                "pan": {"type": "number"},
                "band": {"type": "string"},
                "other": {"type": "string"},
                "destName": {"type": "string"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_master",
        "description": (
            "Master the mix bus for a delivery target (streaming / dynamic / loud). "
            "Renders, plans, applies ReaLimit/ReaComp on the master track (not creative "
            "track FX), renders again, and returns before/after measurements. One undo. "
            "Canonical: 'Master this for streaming but keep it dynamic.' "
            "Destructive bulk edit: pass confirm=true after the user agrees. "
            "dryRun plans without mutating and does not need confirm."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {
                    "type": "string",
                    "enum": ["streaming", "dynamic", "loud"],
                    "description": "streaming (default) keeps dynamics around -14 LUFS; loud is hotter.",
                },
                "keepDynamic": {
                    "type": "boolean",
                    "description": "If true, cap gain and skip heavy compression. Default true unless intent is loud.",
                },
                "dryRun": {
                    "type": "boolean",
                    "description": "Render and return the plan without mutating the master chain.",
                },
                "confirm": {
                    "type": "boolean",
                    "description": "Required to mutate. Describe the change first, then pass true.",
                },
                "scope": {"type": "string", "enum": ["entire", "range", "section", "selection"]},
                "sectionId": {"type": "string"},
                "sectionType": {"type": "string"},
                "occurrence": {"type": "integer"},
                "startSeconds": {"type": "number"},
                "endSeconds": {"type": "number"},
                "lengthSeconds": {"type": "number"},
                "lengthBars": {"type": "number"},
            },
        },
    },
    {
        "name": "insert_generated_fx",
        "description": (
            "Compile a validated DSP Graph IR to namespaced JSFX and insert it on a track. "
            "The compiler writes JSFX; never pass JSFX/C++/EEL. "
            "Use intent=dark_tape_delay for 'Create a dark unstable tape delay', "
            "or intent=darken_on_kick with source/sourceTrackId for kick-triggered darkening. "
            "Macros become automatable sliders. One undo restores FX and any sidechain send."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "trackId": {"type": "string", "description": "Stable track_... id."},
                "target": {
                    "type": "string",
                    "description": "Track query such as guitar, last synth, or 두 번째 asdf.",
                },
                "intent": {
                    "type": "string",
                    "description": "Preset graph: dark_tape_delay / melting_echo / darken_on_kick when graph is omitted.",
                },
                "graph": {
                    "type": "object",
                    "description": "Typed effect_graph (nodes, connections, macros). No jsfx/eel/cpp fields.",
                },
                "sourceTrackId": {
                    "type": "string",
                    "description": "Kick/source track_... id when the graph has sidechains.",
                },
                "source": {
                    "type": "string",
                    "description": "Kick/source track query when the graph has sidechains.",
                },
                "occurrence": {
                    "type": "integer",
                    "minimum": -1,
                    "maximum": 32,
                },
            },
        },
    },
    {
        "name": "set_effect_macro",
        "description": (
            "Set a generated-effect macro slider (Melt, Instability, Darkness, Feedback, Mix). "
            "Use after insert_generated_fx. 'Increase instability' maps here. One undo."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "trackId": {"type": "string"},
                "target": {"type": "string"},
                "fxId": {"type": "string"},
                "macro": {
                    "type": "string",
                    "description": "Macro/slider name such as Instability or Melt.",
                },
                "value": {"type": "number", "description": "Absolute slider value."},
                "delta": {"type": "number", "minimum": -1, "maximum": 1},
                "amount": {
                    "type": "number",
                    "minimum": 0.01,
                    "maximum": 1,
                    "description": "Increase by this fraction of the slider range. Default 0.15.",
                },
                "occurrence": {"type": "integer", "minimum": -1, "maximum": 32},
            },
            "required": ["macro"],
        },
    },
    {
        "name": "insert_reactive_fx",
        "description": (
            "Insert a kick-triggered generated FX on a target track and route a sidechain send. "
            "Use for 'Whenever the kick hits, make the guitar temporarily darker.' "
            "Never emit JSFX/C++/EEL. One undo restores FX and routing."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "trackId": {"type": "string"},
                "target": {
                    "type": "string",
                    "description": "Affected track, e.g. guitar.",
                },
                "sourceTrackId": {"type": "string"},
                "source": {
                    "type": "string",
                    "description": "Sidechain source track, e.g. kick.",
                },
                "intent": {
                    "type": "string",
                    "description": "Preset graph. Default darken_on_kick.",
                },
                "graph": {"type": "object"},
                "occurrence": {"type": "integer", "minimum": -1, "maximum": 32},
            },
        },
    },
    {
        "name": "apply_sound",
        "description": "Apply a sound/effect intent through existing apply_sound Command IR.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {
                    "type": "string",
                    "description": "Track query such as guitar, last synth, or 두 번째 asdf.",
                },
                "trackId": {"type": "string"},
                "amount": {"type": "number"},
                "plugin": {"type": "string"},
                "source": {"type": "string"},
                "sourceTrackId": {"type": "string"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_effect_automation",
        "description": "Automate an FX parameter over a section or time range.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {
                    "type": "string",
                    "description": "Track query such as guitar, last synth, or 두 번째 asdf.",
                },
                "trackId": {"type": "string"},
                "sectionType": {"type": "string"},
                "sectionId": {"type": "string"},
                "occurrence": {"type": "integer"},
                "amount": {"type": "number"},
                "bars": {"type": "number"},
                "startBar": _RANGE_PROPERTIES["startBar"],
                "endBar": _RANGE_PROPERTIES["endBar"],
                "lengthBars": _RANGE_PROPERTIES["lengthBars"],
                "lastBars": _RANGE_PROPERTIES["lastBars"],
                "useSelection": _RANGE_PROPERTIES["useSelection"],
                "sectionName": _RANGE_PROPERTIES["sectionName"],
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_arrangement",
        "description": "Apply a section arrangement transform (maps to transform_section).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "transform": {"type": "string"},
                "sectionType": {"type": "string"},
                "sectionId": {"type": "string"},
                "occurrence": {"type": "integer"},
                "amount": {"type": "number"},
                "layerRole": {"type": "string"},
                "bars": {"type": "number"},
            },
            "required": ["transform"],
        },
    },
    {
        "name": "create_accompaniment",
        "description": (
            "Source-conditioned accompaniment only. Generates drums and/or bass that fit "
            "an existing analyzable MIDI or audio item (selected item, or trackId/itemId). "
            "Roles: drums, bass. "
            "NOT general-purpose MIDI composition. Do not use for melody, pad, synth, "
            "harmony, arpeggio, or bass on an empty track with no source. "
            "For source-free composition use create_midi_part. "
            "If the source cannot be analyzed, report the error; do not substitute another role "
            "or click the piano roll."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "roles": {"type": "array", "items": {"type": "string"}},
                "trackId": {"type": "string"},
                "itemId": {"type": "string"},
                "density": {"type": "number"},
                "trackName": {"type": "string"},
            },
            "required": ["roles"],
        },
    },
    {
        "name": "create_midi_part",
        "description": (
            "Source-free generative MIDI composition for dream_pop role parts. "
            "Writes melody, bass, chords, arpeggio, pad, or counter_melody. "
            "Use for dream pop / bass / pad / arp / chords. "
            "For the conversational melancholic first-sound melody "
            "('Create a sparse, melancholic 8-bar melody…', 'create a melody') "
            "prefer melody_create. Do not use create_accompaniment for melody. "
            "One undo block."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "role": {
                    "type": "string",
                    "description": "melody, bass, chords, arpeggio, pad, or counter_melody.",
                },
                "style": {"type": "string", "description": "Policy preset. Currently dream_pop."},
                "key": {"type": "string"},
                "mode": {"type": "string"},
                "bars": {"type": "number", "minimum": 0.001, "maximum": 10000},
                "progression": {"type": "array", "items": {"type": "string"}},
                "trackId": {"type": "string"},
                "target": {
                    "type": "string",
                    "description": "Existing track query. Do not use trackName for targeting.",
                },
                "trackName": {"type": "string"},
                "octave": {"type": "integer", "minimum": 1, "maximum": 7},
                "density": {"type": "number", "minimum": 0, "maximum": 1},
                **_RANGE_PROPERTIES,
            },
            "required": ["role"],
        },
    },
    {
        "name": "melody_create",
        "description": (
            "Semantic melody.create: compose a playable melody and write it into REAPER. "
            "Use this for 'Create a sparse, melancholic 8-bar melody in A minor at 92 BPM' "
            "and for 'create a melody' / '멜로디 만들어줘' that is not a dream-pop Production IR part. "
            "Routes Music Engine → ReaScript MIDI → C++ verify → play. "
            "Returns certification flags; audibleOutputConfirmed requires C++ peak meters while playing. "
            "Do not use create_accompaniment. dream-pop role parts still use create_midi_part."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "utterance": {"type": "string", "description": "User wording. Preferred when present."},
                "key": {"type": "string"},
                "mode": {"type": "string"},
                "bars": {"type": "integer", "minimum": 1, "maximum": 64},
                "tempo_bpm": {"type": "number", "minimum": 1, "maximum": 960},
                "density": {"type": "string"},
                "mood": {"type": "string"},
                "play": {"type": "boolean", "description": "Start transport after verify. Default true."},
            },
        },
    },
    {
        "name": "melody_simplify",
        "description": (
            "Semantic melody.simplify: thin and repeat the existing first-sound melody. "
            "Use after melody_create when the user says 'Make it simpler and more repetitive.'"
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "utterance": {"type": "string"},
                "play": {"type": "boolean"},
            },
        },
    },
    {
        "name": "melody_replace_range",
        "description": (
            "Semantic melody.replace_range: keep early bars and rewrite the rest. "
            "Use when the user says 'Keep the first two bars, but rewrite bars 3–8.' "
            "C++ verifies preserved vs rewritten ranges."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "utterance": {"type": "string"},
                "keepBars": {"type": "integer", "minimum": 1, "maximum": 32},
                "play": {"type": "boolean"},
            },
        },
    },
    {
        "name": "apply_production_plan",
        "description": (
            "Apply a structured ProductionPlan of existing high-level ops "
            "(settings, section, parts, mix/sound) as one undo. "
            "Use this for '8-bar dream pop verse' / '8마디 드림팝 버스 만들어줘' "
            "instead of chaining create_section + create_midi_part + apply_sound + apply_mix. "
            "Pass macro or intents, not both. Macros: dream_pop_verse, dream_pop_chorus. "
            "dryRun compiles and returns stages/commands without mutating REAPER. "
            "Not a new C++ Command IR type; nested commands stay registered types. "
            "execute_transaction is internal (cap 32), not an MCP tool."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "macro": {
                    "type": "string",
                    "description": "Named plan: dream_pop_verse or dream_pop_chorus.",
                },
                "intents": {
                    "type": "array",
                    "items": {"type": "object"},
                    "description": "Production IR intents. Mutually exclusive with macro.",
                },
                "plan": {
                    "type": "string",
                    "description": "Optional plan label when passing intents.",
                },
                "bars": {"type": "number", "minimum": 0.001, "maximum": 10000},
                "startBar": _RANGE_PROPERTIES["startBar"],
                "key": {"type": "string"},
                "mode": {"type": "string"},
                "tempo_bpm": {
                    "type": "number",
                    "minimum": 1,
                    "maximum": 960,
                    "description": "Optional SetTempo prepended onto a named macro.",
                },
                "dryRun": {
                    "type": "boolean",
                    "description": "Compile and return stages without mutating REAPER.",
                },
            },
        },
    },
    {
        "name": "apply_production_workflow",
        "description": (
            "Apply a named production workflow (analyze → section → parts → sound → mix → verify) "
            "as one undo. Canonical: 'Work this up: add drums and bass that fit this, make the "
            "guitar dreamy and distant, then verify.' Inspect first with plan_production_workflow. "
            "dryRun compiles without mutating. Missing source or guitar is an honest gap. "
            "Not a new C++ Command IR type."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workflow": {
                    "type": "string",
                    "description": "Named workflow. Default work_this_up.",
                },
                "intents": {
                    "type": "array",
                    "items": {"type": "object"},
                    "description": "Optional Production IR intents instead of a named workflow.",
                },
                "plan": {"type": "string"},
                "dryRun": {
                    "type": "boolean",
                    "description": "Compile and return the inspectable plan without mutating REAPER.",
                },
            },
        },
    },
    {
        "name": "apply_advice",
        "description": (
            "Explicit Apply of an advisor ProductionPlan, then before/after snapshot "
            "verification. Advice is not permission to mutate — call this only when "
            "the user asks to apply. Pass the suggestion's intents/plan from "
            "advise_project, or question (+ optional topic/index) to re-advise and "
            "apply. dryRun compiles without mutating. Uses existing Command IR inside "
            "one undo (execute_transaction when more than one command). Not a new C++ type."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "intents": {
                    "type": "array",
                    "items": {"type": "object"},
                    "description": "Production IR intents from advise_project suggestion.plan. XOR with question.",
                },
                "plan": {
                    "description": "Optional plan label string, or the suggestion.plan object {plan, intents}.",
                },
                "question": {
                    "type": "string",
                    "description": "Re-run advise_project on the current snapshot and apply an applyable suggestion.",
                },
                "topic": {
                    "type": "string",
                    "description": "When using question, pick this suggestion topic (loud_track, chorus_energy, ...).",
                },
                "index": {
                    "type": "integer",
                    "minimum": 0,
                    "description": "When using question without topic, 0-based applyable suggestion index.",
                },
                "dryRun": {
                    "type": "boolean",
                    "description": "Compile and verify expected changes without mutating REAPER.",
                },
            },
        },
    },
    {
        "name": "capture_project_version",
        "description": (
            "Store a named logical version of the current mix (tempo/volume/pan digest + notes). "
            "Does not mutate REAPER. Not Git and not undo history. Name defaults to A, B, C… "
            "Use before an experiment so 'that mix was better' can restore it."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "description": "Version name such as A or B. Auto-assigned if omitted."},
                "notes": {"type": "string", "description": "AI/user note stored with the version."},
            },
        },
    },
    {
        "name": "restore_project_version",
        "description": (
            "Restore tempo/volume/pan from a named logical version through existing Command IR "
            "(one undo). Does not recreate missing tracks, MIDI, or FX. "
            "Use for 'I like B. Use that.' dryRun compiles without mutating. "
            "Destructive bulk edit: pass confirm=true after the user agrees."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "version": {"type": "string", "description": "Version name or id. Alias: name."},
                "name": {"type": "string"},
                "dryRun": {"type": "boolean"},
                "confirm": {
                    "type": "boolean",
                    "description": "Required to mutate. Describe the change first, then pass true.",
                },
            },
        },
    },
    {
        "name": "install_plugin",
        "description": (
            "Install an allowlisted plugin on the Windows REAPER host so insert_fx can use it. "
            "If the inbox file is missing and the allowlist pins https+sha256, the host downloads "
            "that URL only. Does not search the web, click the FX browser, run .exe installers, "
            "or accept a URL from the agent. Not undoable. Pass confirm=true (or dryRun)."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "id": {"type": "string", "description": "Allowlist plugin id."},
                "fileName": {"type": "string", "description": "Allowlist basename (.jsfx / .vst3 / .dll)."},
                "source": {"type": "string", "enum": ["inbox", "url"]},
                "dryRun": {"type": "boolean"},
                "confirm": {
                    "type": "boolean",
                    "description": "Required to copy/download. Describe the plugin first, then pass true.",
                },
            },
        },
    },
    {
        "name": "undo",
        "description": "Undo the last REAPER undo block created by the production OS.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "redo",
        "description": "Redo the last undone production OS undo block.",
        "inputSchema": {"type": "object", "properties": {}},
    },
]


def _require(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def _copy(arguments: dict[str, Any], keys: tuple[str, ...]) -> dict[str, Any]:
    parameters: dict[str, Any] = {}
    for key in keys:
        if key in arguments and arguments[key] is not None:
            parameters[key] = arguments[key]
    return parameters


def _capability_gap(message: str) -> None:
    raise RuntimeError("CAPABILITY_GAP: " + message + _GAP_NO_GUI)


def _present(arguments: dict[str, Any], key: str) -> bool:
    return key in arguments and arguments[key] is not None


def _apply_project_settings(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    if _present(arguments, "time_signature") or _present(arguments, "timeSignature"):
        _capability_gap(
            "time_signature write is not implemented on the current backend "
            "(inspector can read meter; there is no set_time_signature Command IR)."
        )
    tempo = arguments.get("tempo_bpm", arguments.get("bpm"))
    if tempo is None:
        raise RuntimeError("apply_project_settings requires tempo_bpm.")
    try:
        bpm = float(tempo)
    except (TypeError, ValueError) as exc:
        raise RuntimeError("tempo_bpm must be a number.") from exc
    if not 1.0 <= bpm <= 960.0:
        raise RuntimeError("tempo_bpm must be between 1 and 960.")
    return _require(request_fn("set_tempo", {"bpm": bpm}), "apply_project_settings")


def _create_track(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    name = arguments.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
        raise RuntimeError("create_track.name must be 1–256 characters.")
    return _require(request_fn("create_track", {"name": name.strip()}), "create_track")


def _update_track(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    if _present(arguments, "mute") or _present(arguments, "solo"):
        _capability_gap(
            "track mute/solo write is not implemented (inspector reports mute/solo; "
            "there is no set_track_mute / set_track_solo Command IR)."
        )
    track_id = _resolve_mcp_track(arguments, request_fn, required=True, use_occurrence=True)
    commands: list[dict[str, Any]] = []
    if _present(arguments, "name"):
        name = arguments["name"]
        if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
            raise RuntimeError("update_track.name must be 1–256 characters.")
        commands.append({"type": "rename_track", "parameters": {"trackId": track_id, "name": name.strip()}})
    if _present(arguments, "volume"):
        try:
            volume = float(arguments["volume"])
        except (TypeError, ValueError) as exc:
            raise RuntimeError("update_track.volume must be a number.") from exc
        if not 0.0 <= volume <= 4.0:
            raise RuntimeError("update_track.volume must be between 0 and 4 (linear gain).")
        commands.append({"type": "set_track_volume", "parameters": {"trackId": track_id, "volume": volume}})
    if _present(arguments, "pan"):
        try:
            pan = float(arguments["pan"])
        except (TypeError, ValueError) as exc:
            raise RuntimeError("update_track.pan must be a number.") from exc
        if not -1.0 <= pan <= 1.0:
            raise RuntimeError("update_track.pan must be between -1 and 1.")
        commands.append({"type": "set_track_pan", "parameters": {"trackId": track_id, "pan": pan}})
    if not commands:
        raise RuntimeError("update_track requires name, volume, and/or pan.")
    if len(commands) == 1:
        only = commands[0]
        return _require(request_fn(str(only["type"]), only["parameters"]), "update_track")
    return _require(
        request_fn(
            "execute_transaction",
            {"instruction": "Update track", "commands": commands},
        ),
        "update_track",
    )


def _range_needs_snapshot(arguments: dict[str, Any]) -> bool:
    return bool(
        arguments.get("useSelection")
        or arguments.get("currentSelection")
        or arguments.get("lastBars") is not None
        or arguments.get("sectionId")
        or arguments.get("sectionType")
        or arguments.get("sectionName")
    )


def _tool_snapshot(arguments: dict[str, Any], request_fn: RequestFn, extra: bool = False) -> dict[str, Any]:
    if extra or _range_needs_snapshot(arguments):
        try:
            return snapshot_for_range(request_fn)
        except RangeError as exc:
            raise RuntimeError(str(exc)) from exc
    return {}


def _mcp_snapshot(request_fn: RequestFn, *, attach_analysis: bool = False) -> dict[str, Any]:
    try:
        if attach_analysis:
            response = request_fn("get_project_snapshot", {"attachAnalysis": True})
            if not isinstance(response, dict) or not response.get("success"):
                error = (response or {}).get("error") if isinstance(response, dict) else {}
                message = error.get("message") if isinstance(error, dict) else "get_project_snapshot failed"
                raise RangeError(str(message))
            result = response.get("result")
            return result if isinstance(result, dict) else {}
        return snapshot_for_range(request_fn)
    except RangeError as exc:
        raise RuntimeError(str(exc)) from exc


def _last_snapshot_track_id(request_fn: RequestFn) -> str:
    snap = _mcp_snapshot(request_fn)
    tracks = snap.get("tracks") or []
    for track in reversed(tracks):
        track_id = track.get("id") if isinstance(track, dict) else None
        if isinstance(track_id, str) and track_id.startswith("track_"):
            return track_id
    raise RuntimeError("No track is available for generated FX.")


def _resolve_generated_track(arguments: dict[str, Any], request_fn: RequestFn) -> str:
    track_id = _resolve_mcp_track(arguments, request_fn, required=False)
    if track_id:
        return track_id
    return _last_snapshot_track_id(request_fn)


def _resolve_mcp_track(
    arguments: dict[str, Any],
    request_fn: RequestFn,
    *,
    required: bool,
    snapshot: dict[str, Any] | None = None,
    query: str | None = None,
    use_occurrence: bool = False,
) -> str | None:
    track_id = arguments.get("trackId")
    if isinstance(track_id, str) and track_id.startswith("track_"):
        return track_id
    raw = query if query is not None else arguments.get("target")
    if not isinstance(raw, str) or not raw.strip():
        if required:
            raise RuntimeError("trackId or target is required.")
        return None
    if raw.startswith("track_"):
        return raw
    snap = snapshot if snapshot is not None else _mcp_snapshot(request_fn)
    parsed: dict[str, Any] = parse_target(raw)
    if use_occurrence and "occurrence" in arguments and arguments["occurrence"] is not None:
        parsed["occurrence"] = int(arguments["occurrence"])
    try:
        hit = resolve_target(parsed, snap, required=required)
    except TargetError as exc:
        raise RuntimeError(str(exc)) from exc
    return None if hit is None else hit.track_id


def _resolve_named_id(
    query: Any,
    request_fn: RequestFn,
    *,
    snapshot: dict[str, Any] | None = None,
    required: bool = False,
) -> str | None:
    if not isinstance(query, str) or not query.strip():
        return None
    if query.startswith("track_"):
        return query
    snap = snapshot if snapshot is not None else _mcp_snapshot(request_fn)
    try:
        hit = resolve_target(query, snap, required=required)
    except TargetError as exc:
        raise RuntimeError(str(exc)) from exc
    return None if hit is None else hit.track_id


def _fill_musical_parameters(
    parameters: dict[str, Any],
    request_fn: RequestFn,
    *,
    snapshot: dict[str, Any] | None = None,
    always_progression: bool = False,
) -> dict[str, Any]:
    snap = snapshot
    if snap is None:
        snap = _mcp_snapshot(request_fn, attach_analysis=True)
    musical = resolve_musical_context(
        snap,
        key=str(parameters["key"]) if parameters.get("key") else None,
        mode=str(parameters["mode"]) if parameters.get("mode") else None,
        progression=list(parameters["progression"]) if parameters.get("progression") else None,
    )
    parameters["key"] = musical.key
    parameters["mode"] = musical.mode
    if not parameters.get("progression") and (always_progression or musical.progression):
        parameters["progression"] = list(musical.progression)
    return snap


def _resolve_tool_range(
    arguments: dict[str, Any],
    request_fn: RequestFn,
    *,
    bars_are_length: bool = False,
    snapshot: dict[str, Any] | None = None,
) -> dict[str, Any]:
    snap = snapshot if snapshot is not None else _tool_snapshot(arguments, request_fn)
    try:
        return resolve_range(arguments, snap, bars_are_length=bars_are_length)
    except RangeError as exc:
        raise RuntimeError(str(exc)) from exc


def _apply_start(parameters: dict[str, Any], resolved: dict[str, Any]) -> None:
    if "start" in resolved:
        parameters["start"] = resolved["start"]
    elif "startSeconds" in resolved:
        parameters["startSeconds"] = resolved["startSeconds"]


def _create_section(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    name = arguments.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
        raise RuntimeError("create_section.name must be 1–256 characters.")
    parameters: dict[str, Any] = {"name": name.strip()}
    section_type = arguments.get("type")
    if isinstance(section_type, str) and section_type.strip():
        parameters["type"] = section_type.strip()

    needs_append = not _present(arguments, "startBar") and not _present(arguments, "startSeconds")
    snapshot = _tool_snapshot(arguments, request_fn, extra=needs_append)
    args = dict(arguments)
    if needs_append and not _range_needs_snapshot(arguments):
        args["startBar"] = next_section_start_bar(snapshot)
    if (
        not _present(args, "lengthBars")
        and not _present(args, "bars")
        and not _present(args, "lengthSeconds")
        and not _present(args, "endBar")
        and not _range_needs_snapshot(args)
    ):
        args["lengthBars"] = 8.0

    resolved = _resolve_tool_range(args, request_fn, bars_are_length=True, snapshot=snapshot)
    _apply_start(parameters, resolved)
    if "lengthBars" in resolved:
        parameters["lengthBars"] = resolved["lengthBars"]
    elif "lengthSeconds" in resolved:
        parameters["lengthSeconds"] = resolved["lengthSeconds"]
    if "start" not in parameters and "startSeconds" not in parameters:
        parameters["start"] = {"bar": next_section_start_bar(snapshot), "beat": 1, "tick": 0}
    if "lengthBars" not in parameters and "lengthSeconds" not in parameters:
        parameters["lengthBars"] = 8.0
    return _require(request_fn("create_section", parameters), "create_section")


def _update_section(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    snapshot = _tool_snapshot(
        arguments,
        request_fn,
        extra=not (isinstance(arguments.get("sectionId"), str) and str(arguments.get("sectionId")).startswith("section_")),
    )
    section_id = arguments.get("sectionId")
    if not isinstance(section_id, str) or not section_id.startswith("section_"):
        try:
            section = find_authoring_section(
                snapshot,
                section_type=str(arguments["sectionType"]).strip() if isinstance(arguments.get("sectionType"), str) else None,
                section_name=str(arguments["sectionName"]).strip() if isinstance(arguments.get("sectionName"), str) else None,
                occurrence=int(arguments["occurrence"]) if _present(arguments, "occurrence") else None,
            )
        except RangeError as exc:
            raise RuntimeError("update_section requires sectionId, sectionName, or sectionType. " + str(exc)) from exc
        section_id = str(section.get("id") or "")
        if not section_id.startswith("section_"):
            raise RuntimeError("update_section could not resolve a section_... identifier.")
    parameters: dict[str, Any] = {"sectionId": section_id}
    if _present(arguments, "name"):
        name = arguments["name"]
        if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
            raise RuntimeError("update_section.name must be 1–256 characters.")
        parameters["name"] = name.strip()
    if _present(arguments, "type"):
        parameters["type"] = str(arguments["type"]).strip()

    range_args = {
        key: arguments[key]
        for key in (
            "startBar",
            "endBar",
            "lengthBars",
            "startSeconds",
            "lengthSeconds",
            "lastBars",
            "useSelection",
            "currentSelection",
        )
        if key in arguments
    }
    if range_args:
        resolved = _resolve_tool_range(range_args, request_fn, bars_are_length=True, snapshot=snapshot)
        _apply_start(parameters, resolved)
        if "lengthBars" in resolved:
            parameters["lengthBars"] = resolved["lengthBars"]
        elif "lengthSeconds" in resolved:
            parameters["lengthSeconds"] = resolved["lengthSeconds"]
    if len(parameters) == 1:
        raise RuntimeError("update_section requires name, type, and/or a time range.")
    return _require(request_fn("update_section", parameters), "update_section")


def _create_chord_progression(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    resolved: dict[str, Any] = {}
    snapshot: dict[str, Any] = {}
    need_context = not (isinstance(arguments.get("key"), str) and str(arguments.get("key")).strip())
    if has_range_fields(arguments) or _present(arguments, "startSeconds") or need_context:
        snapshot = _mcp_snapshot(
            request_fn,
            attach_analysis=need_context,
        )
    if has_range_fields(arguments) or _present(arguments, "startSeconds"):
        resolved = _resolve_tool_range(arguments, request_fn, snapshot=snapshot or None)
    if _present(arguments, "bars"):
        bars = float(arguments["bars"])
    elif "lengthBars" in resolved:
        bars = float(resolved["lengthBars"])
    elif "lengthSeconds" in resolved:
        bars = max(0.25, float(resolved["lengthSeconds"]) / seconds_per_bar(snapshot))
    else:
        raise RuntimeError(
            "create_chord_progression.bars is required, or pass startBar+endBar / lastBars / useSelection."
        )
    parameters: dict[str, Any] = {
        "bars": bars,
        "progression": arguments.get("progression") or ["I", "V", "vi", "IV"],
    }
    if isinstance(arguments.get("key"), str) and arguments["key"].strip():
        parameters["key"] = arguments["key"].strip()
    if _present(arguments, "mode"):
        parameters["mode"] = str(arguments["mode"]).strip()
    track_id = _resolve_mcp_track(
        arguments,
        request_fn,
        required=False,
        snapshot=snapshot or None,
    )
    if track_id:
        parameters["trackId"] = track_id
    elif _present(arguments, "trackName"):
        parameters["trackName"] = str(arguments["trackName"]).strip()
    if _present(arguments, "octave"):
        parameters["octave"] = int(arguments["octave"])
    if _present(arguments, "voicing"):
        parameters["voicing"] = str(arguments["voicing"]).strip()
    if _present(arguments, "includeBass"):
        parameters["includeBass"] = bool(arguments["includeBass"])
    if resolved:
        _apply_start(parameters, resolved)
    _fill_musical_parameters(
        parameters,
        request_fn,
        snapshot=snapshot or None,
        always_progression=True,
    )
    if not isinstance(parameters["progression"], list) or not parameters["progression"]:
        raise RuntimeError("create_chord_progression.progression must be a non-empty string list.")
    return _require(request_fn("create_chord_progression", parameters), "create_chord_progression")


def _create_accompaniment(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    roles = arguments.get("roles")
    if not isinstance(roles, list) or not roles:
        raise RuntimeError("create_accompaniment.roles must be a non-empty list (drums and/or bass).")
    normalized: list[str] = []
    for raw in roles:
        if not isinstance(raw, str) or not raw.strip():
            raise RuntimeError("create_accompaniment.roles must contain role names.")
        role = raw.strip().lower()
        role = _ACCOMPANIMENT_ALIASES.get(role, role)
        if role in _COMPOSITION_ROLES or role not in _ACCOMPANIMENT_ROLES:
            _capability_gap(
                "create_accompaniment is source-conditioned accompaniment for drums and bass only. "
                "It requires an analyzable MIDI/audio source and is not general MIDI composition. "
                f"Role {raw!r} is not supported. Use create_midi_part for source-free melody/bass/"
                "chords/pad/arpeggio/counter_melody."
            )
        if role not in normalized:
            normalized.append(role)
    parameters = _copy(arguments, ("trackId", "itemId", "density", "trackName"))
    parameters["roles"] = normalized
    return _require(request_fn("create_accompaniment", parameters), "create_accompaniment")


def _create_midi_part(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    role = arguments.get("role")
    if not isinstance(role, str) or not role.strip():
        raise RuntimeError("create_midi_part.role is required.")
    parameters: dict[str, Any] = {"role": role.strip()}
    if _present(arguments, "style"):
        parameters["style"] = arguments["style"]
    if _present(arguments, "key"):
        parameters["key"] = arguments["key"]
    if _present(arguments, "mode"):
        parameters["mode"] = arguments["mode"]
    if _present(arguments, "bars"):
        parameters["bars"] = float(arguments["bars"])
    if _present(arguments, "progression"):
        progression = arguments["progression"]
        if not isinstance(progression, list) or not progression or not all(isinstance(item, str) for item in progression):
            raise RuntimeError("create_midi_part.progression must be a non-empty string list.")
        parameters["progression"] = progression
    if _present(arguments, "trackId") or _present(arguments, "target"):
        track_id = _resolve_mcp_track(arguments, request_fn, required=False, snapshot=None)
        if track_id:
            parameters["trackId"] = track_id
    elif _present(arguments, "trackName"):
        parameters["trackName"] = arguments["trackName"]
    if _present(arguments, "octave"):
        parameters["octave"] = int(arguments["octave"])
    if _present(arguments, "density"):
        parameters["density"] = float(arguments["density"])
    snapshot: dict[str, Any] | None = None
    if has_range_fields(arguments) or _present(arguments, "startSeconds"):
        snapshot = _tool_snapshot(arguments, request_fn)
        resolved = _resolve_tool_range(arguments, request_fn, snapshot=snapshot)
        _apply_start(parameters, resolved)
        if "bars" not in parameters:
            if "lengthBars" in resolved:
                parameters["bars"] = float(resolved["lengthBars"])
            elif "lengthSeconds" in resolved:
                parameters["bars"] = max(0.25, float(resolved["lengthSeconds"]) / seconds_per_bar(snapshot))
    _fill_musical_parameters(parameters, request_fn, snapshot=snapshot)
    response = request_fn("create_midi_part", parameters)
    if response.get("success"):
        result = response.get("result")
        return result if isinstance(result, dict) else {}
    error = response.get("error") or {}
    message = str(error.get("message") or "")
    if "unknown command type" in message.lower() and role.strip().lower() in {
        "melody",
        "lead",
        "synth",
        "synth_melody",
    }:
        from prototype.engine import run_prototype

        key = str(parameters.get("key") or "A")
        mode = str(parameters.get("mode") or "minor")
        bars = parameters.get("bars") or 8
        utterance = f"Create a sparse {int(float(bars))}-bar melody in {key} {mode}."
        payload = run_prototype(utterance, request_fn, progress=None, play=False)
        payload["fallback"] = "prototype_insert_midi_note"
        payload["backendError"] = message
        return payload
    raise RuntimeError(message or "create_midi_part failed")


def _melody_tool(capability: str, arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    from prototype.router import PrototypeError, run_capability

    play = arguments.get("play")
    try:
        return run_capability(
            capability,
            arguments,
            request_fn,
            progress=None,
            play=True if play is None else bool(play),
        )
    except PrototypeError as exc:
        raise RuntimeError(f"{capability} failed ({exc.layer}): {exc}") from exc


def _optional_float(arguments: dict[str, Any], key: str) -> float | None:
    if not _present(arguments, key):
        return None
    try:
        return float(arguments[key])
    except (TypeError, ValueError) as exc:
        raise RuntimeError(f"apply_production_plan.{key} must be a number.") from exc


def _optional_int(arguments: dict[str, Any], key: str) -> int | None:
    if not _present(arguments, key):
        return None
    try:
        return int(arguments[key])
    except (TypeError, ValueError) as exc:
        raise RuntimeError(f"apply_production_plan.{key} must be an integer.") from exc


def _optional_str(arguments: dict[str, Any], key: str) -> str | None:
    if not _present(arguments, key):
        return None
    value = arguments[key]
    if not isinstance(value, str) or not value.strip():
        raise RuntimeError(f"apply_production_plan.{key} must be a non-empty string.")
    return value.strip()


def _apply_production_plan(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    dry = bool(arguments.get("dryRun", arguments.get("dry_run")))
    macro = arguments.get("macro")
    intents = arguments.get("intents")
    has_macro = isinstance(macro, str) and bool(macro.strip())
    has_intents = isinstance(intents, list) and bool(intents)
    if has_macro and has_intents:
        raise RuntimeError("apply_production_plan: pass macro or intents, not both.")
    if not has_macro and not has_intents:
        raise RuntimeError(
            "apply_production_plan requires macro or a non-empty intents array. "
            f"Supported macros: {', '.join(MACRO_NAMES)}."
        )
    snapshot = _mcp_snapshot(request_fn, attach_analysis=True)
    try:
        if has_macro:
            plan = expand_macro(
                str(macro),
                snapshot,
                bars=_optional_float(arguments, "bars"),
                start_bar=_optional_int(arguments, "startBar"),
                key=_optional_str(arguments, "key"),
                mode=_optional_str(arguments, "mode"),
                tempo_bpm=_optional_float(arguments, "tempo_bpm"),
            )
        else:
            raw = {
                "plan": arguments["plan"]
                if isinstance(arguments.get("plan"), str) and arguments["plan"].strip()
                else "Apply production plan.",
                "intents": intents,
            }
            plan = parse_production_plan(raw)
        return run_production_plan(plan, snapshot, request_fn, dry_run=dry)
    except UnsupportedIntent as exc:
        raise RuntimeError(str(exc)) from exc


def _apply_advice(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    dry = bool(arguments.get("dryRun", arguments.get("dry_run")))
    question = arguments.get("question") if isinstance(arguments.get("question"), str) else None
    intents = arguments.get("intents")
    plan_arg = arguments.get("plan")
    label = None
    nested = None
    if isinstance(plan_arg, dict):
        if isinstance(plan_arg.get("intents"), list) and plan_arg.get("intents"):
            nested = plan_arg["intents"]
        if isinstance(plan_arg.get("plan"), str) and plan_arg["plan"].strip():
            label = plan_arg["plan"].strip()
    elif isinstance(plan_arg, str) and plan_arg.strip():
        label = plan_arg.strip()
    has_top = isinstance(intents, list) and bool(intents)
    has_nested = isinstance(nested, list) and bool(nested)
    if has_top and has_nested:
        raise RuntimeError("apply_advice: pass intents or plan.intents, not both.")
    raw_intents = intents if has_top else nested
    topic = arguments["topic"].strip() if isinstance(arguments.get("topic"), str) and arguments["topic"].strip() else None
    index = 0
    if "index" in arguments and arguments["index"] is not None:
        try:
            index = int(arguments["index"])
        except (TypeError, ValueError) as exc:
            raise RuntimeError("apply_advice.index must be an integer.") from exc
    try:
        return apply_advice(
            request_fn,
            intents=raw_intents if isinstance(raw_intents, list) else None,
            plan_label=label,
            question=question,
            topic=topic,
            index=index,
            dry_run=dry,
        )
    except UnsupportedIntent as exc:
        raise RuntimeError(str(exc)) from exc


def _capture_project_version(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    snapshot = _mcp_snapshot(request_fn, attach_analysis=False)
    name = arguments.get("name") if isinstance(arguments.get("name"), str) else None
    notes = arguments.get("notes") if isinstance(arguments.get("notes"), str) else ""
    try:
        record = capture_version(snapshot, name=name, notes=notes)
    except ValueError as exc:
        raise RuntimeError(str(exc)) from exc
    return {"mutated": False, "version": record}


def _restore_project_version(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    query = arguments.get("version", arguments.get("name"))
    if not isinstance(query, str) or not query.strip():
        raise RuntimeError("restore_project_version.version is required.")
    dry = bool(arguments.get("dryRun", arguments.get("dry_run")))
    snapshot = _mcp_snapshot(request_fn, attach_analysis=False)
    try:
        return restore_version(snapshot, query.strip(), request_fn, dry_run=dry)
    except ValueError as exc:
        raise RuntimeError(str(exc)) from exc


def call_write(name: str, arguments: dict[str, Any] | None, request_fn: RequestFn = request) -> dict[str, Any]:
    arguments = arguments or {}
    return observe_call("write", name, arguments, lambda: _dispatch_write(name, arguments, request_fn))


def _dispatch_write(name: str, arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    require_confirm(name, arguments)
    if name == "apply_project_settings":
        return _apply_project_settings(arguments, request_fn)
    if name == "create_track":
        return _create_track(arguments, request_fn)
    if name == "update_track":
        return _update_track(arguments, request_fn)
    if name == "create_section":
        return _create_section(arguments, request_fn)
    if name == "update_section":
        return _update_section(arguments, request_fn)
    if name == "create_chord_progression":
        return _create_chord_progression(arguments, request_fn)
    if name == "apply_mix":
        parameters = _copy(arguments, ("intent", "amount", "pan", "band"))
        has_query = (
            (isinstance(arguments.get("trackId"), str) and str(arguments["trackId"]).startswith("track_"))
            or (isinstance(arguments.get("target"), str) and str(arguments["target"]).strip())
        )
        if has_query:
            track_id = _resolve_mcp_track(arguments, request_fn, required=True)
            if track_id:
                parameters["trackId"] = track_id
        other = arguments.get("other")
        other_id = _resolve_named_id(other, request_fn, required=False)
        if other_id:
            parameters["otherTrackId"] = other_id
        elif isinstance(other, str) and other.strip():
            parameters["other"] = other
        dest = arguments.get("destName")
        dest_id = _resolve_named_id(dest, request_fn, required=False)
        if dest_id:
            parameters["destTrackId"] = dest_id
        elif isinstance(dest, str) and dest.strip():
            parameters["destName"] = dest
        return _require(request_fn("apply_mix", parameters), name)
    if name == "apply_master":
        parameters = _mix_target_args(arguments)
        if "intent" in arguments and arguments["intent"] is not None:
            parameters["intent"] = str(arguments["intent"])
        if "keepDynamic" in arguments and arguments["keepDynamic"] is not None:
            parameters["keepDynamic"] = bool(arguments["keepDynamic"])
        if "dryRun" in arguments and arguments["dryRun"] is not None:
            parameters["dryRun"] = bool(arguments["dryRun"])
        return _require(
            _request_mix(request_fn, "apply_master", parameters, APPLY_MASTER_TIMEOUT),
            name,
        )
    if name == "insert_generated_fx":
        parameters: dict[str, Any] = {}
        parameters["trackId"] = _resolve_generated_track(arguments, request_fn)
        if isinstance(arguments.get("intent"), str) and arguments["intent"].strip():
            parameters["intent"] = str(arguments["intent"]).strip().lower().replace(" ", "_").replace("-", "_")
        graph = arguments.get("graph")
        if isinstance(graph, dict):
            parameters["graph"] = graph
        if "intent" not in parameters and "graph" not in parameters:
            parameters["intent"] = "dark_tape_delay"
        source_id = _resolve_mcp_track(
            {"trackId": arguments.get("sourceTrackId"), "target": arguments.get("source")},
            request_fn,
            required=False,
        )
        if source_id:
            parameters["sourceTrackId"] = source_id
        return _require(request_fn("insert_generated_fx", parameters), name)
    if name == "insert_reactive_fx":
        parameters = {}
        parameters["trackId"] = _resolve_generated_track(arguments, request_fn)
        source_id = _resolve_mcp_track(
            {"trackId": arguments.get("sourceTrackId"), "target": arguments.get("source")},
            request_fn,
            required=True,
        )
        if not source_id:
            raise RuntimeError("insert_reactive_fx.source or sourceTrackId is required.")
        parameters["sourceTrackId"] = source_id
        if isinstance(arguments.get("intent"), str) and arguments["intent"].strip():
            parameters["intent"] = str(arguments["intent"]).strip().lower().replace(" ", "_").replace("-", "_")
        graph = arguments.get("graph")
        if isinstance(graph, dict):
            parameters["graph"] = graph
        if "intent" not in parameters and "graph" not in parameters:
            parameters["intent"] = "darken_on_kick"
        return _require(request_fn("insert_generated_fx", parameters), name)
    if name == "set_effect_macro":
        macro = arguments.get("macro")
        if not isinstance(macro, str) or not macro.strip():
            raise RuntimeError("set_effect_macro.macro is required.")
        parameters = {"macro": macro.strip()}
        parameters["trackId"] = _resolve_generated_track(arguments, request_fn)
        if isinstance(arguments.get("fxId"), str) and arguments["fxId"].strip():
            parameters["fxId"] = str(arguments["fxId"]).strip()
        if "value" in arguments and arguments["value"] is not None:
            parameters["value"] = float(arguments["value"])
        elif "delta" in arguments and arguments["delta"] is not None:
            parameters["delta"] = float(arguments["delta"])
        elif "amount" in arguments and arguments["amount"] is not None:
            parameters["amount"] = float(arguments["amount"])
        return _require(request_fn("set_effect_macro", parameters), name)
    if name == "apply_sound":
        parameters = _copy(arguments, ("intent", "amount", "plugin", "sourceTrackId"))
        track_id = _resolve_mcp_track(arguments, request_fn, required=True)
        if track_id:
            parameters["trackId"] = track_id
        source = arguments.get("source")
        source_id = _resolve_named_id(source, request_fn, required=False)
        if source_id:
            parameters["sourceTrackId"] = source_id
        elif isinstance(source, str) and source.strip():
            parameters["source"] = source
        return _require(request_fn("apply_sound", parameters), name)
    if name == "apply_effect_automation":
        parameters = _copy(
            arguments,
            (
                "intent",
                "sectionType",
                "sectionId",
                "occurrence",
                "amount",
                "bars",
            ),
        )
        track_id = _resolve_mcp_track(arguments, request_fn, required=True)
        if track_id:
            parameters["trackId"] = track_id
        if (
            _present(arguments, "startBar")
            or _present(arguments, "endBar")
            or _present(arguments, "lengthBars")
            or _present(arguments, "lastBars")
            or _present(arguments, "useSelection")
            or _present(arguments, "sectionName")
        ):
            resolved = _resolve_tool_range(arguments, request_fn)
            _apply_start(parameters, resolved)
            if "lengthBars" in resolved and "bars" not in parameters:
                parameters["lengthBars"] = resolved["lengthBars"]
            elif "lengthSeconds" in resolved:
                parameters["lengthSeconds"] = resolved["lengthSeconds"]
        return _require(request_fn("apply_effect_automation", parameters), name)
    if name == "apply_arrangement":
        return _require(
            request_fn(
                "transform_section",
                _copy(
                    arguments,
                    ("transform", "sectionType", "sectionId", "occurrence", "amount", "layerRole", "bars"),
                ),
            ),
            name,
        )
    if name == "create_accompaniment":
        return _create_accompaniment(arguments, request_fn)
    if name == "create_midi_part":
        return _create_midi_part(arguments, request_fn)
    if name == "melody_create":
        return _melody_tool("melody.create", arguments, request_fn)
    if name == "melody_simplify":
        return _melody_tool("melody.simplify", arguments, request_fn)
    if name == "melody_replace_range":
        return _melody_tool("melody.replace_range", arguments, request_fn)
    if name == "apply_production_plan":
        return _apply_production_plan(arguments, request_fn)
    if name == "apply_production_workflow":
        dry = bool(arguments.get("dryRun", arguments.get("dry_run")))
        snapshot = _mcp_snapshot(request_fn, attach_analysis=True)
        try:
            return run_workflow(
                snapshot,
                request_fn,
                workflow=str(arguments["workflow"]).strip() if isinstance(arguments.get("workflow"), str) else None,
                intents=arguments.get("intents") if isinstance(arguments.get("intents"), list) else None,
                plan_label=str(arguments["plan"]).strip() if isinstance(arguments.get("plan"), str) else None,
                dry_run=dry,
            )
        except UnsupportedIntent as exc:
            raise RuntimeError(str(exc)) from exc
    if name == "apply_advice":
        return _apply_advice(arguments, request_fn)
    if name == "capture_project_version":
        return _capture_project_version(arguments, request_fn)
    if name == "restore_project_version":
        return _restore_project_version(arguments, request_fn)
    if name == "install_plugin":
        if arguments.get("url") or arguments.get("query") or arguments.get("search"):
            _capability_gap(
                "install_plugin does not take url/query/search. Pin https+sha256 on the Windows allowlist."
            )
        source = str(arguments.get("source") or "").strip().lower()
        if source == "reapack":
            _capability_gap("ReaPack has no install-by-package-id API.")
        parameters = _copy(arguments, ("id", "fileName", "source", "dryRun"))
        if not parameters.get("id") and not parameters.get("fileName"):
            raise RuntimeError("install_plugin requires id or fileName")
        if request_fn is request:
            response = request("install_plugin", parameters, timeout=INSTALL_PLUGIN_TIMEOUT)
        else:
            response = request_fn("install_plugin", parameters)
        return _require(response, name)
    if name == "undo":
        return _require(request_fn("undo", None), name)
    if name == "redo":
        return _require(request_fn("redo", None), name)
    raise RuntimeError(f"Unknown write tool: {name}")
