"""Replaceable planners: mock, OpenAI-compatible, or none (deterministic matcher)."""

from __future__ import annotations

import json
import os
import urllib.error
import urllib.request
from typing import Protocol

from agent.schemas import UnsupportedIntent
from agent.text import normalize_utterance


class PlanProvider(Protocol):
    def complete(self, system: str, user: str) -> str: ...


_CANNED: dict[str, str] = {
    "set tempo to 92": json.dumps(
        {"plan": "Set the project tempo to 92 BPM.", "intents": [{"type": "SetTempo", "bpm": 92}]}
    ),
    "set the tempo to 92": json.dumps(
        {"plan": "Set the project tempo to 92 BPM.", "intents": [{"type": "SetTempo", "bpm": 92}]}
    ),
    "create a piano track": json.dumps(
        {"plan": "Create a piano track.", "intents": [{"type": "CreateTrack", "name": "Piano"}]}
    ),
    "create an 8-bar d major chord progression": json.dumps(
        {
            "plan": "Create an 8-bar D major I-V-vi-IV progression on the last track.",
            "intents": [
                {
                    "type": "CreateChordProgression",
                    "key": "D",
                    "mode": "major",
                    "bars": 8,
                    "progression": ["I", "V", "vi", "IV"],
                    "target": "last_track",
                }
            ],
        }
    ),
    "create an 8 bar d major chord progression": json.dumps(
        {
            "plan": "Create an 8-bar D major I-V-vi-IV progression on the last track.",
            "intents": [
                {
                    "type": "CreateChordProgression",
                    "key": "D",
                    "mode": "major",
                    "bars": 8,
                    "progression": ["I", "V", "vi", "IV"],
                    "target": "last_track",
                }
            ],
        }
    ),
    "make it quieter": json.dumps(
        {
            "plan": "Lower the last track volume.",
            "intents": [{"type": "MakeQuieter", "target": "last_track", "factor": 0.5}],
        }
    ),
    "undo that": json.dumps({"plan": "Undo the last change.", "intents": [{"type": "Undo"}]}),
    "undo": json.dumps({"plan": "Undo the last change.", "intents": [{"type": "Undo"}]}),
    "make drums that fit this": json.dumps(
        {
            "plan": "Create a drum accompaniment that fits the selected source.",
            "intents": [{"type": "CreateAccompaniment", "roles": ["drums"], "target": "last_item"}],
        }
    ),
    "generate a simple drum accompaniment": json.dumps(
        {
            "plan": "Create a drum accompaniment that fits the selected source.",
            "intents": [{"type": "CreateAccompaniment", "roles": ["drums"], "target": "last_item"}],
        }
    ),
    "add a simple bass that follows this but stays out of the way": json.dumps(
        {
            "plan": "Create a bass accompaniment that follows the selected source.",
            "intents": [{"type": "CreateAccompaniment", "roles": ["bass"], "target": "last_item"}],
        }
    ),
    "give me drums and bass for this": json.dumps(
        {
            "plan": "Create drum and bass parts that fit the selected source.",
            "intents": [{"type": "CreateAccompaniment", "roles": ["drums", "bass"], "target": "last_item"}],
        }
    ),
    "make the second chorus bigger": json.dumps(
        {
            "plan": "Increase energy in the second chorus only.",
            "intents": [
                {"type": "IncreaseSectionEnergy", "sectionType": "chorus", "occurrence": 2, "amount": 0.6}
            ],
        }
    ),
    "duplicate the verse with variation": json.dumps(
        {
            "plan": "Duplicate the verse with variation.",
            "intents": [{"type": "DuplicateWithVariation", "sectionType": "verse"}],
        }
    ),
    "add a layer in the chorus": json.dumps(
        {
            "plan": "Add a doubling layer in the chorus.",
            "intents": [{"type": "AddLayer", "sectionType": "chorus", "role": "double"}],
        }
    ),
    "remove the extra layer from the chorus": json.dumps(
        {
            "plan": "Remove the extra layer from the chorus.",
            "intents": [{"type": "RemoveLayer", "sectionType": "chorus"}],
        }
    ),
    "add a transition into the chorus": json.dumps(
        {
            "plan": "Add a transition into the chorus.",
            "intents": [{"type": "AddTransition", "sectionType": "chorus", "bars": 1.0}],
        }
    ),
    "the guitar is too forward. move it back slightly": json.dumps(
        {
            "plan": "Move the guitar backward in the mix.",
            "intents": [{"type": "MoveInstrumentBackward", "target": "guitar", "amount": 0.35}],
        }
    ),
    "push this guitar backward": json.dumps(
        {
            "plan": "Move the guitar backward in the mix.",
            "intents": [{"type": "MoveInstrumentBackward", "target": "guitar", "amount": 0.6}],
        }
    ),
    "the vocal needs more clarity": json.dumps(
        {
            "plan": "Increase clarity on the vocal.",
            "intents": [{"type": "IncreaseClarity", "target": "vocal", "amount": 0.6}],
        }
    ),
    "the bass and kick are fighting": json.dumps(
        {
            "plan": "Reduce masking between bass and kick.",
            "intents": [{"type": "ReduceMasking", "target": "bass", "other": "kick", "amount": 0.6}],
        }
    ),
    "make the guitar quieter": json.dumps(
        {
            "plan": "Lower the guitar track volume.",
            "intents": [{"type": "MakeQuieter", "target": "guitar", "factor": 0.5}],
        }
    ),
    "pan the guitar left": json.dumps(
        {
            "plan": "Pan the guitar left.",
            "intents": [{"type": "SetPan", "target": "guitar", "pan": -0.45}],
        }
    ),
    "add reverb to the guitar": json.dumps(
        {
            "plan": "Add a reverb send on the guitar.",
            "intents": [{"type": "SetReverb", "target": "guitar", "amount": 0.6}],
        }
    ),
    "compress the vocal": json.dumps(
        {
            "plan": "Compress the vocal.",
            "intents": [{"type": "CompressTrack", "target": "vocal", "amount": 0.6}],
        }
    ),
    "balance the tracks": json.dumps(
        {
            "plan": "Balance track levels.",
            "intents": [{"type": "BalanceTracks", "amount": 0.6}],
        }
    ),
    "make this guitar more dreamy and washed out": json.dumps(
        {
            "plan": "Make the guitar dreamier.",
            "intents": [{"type": "MakeDreamier", "target": "guitar", "amount": 0.6}],
        }
    ),
    "make the guitar dreamy": json.dumps(
        {
            "plan": "Make the guitar dreamier.",
            "intents": [{"type": "MakeDreamier", "target": "guitar", "amount": 0.6}],
        }
    ),
    "make this guitar dreamy and distant": json.dumps(
        {
            "plan": "Make the guitar dreamier and move it backward in the mix.",
            "intents": [
                {"type": "MakeDreamier", "target": "guitar", "amount": 0.6},
                {"type": "MoveInstrumentBackward", "target": "guitar", "amount": 0.6},
            ],
        }
    ),
    "increase reverb on the guitar": json.dumps(
        {
            "plan": "Increase on-track reverb on the guitar.",
            "intents": [{"type": "IncreaseReverb", "target": "guitar", "amount": 0.6}],
        }
    ),
    "add more distortion to the guitar": json.dumps(
        {
            "plan": "Increase distortion on the guitar.",
            "intents": [{"type": "IncreaseDistortion", "target": "guitar", "amount": 0.6}],
        }
    ),
    "make this guitar sound like a telephone": json.dumps(
        {
            "plan": "Create a telephone effect on the guitar.",
            "intents": [{"type": "CreateTelephoneEffect", "target": "guitar", "amount": 0.6}],
        }
    ),
    "give the vocal a telephone effect": json.dumps(
        {
            "plan": "Create a telephone effect on the vocal.",
            "intents": [{"type": "CreateTelephoneEffect", "target": "vocal", "amount": 0.6}],
        }
    ),
    "copy the effect chain from guitar 1 to guitar 2": json.dumps(
        {
            "plan": "Copy the FX chain from guitar 1 to guitar 2.",
            "intents": [{"type": "CopyFxChain", "source": "guitar 1", "target": "guitar 2"}],
        }
    ),
    "copy the effect chain from guitar 1 to guitar 2, but add slightly more distortion": json.dumps(
        {
            "plan": "Copy the FX chain from guitar 1 to guitar 2 and add distortion.",
            "intents": [
                {"type": "CopyFxChain", "source": "guitar 1", "target": "guitar 2"},
                {"type": "IncreaseDistortion", "target": "guitar 2", "amount": 0.35},
            ],
        }
    ),
    "increase reverb into the chorus": json.dumps(
        {
            "plan": "Increase reverb into the chorus.",
            "intents": [
                {
                    "type": "IncreaseReverbIntoSection",
                    "target": "last_track",
                    "sectionType": "chorus",
                    "amount": 0.6,
                    "bars": 4.0,
                }
            ],
        }
    ),
    "increase the reverb gradually during the last 4 bars before the chorus": json.dumps(
        {
            "plan": "Increase reverb during the last 4 bars before the chorus.",
            "intents": [
                {
                    "type": "IncreaseReverbIntoSection",
                    "target": "last_track",
                    "sectionType": "chorus",
                    "amount": 0.6,
                    "bars": 4.0,
                }
            ],
        }
    ),
    "make the delay feedback rise during the final two bars": json.dumps(
        {
            "plan": "Raise delay feedback over the last 2 bars.",
            "intents": [
                {"type": "RiseDelayFeedback", "target": "last_track", "amount": 0.6, "bars": 2.0}
            ],
        }
    ),
    "only use the effect in the bridge": json.dumps(
        {
            "plan": "Use the effect only in the bridge.",
            "intents": [
                {
                    "type": "RestrictEffectToSection",
                    "target": "last_track",
                    "sectionType": "bridge",
                    "amount": 0.6,
                }
            ],
        }
    ),
    "create a dark unstable tape delay": json.dumps(
        {
            "plan": "Create a dark unstable tape delay (generated JSFX).",
            "intents": [{"type": "InsertGeneratedFX", "intent": "dark_tape_delay"}],
        }
    ),
    "increase instability": json.dumps(
        {
            "plan": "Increase the Instability macro on the generated effect.",
            "intents": [{"type": "SetEffectMacro", "macro": "Instability", "amount": 0.15}],
        }
    ),
    "whenever the kick hits, make the guitar temporarily darker": json.dumps(
        {
            "plan": "Darken the guitar whenever the kick hits (generated sidechain FX).",
            "intents": [
                {
                    "type": "InsertReactiveFX",
                    "intent": "darken_on_kick",
                    "target": "guitar",
                    "source": "kick",
                }
            ],
        }
    ),
    "darken the guitar briefly whenever the kick hits": json.dumps(
        {
            "plan": "Darken the guitar whenever the kick hits (generated sidechain FX).",
            "intents": [
                {
                    "type": "InsertReactiveFX",
                    "intent": "darken_on_kick",
                    "target": "guitar",
                    "source": "kick",
                }
            ],
        }
    ),
    "work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify": json.dumps(
        {
            "plan": "Work this up: drums and bass that fit the source, dreamy distant guitar, then verify.",
            "intents": [
                {"type": "CreateAccompaniment", "roles": ["drums", "bass"], "target": "last_item"},
                {"type": "MakeDreamier", "target": "guitar", "amount": 0.6},
                {"type": "MoveInstrumentBackward", "target": "guitar", "amount": 0.6},
            ],
        }
    ),
}


class MockLlmProvider:
    """Returns canned Production IR JSON for the Phase 7–16 acceptance phrases."""

    def complete(self, system: str, user: str) -> str:
        utterance = _utterance_from_user(user)
        key = normalize_utterance(utterance)
        canned = _CANNED.get(key)
        if canned is None:
            raise UnsupportedIntent(
                f"Mock LLM has no fixture for {utterance!r}.",
                "UNSUPPORTED_INTENT",
            )
        return canned


def _utterance_from_user(user: str) -> str:
    try:
        payload = json.loads(user)
    except json.JSONDecodeError:
        return user
    if isinstance(payload, dict) and isinstance(payload.get("utterance"), str):
        return payload["utterance"]
    return user


class OpenAICompatProvider:
    """Optional OpenAI-compatible chat completions. Provider choice stays replaceable."""

    def __init__(
        self,
        api_key: str | None = None,
        base_url: str | None = None,
        model: str | None = None,
        timeout: float = 30.0,
    ) -> None:
        self.api_key = api_key if api_key is not None else os.environ.get("RPOS_LLM_API_KEY", "")
        self.base_url = (
            base_url if base_url is not None else os.environ.get("RPOS_LLM_BASE_URL", "https://api.openai.com/v1")
        ).rstrip("/")
        self.model = model if model is not None else os.environ.get("RPOS_LLM_MODEL", "gpt-4o-mini")
        self.timeout = timeout

    def complete(self, system: str, user: str) -> str:
        if not self.api_key:
            raise UnsupportedIntent("RPOS_LLM_API_KEY is not set.", "LLM_NOT_CONFIGURED")
        body = json.dumps(
            {
                "model": self.model,
                "temperature": 0,
                "response_format": {"type": "json_object"},
                "messages": [
                    {"role": "system", "content": system},
                    {"role": "user", "content": user},
                ],
            }
        ).encode("utf-8")
        request = urllib.request.Request(
            f"{self.base_url}/chat/completions",
            data=body,
            headers={
                "Content-Type": "application/json",
                "Authorization": f"Bearer {self.api_key}",
            },
            method="POST",
        )
        try:
            with urllib.request.urlopen(request, timeout=self.timeout) as response:
                payload = json.loads(response.read().decode("utf-8"))
        except urllib.error.URLError as exc:
            raise UnsupportedIntent(f"LLM request failed: {exc}.", "LLM_ERROR") from exc
        try:
            content = payload["choices"][0]["message"]["content"]
        except (KeyError, IndexError, TypeError) as exc:
            raise UnsupportedIntent("LLM response missing message content.", "LLM_ERROR") from exc
        if not isinstance(content, str) or not content.strip():
            raise UnsupportedIntent("LLM returned an empty plan.", "LLM_ERROR")
        return content
