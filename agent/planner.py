"""Utterance → Production IR. LLM is optional; Phase 7 phrases also match deterministically."""

from __future__ import annotations

import re
from typing import Any

from agent.context import ConversationContext
from agent.macros import MACRO_DREAM_POP_CHORUS, MACRO_DREAM_POP_VERSE, expand_macro
from agent.prompts import SYSTEM_PROMPT, build_user_prompt
from agent.schemas import ProductionPlan, UnsupportedIntent, parse_production_plan
from agent.text import normalize_utterance

_TEMPO = re.compile(
    r"^(?:please\s+)?set(?:\s+the)?\s+tempo\s+to\s+(\d+(?:\.\d+)?)\s*(?:bpm)?$",
    re.IGNORECASE,
)
_TEMPO_KO = re.compile(
    r"^(?:bpm(?:을|를)?\s*)?(\d+(?:\.\d+)?)\s*(?:bpm)?(?:으로|로)?\s*(?:바꿔|변경해|맞춰)(?:\s*(?:줘|주세요|요))?$"
)
_TRACK_EN = re.compile(
    r"^(?:please\s+)?(?:create|add|make)(?:\s+me)?(?:\s+an|\s+a)?(?:\s+one)?\s+"
    r"(piano|synth|guitar|bass|drums?|vocal|vocals|pad)\s+tracks?$",
    re.IGNORECASE,
)
_TRACK_KO = re.compile(
    r"^(피아노|신스|신디|기타|베이스|드럼|보컬|패드)\s*트랙(?:을|를)?\s*(?:하나\s*)?(?:만들어|추가해)(?:\s*(?:줘|주세요|요))?$"
)
_RENAME_EN = re.compile(
    r"^(?:please\s+)?rename(?:\s+(?:the|this|that)(?:\s+last)?)?\s+track\s+to\s+(.+)$",
    re.IGNORECASE,
)
_RENAME_KO = re.compile(
    r"^트랙\s*이름을\s+(.+?)(?:으로|로)\s*(?:바꿔|변경해)(?:\s*(?:줘|주세요|요))?$"
)
_SECTION_EN = re.compile(
    r"^(?:please\s+)?(?:create|add|make)(?:\s+an|\s+a)?"
    r"(?:\s+(\d+(?:\.\d+)?)[\s-]*bars?)?"
    r"\s+(intro|verse|pre[-\s]?chorus|chorus|bridge|outro)"
    r"(?:\s+section)?$",
    re.IGNORECASE,
)
_SECTION_KO = re.compile(
    r"^(?:(\d+(?:\.\d+)?)\s*마디\s+)?"
    r"(intro|verse|chorus|bridge|outro|pre[-\s]?chorus|"
    r"인트로|벌스|버스|코러스|브리지|브릿지|아웃트로|프리코러스)"
    r"(?:\s*(\d+(?:\.\d+)?)\s*마디)?"
    r"(?:\s*(?:짜리|로|를|을|섹션))?"
    r"\s*(?:만들어|추가해)(?:\s*(?:줘|주세요|요))?$"
)
_MACRO_EN = re.compile(
    r"^(?:please\s+)?(?:create|make|write|add)(?:\s+me)?(?:\s+an|\s+a)?"
    r"(?:\s+(\d+(?:\.\d+)?)[\s-]*bars?)?"
    r"\s+dream[\s-]?pop"
    r"\s+(verse|chorus)"
    r"(?:\s+section)?$",
    re.IGNORECASE,
)
_MACRO_KO = re.compile(
    r"^(?:(\d+(?:\.\d+)?)\s*마디\s+)?"
    r"드림\s*팝\s+"
    r"(벌스|버스|코러스|verse|chorus)"
    r"(?:\s*(?:를|을|짜리))?"
    r"\s*(?:만들어|추가해|써)(?:\s*(?:줘|주세요|요))?$"
)
_UPDATE_SECTION_EN = re.compile(
    r"^(?:please\s+)?(?:make|resize)(?:\s+the)?\s+"
    r"(intro|verse|pre[-\s]?chorus|chorus|bridge|outro)"
    r"(?:\s+section)?\s+(\d+(?:\.\d+)?)[\s-]*bars?(?:\s+long)?$",
    re.IGNORECASE,
)
_UPDATE_SECTION_KO = re.compile(
    r"^(intro|verse|chorus|bridge|outro|pre[-\s]?chorus|"
    r"인트로|벌스|버스|코러스|브리지|브릿지|아웃트로|프리코러스)"
    r"\s*(?:를|을)?\s*(\d+(?:\.\d+)?)\s*마디로\s*(?:늘려|줄여|바꿔|만들어)(?:\s*(?:줘|주세요|요))?$"
)
_BARS_SPAN = re.compile(r"(?:in|on)\s+bars?\s+(\d+)\s*[-–~]\s*(\d+)", re.IGNORECASE)
_LAST_SPAN = re.compile(r"(?:in\s+)?(?:the\s+)?last\s+(\d+(?:\.\d+)?)\s+bars?", re.IGNORECASE)
_SEL_SPAN = re.compile(r"(?:in|on)\s+(?:the\s+)?(?:current\s+)?selection", re.IGNORECASE)
_IN_SECTION = re.compile(
    r"(?:in|on)\s+(?:the\s+)?(intro|verse|pre[-\s]?chorus|chorus|bridge|outro)",
    re.IGNORECASE,
)
_KO_SPAN = re.compile(r"(\d+)\s*[-–~]\s*(\d+)\s*마디(?:에|에서|로)?")
_KO_LAST = re.compile(r"마지막\s*(\d+(?:\.\d+)?)\s*마디(?:에|에서)?")
_KO_IN_SECTION = re.compile(
    r"(인트로|벌스|버스|코러스|브리지|브릿지|아웃트로|verse|chorus)(?:에|에서)"
)
_TRACK_NAMES = {
    "piano": "Piano",
    "synth": "Synth",
    "guitar": "Guitar",
    "bass": "Bass",
    "drum": "Drums",
    "drums": "Drums",
    "vocal": "Vocal",
    "vocals": "Vocal",
    "pad": "Pad",
    "피아노": "Piano",
    "신스": "Synth",
    "신디": "Synth",
    "기타": "Guitar",
    "베이스": "Bass",
    "드럼": "Drums",
    "보컬": "Vocal",
    "패드": "Pad",
}
_SECTION_NAMES = {
    "intro": ("Intro", "intro"),
    "verse": ("Verse", "verse"),
    "chorus": ("Chorus", "chorus"),
    "bridge": ("Bridge", "bridge"),
    "outro": ("Outro", "outro"),
    "pre_chorus": ("Pre-Chorus", "pre_chorus"),
    "prechorus": ("Pre-Chorus", "pre_chorus"),
    "pre chorus": ("Pre-Chorus", "pre_chorus"),
    "인트로": ("Intro", "intro"),
    "벌스": ("Verse", "verse"),
    "버스": ("Verse", "verse"),
    "코러스": ("Chorus", "chorus"),
    "브리지": ("Bridge", "bridge"),
    "브릿지": ("Bridge", "bridge"),
    "아웃트로": ("Outro", "outro"),
    "프리코러스": ("Pre-Chorus", "pre_chorus"),
}
_PROGRESSION = re.compile(
    r"^(?:please\s+)?create(?:\s+an|\s+a)?\s+(\d+(?:\.\d+)?)[\s-]*bars?\s+"
    r"([a-g](?:#|b)?)\s*(major|minor)?\s+chord\s+progression$",
    re.IGNORECASE,
)
_QUIETER = re.compile(
    r"^(?:please\s+)?make\s+(?:it|that|this|the\s+track)\s+(?:a\s+(?:bit|little)\s+)?quieter$",
    re.IGNORECASE,
)
_UNDO = re.compile(r"^(?:please\s+)?undo(?:\s+that)?$", re.IGNORECASE)
_DRUMS = re.compile(
    r"^(?:please\s+)?(?:make|add|create|generate)(?:\s+a|\s+an)?(?:\s+simple)?\s+"
    r"drums?(?:\s+accompaniment)?(?:\s+that\s+fit(?:s)?\s+(?:this|it))?$",
    re.IGNORECASE,
)
_DRUMS_AND_BASS = re.compile(
    r"^(?:please\s+)?(?:give\s+me|make|add|create|generate)(?:\s+a|\s+an)?(?:\s+simple)?\s+"
    r"drums?(?:\s+and\s+|\s+&\s+|\s*\+\s*)(?:a\s+)?(?:simple\s+)?bass(?:line)?"
    r"(?:\s+that\s+fit(?:s)?\s+(?:this|it))?(?:\s+for\s+(?:this|it))?$",
    re.IGNORECASE,
)
_BASS = re.compile(
    r"^(?:please\s+)?(?:make|add|create|generate)(?:\s+a|\s+an)?(?:\s+simple)?\s+"
    r"bass(?:line)?(?:\s+accompaniment)?"
    r"(?:\s+that\s+follows?\s+(?:this|it)(?:\s+but\s+stays?\s+out\s+of\s+the\s+way)?)?"
    r"(?:\s+that\s+fit(?:s)?\s+(?:this|it))?$",
    re.IGNORECASE,
)
# Melody/pad/chords/arp/counter-melody are never accompaniment. "dream pop" is
# optional so "멜로디 만들어줘" / "create a melody" reach CreateMidiPart.
# Bass stays on create_accompaniment unless the user says dream-pop / MIDI part.
_MIDI_PART = re.compile(
    r"^(?:please\s+)?(?:create|write|add|generate|make)(?:\s+me)?"
    r"(?:\s+an|\s+a)?"
    r"(?:\s+(\d+(?:\.\d+)?)[\s-]*bars?)?"
    r"(?:\s+dream[\s-]?pop)?"
    r"(?:\s+synth)?"
    r"\s+(melody|chords?|arpeggio|pad|counter[\s-]?melody|lead)"
    r"(?:\s+midi)?(?:\s+part)?$",
    re.IGNORECASE,
)
_MIDI_PART_BASS = re.compile(
    r"^(?:please\s+)?(?:create|write|add|generate|make)(?:\s+me)?"
    r"(?:\s+an|\s+a)?"
    r"(?:\s+(\d+(?:\.\d+)?)[\s-]*bars?)?"
    r"\s+dream[\s-]?pop\s+"
    r"(?:synth\s+)?bass(?:line)?"
    r"(?:\s+midi)?(?:\s+part)?$",
    re.IGNORECASE,
)
_MIDI_PART_KO = re.compile(
    r"^(?:(\d+(?:\.\d+)?)\s*마디\s+)?"
    r"(?:드림\s*팝\s+)?"
    r"(멜로디|리드|신스(?:\s*멜로디)?|코드|화음|아르페지오|패드|카운터\s*멜로디)"
    r"(?:\s*(?:를|을))?"
    r"\s*(?:만들어|생성해|써|넣어|추가해|작곡해)"
    r"(?:\s*(?:줘|주세요|요))?"
    r"$"
)
_MIDI_PART_ROLE_ALIASES = {
    "bassline": "bass",
    "chord": "chords",
    "chords": "chords",
    "countermelody": "counter_melody",
    "counter_melody": "counter_melody",
    "lead": "melody",
    "synth": "melody",
    "synth_melody": "melody",
}
_MIDI_PART_KO_ROLES = {
    "멜로디": "melody",
    "리드": "melody",
    "신스": "melody",
    "신스멜로디": "melody",
    "신스 멜로디": "melody",
    "코드": "chords",
    "화음": "chords",
    "아르페지오": "arpeggio",
    "패드": "pad",
    "카운터멜로디": "counter_melody",
    "카운터 멜로디": "counter_melody",
}
_ORDINAL = r"(?P<ordinal>first|second|third|fourth|last|1st|2nd|3rd|4th)"
_SECTION = r"(?P<section>intro|verse|pre-chorus|prechorus|pre chorus|pre_chorus|chorus|bridge|outro)"
_BIGGER = re.compile(
    rf"^(?:please\s+)?make(?:\s+the)?\s+(?:{_ORDINAL}\s+)?{_SECTION}"
    rf"(?:\s+section)?\s+(?:bigger|larger|louder|more\s+energetic)$",
    re.IGNORECASE,
)
_SMALLER = re.compile(
    rf"^(?:please\s+)?make(?:\s+the)?\s+(?:{_ORDINAL}\s+)?{_SECTION}"
    rf"(?:\s+section)?\s+(?:smaller|less\s+energetic|sparser)$",
    re.IGNORECASE,
)
_DUPLICATE = re.compile(
    rf"^(?:please\s+)?duplicate(?:\s+the)?\s+(?:{_ORDINAL}\s+)?{_SECTION}"
    rf"(?:\s+section)?(?:\s+with\s+variation)?$",
    re.IGNORECASE,
)
_ADD_LAYER = re.compile(
    rf"^(?:please\s+)?add(?:\s+a|\s+an)?(?:\s+extra)?\s+layer"
    rf"(?:\s+(?:in|to|on)\s+the\s+(?:{_ORDINAL}\s+)?{_SECTION}(?:\s+section)?)?$",
    re.IGNORECASE,
)
_REMOVE_LAYER = re.compile(
    rf"^(?:please\s+)?remove(?:\s+the)?(?:\s+extra)?\s+layer"
    rf"(?:\s+(?:from|in|on)\s+the\s+(?:{_ORDINAL}\s+)?{_SECTION}(?:\s+section)?)?$",
    re.IGNORECASE,
)
_TRANSITION = re.compile(
    rf"^(?:please\s+)?add(?:\s+a)?\s+transition\s+(?:in)?to(?:\s+the)?\s+(?:{_ORDINAL}\s+)?{_SECTION}"
    rf"(?:\s+section)?$",
    re.IGNORECASE,
)
_INSTR = r"(?:guitar|gtr|vocal|vox|voice|bass|kick|snare|drums?|piano|keys|synth|pad)"
_QUIETER_NAMED = re.compile(
    rf"^(?:please\s+)?make(?:\s+the)?\s+({_INSTR})\s+(?:a\s+(?:bit|little)\s+)?quieter$",
    re.IGNORECASE,
)
_RESOLVER_ORDINAL = (
    r"(?:first|1st|second|2nd|third|3rd|fourth|4th|fifth|5th|last|"
    r"첫\s*번째|두\s*번째|세\s*번째|네\s*번째|첫번째|두번째|마지막)"
)
_RESOLVER_SECTION = (
    r"(?:intro|verse|pre[-\s]?chorus|chorus|bridge|outro|"
    r"인트로|벌스|버스|코러스|브리지|브릿지|아웃트로)"
)
_QUIETER_RESOLVER = re.compile(
    rf"^(?:please\s+)?(?:make\s+(?:the\s+)?)?"
    rf"((?:{_RESOLVER_ORDINAL})\s+\S+|(?:{_RESOLVER_SECTION})\s+\S+)"
    rf"\s+(?:a\s+(?:bit|little)\s+)?(?:quieter|softer)\s*[.!]?\s*$",
    re.IGNORECASE,
)
_KO_QUIETER_RESOLVER = re.compile(
    rf"^((?:{_RESOLVER_ORDINAL}|{_RESOLVER_SECTION})\s+\S+?)(?:를|을)?\s*"
    rf"(?:더\s*)?(?:조용히|작게)\s*(?:해(?:줘|라|요)?)?\s*$"
)
_BACKWARD_PUSH = re.compile(
    rf"^(?:please\s+)?(?:push|move|put)(?:\s+(?:this|the|that))?\s+({_INSTR})\s+"
    rf"(?:farther\s+|slightly\s+)?(?:back|backward|backwards)(?:\s+slightly)?$",
    re.IGNORECASE,
)
_BACKWARD_TOO_FORWARD = re.compile(
    rf"^(?:please\s+)?(?:the\s+)?({_INSTR})\s+is\s+too\s+forward"
    rf"(?:[.!,]\s*(?:please\s+)?(?:move|push)\s+(?:it\s+)?(?:back|backward|backwards)(?:\s+slightly)?)?$",
    re.IGNORECASE,
)
_FORWARD = re.compile(
    rf"^(?:please\s+)?(?:push|move|bring)(?:\s+(?:this|the|that))?\s+({_INSTR})\s+forward$",
    re.IGNORECASE,
)
_CLARITY_NEEDS = re.compile(
    rf"^(?:please\s+)?(?:the\s+)?({_INSTR})\s+needs\s+more\s+clarity$",
    re.IGNORECASE,
)
_CLARITY_GIVE = re.compile(
    rf"^(?:please\s+)?(?:give|add)(?:\s+the)?\s+({_INSTR})\s+more\s+clarity$",
    re.IGNORECASE,
)
_CLARITY_MAKE = re.compile(
    rf"^(?:please\s+)?make(?:\s+the)?\s+({_INSTR})\s+(?:clearer|brighter)$",
    re.IGNORECASE,
)
_MASKING = re.compile(
    rf"^(?:please\s+)?(?:the\s+)?({_INSTR})\s+and(?:\s+the)?\s+({_INSTR})\s+are\s+fighting$",
    re.IGNORECASE,
)
_PAN = re.compile(
    rf"^(?:please\s+)?pan(?:\s+the)?\s+({_INSTR})\s+(left|right|center|centre)$",
    re.IGNORECASE,
)
_REVERB = re.compile(
    rf"^(?:please\s+)?(?:add|set|put)(?:\s+some)?\s+reverb\s+(?:to|on)(?:\s+the)?\s+({_INSTR})$",
    re.IGNORECASE,
)
_COMPRESS = re.compile(
    rf"^(?:please\s+)?compress(?:\s+the)?\s+({_INSTR})$",
    re.IGNORECASE,
)
_EQ = re.compile(
    rf"^(?:please\s+)?(?:(?:add|apply)\s+(?:an?\s+)?eq(?:\s+to)?|eq)(?:\s+the)?\s+({_INSTR})$",
    re.IGNORECASE,
)
_BALANCE = re.compile(
    r"^(?:please\s+)?balance(?:\s+the)?\s+tracks$",
    re.IGNORECASE,
)
_SEND = re.compile(
    rf"^(?:please\s+)?(?:create|add)(?:\s+a)?\s+send\s+from(?:\s+the)?\s+({_INSTR})\s+to(?:\s+the)?\s+({_INSTR})$",
    re.IGNORECASE,
)
_DREAMY_DISTANT = re.compile(
    rf"^(?:please\s+)?make(?:\s+(?:this|the|that))?\s+({_INSTR})\s+"
    rf"(?:(?:more\s+)?(?:dreamy|dreamier)\s+and\s+distant|distant\s+and\s+(?:more\s+)?(?:dreamy|dreamier))$",
    re.IGNORECASE,
)
_DREAMY = re.compile(
    rf"^(?:please\s+)?make(?:\s+(?:this|the|that))?\s+({_INSTR})\s+"
    rf"(?:more\s+)?(?:dreamy|dreamier)(?:\s+and\s+washed\s+out)?$",
    re.IGNORECASE,
)
_INCREASE_REVERB = re.compile(
    rf"^(?:please\s+)?(?:increase(?:\s+the)?\s+reverb\s+on(?:\s+the)?\s+({_INSTR})"
    rf"|make(?:\s+the)?\s+({_INSTR})\s+(?:more\s+)?(?:reverberant|wetter))$",
    re.IGNORECASE,
)
_INCREASE_DISTORTION = re.compile(
    rf"^(?:please\s+)?(?:(?:add|increase)(?:\s+(?:slightly\s+)?more)?\s+distortion\s+(?:to|on)(?:\s+the)?\s+({_INSTR})"
    rf"|make(?:\s+the)?\s+({_INSTR})\s+(?:more\s+)?distort(?:ed|ion))$",
    re.IGNORECASE,
)
_TELEPHONE = re.compile(
    rf"^(?:please\s+)?(?:make(?:\s+(?:this|the|that))?\s+({_INSTR})\s+(?:sound\s+)?(?:like\s+a\s+)?telephone(?:\s+effect)?"
    rf"|give(?:\s+the)?\s+({_INSTR})\s+a\s+telephone\s+effect)$",
    re.IGNORECASE,
)
_DARK_TAPE = re.compile(
    r"^(?:please\s+)?(?:create|make|add)(?:\s+me)?(?:\s+a|\s+an)?\s+"
    r"dark(?:\s+and)?\s+unstable\s+tape\s+delay"
    r"(?:\s+(?:on|for)(?:\s+(?:this|the|that))?\s+(.+))?$",
    re.IGNORECASE,
)
_INCREASE_MACRO = re.compile(
    r"^(?:please\s+)?(?:increase|raise|boost)\s+(melt|instability|darkness|feedback|mix)"
    r"(?:\s+(?:on|of)(?:\s+(?:this|the|that))?\s+(.+))?$",
    re.IGNORECASE,
)
_KICK_DARKEN = re.compile(
    r"^(?:please\s+)?(?:whenever|when)\s+(?:the\s+)?(.+?)\s+hits?,"
    r"\s+make(?:\s+(?:this|the|that))?\s+(.+?)\s+"
    r"(?:temporarily\s+|briefly\s+)?(?:darker|go\s+underwater)$",
    re.IGNORECASE,
)
_KICK_DARKEN_ALT = re.compile(
    r"^(?:please\s+)?darken(?:\s+(?:this|the|that))?\s+(.+?)\s+"
    r"(?:briefly\s+|temporarily\s+)?whenever\s+(?:the\s+)?(.+?)\s+hits?$",
    re.IGNORECASE,
)
_KICK_DARKEN_MAKE = re.compile(
    r"^(?:please\s+)?make(?:\s+(?:this|the|that))?\s+(.+?)\s+"
    r"(?:temporarily\s+|briefly\s+)?darker\s+whenever\s+(?:the\s+)?(.+?)\s+hits?$",
    re.IGNORECASE,
)
_COPY_FX_DIST = re.compile(
    r"^(?:please\s+)?copy(?:\s+the)?\s+(?:effect|fx)\s+chain\s+from(?:\s+the)?\s+(.+?)\s+to(?:\s+the)?\s+(.+?)"
    r",\s+but\s+add\s+(?:slightly\s+)?more\s+distortion$",
    re.IGNORECASE,
)
_COPY_FX = re.compile(
    r"^(?:please\s+)?copy(?:\s+the)?\s+(?:effect|fx)\s+chain\s+from(?:\s+the)?\s+(.+?)\s+to(?:\s+the)?\s+(.+)$",
    re.IGNORECASE,
)
_BAR_COUNT = r"(?P<bars>\d+(?:\.\d+)?|two|three|four)"
_REVERB_INTO = re.compile(
    rf"^(?:please\s+)?increase(?:\s+the)?\s+reverb(?:\s+gradually)?"
    rf"\s+(?:in)?to(?:\s+the)?\s+(?:{_ORDINAL}\s+)?{_SECTION}(?:\s+section)?$",
    re.IGNORECASE,
)
_REVERB_BEFORE = re.compile(
    rf"^(?:please\s+)?increase(?:\s+the)?\s+reverb(?:\s+gradually)?"
    rf"\s+during\s+the\s+last\s+{_BAR_COUNT}\s+bars?\s+before(?:\s+the)?\s+"
    rf"(?:{_ORDINAL}\s+)?{_SECTION}(?:\s+section)?$",
    re.IGNORECASE,
)
_FEEDBACK_RISE = re.compile(
    rf"^(?:please\s+)?make(?:\s+the)?\s+delay\s+feedback\s+rise\s+during\s+the\s+"
    rf"(?:final|last)\s+{_BAR_COUNT}\s+bars?"
    rf"(?:\s+(?:of|in)(?:\s+the)?\s+(?:{_ORDINAL}\s+)?{_SECTION}(?:\s+section)?)?$",
    re.IGNORECASE,
)
_ONLY_EFFECT = re.compile(
    rf"^(?:please\s+)?only\s+use\s+the\s+effect\s+in(?:\s+the)?\s+(?:{_ORDINAL}\s+)?{_SECTION}"
    rf"(?:\s+section)?$",
    re.IGNORECASE,
)

_ORDINAL_VALUES = {
    "first": 1,
    "1st": 1,
    "second": 2,
    "2nd": 2,
    "third": 3,
    "3rd": 3,
    "fourth": 4,
    "4th": 4,
    "last": -1,
}


def _section_type_token(raw: str) -> str:
    value = " ".join(raw.strip().lower().replace("-", " ").replace("_", " ").split())
    if value in {"pre chorus", "prechorus"}:
        return "pre_chorus"
    return value.replace(" ", "_")


def _arrangement_fields(match: re.Match[str]) -> dict:
    fields: dict = {}
    section = match.groupdict().get("section")
    if section:
        fields["sectionType"] = _section_type_token(section)
    ordinal = match.groupdict().get("ordinal")
    if ordinal:
        fields["occurrence"] = _ORDINAL_VALUES[ordinal.lower()]
    return fields


def _mix_target_name(raw: str) -> str:
    value = raw.strip().lower()
    aliases = {
        "gtr": "guitar",
        "vox": "vocal",
        "voice": "vocal",
        "drum": "drums",
        "piano": "keys",
        "synth": "keys",
        "pad": "keys",
    }
    return aliases.get(value, value)


def _mix_amount(text: str) -> float:
    return 0.35 if "slight" in text else 0.6


def _bars_token(raw: str) -> float:
    words = {"two": 2.0, "three": 3.0, "four": 4.0}
    key = raw.strip().lower()
    if key in words:
        return words[key]
    return float(key)


def _normalize_midi_part_role(raw: str) -> str:
    key = raw.strip().lower().replace("-", " ")
    collapsed = key.replace(" ", "")
    if key in _MIDI_PART_KO_ROLES:
        return _MIDI_PART_KO_ROLES[key]
    if collapsed in _MIDI_PART_KO_ROLES:
        return _MIDI_PART_KO_ROLES[collapsed]
    ident = key.replace(" ", "_")
    return _MIDI_PART_ROLE_ALIASES.get(ident, ident)


def _plan_midi_part(role_raw: str, bars: str | None, range_fields: dict | None = None) -> ProductionPlan:
    role = _normalize_midi_part_role(role_raw)
    intent: dict = {"type": "CreateMidiPart", "role": role, "style": "dream_pop"}
    if bars:
        intent["bars"] = float(bars)
    if range_fields:
        intent.update(range_fields)
    return parse_production_plan(
        {
            "plan": f"Create a source-free dream pop {role} MIDI part.",
            "intents": [intent],
        }
    )


def _section_pair(raw: str) -> tuple[str, str]:
    key = raw.strip().lower().replace("-", "_")
    key = re.sub(r"\s+", " ", key)
    if key in _SECTION_NAMES:
        return _SECTION_NAMES[key]
    collapsed = key.replace(" ", "_")
    return _SECTION_NAMES.get(collapsed, (raw.strip().title(), "custom"))


def _peel_range(text: str) -> tuple[str, dict]:
    fields: dict = {}
    rest = text
    match = _BARS_SPAN.search(rest)
    if match:
        fields["startBar"] = int(match.group(1))
        fields["endBar"] = int(match.group(2))
        rest = (rest[: match.start()] + " " + rest[match.end() :]).strip()
    match = _KO_SPAN.search(rest)
    if match and "startBar" not in fields:
        fields["startBar"] = int(match.group(1))
        fields["endBar"] = int(match.group(2))
        rest = (rest[: match.start()] + " " + rest[match.end() :]).strip()
    match = _LAST_SPAN.search(rest)
    if match and "startBar" not in fields:
        fields["lastBars"] = float(match.group(1))
        rest = (rest[: match.start()] + " " + rest[match.end() :]).strip()
    match = _KO_LAST.search(rest)
    if match and "lastBars" not in fields and "startBar" not in fields:
        fields["lastBars"] = float(match.group(1))
        rest = (rest[: match.start()] + " " + rest[match.end() :]).strip()
    match = _SEL_SPAN.search(rest)
    if match and "startBar" not in fields and "lastBars" not in fields:
        fields["useSelection"] = True
        rest = (rest[: match.start()] + " " + rest[match.end() :]).strip()
    match = _IN_SECTION.search(rest)
    if match and "sectionType" not in fields:
        _, section_type = _section_pair(match.group(1))
        fields["sectionType"] = section_type
        rest = (rest[: match.start()] + " " + rest[match.end() :]).strip()
    match = _KO_IN_SECTION.search(rest)
    if match and "sectionType" not in fields:
        _, section_type = _section_pair(match.group(1))
        fields["sectionType"] = section_type
        rest = (rest[: match.start()] + " " + rest[match.end() :]).strip()
    rest = re.sub(r"\s+", " ", rest).strip(" ,")
    return rest, fields


def _with_range(intent: dict, range_fields: dict) -> dict:
    merged = dict(intent)
    merged.update(range_fields)
    return merged


def _location_range(range_fields: dict) -> dict:
    """Bar/selection location only. Do not overwrite CreateSection.sectionType."""
    return {
        key: value
        for key, value in range_fields.items()
        if key in {"startBar", "endBar", "lastBars", "useSelection"}
    }


def match_mvp_utterance(utterance: str, project_state: dict[str, Any] | None = None) -> ProductionPlan | None:
    text = normalize_utterance(utterance)
    if not text:
        return None

    tempo = _TEMPO.match(text)
    if tempo:
        bpm = float(tempo.group(1))
        return parse_production_plan(
            {"plan": f"Set the project tempo to {bpm:g} BPM.", "intents": [{"type": "SetTempo", "bpm": bpm}]}
        )

    tempo_ko = _TEMPO_KO.match(text)
    if tempo_ko:
        bpm = float(tempo_ko.group(1))
        return parse_production_plan(
            {"plan": f"Set the project tempo to {bpm:g} BPM.", "intents": [{"type": "SetTempo", "bpm": bpm}]}
        )

    track_en = _TRACK_EN.match(text)
    if track_en:
        name = _TRACK_NAMES[track_en.group(1).lower()]
        return parse_production_plan(
            {"plan": f"Create a {name} track.", "intents": [{"type": "CreateTrack", "name": name}]}
        )

    track_ko = _TRACK_KO.match(text)
    if track_ko:
        name = _TRACK_NAMES[track_ko.group(1)]
        return parse_production_plan(
            {"plan": f"Create a {name} track.", "intents": [{"type": "CreateTrack", "name": name}]}
        )

    raw = re.sub(r"[.!?]+$", "", utterance.strip())
    rename_en = _RENAME_EN.match(raw)
    if rename_en:
        name = rename_en.group(1).strip().strip("\"'")
        return parse_production_plan(
            {
                "plan": f"Rename the last track to {name}.",
                "intents": [{"type": "RenameTrack", "name": name, "target": "last_track"}],
            }
        )

    rename_ko = _RENAME_KO.match(raw)
    if rename_ko:
        name = rename_ko.group(1).strip().strip("\"'")
        return parse_production_plan(
            {
                "plan": f"Rename the last track to {name}.",
                "intents": [{"type": "RenameTrack", "name": name, "target": "last_track"}],
            }
        )

    macro_en = _MACRO_EN.match(text)
    if macro_en:
        section = macro_en.group(2).lower()
        name = MACRO_DREAM_POP_CHORUS if section == "chorus" else MACRO_DREAM_POP_VERSE
        bars = float(macro_en.group(1)) if macro_en.group(1) else None
        return expand_macro(name, project_state, bars=bars)

    macro_ko = _MACRO_KO.match(text)
    if macro_ko:
        token = macro_ko.group(2).strip().lower()
        name = MACRO_DREAM_POP_CHORUS if token in {"chorus", "코러스"} else MACRO_DREAM_POP_VERSE
        bars = float(macro_ko.group(1)) if macro_ko.group(1) else None
        return expand_macro(name, project_state, bars=bars)

    section_core, range_fields = _peel_range(text)
    section_en = _SECTION_EN.match(text) or _SECTION_EN.match(section_core)
    if section_en:
        display, section_type = _section_pair(section_en.group(2))
        intent: dict = {"type": "CreateSection", "name": display, "sectionType": section_type}
        if section_en.group(1):
            intent["lengthBars"] = float(section_en.group(1))
        intent = _with_range(intent, _location_range(range_fields))
        return parse_production_plan({"plan": f"Create a {display} section.", "intents": [intent]})

    section_ko = _SECTION_KO.match(text) or _SECTION_KO.match(section_core)
    if section_ko:
        display, section_type = _section_pair(section_ko.group(2))
        intent = {"type": "CreateSection", "name": display, "sectionType": section_type}
        bars = section_ko.group(1) or section_ko.group(3)
        if bars:
            intent["lengthBars"] = float(bars)
        intent = _with_range(intent, _location_range(range_fields))
        return parse_production_plan({"plan": f"Create a {display} section.", "intents": [intent]})

    update_en = _UPDATE_SECTION_EN.match(text)
    if update_en:
        display, section_type = _section_pair(update_en.group(1))
        return parse_production_plan(
            {
                "plan": f"Resize the {display} section.",
                "intents": [
                    {
                        "type": "UpdateSection",
                        "sectionType": section_type,
                        "lengthBars": float(update_en.group(2)),
                    }
                ],
            }
        )

    update_ko = _UPDATE_SECTION_KO.match(text)
    if update_ko:
        display, section_type = _section_pair(update_ko.group(1))
        return parse_production_plan(
            {
                "plan": f"Resize the {display} section.",
                "intents": [
                    {
                        "type": "UpdateSection",
                        "sectionType": section_type,
                        "lengthBars": float(update_ko.group(2)),
                    }
                ],
            }
        )

    progression = _PROGRESSION.match(text)
    if progression:
        bars = float(progression.group(1))
        key = progression.group(2)
        key = key[0].upper() + key[1:]
        mode = (progression.group(3) or "major").lower()
        return parse_production_plan(
            {
                "plan": f"Create a {bars:g}-bar {key} {mode} I-V-vi-IV progression.",
                "intents": [
                    {
                        "type": "CreateChordProgression",
                        "key": key,
                        "mode": mode,
                        "bars": bars,
                        "progression": ["I", "V", "vi", "IV"],
                        "target": "last_track",
                    }
                ],
            }
        )

    if _QUIETER.match(text):
        return parse_production_plan(
            {
                "plan": "Lower the last track volume.",
                "intents": [{"type": "MakeQuieter", "target": "last_track", "factor": 0.5}],
            }
        )

    quieter_resolver = _QUIETER_RESOLVER.match(text) or _KO_QUIETER_RESOLVER.match(text)
    if quieter_resolver:
        target = quieter_resolver.group(1).strip()
        return parse_production_plan(
            {
                "plan": f"Lower the {target} track volume.",
                "intents": [{"type": "MakeQuieter", "target": target, "factor": 0.5}],
            }
        )

    quieter_named = _QUIETER_NAMED.match(text)
    if quieter_named:
        target = _mix_target_name(quieter_named.group(1))
        return parse_production_plan(
            {
                "plan": f"Lower the {target} track volume.",
                "intents": [{"type": "MakeQuieter", "target": target, "factor": 0.5}],
            }
        )

    if _UNDO.match(text):
        return parse_production_plan({"plan": "Undo the last change.", "intents": [{"type": "Undo"}]})

    midi_core, range_fields = _peel_range(text)
    midi_part = _MIDI_PART.match(text) or _MIDI_PART.match(midi_core)
    if midi_part:
        return _plan_midi_part(midi_part.group(2), midi_part.group(1), range_fields)

    midi_part_bass = _MIDI_PART_BASS.match(text) or _MIDI_PART_BASS.match(midi_core)
    if midi_part_bass:
        return _plan_midi_part("bass", midi_part_bass.group(1), range_fields)

    midi_part_ko = _MIDI_PART_KO.match(text) or _MIDI_PART_KO.match(midi_core)
    if midi_part_ko:
        return _plan_midi_part(midi_part_ko.group(2), midi_part_ko.group(1), range_fields)

    if _DRUMS_AND_BASS.match(text):
        return parse_production_plan(
            {
                "plan": "Create drum and bass parts that fit the selected source.",
                "intents": [{"type": "CreateAccompaniment", "roles": ["drums", "bass"], "target": "last_item"}],
            }
        )

    if _BASS.match(text):
        return parse_production_plan(
            {
                "plan": "Create a bass accompaniment that follows the selected source.",
                "intents": [{"type": "CreateAccompaniment", "roles": ["bass"], "target": "last_item"}],
            }
        )

    if _DRUMS.match(text):
        return parse_production_plan(
            {
                "plan": "Create a drum accompaniment that fits the selected source.",
                "intents": [{"type": "CreateAccompaniment", "roles": ["drums"], "target": "last_item"}],
            }
        )

    bigger = _BIGGER.match(text)
    if bigger:
        fields = _arrangement_fields(bigger)
        return parse_production_plan(
            {
                "plan": "Increase energy in the targeted section.",
                "intents": [{"type": "IncreaseSectionEnergy", "amount": 0.6, **fields}],
            }
        )

    smaller = _SMALLER.match(text)
    if smaller:
        fields = _arrangement_fields(smaller)
        return parse_production_plan(
            {
                "plan": "Decrease energy in the targeted section.",
                "intents": [{"type": "DecreaseSectionEnergy", "amount": 0.6, **fields}],
            }
        )

    duplicate = _DUPLICATE.match(text)
    if duplicate:
        fields = _arrangement_fields(duplicate)
        return parse_production_plan(
            {
                "plan": "Duplicate the targeted section with variation.",
                "intents": [{"type": "DuplicateWithVariation", **fields}],
            }
        )

    add_layer = _ADD_LAYER.match(text)
    if add_layer:
        fields = _arrangement_fields(add_layer)
        return parse_production_plan(
            {
                "plan": "Add a doubling layer in the targeted section.",
                "intents": [{"type": "AddLayer", "role": "double", **fields}],
            }
        )

    remove_layer = _REMOVE_LAYER.match(text)
    if remove_layer:
        fields = _arrangement_fields(remove_layer)
        return parse_production_plan(
            {
                "plan": "Remove the extra layer from the targeted section.",
                "intents": [{"type": "RemoveLayer", **fields}],
            }
        )

    transition = _TRANSITION.match(text)
    if transition:
        fields = _arrangement_fields(transition)
        return parse_production_plan(
            {
                "plan": "Add a transition into the targeted section.",
                "intents": [{"type": "AddTransition", "bars": 1.0, **fields}],
            }
        )

    reverb_into = _REVERB_INTO.match(text)
    if reverb_into:
        fields = _arrangement_fields(reverb_into)
        return parse_production_plan(
            {
                "plan": "Increase reverb into the targeted section.",
                "intents": [
                    {
                        "type": "IncreaseReverbIntoSection",
                        "target": "last_track",
                        "amount": 0.6,
                        "bars": 4.0,
                        **fields,
                    }
                ],
            }
        )

    reverb_before = _REVERB_BEFORE.match(text)
    if reverb_before:
        fields = _arrangement_fields(reverb_before)
        bars = _bars_token(reverb_before.group("bars"))
        return parse_production_plan(
            {
                "plan": f"Increase reverb during the last {bars:g} bars before the section.",
                "intents": [
                    {
                        "type": "IncreaseReverbIntoSection",
                        "target": "last_track",
                        "amount": 0.6,
                        "bars": bars,
                        **fields,
                    }
                ],
            }
        )

    feedback = _FEEDBACK_RISE.match(text)
    if feedback:
        fields = _arrangement_fields(feedback)
        bars = _bars_token(feedback.group("bars"))
        intent: dict = {
            "type": "RiseDelayFeedback",
            "target": "last_track",
            "amount": 0.6,
            "bars": bars,
        }
        intent.update(fields)
        return parse_production_plan(
            {
                "plan": f"Raise delay feedback over the last {bars:g} bars.",
                "intents": [intent],
            }
        )

    only_effect = _ONLY_EFFECT.match(text)
    if only_effect:
        fields = _arrangement_fields(only_effect)
        return parse_production_plan(
            {
                "plan": "Use the effect only in the targeted section.",
                "intents": [
                    {
                        "type": "RestrictEffectToSection",
                        "target": "last_track",
                        "amount": 0.6,
                        **fields,
                    }
                ],
            }
        )

    copy_dist = _COPY_FX_DIST.match(text)
    if copy_dist:
        source = copy_dist.group(1).strip()
        target = copy_dist.group(2).strip()
        return parse_production_plan(
            {
                "plan": f"Copy the FX chain from {source} to {target} and add distortion.",
                "intents": [
                    {"type": "CopyFxChain", "source": source, "target": target},
                    {"type": "IncreaseDistortion", "target": target, "amount": 0.35},
                ],
            }
        )

    copy_fx = _COPY_FX.match(text)
    if copy_fx:
        source = copy_fx.group(1).strip()
        target = copy_fx.group(2).strip()
        return parse_production_plan(
            {
                "plan": f"Copy the FX chain from {source} to {target}.",
                "intents": [{"type": "CopyFxChain", "source": source, "target": target}],
            }
        )

    dreamy_distant = _DREAMY_DISTANT.match(text)
    if dreamy_distant:
        target = _mix_target_name(dreamy_distant.group(1))
        return parse_production_plan(
            {
                "plan": f"Make the {target} dreamier and move it backward in the mix.",
                "intents": [
                    {"type": "MakeDreamier", "target": target, "amount": 0.6},
                    {"type": "MoveInstrumentBackward", "target": target, "amount": 0.6},
                ],
            }
        )

    dreamy = _DREAMY.match(text)
    if dreamy:
        target = _mix_target_name(dreamy.group(1))
        return parse_production_plan(
            {
                "plan": f"Make the {target} dreamier.",
                "intents": [{"type": "MakeDreamier", "target": target, "amount": 0.6}],
            }
        )

    increase_reverb = _INCREASE_REVERB.match(text)
    if increase_reverb:
        target = _mix_target_name(increase_reverb.group(1) or increase_reverb.group(2))
        return parse_production_plan(
            {
                "plan": f"Increase on-track reverb on the {target}.",
                "intents": [{"type": "IncreaseReverb", "target": target, "amount": 0.6}],
            }
        )

    increase_dist = _INCREASE_DISTORTION.match(text)
    if increase_dist:
        target = _mix_target_name(increase_dist.group(1) or increase_dist.group(2))
        return parse_production_plan(
            {
                "plan": f"Increase distortion on the {target}.",
                "intents": [{"type": "IncreaseDistortion", "target": target, "amount": _mix_amount(text)}],
            }
        )

    telephone = _TELEPHONE.match(text)
    if telephone:
        target = _mix_target_name(telephone.group(1) or telephone.group(2))
        return parse_production_plan(
            {
                "plan": f"Create a telephone effect on the {target}.",
                "intents": [{"type": "CreateTelephoneEffect", "target": target, "amount": 0.6}],
            }
        )

    backward = _BACKWARD_PUSH.match(text) or _BACKWARD_TOO_FORWARD.match(text)
    if backward:
        target = _mix_target_name(backward.group(1))
        amount = _mix_amount(text)
        return parse_production_plan(
            {
                "plan": f"Move the {target} backward in the mix.",
                "intents": [{"type": "MoveInstrumentBackward", "target": target, "amount": amount}],
            }
        )

    forward = _FORWARD.match(text)
    if forward:
        target = _mix_target_name(forward.group(1))
        return parse_production_plan(
            {
                "plan": f"Move the {target} forward in the mix.",
                "intents": [{"type": "MoveInstrumentForward", "target": target, "amount": 0.6}],
            }
        )

    clarity = _CLARITY_NEEDS.match(text) or _CLARITY_GIVE.match(text) or _CLARITY_MAKE.match(text)
    if clarity:
        target = _mix_target_name(clarity.group(1))
        return parse_production_plan(
            {
                "plan": f"Increase clarity on the {target}.",
                "intents": [{"type": "IncreaseClarity", "target": target, "amount": 0.6}],
            }
        )

    masking = _MASKING.match(text)
    if masking:
        left = _mix_target_name(masking.group(1))
        right = _mix_target_name(masking.group(2))
        return parse_production_plan(
            {
                "plan": f"Reduce masking between {left} and {right}.",
                "intents": [{"type": "ReduceMasking", "target": left, "other": right, "amount": 0.6}],
            }
        )

    pan = _PAN.match(text)
    if pan:
        target = _mix_target_name(pan.group(1))
        side = pan.group(2).lower()
        pan_value = -0.45 if side == "left" else 0.45 if side == "right" else 0.0
        return parse_production_plan(
            {
                "plan": f"Pan the {target} {side}.",
                "intents": [{"type": "SetPan", "target": target, "pan": pan_value}],
            }
        )

    reverb = _REVERB.match(text)
    if reverb:
        target = _mix_target_name(reverb.group(1))
        return parse_production_plan(
            {
                "plan": f"Add a reverb send on the {target}.",
                "intents": [{"type": "SetReverb", "target": target, "amount": 0.6}],
            }
        )

    compress = _COMPRESS.match(text)
    if compress:
        target = _mix_target_name(compress.group(1))
        return parse_production_plan(
            {
                "plan": f"Compress the {target}.",
                "intents": [{"type": "CompressTrack", "target": target, "amount": 0.6}],
            }
        )

    eq = _EQ.match(text)
    if eq:
        target = _mix_target_name(eq.group(1))
        return parse_production_plan(
            {
                "plan": f"Adjust EQ on the {target}.",
                "intents": [{"type": "AdjustEQ", "target": target, "band": "presence", "amount": 0.6}],
            }
        )

    if _BALANCE.match(text):
        return parse_production_plan(
            {
                "plan": "Balance track levels.",
                "intents": [{"type": "BalanceTracks", "amount": 0.6}],
            }
        )

    send = _SEND.match(text)
    if send:
        source = _mix_target_name(send.group(1))
        dest = _mix_target_name(send.group(2))
        return parse_production_plan(
            {
                "plan": f"Create a send from {source} to {dest}.",
                "intents": [{"type": "CreateSend", "target": source, "dest": dest, "amount": 0.6}],
            }
        )

    dark_tape = _DARK_TAPE.match(text)
    if dark_tape:
        target = dark_tape.group(1)
        intent: dict[str, Any] = {"type": "InsertGeneratedFX", "intent": "dark_tape_delay"}
        if target and target.strip():
            intent["target"] = target.strip()
        return parse_production_plan(
            {
                "plan": "Create a dark unstable tape delay (generated JSFX).",
                "intents": [intent],
            }
        )

    increase_macro = _INCREASE_MACRO.match(text)
    if increase_macro:
        macro_raw = increase_macro.group(1).strip()
        macro = macro_raw[:1].upper() + macro_raw[1:].lower()
        if macro_raw.lower() == "mix":
            macro = "Mix"
        target = increase_macro.group(2)
        intent = {"type": "SetEffectMacro", "macro": macro, "amount": 0.15}
        if target and target.strip():
            intent["target"] = target.strip()
        return parse_production_plan(
            {
                "plan": f"Increase the {macro} macro on the generated effect.",
                "intents": [intent],
            }
        )

    kick_darken = _KICK_DARKEN.match(text) or _KICK_DARKEN_MAKE.match(text)
    if kick_darken:
        if kick_darken.re is _KICK_DARKEN:
            source = kick_darken.group(1).strip()
            target = kick_darken.group(2).strip()
        else:
            target = kick_darken.group(1).strip()
            source = kick_darken.group(2).strip()
        return parse_production_plan(
            {
                "plan": f"Darken the {target} whenever the {source} hits (generated sidechain FX).",
                "intents": [
                    {
                        "type": "InsertReactiveFX",
                        "intent": "darken_on_kick",
                        "target": target,
                        "source": source,
                    }
                ],
            }
        )
    kick_darken_alt = _KICK_DARKEN_ALT.match(text)
    if kick_darken_alt:
        target = kick_darken_alt.group(1).strip()
        source = kick_darken_alt.group(2).strip()
        return parse_production_plan(
            {
                "plan": f"Darken the {target} whenever the {source} hits (generated sidechain FX).",
                "intents": [
                    {
                        "type": "InsertReactiveFX",
                        "intent": "darken_on_kick",
                        "target": target,
                        "source": source,
                    }
                ],
            }
        )

    return None


def project_summary(project_state: dict[str, Any]) -> dict[str, Any]:
    tracks = []
    for track in project_state.get("tracks") or []:
        tracks.append(
            {
                "id": track.get("id"),
                "name": track.get("name"),
                "volume": track.get("volume"),
                "itemCount": len(track.get("items") or []),
            }
        )
    sections = []
    for section in project_state.get("sections") or []:
        sections.append(
            {
                "id": section.get("id"),
                "name": section.get("name"),
                "type": section.get("type"),
                "startBar": section.get("startBar"),
                "lengthBars": section.get("lengthBars"),
            }
        )
    return {
        "tempo": project_state.get("tempo"),
        "timeSignature": project_state.get("timeSignature"),
        "tracks": tracks,
        "sections": sections,
    }


def plan_utterance(
    utterance: str,
    context: ConversationContext,
    project_state: dict[str, Any],
    provider: Any | None = None,
) -> ProductionPlan:
    if provider is not None:
        user = build_user_prompt(utterance, context.snapshot(), project_summary(project_state))
        raw = provider.complete(SYSTEM_PROMPT, user)
        return parse_production_plan(raw)

    matched = match_mvp_utterance(utterance, project_state)
    if matched is None:
        raise UnsupportedIntent(
            "No planner matched this utterance. Use a supported phrase "
            "or set RPOS_LLM_API_KEY for the OpenAI-compatible provider."
        )
    return matched
