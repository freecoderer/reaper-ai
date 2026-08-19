# REAPER Natural-Language Production OS — PLAN.md

**Current implementation (version 0.19.0 C++ / MCP 0.32.0):** Phase 0–16, the Architectural Checkpoint, Phase 17–28, and CB-00–CB-04 are complete. First audible melody is dogfooded. Allowlisted plugin install is a capability extension on OS 1.0 (not a numbered Phase 29). **Phase 28 (Reliability / Personal Production OS 1.0) is current.** There is no numbered Phase 29 in this PLAN. This project is **PERSONAL-USE-FIRST**. Do not modify or rewrite completed Phase 0–16 except for bug fixes, missing MCP exposure, or narrowly scoped capability extensions. Live matrix: `docs/capability-matrix.md`. Dogfood: `docs/first-sound.md`.

## 0. Project Definition

This project is not just an AI assistant that can click buttons in REAPER.

The goal is to build a **Natural-Language Music Production Operating System** on top of REAPER.

The user should be able to create, edit, arrange, mix, master, design sounds, control effects, synthesize new audio effects, analyze, and iterate on music through conversation while retaining the full power and editability of a real DAW project.

The core experience should eventually look like this:

```text
User records or imports a source part in REAPER
(guitar, vocal, piano, loop, humming, … — whatever is selected)

"Make drums that fit this."

→ Analyze the selected audio / MIDI
→ Detect tempo / beat / groove / dynamics / phrase structure
→ Generate a drum arrangement
→ Create MIDI or audio in REAPER

"Add a bassline and simple keys that follow this but leave space."

→ Analyze harmony + rhythm
→ Generate the requested roles
→ Insert them into the project

"Make the chorus bigger."

→ Understand song structure
→ Modify arrangement + automation + mix

"The kick and bass are fighting."

→ Analyze low-end interaction
→ Propose or execute corrective mix / arrangement actions

"Make the mix warmer and push the guitar slightly backward."

→ Analyze the current mix
→ Apply high-level mix intent
→ Execute deterministic plugin / routing / automation operations

"Make this guitar more dreamy and washed out."

→ Inspect the guitar track, FX chain, and audio
→ Create a high-level sound / effect intent
→ Choose available plugins by capability
→ Build or modify an FX chain and automation
→ Verify the resulting REAPER state

"Master this for streaming, but keep it dynamic."

→ Render
→ Analyze loudness / peaks / spectral balance / width
→ Apply mastering plan
→ Render again
→ Verify result

"Undo that."

→ Restore the previous logical agent transaction
```

The system should feel less like an AI chatbot attached to REAPER and more like a programmable music-production layer where:

**Natural Language + Current Project + Recorded Audio/MIDI → Musical and Sonic Understanding → Production Decisions → Deterministic REAPER Actions**

---

# 1. Product Principles

## 1.1 REAPER is the execution engine

REAPER owns:

- project timeline
- audio playback
- recording
- tracks
- media items
- takes
- MIDI
- plugins
- routing
- automation
- transport
- rendering

The AI system sits above REAPER.

## 1.2 The LLM must not directly control raw REAPER APIs

Never design the normal runtime path as:

```text
User
→ LLM
→ generated arbitrary C++
→ compile
→ immediately execute inside REAPER
```

The same ban applies to arbitrary generated JSFX, Faust, or other executable DSP source as the primary LLM output.

Instead use:

```text
User Intent
→ Agent Plan
→ High-Level Production IR
→ Deterministic Command IR
→ Validation
→ C++ REAPER Executor
→ State Verification
```

Custom effects add one more deterministic IR, not a compiler escape hatch:

```text
Sound Intent
→ DSP Intent
→ DSP Graph / DSP IR
→ Validation
→ Effect Backend / Compiler
→ JSFX (first) or later native / VST3 / CLAP
→ REAPER Command IR
→ C++ Executor
```

## 1.3 REAPER state is the source of truth

The LLM must never rely on memory alone for project state.

Before modifying important objects, the system must be able to inspect:

- current tracks
- items
- MIDI
- FX
- routing
- automation
- markers / regions
- tempo / time signature
- selected objects
- transport
- project length
- logical song sections

## 1.4 Audio understanding is a first-class subsystem

Audio analysis is not an optional future extra.

The system should eventually understand user-recorded material well enough to support workflows such as:

- selected audio / MIDI → N matching instrument parts (drums, bass, keys, complementary layer, …)
- selected audio / MIDI → full arrangement sketch
- vocal / humming → melody + chords + harmony parts
- reference audio → arrangement / mix characteristics
- existing mix → mix diagnosis
- existing FX chain → effect / space / timbre diagnosis
- recorded source tone → custom distortion / saturation design
- rendered master → mastering verification

The source is whatever the user selected. Guitar is a common example, not a product constraint.

## 1.5 Musical intent must remain higher-level than DAW operations

Examples:

```text
IncreaseSectionEnergy
ReduceMasking
MoveInstrumentBackward
MakeDreamier
CreateTelephoneEffect
AddTransition
SimplifyBassline
CreateDrumAccompaniment
MasterForStreaming
```

These should compile into lower-level deterministic operations.

Natural-language sound descriptions must not map directly to hard-coded plugin parameters.

Wrong:

```text
"Make this guitar more distant"
→ set Valhalla decay = 6.0
```

Right:

```text
"Make this guitar more distant"
→ MoveInstrumentBackward { target: guitar, amount: 0.6 }
→ Effect Planner chooses among level / EQ / reverb send / pre-delay / stereo / available FX
→ Plugin / FX Chain Plan + Automation Plan
→ REAPER Command IR
→ C++ Executor
```

## 1.6 Every meaningful AI change should be inspectable and reversible

Support:

- plan
- execute
- verify
- undo
- redo
- history
- variations
- snapshots / versions (Phase 21 complete; mix-level restore, not Git)

## 1.7 Personal-use-first

This repository is **PERSONAL-USE-FIRST**.

The primary near-term goal is to build a highly capable personal AI music-production system on top of REAPER as early as possible.

That does **not** mean building a proprietary LLM agent runtime first. For personal use, external high-capability agents (Codex, Hermes, and similar MCP clients) should initially provide:

- conversation
- LLM reasoning
- agent loop
- tool selection
- model access

This repository should own:

- deterministic REAPER control
- Project State / Project Snapshot
- MIDI / music understanding
- audio analysis
- production operations
- FX / automation
- validation
- transactions / undo
- verification

Do not bind the core architecture to MCP or to any single LLM provider.

## 1.8 Priority chain

Work toward personal usefulness in this order:

```text
CONTROL
→ UNDERSTAND
→ CONNECT
→ CLOSE          (CB-00–CB-04; before Phase 19)
→ ADVISE
→ ACT
→ VERIFY
→ PRODUCE
→ EXTEND DSP
```

Meaning:

- **CONTROL** — deterministic REAPER mutation (Phases 0–16)
- **UNDERSTAND** — canonical Project Snapshot / Context (Phase 17)
- **CONNECT** — thin MCP adapter over the existing backend (Phase 18)
- **CLOSE** — capability parity + generative MIDI + authoring + target resolver + macros (CB-00–CB-04). Phase 19 does not start until this vocabulary works in Hermes.
- **ADVISE** — read-only personal AI advisor via external agents (Phase 19)
- **ACT** — explicit Apply of a production plan (Phase 20)
- **VERIFY** — before/after snapshot comparison and undo (Phases 20–21)
- **PRODUCE** — render, mix analysis, mastering (Phases 22–23)
- **EXTEND DSP** — DSP Graph, generated JSFX, audio-reactive effects (Phases 24–26)

## 1.9 One execution architecture

MCP is a **thin adapter** over the existing backend. It must not create a second REAPER execution architecture.

MCP tools and any future custom API-based LLM agent must reuse the same path:

```text
Production IR
→ Command IR
→ Validator
→ Executor
→ REAPER C++ Extension
```

The in-repo `agent/` package (Phase 7 / 12) is a Production IR compiler and local chat loop. Keep it. Do not grow it into a competing high-capability agent runtime before MCP exists. If a custom GPT / Claude / other API agent is added later, it must call the same Production / Project services as the MCP adapter.

---

# 2. Target Architecture

The production stack below is owned by this repository. The "Conversational Agent" box may be an **external** MCP client (Codex / Hermes / similar) or the in-repo Production IR compiler. It must not become a second REAPER execution path.

```text
┌────────────────────────────────────────────────────────────┐
│                         FRONTEND                           │
│                                                            │
│ Chat / Command Input                                       │
│ Project Context                                            │
│ Track / Section Selection                                  │
│ Waveform / Analysis                                        │
│ Agent Plan                                                 │
│ Execute / Undo / Redo                                      │
│ Variations                                                 │
│ Mix / FX / Master Suggestions                              │
└────────────────────────────┬───────────────────────────────┘
                             │
                             ▼
┌────────────────────────────────────────────────────────────┐
│                  CONVERSATIONAL AGENT                      │
│                                                            │
│ Intent Understanding                                       │
│ Context Resolution                                         │
│ Planning                                                   │
│ Tool Selection                                             │
│ Transaction Scope                                          │
└────────────────────────────┬───────────────────────────────┘
                             │
             ┌───────────────┼─────────────────┐
             ▼               ▼                 ▼
┌────────────────┐  ┌─────────────────┐  ┌─────────────────┐
│ Project State  │  │ Audio / MIR     │  │ Conversation    │
│ Understanding  │  │ Understanding   │  │ Context         │
└───────┬────────┘  └────────┬────────┘  └────────┬────────┘
        │                    │                    │
        └────────────────────┴────────────┬───────┘
                                         ▼
┌────────────────────────────────────────────────────────────┐
│                 PRODUCTION PLANNING LAYER                  │
│                                                            │
│ Composition                                                │
│ Arrangement                                                │
│ Accompaniment                                              │
│ Sound Design / Effects                                     │
│ Mixing                                                     │
│ Mastering                                                  │
│ Transformations                                            │
└────────────────────────────┬───────────────────────────────┘
                             │
                             ▼
┌────────────────────────────────────────────────────────────┐
│               HIGH-LEVEL PRODUCTION IR                     │
│                                                            │
│ CreateSection                                              │
│ CreateChordProgression                                     │
│ CreateDrumAccompaniment                                    │
│ GenerateBassline                                           │
│ IncreaseSectionEnergy                                      │
│ ReduceMasking                                              │
│ MoveInstrumentBackward                                     │
│ MakeDreamier                                               │
│ CreateTelephoneEffect                                      │
│ SynthesizeCustomEffect                                     │
│ MasterForStreaming                                         │
└────────────────────────────┬───────────────────────────────┘
                             │
                             ▼
┌────────────────────────────────────────────────────────────┐
│                    COMMAND COMPILER                        │
│                                                            │
│ High-level intent → deterministic REAPER commands          │
└────────────────────────────┬───────────────────────────────┘
                             │
                             ▼
┌────────────────────────────────────────────────────────────┐
│                  REAPER COMMAND IR                         │
│                                                            │
│ CreateTrack                                                │
│ CreateMidiItem                                             │
│ InsertMidiNotes                                            │
│ InsertFX                                                   │
│ SetFXParameter                                             │
│ CreateSend                                                 │
│ CreateAutomation                                           │
│ CreateRegion                                               │
│ Render                                                     │
└────────────────────────────┬───────────────────────────────┘
                             │
                             ▼
┌────────────────────────────────────────────────────────────┐
│                    C++ REAPER CORE                         │
│                                                            │
│ Validation                                                 │
│ Stable IDs                                                 │
│ Transactions                                               │
│ Main-thread Execution                                      │
│ Undo Integration                                           │
│ State Inspection                                           │
│ Structured Results                                         │
└────────────────────────────┬───────────────────────────────┘
                             │
                             ▼
                         ┌────────┐
                         │ REAPER │
                         └───┬────┘
                             │
                             ▼
                       Render / State
                             │
                             ▼
                    Audio / State Analysis
                             │
                             └──────────────► Agent
```

Personal-use-first near-term runtime (external reasoning, owned execution):

```text
Codex / Hermes / similar agent
        ↓
       MCP          ← thin adapter only (Phase 18)
        ↓
Production / Project Services
        ↓
Production IR / Command IR
        ↓
C++ REAPER Extension
        ↓
REAPER
```

A custom GPT / Claude / etc. API-based agent may be added later. If added, it must reuse the same backend:

```text
Custom Agent
      ↓
Production / Project Services
      ↑
MCP Adapter
```

MCP and a future custom agent are two clients of the same services. Neither may talk to raw REAPER APIs, emit executable C++ / JSFX, or skip Validator → Executor.

---

# 3. Major Subsystems

## 3.1 REAPER Control Engine

Primary language: C++

Responsibilities:

- REAPER extension integration
- project access
- track access
- item / take access
- MIDI access
- FX manipulation
- routing
- automation
- transport
- markers / regions
- rendering
- undo integration
- transaction execution
- safe command dispatch
- stable object references
- state inspection

The C++ layer should remain deterministic and should not contain LLM reasoning.

---

## 3.2 Project Understanding Engine

Produces a canonical structured representation of the current REAPER project.

Example responsibilities:

- project tempo / meter
- track list
- track names and IDs
- item positions
- MIDI notes
- FX chains
- FX order
- enabled / bypassed FX
- FX parameters and current values
- FX automation
- routing
- sends / buses
- automation
- selected tracks / items
- regions / markers
- project duration
- transport state
- logical sections

Example:

```json
{
  "project": {
    "tempo": 92,
    "timeSignature": "4/4"
  },
  "tracks": [
    {
      "id": "track_1a2b",
      "name": "Guitar",
      "items": [],
      "fx": [
        {
          "id": "fx_3c4d",
          "index": 0,
          "pluginId": "plugin_reaeq",
          "name": "ReaEQ",
          "enabled": true,
          "parameters": [
            {
              "id": "param_gain_band2",
              "name": "Gain",
              "value": -2.5
            }
          ]
        }
      ],
      "sends": []
    }
  ],
  "sections": [
    {
      "id": "section_chorus_1",
      "type": "chorus",
      "startBar": 33,
      "lengthBars": 16
    }
  ]
}
```

The first inspector milestone may return only tracks. FX chain, parameter, send, and automation export are required before sound-design execution, not before the first create-track slice.

Phase 17 must reuse this inspector and the existing analysis / plugin / section / FX / transaction modules rather than inventing a parallel project tree.

Prefer two representations where useful:

1. Full deterministic **ProjectSnapshot** — complete structured state for verification, diff, and restore.
2. Compact LLM-oriented **ProjectContext** — selected / section-scoped summary for external agents.

Do not send unnecessarily huge raw data (full MIDI dumps, raw audio, every FX parameter on every track) to LLM clients by default.

---

## 3.3 Plugin Registry / Capability Model

The Agent must not assume a specific third-party plugin is installed.

Long-term, the system inspects what REAPER can actually load and describes each plugin by capabilities rather than by a hard-coded brand mapping.

Conceptual object:

```text
Plugin

- stable ID
- name
- vendor
- type
- capabilities
- parameters
- presets if accessible
- supported automation
```

Example capabilities:

```text
ReaEQ
→ eq
→ filtering
→ tone shaping
→ masking reduction

Valhalla VintageVerb
→ reverb
→ space
→ depth
→ ambience

ReaDelay
→ delay
→ echo
→ rhythmic space

ReaVerbate / stock reverb
→ reverb
→ space
→ ambience
```

The Effect Planner should choose an appropriate available plugin for an intent.

If the user names a plugin ("Use Valhalla VintageVerb"), that is a planner constraint, not a raw-API escape hatch. If the plugin is missing, the system should fail clearly or fall back to another plugin with the same capability, depending on the request.

Do not attempt to catalog every plugin in the world. The registry is the set of plugins actually available in this REAPER install, plus a small capability map that can grow.

---

# 4. Source Analysis Engine

This subsystem converts a selected source into structured musical context.

There are two input paths. They must fill the **same** result schema. Downstream planners must not care whether the source was audio or MIDI.

```text
Selected Item / Track
     │
     ├── MIDI take
     │      → read note / CC events (no render, no pitch tracking)
     │      → onsets, velocity contour, IOI / density, pitch classes
     │      → beat grid from the REAPER tempo map (high confidence)
     │
     └── Audio take
            → access / render
            → MIR: tempo, beat, onset, dynamics, later pitch / harmony
```

Prefer the MIDI path when the selection is MIDI. Do not bounce MIDI to audio in order to "analyze" it. Audio MIR is for recorded or imported audio, and for cases where the useful signal is not in the MIDI events (tone, space, mix).

It may initially be implemented outside C++ if Python provides faster access to MIR / ML tooling. MIDI event analysis can live next to the existing C++ MIDI inspector.

Potential analysis modules:

```text
TempoDetector          (audio; MIDI uses project tempo map)
BeatTracker            (audio; MIDI uses TimeMap + note grid)
DownbeatTracker
OnsetDetector          (audio) / note-start onsets (MIDI)
PitchTracker           (audio) / note pitches (MIDI)
KeyDetector
ChordDetector
LoudnessAnalyzer       (audio)
DynamicsAnalyzer       (audio envelope / MIDI velocity)
SpectralAnalyzer       (audio only)
GrooveAnalyzer
TimbreAnalyzer         (audio only)
PhraseDetector
SectionDetector
StereoAnalyzer         (audio only)
PhaseAnalyzer          (audio only)
EmbeddingExtractor     (audio)
```

Canonical result concept:

```text
SourceAnalysisResult

- sourceKind          audio | midi
- estimated BPM
- meter
- beats
- downbeats
- onsets
- pitch / notes       (MIDI: exact events; audio: estimated, with confidence)
- key
- chord events
- phrase boundaries
- section boundaries
- dynamics
- spectral profile    (audio only; omit or null for MIDI)
- groove profile
- stereo profile      (audio only)
- confidence values
```

All analysis results should include confidence where appropriate.

Do not silently present uncertain analysis as fact. MIDI note times and pitches should be marked high-confidence. Audio pitch / BPM estimates must not.

---

# 5. Reference-Aware Generation

A major long-term capability is generating new material from existing recorded or MIDI material.

The source is the user's selection, not a hard-coded instrument. A guitar take, a vocal, a piano loop, a hummed melody, or a reference mix are all valid inputs.

The product shape is:

```text
Selected Source
→ Musical / rhythmic / harmonic analysis
→ Requested roles (1..N)
→ Role planners
→ MIDI / audio parts in REAPER
```

Examples of the same pipeline:

```text
"Make drums that fit this."
"Add a simple bass that follows this but stays out of the way."
"Give me drums and bass for this loop."
"Add pads and a counter melody under this vocal."
```

Do not implement a separate guitar-drums engine and a separate guitar-bass engine. One accompaniment planner chooses roles; each role has a generator that reads the same reference analysis.

## 5.1 Source → Groove-Fit Parts

First roles to ship are groove-led (drums / percussion), because they can start from tempo, onsets, accents, and dynamics without requiring reliable pitch.

Pipeline:

```text
Selected Item / Track
→ Classify source (MIDI events vs audio)
→ MIDI: notes → onsets / velocity / grid
   Audio: render → tempo / beat / onset / dynamics
→ Groove / phrase profile
→ Accompaniment Planner { roles }
→ Role Pattern(s)
→ MIDI
→ REAPER
```

Generated groove parts should be able to react to:

- attack / onset pattern of the source
- rhythmic density
- accents
- phrase endings
- dynamic contour
- section energy
- swing / timing feel

## 5.2 Source → Pitch-Aware Parts

Later roles (bass, keys, harmony, complementary melody) also consume:

- pitch / chords
- harmonic rhythm
- groove
- accents
- phrase boundaries

A bass (or other harmonic part) should be able to:

- follow roots or implied harmony
- lock with the source groove
- lock with kick when drums exist
- create counter-rhythm
- leave space
- vary by section

## 5.3 Vocal / Hum → Harmony

Pipeline:

```text
Recorded Vocal / Hum
→ Pitch Tracking
→ Note Segmentation
→ Key Estimation
→ Melody Representation
→ Harmonization
→ Chord Progression
→ MIDI / Instrument Tracks
```

This is the same reference-aware path with a vocal-like source and harmony-oriented roles.

## 5.4 Existing Arrangement → New Parts

Example:

```text
"Add a complementary guitar that sits with the current one."
"Add a second layer that only plays in the chorus."
```

The system should inspect both project state and musical content before generating.

---

# 6. Music Representation

Create explicit musical domain objects.

## Note

```text
pitch
velocity
start
duration
channel
articulation
```

## Chord

```text
root
quality
extensions
inversion
voicing
```

## Scale / Key

```text
root
mode
pitch classes
```

## Rhythm Pattern

```text
grid
events
velocity
swing
probability
microtiming
```

## Phrase

```text
start
length
motif
energy
variation source
```

## Section

```text
id
type
start
length
energy
harmony
instrumentation
```

---

# 7. Musical Timeline

The system should support:

- seconds
- beats
- bars
- PPQ
- REAPER project time

Music-oriented commands should use musical positions whenever possible.

Example:

```json
{
  "bar": 17,
  "beat": 1,
  "tick": 0
}
```

The engine performs conversion.

---

# 8. High-Level Production IR

The Agent should prefer high-level structured operations.

## Composition

```text
CreateChordProgression
CreateMelody
CreateBassline
CreateDrumPattern
CreateArpeggio
HarmonizeMelody
GenerateVariation
```

## Arrangement

```text
CreateSection
DuplicateSection
TransformSection
IncreaseSectionEnergy
DecreaseSectionEnergy
AddTransition
CreateBuildUp
CreateDrop
SimplifyArrangement
AddLayer
RemoveLayer
```

## Accompaniment

```text
CreateAccompaniment
CreateDrumAccompaniment
CreateBassAccompaniment
CreateHarmonyAccompaniment
CreateCounterMelody
FollowReferenceGroove
```

`CreateAccompaniment` takes a reference (selected items / tracks) and a list of roles to realize, for example `{ roles: [drums, bass] }`. Role-specific operations remain valid specializations of the same planner.

## Mixing

Mix-balance and relative placement. These intents may also be emitted by Sound Design; they still compile through the same Command IR.

```text
BalanceTracks
ReduceMasking
AdjustEQ
ControlDynamics
CompressTrack
SetPan
AdjustStereoWidth
MoveInstrumentForward
MoveInstrumentBackward
IncreaseWarmth
IncreaseClarity
ReduceHarshness
CreateBus
CreateSend
SidechainCompress
AutomateVolume
AutomateFX
GlueBus
```

## Sound Design / Effects

Creative timbre, space, FX-chain construction, and effect automation. Natural language lands here as structured intent, not as plugin-parameter dumps.

```text
MakeDarker
MakeBrighter
MakeWarmer
MakeColder
MakeDreamier
MakeLoFi
AddMovement
AddTexture
MoveForward
MoveBackward
IncreaseReverb
IncreaseDistortion
IncreaseWidth
ReduceHarshness
SoftenTransients
CreateTelephoneEffect
CreateUnderwaterEffect
CreateReverseReverb
CreateBuildUpEffect
SetNamedPluginConstraint
CopyFxChain
SynthesizeCustomEffect
SetEffectMacro
SaveGeneratedEffect
VaryGeneratedEffect
```

## Mastering

```text
AnalyzeMaster
BalanceSpectrum
ControlLowEnd
ControlDynamics
IncreaseLoudness
LimitTruePeak
AdjustStereoImage
MasterForStreaming
CreateDynamicMaster
CreateLoudMaster
```

These operations compile into deterministic lower-level commands.

---

# 9. Mixing Engine

Mixing should not be treated as a collection of fixed plugin recipes.

The Mixing Engine should combine:

```text
Current Project State
+
Audio Analysis
+
User Intent
+
Production Context
```

Example:

```text
"The guitar is too forward. Make the vocal clearer."
```

Possible interpretation:

```text
MoveInstrumentBackward(guitar)
IncreaseClarity(vocal)
```

The Mixing Engine can then decide whether to use:

- level
- EQ
- compression
- saturation
- reverb
- delay
- stereo positioning
- automation
- arrangement changes

A mix problem may sometimes be better solved at the arrangement level.

Example:

```text
Kick/Bass conflict
→ EQ solution
or
→ sidechain solution
or
→ octave / note-duration change
or
→ rhythmic arrangement change
```

The architecture must allow cross-layer solutions.

Sound-design requests are not Mixing Engine recipes with different adjectives.

- Mixing owns balance, masking, buses, relative level, and "this is too loud / too forward in the mix."
- Sound Design owns timbre, space, FX-chain construction, named-plugin constraints, creative effects, and (later) custom DSP synthesis.
- Shared intents such as `MoveInstrumentBackward` or `IncreaseWidth` may be produced by either engine.
- A single compilation path turns those intents into Plugin / FX Chain / Automation plans, and later into DSP graphs when no installed plugin is sufficient.
- Do not maintain two independent hard-coded plugin-parameter tables for the same intent.

---

# 10. Sound Design / Effects Engine

Sound design and effects control are a first-class production domain, equal to composition, arrangement, mixing, and mastering.

The user should be able to say things like:

```text
"Make this guitar more dreamy and washed out."
"Push the guitar farther back."
"Make the vocal sound like it's coming through a telephone."
"Add distortion, chorus, delay, then reverb to this guitar."
"Use Valhalla VintageVerb and set the decay to around 6 seconds."
"Increase the reverb gradually during the last 4 bars before the chorus."
"Only add delay to the last word of the vocal phrase."
"Make the guitar slowly become more broken and unstable during the bridge."
"Copy the effect chain from Guitar 1 to Guitar 2, but add slightly more distortion."
"Make this sound darker / warmer / wider / more distant / more lo-fi."
"Create an effect where every guitar attack slightly bends downward in pitch and the delay slowly melts away like damaged tape."
"Make a reverb whose decay becomes shorter when the input gets louder."
"Create a broken cassette effect with irregular wow/flutter, saturation, dropouts, and filtered noise."
"Whenever the kick hits, make the guitar temporarily sound underwater."
"Design a custom distortion specifically for this recorded guitar tone."
```

## 10.1 Compilation path

Natural-language FX talk must not jump to raw plugin knobs, and it must not jump to generated C++ or generated JSFX source.

There are two long-term realization paths after the same Sound Intent:

```text
Sound Intent
     │
     ├── Existing Effect Path
     │      ↓
     │   Plugin Registry
     │      ↓
     │   VST / VST3 / CLAP / JSFX already installed
     │      ↓
     │   FX Chain Plan + Automation Plan
     │
     └── Custom Effect Synthesis Path
            ↓
         DSP Intent
            ↓
         DSP Graph / DSP IR
            ↓
         Validation
            ↓
         Effect Backend / Compiler
            ↓
         JSFX initially
            ↓
         Native DSP / VST3 / CLAP later
            ↓
         insert into REAPER
```

The Effect Planner chooses the path. Prefer an installed plugin when capability + quality are enough. Synthesize a custom effect when the user asks to create a new effect, when no installed plugin matches, or when the behavior is audio-reactive / unique.

Both paths still end in REAPER Command IR. The LLM never ships executable DSP.

The existing-plugin specialization remains:

```text
Natural Language
→ Sound / Effect Intent
→ Effect Planner
→ Plugin / FX Chain Plan
→ Automation Plan
→ REAPER Command IR
→ C++ Executor
```

This is a specialization of the global pipeline:

```text
User Intent
→ Agent Plan
→ High-Level Production IR
→ Command Compiler
→ Deterministic Command IR
→ Validation
→ C++ REAPER Executor
→ State Verification
```

The Effect Planner is the compiler for sound-design Production IR. It is not allowed to emit arbitrary REAPER API names or generated C++.

Example:

```text
"Make the guitar more distant"

→ MoveInstrumentBackward {
    target: guitar,
    amount: 0.6
  }

→ Effect Planner inspects:
    current guitar FX
    sends
    available plugins
    audio / mix context if needed

→ may adjust some combination of:
    track level
    EQ / high-frequency content
    reverb send
    pre-delay
    stereo position
    other available spatial effects
```

An explicit chain request is still compiled, not executed as a string of API calls:

```text
"Add distortion, chorus, delay, then reverb to this guitar."

→ FX Chain Plan:
    insert distortion-capable plugin
    insert chorus-capable plugin
    insert delay-capable plugin
    insert reverb-capable plugin
    preserve order

→ Command IR:
    InsertFX / ReorderFX / SetFXParameter / ...
```

A named-plugin request is a constraint on the planner:

```text
"Use Valhalla VintageVerb and set the decay to around 6 seconds."

→ SetNamedPluginConstraint { plugin: Valhalla VintageVerb }
→ IncreaseReverb or SetReverbDecay { approxSeconds: 6 }
→ if the plugin is installed: insert or reuse it, set the decay-related parameter
→ if not: structured error or capability fallback, never a guessed hidden mapping
```

## 10.2 Sound / Effect Intent

High-level sonic operations. Amounts should be structured (normalized or musical), not plugin-native units, until the planner binds a real parameter.

```text
MakeDarker
MakeBrighter
MakeWarmer
MakeColder
MakeDreamier
MakeLoFi
AddMovement
AddTexture
MoveForward
MoveBackward
IncreaseReverb
IncreaseDistortion
IncreaseWidth
ReduceHarshness
SoftenTransients
CreateTelephoneEffect
CreateUnderwaterEffect
CreateReverseReverb
CreateBuildUpEffect
```

## 10.3 Effect Planner outputs

Before Command IR, the planner should produce inspectable artifacts:

```text
FxChainPlan

- target track / item / take
- plugins to insert, reuse, bypass, or remove
- order
- capability used for each slot
- named-plugin constraints
- parameter intents (still high-level until bound)

AutomationPlan

- target FX or send parameters
- musical range (bars / beats / section / phrase)
- shape (linear, rising, only-in-range, hold)
- existing automation policy (replace / overlay)
```

These plans are part of the agent transaction and must be undoable as one logical change.

## 10.4 Effect automation

Natural language must support time- and section-aware FX automation, using the musical timeline and section model.

```text
"Increase reverb into the chorus."
"Make the delay feedback rise during the final two bars."
"Only use the effect in the bridge."
"Increase the reverb gradually during the last 4 bars before the chorus."
"Only add delay to the last word of the vocal phrase."
```

Phrase-local requests depend on audio / MIR (onset, phrase boundary, vocal segmentation) plus item or envelope targeting. Until that analysis exists, the engine should not pretend it can isolate "the last word."

## 10.5 Relationship to other engines

### Composition

Composition creates musical material. Sound Design does not write notes. A compositional request may still carry a sonic character ("a dreamy pad"), which Sound Design realizes after the material exists.

### Arrangement

Arrangement owns sections, energy, and layering. Sound Design may be scoped to a section ("only in the bridge"). Arrangement energy changes may compile partly to FX automation (build-up reverb). Cross-layer solutions are allowed; the Agent must record which engine produced the intent.

### Audio Analysis

Required for:

- verifying darker / brighter / louder / more distant after a change
- locating sections and the last N bars
- phrase-local FX such as the last word of a vocal
- render → analyze → adjust of an effect result
- designing a custom distortion / saturation graph from a recorded guitar tone
- locating kick transients that should drive a guitar sidechain effect

Uncertain analysis must not be treated as fact.

### Mixing

Mixing answers "where does this sit in the mix?" Sound Design answers "what does this object sound like?" They share some Production IR types. They must not each hard-code a private plugin recipe for `MoveInstrumentBackward`.

### Mastering

Mastering operates on the mix bus / master chain with measurable delivery targets. It may use the Plugin Registry. Creative track-level sound design is not mastering.

### Project State

Always inspect current FX chains, bypass state, parameters, sends, and automation before mutating. The LLM must not assume what is on the guitar track.

### REAPER Command IR

The only execution currency. Sound intents and DSP graphs never cross the C++ boundary as source code. The executor sees `InsertFX`, `SetFXParameter`, `InstallGeneratedEffect`, `SetEffectMacro`, `CreateSend`, `AddAutomationPoint`, and similar typed commands.

---

# 11. Plugin Registry and FX Inspection

## 11.1 Registry

See also §3.3.

The registry is built from this REAPER installation, not from a global plugin encyclopedia.

Responsibilities:

- enumerate installed FX
- stable plugin IDs
- name / vendor / type
- capability tags
- parameter metadata when REAPER exposes it
- presets if accessible
- whether a parameter can be automated

The Agent selects plugins by intent + capability + optional user constraint.

## 11.2 FX state inspection

Project state must eventually include, per track / take where applicable:

- FX chain
- FX order
- enabled / bypassed
- plugin identity
- available parameters
- current parameter values
- automation on those parameters
- effect-related sends

Without this, the planner cannot copy a chain, add "slightly more distortion," or undo-verify FX restoration.

## 11.3 Copy and variation

```text
"Copy the effect chain from Guitar 1 to Guitar 2, but add slightly more distortion."
```

Pipeline:

```text
Inspect Guitar 1 FX chain
→ Clone as FxChainPlan on Guitar 2
→ IncreaseDistortion { amount: slight } on the copied chain
→ Command IR
→ Verify both chains
```

Generated custom effects are copied by cloning the DSP Graph IR and recompiling, not by assuming a vendor preset name.

---

# 12. Custom Effect Synthesis / DSP Engine

This is a Sound Design subsystem, not a Mixing feature and not a replacement for the Plugin Registry.

Mixing still balances a mix. Existing-plugin Sound Design still prefers installed VST/VST3/CLAP/JSFX. Custom Effect Synthesis is used when the user wants a **new** effect, or when installed plugins cannot express the requested behavior.

Do not implement this engine in early milestones (it is Phases 24–26). The first create-track control slice does not depend on it.

## 12.1 Layer separation

```text
Sound Intent
  High-level sonic request. Shared with the existing-plugin path.
  Example: MakeDreamier, CreateTapeInstability, ReactToKick

Effect Planner
  Chooses existing-plugin path vs custom DSP path.
  May use both: stock EQ plus a generated tape-delay.

Existing Plugin Selection
  Plugin Registry + FxChainPlan. See §11.

DSP Intent
  Why a new graph is needed, targets, analysis inputs, macro names.
  Still not executable.

DSP Graph / DSP IR
  Typed nodes, connections, modulation, sidechains, macros.
  This is the LLM-facing DSP artifact. JSON, validatable, no C++.

DSP Validation
  Deterministic. Rejects unsafe or unknown graphs before any code is emitted.

Effect Backend / Compiler
  Graph → backend source or native object.
  First backend: JSFX.
  Later: native C++ DSP, then optional VST3 / CLAP export.

REAPER Integration
  Write the compiled effect into a controlled Effects folder,
  insert it with Command IR, expose macros as automatable parameters,
  verify, undo.
```

Wrong runtime:

```text
LLM → arbitrary generated C++ or JSFX text → compile → run in REAPER
```

Right runtime:

```text
LLM → DSP Graph IR → validator → JSFX compiler → InsertGeneratedFX → inspect
```

## 12.2 Why JSFX is the preferred first backend

JSFX is a sensible **first** compilation target for this architecture:

- It is native to REAPER. No VST3/CLAP SDK, installer, or code signing is required to try a new effect.
- A generated effect is a text file. It can live under a namespaced folder such as `Effects/reaper_production_os/generated/` and be versioned next to the DSP Graph IR.
- Insertion can reuse the existing FX Command IR once the file exists (`InsertFX` / `InsertGeneratedFX`).
- Macros map naturally to JSFX sliders, which REAPER can automate.
- The same DSP Graph can later be retargeted to native C++, VST3, or CLAP without changing Sound Intent or the planner.

JSFX is not the long-term ceiling:

- EEL2 is a small language. Large convolution, heavy FFT, or highly optimized native DSP may outgrow it.
- Debugging generated JSFX is weaker than a native toolchain.
- Sidechain and multi-track control often still need REAPER routing (sends, channels) in addition to the JSFX file.
- A useful generated effect should be exportable later as a standalone plugin. That is a **backend**, not a reason to skip the DSP Graph.

The compiler, not the LLM, writes JSFX. If a backend cannot implement a node type, validation fails with a structured error.

## 12.3 Later backends

```text
DSP Graph
├── JSFX Backend          (first)
├── Native C++ DSP Backend
├── CLAP Backend          (export)
└── VST3 Backend          (export)
```

Native DSP belongs in the deterministic C++ core or a dedicated DSP library, still compiled from the same graph. VST3/CLAP export is optional productization after an effect has proven useful inside REAPER.

## 12.4 Minimal DSP Graph / DSP IR

**Status:** Phase 24 implements offline validation (`validate_dsp_graph` in `src/dsp/graph.cpp`). Phase 25 compiles validated graphs to namespaced JSFX (`src/dsp/jsfx.cpp`) and inserts via `insert_generated_fx`. Phase 26 compiles sidechain graphs and creates the required REAPER send.

A graph must be explicit enough to validate and compile without guessing.

Required:

```text
id
name
version
nodes[]
connections[]
macros[]
wetDry          (always present; default mix)
```

Node:

```text
id
type            (whitelist only: delay, lowpass, saturation, ...)
parameters      (typed, ranged)
```

Connection:

```text
from            (node id, "input", or sidechain id)
to              (node id or "output")
channel         (optional; default audio)
kind            (audio | control | sidechain)
```

Modulation / control:

```text
source          (lfo, envelope_follower, control signal, sidechain, macro)
target          (nodeId.parameter)
depth
bipolar
range
```

Sidechain:

```text
id
role            (e.g. kick_transient, vocal_sibilance)
binding         (REAPER track/send to resolve at integration time)
```

Macro:

```text
name            (Melt, Instability, Darkness, Feedback, Width, Mix)
min / max / default
mapping[]       (one or more node parameters with curve)
automatable     true
```

Example (conceptual):

```json
{
  "type": "effect_graph",
  "name": "Melting Echo",
  "nodes": [
    {
      "id": "delay_1",
      "type": "delay",
      "parameters": { "timeMs": 320, "feedback": 0.45 }
    },
    {
      "id": "pitch_mod_1",
      "type": "pitch_modulation",
      "parameters": { "depthCents": 15, "rateHz": 0.7 }
    },
    {
      "id": "filter_1",
      "type": "lowpass",
      "parameters": { "cutoffHz": 4200 }
    },
    {
      "id": "saturation_1",
      "type": "saturation",
      "parameters": { "amount": 0.25 }
    }
  ],
  "connections": [
    ["input", "delay_1"],
    ["delay_1", "pitch_mod_1"],
    ["pitch_mod_1", "filter_1"],
    ["filter_1", "saturation_1"],
    ["saturation_1", "output"]
  ],
  "macros": [
    { "name": "Melt", "mapping": ["delay_1.feedback", "pitch_mod_1.depthCents"] },
    { "name": "Instability", "mapping": ["pitch_mod_1.depthCents", "pitch_mod_1.rateHz"] },
    { "name": "Darkness", "mapping": ["filter_1.cutoffHz"] },
    { "name": "Feedback", "mapping": ["delay_1.feedback"] },
    { "name": "Mix", "mapping": ["wetDry"] }
  ]
}
```

After insert, conversation can target macros, not hidden node ids:

```text
"Increase Melt."
"Make Instability less extreme."
"Only automate Darkness during the bridge."
"Save this effect."
"Use this same effect on Guitar 2."
"Make a slightly more aggressive variation."
```

Those become `SetEffectMacro`, automation plans, graph clone + mutate, and `InsertGeneratedFX` on another track.

## 12.5 Building blocks (long-term whitelist)

### Basic DSP

gain, pan, delay, feedback, filters, EQ, saturation, waveshaping, clipping, compression, expansion, gating, limiting

### Modulation

LFO, envelope follower, random modulation, sample-and-hold, pitch modulation, amplitude modulation, frequency modulation where appropriate

### Time / space

delay, multi-tap delay, diffusion, simple reverb structures, chorus, flanger, phaser

### Analysis / control signals

amplitude envelope, transient detection, band-energy detection, pitch / frequency tracking where feasible, sidechain input

### Routing / graph features

serial chains, parallel paths, wet/dry mix, declared feedback paths, modulation routing, sidechain-controlled parameters

The first JSFX backend may implement a **subset**. Unknown `node.type` values fail validation. The LLM must not invent node types at runtime.

## 12.6 Validation rules

Reject the graph before compilation if any of the following hold.

Structure:

- unknown node type
- duplicate node ids
- connection to a missing node
- disconnected required input/output
- modulation target parameter does not exist
- macro mapping points at a missing parameter
- sidechain declared but not bindable

Safety / DSP:

- feedback is only allowed through an explicit `feedback` or delay node, never a silent cycle in the audio graph
- cycle without a delay of at least one sample is invalid
- feedback gain above a hard cap (for example 0.95) is clamped or rejected
- delay time / buffer size above a cap (for example 2 seconds) is rejected
- gain / saturation / clip drive outside node ranges is rejected
- modulation depth that would invert a cutoff or explode feedback is rejected
- number of nodes, connections, and modulation routes above caps is rejected
- estimated CPU / memory over budget is rejected or requires an explicit "heavy" flag

Runtime sandbox of generated JSFX:

- no file, network, or shell access
- no unbounded loops in generated `@sample` code beyond the compiler templates
- compiler injects wet/dry, denormal protection, and an output limiter or clip guard
- generated source is hashed and stored with the graph so undo / save can restore both

The validator is deterministic code. It is not the LLM "being careful." Phase 24 exposes it as Command IR / MCP `validate_dsp_graph`. Invalid graphs return `DSP_GRAPH_INVALID` and never emit JSFX. Phase 25 compiles a validated graph to namespaced JSFX and inserts it; Phase 26 adds sidechain pins plus a REAPER send. Command IR / MCP results still never include JSFX source text.

## 12.7 Audio analysis interaction

Custom DSP may consume analysis, it must not skip it when the request is tone-specific or event-reactive.

```text
"Design a distortion specifically for this guitar."

Selected Guitar
→ Spectral Analysis
→ Dynamic Analysis
→ Transient Analysis
→ DSP Design Intent
→ Custom Saturation / Filtering Graph
→ Generated Effect
```

```text
"Whenever the kick hits, make the guitar briefly go underwater."

Kick Sidechain
→ Envelope Follower / transient control signal
→ Modulate guitar low-pass cutoff
→ Increase reverb wet
→ Slight pitch modulation
```

```text
"Make the reverb react less strongly to sibilance."

High-frequency energy detector
→ Control signal
→ Reduce reverb send / wet
```

Kick→guitar routing may be a generated effect **plus** a REAPER send/sidechain. The DSP Graph names the sidechain; Command IR creates the routing.

## 12.8 Unknowns to investigate before implementation

These are research items, not current work:

- How newly written JSFX is discovered and inserted without restarting REAPER (`TrackFX_AddByName`, resource-path refresh).
- Practical slider / macro limits and `@serialize` preset behavior.
- Sidechain options: extra channels, sends, `gmem`, parameter modulation.
- EEL2 performance for delay + modulation + filters vs native.
- Safe hot-reload when regenerating a variation of an inserted effect.
- Project-portable paths so a generated effect travels with the `.rpp`.
- License / ownership of generated JSFX (user-owned project assets).

---

# 13. Mastering Engine

Mastering operates on the rendered mix and master chain.

Analysis should eventually include:

- integrated loudness
- short-term loudness
- true peak
- peak / RMS
- crest factor
- dynamic range
- spectral balance
- low-end balance
- high-frequency energy
- stereo width
- phase / correlation
- clipping
- potential inter-sample peaks

Example user intent:

```text
"Master this for streaming, but keep it dynamic."
```

Pipeline:

```text
Render Mix
→ Analyze
→ Build Mastering Plan
→ Execute Master Chain Changes
→ Render
→ Analyze Again
→ Compare Against Target
→ Adjust if Necessary
```

---

# 14. Render → Analyze → Adjust Feedback Loop

This is a core long-term capability.

```text
Plan
→ Execute
→ Render
→ Analyze
→ Compare with Intent
→ Adjust
→ Render Again
```

This feedback loop can support:

- section loudness contrast
- tonal balance
- low-end control
- stereo image
- dynamics
- mastering targets
- arrangement density
- effect character (darker / dreamier / more distant) after FX changes

The system must not blindly assume that a parameter change produced the intended audible result.

---

# 15. Frontend

A user-facing frontend should exist, but it is not the first implementation milestone.

Recommended evolution:

## V0 — Cursor / CLI

Use Cursor or a tiny client to send structured commands.

Goal:
prove the core control loop.

## V1 — Local Web Chat UI

Possible stack:

```text
React / TypeScript
→ local API / WebSocket
→ Agent Service
→ REAPER Core
```

Features:

- chat
- execution status
- current project summary
- plan display
- execute
- undo
- retry
- error display

## V2 — Production Assistant UI

Add:

- track context
- section context
- waveform view
- selected reference audio
- analysis results
- variations
- transaction history
- mix suggestions
- sound / FX intent and chain plan
- generated effect macros
- master analysis

## V3 — REAPER-integrated Dockable Experience

Explore a dockable or tightly integrated REAPER UI.

Do not tightly couple the core architecture to a specific frontend technology.

---

# 16. Conversational Context

The system must resolve references such as:

```text
"that guitar"
"the thing you just added"
"the second chorus"
"the part before the bridge"
"make it softer"
"undo that"
```

Store structured conversational context:

```text
lastCreatedObjects
lastModifiedObjects
activeSection
selectedReferenceTrack
lastTransaction
lastGeneratedEffect
```

Project state still remains the source of truth.

---

# 17. Stable IDs

Never rely only on mutable track indices.

Use stable logical references:

```text
track_...
item_...
take_...
fx_...
send_...
plugin_...
dsp_graph_...
generated_fx_...
macro_...
section_...
phrase_...
transaction_...
```

The implementation should use the most reliable REAPER-native identity mechanism available where possible, while keeping the Agent-facing ID layer independent.

---

# 18. Command IR

The low-level deterministic command layer should include operations such as:

```text
Ping
GetProjectState

SetTempo
SetTimeSignature

CreateTrack
DeleteTrack
RenameTrack
SetTrackVolume
SetTrackPan
SetTrackMute
SetTrackSolo

CreateMidiItem
InsertMidiNote
DeleteMidiNote
MoveMidiNote
SetMidiVelocity

CreateAudioItem
MoveItem
TrimItem
SplitItem
DuplicateItem

InsertFX
RemoveFX
EnableFX
DisableFX
ReorderFX
CopyFXChain
GetFXChain
GetFXParameters
SetFXParameter
GetInstalledPlugins
InstallGeneratedEffect
InsertGeneratedFX
SetEffectMacro
SaveGeneratedEffect

CreateSend
DeleteSend
SetSendVolume
SetSendPan

CreateAutomation
AddAutomationPoint
AutomateFXParameter

CreateMarker
CreateRegion
DeleteMarker
DeleteRegion

Play
Stop
Seek

RenderProject
RenderTrack
RenderRegion

Undo
Redo
```

---

# 19. Command Request / Response

Example request:

```json
{
  "requestId": "req_001",
  "command": {
    "type": "create_track",
    "parameters": {
      "name": "Bass"
    }
  }
}
```

Example response:

```json
{
  "requestId": "req_001",
  "success": true,
  "result": {
    "trackId": "track_a21"
  }
}
```

Error:

```json
{
  "requestId": "req_002",
  "success": false,
  "error": {
    "code": "TRACK_NOT_FOUND",
    "message": "Track does not exist."
  }
}
```

---

# 20. Transactions and Undo

A natural-language instruction may produce many low-level actions.

Example:

```text
"Create a chorus."
```

Could generate:

- region
- drums
- bass
- guitars
- MIDI
- automation
- routing

To the user, this should behave as one logical transaction.

Concept:

```text
AgentTransaction

- transactionId
- original user instruction
- plan
- commands
- results
- affected object IDs
- state before / after metadata
- status
```

Support:

```text
undo
redo
history
variations
```

later.

---

# 21. Main-Thread Execution Boundary

IPC / network threads must not arbitrarily mutate REAPER project state.

Use a safe architecture such as:

```text
IPC Thread
→ Validated Command Queue
→ REAPER-safe / Main-thread Dispatcher
→ Command Executor
```

This boundary should exist from the beginning.

---

# 22. Communication Layer

Initial recommendation:

```text
External Client / Agent
→ JSON
→ Local IPC
→ REAPER C++ Extension
```

Possible local transports:

- localhost socket
- named pipe
- local WebSocket
- local HTTP

Choose the simplest reliable implementation.

MCP is not the foundation and is not required for Phases 0–16. It is introduced in Phase 18 as a thin adapter after Project Snapshot exists.

---

# 23. MCP Strategy

MCP should be an adapter, not the foundation.

```text
Cursor
Claude
Codex
Hermes
Custom UI
MCP Client
      │
      ▼
Thin MCP Adapter
      │
      ▼
Production / Project Services
      │
      ▼
Production IR / Command IR
      │
      ▼
Validator → Executor → REAPER C++ Core
```

If a particular agent framework changes, the REAPER core should remain reusable.

## 23.1 External agent strategy (personal-use-first)

For the personal-use-first stage:

```text
Codex / Hermes / similar agent
        ↓
       MCP
        ↓
Production / Project Services
        ↓
Production IR / Command IR
        ↓
C++ REAPER Extension
        ↓
REAPER
```

External agents initially own conversation, LLM reasoning, the agent loop, tool selection, and model access.

This repository owns deterministic REAPER control, snapshot / context, MIDI and audio understanding, production operations, FX / automation, validation, transactions / undo, and verification.

A custom GPT / Claude / etc. API-based agent may be added later. If added, it must reuse the same backend:

```text
Custom Agent
      ↓
Production / Project Services
      ↑
MCP Adapter
```

Do not bind the core architecture to MCP or to any single LLM provider.

## 23.2 What MCP must not do

- Duplicate C++ REAPER control logic.
- Create a second command compiler, validator, executor, or undo stack.
- Send huge raw project dumps to the LLM when a compact ProjectContext would do.
- Mutate REAPER from advisor/read tools.
- Skip Production IR → Command IR → Validator → Executor.

MCP tools wrap existing services (`get_project_state` / snapshot, `analyze_source`, `apply_mix`, `apply_sound`, accompaniment, arrangement, undo/redo, effect automation, and CB-00 semantic wrappers such as `apply_project_settings`). They do not reimplement them. Live inventory: `docs/capability-matrix.md`.

---

# 24. Suggested Repository Structure

```text
reaper-production-os/

├── PLAN.md
├── README.md
├── CMakeLists.txt
├── docs/
│   ├── architecture.md
│   ├── protocol.md
│   ├── command-ir.md
│   └── decisions/
│
├── src/
│   ├── extension/
│   ├── reaper/
│   ├── state/
│   ├── commands/
│   ├── executor/
│   ├── transactions/
│   ├── timeline/
│   ├── protocol/
│   └── utility/
│
├── agent/
│   ├── planner/
│   ├── context/
│   ├── schemas/
│   ├── tools/
│   └── prompts/
│
├── audio_analysis/
│   ├── io/
│   ├── tempo/
│   ├── beat/
│   ├── onset/
│   ├── pitch/
│   ├── harmony/
│   ├── dynamics/
│   ├── spectral/
│   ├── groove/
│   ├── structure/
│   └── embeddings/
│
├── music/
│   ├── theory/
│   ├── rhythm/
│   ├── harmony/
│   ├── melody/
│   └── representation/
│
├── production/
│   ├── composition/
│   ├── arrangement/
│   ├── accompaniment/
│   ├── sound_design/
│   ├── mixing/
│   └── mastering/
│
├── plugins/
│   ├── registry/
│   └── capabilities/
│
├── dsp/
│   ├── graph/
│   ├── validation/
│   ├── compiler/
│   └── backends/
│       ├── jsfx/
│       ├── native/
│       ├── clap/
│       └── vst3/
│
├── frontend/
│   └── app/
│
├── mcp/                      # Phase 18 thin adapter only; no C++ REAPER logic
│
├── tests/
│   ├── unit/
│   ├── integration/
│   ├── e2e/
│   └── fixtures/
│
└── examples/
```

This is a target architecture, not an instruction to create every directory immediately.

Phase 17 snapshot/context belongs with existing `src/state/` plus analysis/production modules, not a second project tree. Phase 18 `mcp/` must call Production / Project services; it must not contain a parallel executor.

---

# 25. Technology Boundaries

Recommended responsibility split:

## C++

Use for:

- REAPER integration
- deterministic project manipulation
- command execution
- project state inspection
- MIDI editing
- FX / routing / automation control
- transactions
- rendering hooks
- performance-sensitive code
- later: native DSP backend compiled from DSP Graph IR

## Python

Potentially use for:

- MIR
- audio analysis
- ML inference
- prototyping generation algorithms
- model integrations
- plugin capability mapping prototypes
- JSFX text emission from a validated DSP Graph (compiler, not LLM output)

## TypeScript

Potentially use for:

- frontend
- local agent service
- thin MCP adapter (Phase 18)
- protocol clients
- orchestration where appropriate

Do not force all subsystems into one language.

---

# 26. Safety and Validation

Never permit the normal agent runtime to execute:

- arbitrary shell commands
- arbitrary generated C++
- arbitrary generated JSFX / DSP source as the LLM output
- arbitrary pointer access
- arbitrary unregistered REAPER API calls

Only registered validated commands should cross the execution boundary.

Validate:

- required fields
- object IDs
- numeric ranges
- time positions
- track existence
- item existence
- plugin existence
- plugin capability match
- plugin parameter ranges
- FX chain order
- DSP graph structure, node whitelist, cycles, feedback caps, gain ranges
- generated-effect sandbox (no file/network/shell in compiled JSFX)
- transaction boundaries

---

# 27. Observability

Log:

```text
timestamp
requestId
user instruction
agent plan
sound / effect intent
fx chain plan
automation plan
dsp graph id
effect backend
macro values
chosen plugin IDs
command
parameters
validation result
execution result
affected object IDs
transactionId
error
```

The system should be debuggable without guessing what the LLM attempted.

---

# 28. Testing Strategy

## Unit Tests

- timeline conversion
- music theory
- command parsing
- schema validation
- chord generation
- rhythm generation
- transformation logic
- effect-intent compilation
- plugin capability matching
- DSP graph validation
- JSFX compiler fixtures

## REAPER Integration Tests

- create track
- rename track
- delete track
- create MIDI item
- insert MIDI
- regions
- FX
- FX parameter read / write
- copy FX chain
- generated JSFX insert (future)
- routing
- automation
- undo

## End-to-End Tests

```text
External Request
→ IPC
→ C++ Extension
→ REAPER Mutation
→ Project Inspection
→ Verified Response
```

## Audio / MIDI Analysis Tests

Use known fixtures with expected:

- BPM
- beats
- onsets
- pitch
- chord / key
- loudness (audio)
- velocity contour (MIDI)

Track confidence and tolerance, not just exact equality.

MIDI fixtures should assert exact note-derived onsets and pitches (high confidence), not MIR tolerance.

---

# 29. Development Phases

**Status as of version 0.18.0 C++ / MCP 0.31.0 (PERSONAL-USE-FIRST):**

| Phase | Name | Status |
| --- | --- | --- |
| 0–16 | Extension through Effect Automation | **complete** — do not modify or rewrite |
| Checkpoint | Freeze Phase 0–16 | **complete** — `docs/architecture.md`, `docs/debt.md` |
| 17 | Project Snapshot / Context Engine | **complete** (0.16.0) |
| 18 | Thin MCP Adapter + Linux Hermes remote | **complete** (0.16.0) |
| CB-00 | Capability Parity & Production Surface Audit | **complete** (0.16.0) — `docs/capability-matrix.md` |
| CB-01 | Generative MIDI Composition | **complete** (0.17.0) |
| CB-02 | Project Authoring Basics | **complete** (0.18.0) |
| CB-03 | Target & Musical Context Resolver | **complete** (MCP 0.19.0; C++ 0.18.0) |
| CB-04 | Production Macro Layer | **complete** (MCP 0.20.0; C++ 0.18.0) |
| 19 | Personal AI Advisor | **complete** (MCP 0.21.0; C++ 0.18.0) |
| 20 | Advice → Apply → Verify → Undo | **complete** (MCP 0.22.0; C++ 0.18.0) |
| 21 | Snapshot History / Version Comparison | **complete** (MCP 0.23.0; C++ 0.18.0) |
| Checkpoint | Architecture + first audible melody | **complete** — `docs/first-sound.md` |
| 22 | Render + Mix Analysis | **complete** (MCP 0.25.0; C++ 0.18.0) |
| 23 | Mastering MVP | **complete** (MCP 0.26.0; C++ 0.18.0) |
| 24 | DSP Graph IR + Validation | **complete** (MCP 0.27.0; C++ 0.18.0) |
| 25 | JSFX Custom Effect Synthesis | **complete** (MCP 0.28.0; C++ 0.18.0) |
| 26 | Audio-Reactive Generated Effects | **complete** (MCP 0.29.0; C++ 0.18.0) |
| 27 | Natural Language Production Workflows | **complete** (MCP 0.30.0; C++ 0.18.0) |
| 28 | Reliability / Personal Production OS 1.0 | **complete** (MCP 0.31.0; C++ 0.18.0) |

CB-00–CB-04 are capability-closure work, not a renumbering of Phases 0–18. Completed phases keep their numbers and history.

Near-term priority chain:

```text
CONTROL → UNDERSTAND → CONNECT → CLOSE (CB-00–CB-04) → ADVISE → ACT → VERIFY → PRODUCE → EXTEND DSP
```

Roadmap revision: the former Phase 19 (Conversational Production OS) is not deleted. It is split across Phases 17–21. Custom DSP is deferred until personal control, understanding, connection, advice, apply, and verify exist. Do not build a proprietary LLM agent runtime before that path exists.

Old → new phase mapping:

| Old | New |
| --- | --- |
| Phase 16 Effect Automation | Phase 16 (**complete** in 0.15.0) |
| Phase 17 Render + Mix Analysis | Phase 22 |
| Phase 18 Mastering MVP | Phase 23 |
| Phase 19 Conversational Production OS | split into Phases 17–21 (not deleted) |
| Phase 20 DSP Graph IR + Validation | Phase 24 |
| Phase 21 JSFX Custom Effect Synthesis MVP | Phase 25 |
| Phase 22 Audio-Reactive Generated Effects | Phase 26 |
| (not a numbered phase) MCP / additional adapters at the end of the old priority list | Phase 18 Thin MCP Adapter |
| — | Phase 17 Project Snapshot / Context Engine (new) |
| — | Phase 19 Personal AI Advisor (new; from old Phase 19 read-only work) |
| — | Phase 20 Advice → Apply → Verify → Undo (new; from old Phase 19 mutations) |
| — | Phase 21 Snapshot History / Version Comparison (new; from old Phase 19 version examples) |
| — | Architectural Checkpoint after Phase 16 (new, not a product phase) |

---

## Phase 0 — Extension Bootstrap

Goal:

```text
REAPER loads the custom C++ extension reliably.
```

Tasks:

- repository initialization
- CMake
- extension entry point
- logging
- local debug workflow
- documentation

Acceptance:

```text
REAPER launches
→ extension loads
→ log confirms load
```

---

## Phase 1 — Deterministic REAPER Control

Implement:

```text
ping
get_project_info
get_tracks
create_track
rename_track
delete_track
set_track_volume
set_track_pan
play
stop
undo
redo
```

No LLM yet.

---

## Phase 2 — External Command Pipeline

Build:

```text
External Client
→ JSON
→ IPC
→ Command Parser
→ Validator
→ Main-thread Dispatcher
→ Executor
→ Structured Result
```

First vertical slice:

```json
{
  "type": "create_track",
  "name": "AI Test Track"
}
```

Must create a real track in a running REAPER project.

---

## Phase 3 — Project Inspector

Implement canonical project-state export.

Start with:

- tempo
- meter
- tracks
- track state
- items
- markers
- regions

Then expand:

- MIDI
- FX chains, order, bypass, parameters
- routing / effect sends
- automation
- selection
- installed-plugin enumeration (full capability registry can wait for the Sound Design phases)

---

## Phase 4 — MIDI + Musical Timeline

Implement:

```text
create_midi_item
insert_midi_note
get_midi_notes
delete_midi_note
move_midi_note
set_velocity
```

Create reliable:

```text
bar ↔ beat ↔ PPQ ↔ seconds
```

conversion.

Acceptance:

```text
Create a 4-bar MIDI item
→ insert a known chord
→ inspect notes
→ verify positions
```

---

## Phase 5 — Sections + Transactions

Implement:

- regions as initial section representation
- logical section IDs
- transactions
- undo grouping
- command history

Acceptance:

```text
One high-level operation
→ multiple REAPER edits
→ one logical undo
```

---

## Phase 6 — Basic Music Engine

Implement:

- Note
- Scale
- Key
- Chord
- Voicing
- Rhythm
- Phrase
- Section

First generation:

```text
CreateChordProgression
```

Acceptance:

```text
Create an 8-bar D-major I–V–vi–IV progression
→ playable MIDI in REAPER
```

---

## Phase 7 — First Natural-Language Layer

Connect an LLM only after deterministic command execution is reliable.

Initial supported conversation:

```text
"Set tempo to 92."
"Create a piano track."
"Create an 8-bar D major chord progression."
"Make it quieter."
"Undo that."
```

The LLM outputs structured production / command requests, not raw code.

---

## Phase 8 — Source Analysis MVP (Audio + MIDI)

Do not attempt every MIR task at once.

The source is the currently selected item or track. It may be audio or MIDI. Guitar, vocal, piano, a loop, or a MIDI clip are all valid.

Both paths must return the same `SourceAnalysisResult` fields for the MVP:

```text
tempo / BPM
beat grid
onsets
basic dynamics
```

### Audio path

```text
audio access / render
→ tempo
→ beat
→ onset
→ dynamics (envelope / loudness contour)
```

BPM and beats are estimates. Include confidence.

### MIDI path

Do not render the MIDI item to audio.

```text
read MIDI notes (existing inspector)
→ onsets = note start times
→ dynamics = velocity contour
→ beat grid / BPM from the REAPER tempo map at that item
→ optional: note density / IOI as groove hints
```

Note times, pitches, and velocities are high-confidence facts. Project tempo is the beat grid unless analysis later opts into "implied tempo from unquantized MIDI."

Pitch / chord / key from MIDI notes can be attached when cheap, but Phase 8 acceptance does not require a harmony engine. That is Phase 10.

Acceptance:

```text
Select a recorded or imported audio item
→ analyze
→ return BPM / beat grid / onset pattern / dynamics

Select a MIDI item with a known rhythm
→ analyze
→ onsets match note starts
→ dynamics follow velocities
→ BPM / beats match the project tempo map
→ sourceKind = midi
```

Do not assume the source is a guitar. Do not bounce MIDI to audio for this milestone.

---

## Phase 9 — Source-Fit Accompaniment MVP

This is a major product milestone. Generate parts that fit a selected source, not a guitar-specific drum engine.

User (any selected audio or MIDI):

```text
"Make drums that fit this."
```

Pipeline:

```text
Selected Item / Track
→ Analyze
→ Build Reference Groove Profile
→ CreateAccompaniment { roles: [drums] }
→ Create Drum Track
→ Insert MIDI
→ Verify
```

The first shipped role may be drums, because it can be deterministic / rule-based from groove analysis alone.

The command and planner must still be role-based (`CreateAccompaniment` + role list), so later roles do not require a new architecture.

Do not require a generative music model for the first implementation.

---

## Phase 10 — Multi-Role / Pitch-Aware Parts

Expand the same planner to N requested roles, including pitch-aware ones.

Add:

- pitch / harmony analysis
- chord approximation
- additional role generators (bass first, then keys / harmony as needed)

User:

```text
"Add a simple bass that follows this but stays out of the way."
"Give me drums and bass for this."
```

Acceptance:

```text
Selected source audio or MIDI
→ analyze groove + implied harmony
→ CreateAccompaniment { roles: [drums, bass] } or { roles: [bass] }
→ insert playable MIDI parts
→ parts align to the analyzed timeline
→ one logical undo removes the generated parts
```

---

## Phase 11 — Arrangement Engine

Support:

- Intro
- Verse
- Pre-Chorus
- Chorus
- Bridge
- Outro

High-level transformations:

```text
IncreaseSectionEnergy
DecreaseSectionEnergy
AddTransition
DuplicateWithVariation
AddLayer
RemoveLayer
```

Acceptance:

```text
"Make the second chorus bigger."
```

modifies only the intended section.

---

## Phase 12 — Frontend V1

Create a simple local frontend.

Must show:

- chat
- connection state
- active REAPER project
- agent plan
- execution result
- undo
- errors

Do not build a replacement DAW.

REAPER remains the main editor.

---

## Phase 13 — Mixing Engine MVP

Start with measurable, inspectable mix operations.

Support:

```text
BalanceTracks
AdjustEQ
CompressTrack
SetPan
CreateSend
SetReverb
ReduceMasking
```

User examples:

```text
"Make the guitar quieter."
"Push this guitar backward."
"The vocal needs more clarity."
"The bass and kick are fighting."
```

The engine should inspect state and audio before applying non-trivial changes.

Do not implement the Sound Design / Effects Engine in this phase. Shared intents such as `MoveInstrumentBackward` may start as mix-level level/pan/send changes. Plugin-capability planning comes next.

---

## Phase 14 — Plugin Registry + FX Inspection MVP

Enumerate installed FX and export per-track FX state.

Must support:

```text
GetInstalledPlugins
GetFXChain
GetFXParameters
InsertFX
RemoveFX
EnableFX
DisableFX
SetFXParameter
```

Acceptance:

```text
Inspect installed plugins
→ insert a known stock FX on a track
→ get_project_state includes that FX
→ set one parameter
→ undo restores the previous FX state
```

No natural-language layer required.

---

## Phase 15 — Sound Design / Effects Engine MVP

Compile high-level sound intents into FX chain plans using the registry.

Initial intents:

```text
MakeDreamier
MoveBackward
IncreaseReverb
IncreaseDistortion
CreateTelephoneEffect
CopyFxChain
```

The planner must choose available plugins by capability. It must not map English adjectives directly to a hard-coded vendor parameter table.

Acceptance: see First Sound Design Acceptance Test.

---

## Phase 16 — Effect Automation

**Status:** complete (version 0.15.0).

Section- and timeline-aware FX automation.

```text
"Increase reverb into the chorus."
"Make the delay feedback rise during the final two bars."
"Only use the effect in the bridge."
```

Depends on sections + musical timeline. Phrase-local requests ("last word of the vocal") wait until audio analysis can mark that phrase.

Acceptance:

```text
Create or reuse a reverb on a guitar track
→ automate wet/send up across a known 4-bar range
→ inspect automation points
→ undo restores previous automation
```

Complete this phase according to the existing design in §10.4. Do not start Phase 17 until the architectural checkpoint below is done.

---

## Architectural Checkpoint — Freeze Phase 0–16

Not a new product phase. Required after Phase 16 is complete and **before** Phase 17.

At this checkpoint:

1. Freeze working Phase 0–16 behavior. Do not rewrite completed phases.
2. Run all existing tests (unit, protocol, e2e).
3. Document the current architecture (target location: `docs/architecture.md`).
4. Identify technical debt. Record it; do not "clean it up" as a hidden rewrite.
5. Ensure Project Snapshot can reuse existing inspector / analysis modules (`get_project_state`, `analyze_source`, plugin registry, FX/sends, sections, transaction history).
6. Ensure MCP can be implemented only as an adapter over Production / Project services → Production IR → Command IR → Validator → Executor → C++ extension.
7. Do not refactor working systems solely because external projects use another architecture.

**Status (2026-08-17):** complete.

- Architecture: `docs/architecture.md`
- Debt (recorded, not rewritten): `docs/debt.md`
- Tests run: C++ `ctest` 9/9, `tests/unit/test_agent.py`, `tests/unit/test_frontend_api.py`, all 15 `tests/e2e/*.py` against REAPER extension 0.15.0
- Snapshot reuse: `get_project_state` remains the inspector export; compose with `analyze_source`, plugin registry, FX/sends, sections, automation, `get_history`. Do not add a second REAPER state tree.
- MCP: adapter-only over Production / Project services → Production IR → Command IR → Validator → Executor. Implemented later in 0.16.0 as `agent/mcp/` (Phase 18); still not a second execution stack.

---

## Phase 17 — Project Snapshot / Context Engine

**Status:** complete (version 0.16.0).

Create a canonical structured representation of the current REAPER project.

This is the UNDERSTAND milestone. It aggregates existing systems rather than replacing them:

- project metadata
- tempo / meter
- tracks
- items
- selection
- MIDI
- harmony / key / chord context
- sections
- FX chains
- plugin capabilities
- sends / routing
- automation
- source analysis
- arrangement state
- mix state
- transaction context

Prefer two representations where useful:

1. Full deterministic **ProjectSnapshot** — for verification, diff, restore, and tests.
2. Compact LLM-oriented **ProjectContext** — for MCP / advisor clients.

Do not send unnecessarily huge raw data to LLM clients. Full note lists, raw audio, and every parameter on every plugin belong in the snapshot (or on-demand sub-queries), not in the default LLM context.

`get_project_state` remains the inspector export. Phase 17 composes it with analysis, registry, selection, and transaction context. Do not create a second REAPER state tree.

Acceptance:

```text
get_project_snapshot returns a deterministic structured snapshot
→ get_selected_context / get_section_context return compact ProjectContext
→ MIDI/audio analysis already implemented can be attached without re-running a parallel engine
→ snapshot does not require MCP
```

This phase is read-side. MCP lives in Phase 18 and only consumes this snapshot; it does not replace it.

---

## Phase 18 — Thin MCP Adapter

**Status:** complete (version 0.16.0). Isolated Hermes profile `reaper`, Linux `deploy.sh`, Windows Tailscale bridge: `docs/linux-hermes-deployment.md`.

Expose the existing backend to external agents.

MCP is CONNECT, not a new production engine. Do not duplicate C++ control logic inside the MCP layer.

Initial MCP capabilities should focus on high-value tools:

READ:

- `get_project_snapshot`
- `get_selected_context`
- `get_section_context`
- `analyze_selected_midi`
- `analyze_selected_audio`

ACTION:

- `apply_mix`
- `apply_sound`
- `apply_effect_automation`
- `create_accompaniment`
- `apply_arrangement`
- `undo` / `redo`

Action tools must compile through the same path:

```text
Production IR
→ Command IR
→ Validator
→ Executor
→ REAPER C++ Extension
```

`apply_arrangement` wraps existing arrangement Production IR (`IncreaseSectionEnergy`, `AddLayer`, … / `transform_section`, …). `apply_effect_automation` wraps Phase 16. `analyze_selected_*` wraps existing `analyze_source`. They are adapter names, not a second command set.

Acceptance:

```text
An MCP client can read compact project context
→ call an existing production operation
→ mutation is visible in get_project_snapshot
→ undo restores previous state
→ no MCP-only REAPER API path exists
```

---

## CB-00 — Capability Parity & Production Surface Audit

**Status:** complete (0.16.0). Does not renumber Phases 0–18. Does not start Phase 19.

Close the gap between Phase 0–16 core capabilities and what Hermes can actually call. Maintain `docs/capability-matrix.md` from **code**, not from PLAN claims.

Classes: **A** core+MCP, **B** core but MCP missing, **C** partial, **D** intentionally internal, **E** genuinely missing.

High-level MCP only. Prefer `apply_project_settings` over raw `set_tempo` as the agent-facing name. If a backend write does not exist (time signature, mute/solo), report a capability gap. Never fall back to REAPER computer-use, piano-roll clicking, or silently substituting another musical role.

`create_accompaniment` = source-conditioned drums/bass from an analyzable MIDI/audio item. Not melody/pad/synth. Not empty-track bass. CB-01 added `create_midi_part`.

Acceptance (real snapshot verify, no false success):

```text
read project
→ apply_project_settings tempo_bpm=105
→ snapshot tempo is 105
→ undo restores previous tempo
→ one existing track-level write
→ one existing mix write
→ one existing sound-design write
→ one existing automation write
```

One user request → one logical undo block.

---

## CB-01 — Generative MIDI Composition

**Status:** complete (0.17.0).

Keep `create_accompaniment` as source-conditioned generation.

Add `create_midi_part` for source-free roles: melody, bass, chords, arpeggio, pad, counter_melody. Empty tracks are valid. Style is a parameter/policy set (first preset: `dream_pop`), not a hard-coded MIDI clip.

Uses existing Phase 4 MIDI Command IR after Production IR validation.

---

## CB-02 — Project Authoring Basics

**Status:** complete (0.18.0).

Reuse CB-00 tools so an empty project can start from natural language: tempo, create/rename tracks, create/update sections, range expressions (`bars 1–8`, `Verse`, `current selection`, `last 4 bars`).

`update_section` renames and/or resizes an existing section (region + ext state) as one undo block. Omitted `startBar` on `create_section` appends after the last section. Range fields are resolved in the MCP/agent layer into existing TimeSpec / `bars` Command IR.

---

## CB-03 — Target & Musical Context Resolver

**Status:** complete (MCP 0.19.0; C++ remains 0.18.0).

`resolve_target` / compiler TargetResolver map “두 번째 asdf”, “chorus guitar”, and “last synth” to stable `trackId`s with confidence. Ties ask for occurrence (1-based mixer order among name matches) or `trackId`; they are not picked silently. `synth` is not rewritten to `keys`. `resolve_musical_context` fills omitted key/mode/progression: explicit user constraints → project MIDI harmony (FACT at confidence ≥ 0.99) → nearby MIDI → audio harmony → deterministic C major I–V–vi–IV DEFAULT.

---

## CB-04 — Production Macro Layer

**Status:** complete (MCP 0.20.0; C++ remains 0.18.0).

Hermes must not chain dozens of raw tools for “8-bar dream pop verse”. `apply_production_plan` expands a named macro (`dream_pop_verse`, `dream_pop_chorus`) or an `intents` array into a structured `ProductionPlan` of existing high-level ops (settings, section, parts, mix/sound). Each stage is listed in the result. This is not a new C++ Command IR type and not one opaque mega-command.

English matcher requires **dream pop** so “create an 8-bar verse” stays `CreateSection`. Korean requires **드림팝** (`8마디 드림팝 버스 만들어줘`). Mix/sound in the same plan may target a track created earlier (`Dream Pad`) via pending names; C++ `apply_sound` / `apply_mix` resolve that name at execute time. One user write is one `execute_transaction` undo (cap 32). `execute_transaction` is not an MCP tool. Macros do not use `MakeQuieter`.

Acceptance:

```text
get_project_snapshot
→ apply_production_plan macro=dream_pop_verse (or the matching NL phrase)
→ Verse region, Dream Pad + AI Melody with MIDI, pad wash FX, stages listed
→ one undo restores the pre-apply snapshot
→ “create an 8-bar verse” still creates only a section
```

---

## Phase 19 — Personal AI Advisor

**Status:** complete (MCP 0.21.0; C++ remains 0.18.0).

Use Codex / Hermes as the conversation layer. This repository supplies a deterministic read-only `advise_project` tool: snapshot / selected analysis in, structured FACT / INFERENCE / SUGGESTION out. The in-repo `agent/` loop remains a Production IR compiler; advisor phrases short-circuit to advice and emit no Command IR. Not a proprietary multi-model agent runtime. Apply is Phase 20 `apply_advice`.

Suggestions always have `apply: false`. Uncertain analysis is not labeled FACT. Version comparison uses named sidecar captures (Phase 21); do not invent a previous mix.

Acceptance:

```text
advise_project question="what key is this?"
→ FACT or INFERENCE for key (DEFAULT is not FACT)
→ REAPER project unchanged (undo fingerprint / tracks identical)
→ no MIDI or FX inserted
```

---

## Phase 20 — Advice → Apply → Verify → Undo

**Status:** complete (MCP 0.22.0; C++ remains 0.18.0).

Advice and Apply remain separate operations. `advise_project` is still read-only; applyable suggestions carry a ProductionPlan with `apply: false`. Explicit Apply is MCP `apply_advice` (or the local loop phrase “apply that” / “그 제안 적용해”). Path: Production IR → Command IR → `execute_transaction` when more than one command → new snapshot → digest diff. Not a new C++ Command IR type and not named version history.

Support:

```text
User question
→ Snapshot
→ Advice
→ Proposed Production Plan
→ explicit Apply
→ Production IR
→ Command IR
→ transaction
→ REAPER mutation
→ new Snapshot
→ before/after verification
→ undo
```

Advice and Apply must remain separate operations. An advisor response is not permission to mutate.

This is where former Phase 19 action examples belong once the user explicitly applies them:

```text
"The bass is too busy only in the verse."
"Keep the arrangement but make the chorus wider."
"Use the guitar groove but make the drums more syncopated."
"Make this guitar dreamy and distant."
```

Phrase-local FX ("Only add delay to the last word of the vocal") still depends on analysis that can mark that phrase.

Acceptance:

```text
Advice proposes a production plan
→ project is still unchanged
→ explicit Apply executes through Production IR → Command IR → transaction
→ new snapshot differs in the intended ways
→ verification reports before/after
→ one undo restores the pre-apply snapshot
```

Phrase-local FX (“only the last word”) and “make the drums more syncopated from the guitar groove” remain analysis/accompaniment gaps, not this milestone.

---

## Phase 21 — Snapshot History / Version Comparison

**Status:** complete (MCP 0.23.0; C++ remains 0.18.0).

Named logical versions live in a sidecar JSON store (`REAPER_AI_VERSIONS_PATH` or `%APPDATA%/REAPER/reaper-ai/versions.json`). This is not Phase 5 `get_history` / undo, and it is not Git. A version is a compact snapshot digest (tempo, track volume/pan, section ids) plus notes.

MCP: `capture_project_version`, `list_project_versions`, `diff_project_versions`, `restore_project_version`. Restore writes tempo/volume/pan through existing Command IR (one undo). Missing tracks, MIDI, and FX are not reconstructed.

Support persistent project snapshots / logical versions.

This is not Phase 5 command-history / undo, and it is not Git. Do not attempt full Git semantics unless necessary.

Enable workflows such as:

- compare before and after an AI operation
- compare recent versions
- restore previous logical state
- ask which version has better balance
- retain AI/user notes associated with snapshots

Former Phase 19 examples that belong here:

```text
"That mix was better before the last change."
"Give me three versions."
"I like B. Use that."
```

Acceptance:

```text
Store snapshot A
→ apply an operation
→ store snapshot B
→ diff A vs B is inspectable
→ restore A returns the project to that logical state
→ notes on A/B survive
```

---

## Architecture + Dogfooding Checkpoint — First audible melody

**Status:** implemented in-tree (MCP 0.24.0). Not a numbered product phase. First-sound is dogfooded. Phase 22 follows.

This is a temporary pause to prove:

```text
User natural language → Hermes → semantic melody.* → Music Engine → ReaScript → REAPER makes sound
C++ inspects and verifies. Native play is an Action/OnPlayButton.
```

Existing Phase 0–21 code stays. The checkpoint adds:

- `melody_create` / `melody_simplify` / `melody_replace_range` MCP tools
- Python music engine in `prototype/compose.py`
- Lua `reascripts/reaper_ai/write_midi.lua`
- C++ `run_reascript` (job payload over IPC so Linux MCP can reach Windows REAPER)
- Plan → execute → C++ verify → report, with a routing debug trace

Canonical procedure: `docs/first-sound.md`.

Learnings to fold into PLAN.md after live dogfood (do not rewrite Phase 0–21 now):

- Forcing every MIDI write through C++ Command IR was the wrong default for rapid musical iteration.
- ReaScript is the practical “hands” layer; C++ stays eyes/nervous system/verify.
- A tiny allowlisted `run_reascript` is enough. A generic plugin host is not.

---

## Phase 22 — Render + Mix Analysis

Moved from old Phase 17. Preserve the previous requirements.

**Status:** complete (MCP 0.25.0; C++ remains 0.18.0).

Implement a render/analyze loop.

Analyze:

- loudness
- peaks
- spectral balance
- stereo
- dynamics
- before/after evaluation

Acceptance:

```text
"Make the chorus feel bigger than the verse."
```

can be evaluated after rendering (`compare_mix` with `intent=bigger`). Silent/failed analysis must not report success.

This is the PRODUCE analysis milestone. See also §13–§14. Not auto-mixing. Not mastering.

---

## Phase 23 — Mastering MVP

Moved from old Phase 18. Preserve the existing workflow.

**Status:** complete (MCP 0.26.0; C++ remains 0.18.0).

User:

```text
"Master this for streaming but keep it dynamic."
```

Implemented:

```text
Render
→ Analyze
→ Master Plan
→ Execute (master bus)
→ Render Again
→ Verify
```

Deterministic measurable targets (streaming ≈ -14 LUFS / -1 dBTP, keep-dynamic gain cap). Stock ReaLimit on the master track, not creative track FX. One undo. See First Mastering Acceptance Test.

---

## Phase 24 — DSP Graph IR + Validation

Moved from old Phase 20.

**Status:** complete (MCP 0.27.0; C++ remains 0.18.0). Offline. No REAPER insert. No JSFX emission.

The graph must be deterministic and validated before code generation.

- typed DSP Graph schema (`effect_graph`)
- node whitelist
- connection / cycle / feedback / gain validators
- macro mapping checks
- fixture graphs that must pass or fail (`tests/fixtures/dsp/`)

Acceptance: invalid graphs are rejected (`DSP_GRAPH_INVALID`) without emitting JSFX.

See §12. This is EXTEND DSP, not an early personal-use blocker. Phase 26–28 are complete. This PLAN has no numbered Phase 29.

---

## Phase 25 — JSFX Custom Effect Synthesis

Moved from old Phase 21.

**Status:** complete (MCP 0.28.0; C++ remains 0.18.0). Deterministic compiler writes namespaced JSFX under `Effects/reaper_production_os/generated/`. LLM never emits JSFX/C++/EEL.

Example:

```text
"Create a dark unstable tape delay."
```

Pipeline:

```text
Natural language
→ Sound Design Intent
→ DSP Graph
→ validation
→ JSFX generation
→ load into REAPER
→ expose parameters
→ verify
```

Deterministic compiler: DSP Graph → namespaced JSFX → InsertGeneratedFX.

Macros exposed as automatable sliders. Conversation can `SetEffectMacro`.

The LLM still outputs a graph, never raw JSFX.

Acceptance: see First Custom DSP Acceptance Test.

---

## Phase 26 — Audio-Reactive Generated Effects

Moved from old Phase 22.

**Status:** complete (MCP 0.29.0; C++ remains 0.18.0). Sidechain / control-signal graphs compile to namespaced JSFX with extra input pins. Command IR `insert_generated_fx` with `sourceTrackId` creates a send onto dest channels 3/4. MCP `insert_reactive_fx` is a thin wrapper. LLM never emits JSFX/C++/EEL.

Examples:

- "Whenever the kick hits, make the guitar temporarily darker."
- "Darken the guitar briefly whenever the kick hits."
- envelope followers
- modulation sources
- sidechain-driven generated DSP
- context-aware effects

Pipeline:

```text
Natural language
→ resolve kick and guitar
→ DSP Graph (envelope follower → lowpass / darkness)
→ validation
→ JSFX generation (extra in_pin:sidechain)
→ Command IR inserts FX and the sidechain send
→ inspect routing + macros
→ one undo restores FX and routing
```

Acceptance: see First Audio-Reactive DSP Acceptance Test.

Phase 27 is complete. Phase 28 is complete. This PLAN has no numbered Phase 29.

---

## Phase 27 — Natural Language Production Workflows

**Status:** complete (MCP 0.30.0; C++ remains 0.18.0). Not a new C++ Command IR type. Orchestrates existing engines: analyze (read) → section → parts → sound → mix → verify. Intermediate steps stay structured (`goal`, `constraints`, `steps`, `expectedChanges`, `risk`, `verification`). Users inspect the plan before Apply. Advice/Apply stay separate. Honest gaps; one user write = one undo.

Canonical:

- "Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
- "Show me a plan to work this up."
- Korean: `이거 작업 올려줘` / `작업 계획 보여줘`

Do not steal existing matchers: "Make drums that fit this.", "Make this guitar dreamy and distant.", "create an 8-bar dream pop verse" (`apply_production_plan`).

Ready: analyzable MIDI/audio source **and** a guitar track. Missing source → `NO_SOURCE`. Missing guitar → `TRACK_NOT_FOUND`. Inspect may still return the plan with `ready: false`.

Apply path: snapshot+analysis (read) → CreateSection Verse if none → CreateAccompaniment drums+bass → MakeDreamier guitar → MoveInstrumentBackward guitar → snapshot digest verify. One undo restores writes.

MCP: `plan_production_workflow` (read) then `apply_production_workflow` (`dryRun` compiles without mutating). Local loop short-circuits the same utterances.

Pipeline:

```text
Natural language
→ named workflow (work_this_up)
→ inspectable ProductionPlan envelope
→ existing Command IR (create_section / create_accompaniment / apply_sound / apply_mix)
→ one execute_transaction
→ snapshot verify
→ one undo restores writes
```

Phase 28 is complete. This PLAN has no numbered Phase 29.

---

## Phase 28 — Reliability / Personal Production OS 1.0

**Status:** complete (MCP 0.31.0; C++ remains 0.18.0). Reliability layer over existing engines. Not a new C++ Command IR type. Prefer honest failure (“REAPER unreachable”, “capability missing”) over fake success. Confirm destructive bulk edits. Observe user request, resolved targets, Production IR, tools, Command IR, transaction, verification, errors, latency. Keep MCP high-level; do not turn it into a chatty raw-API surface (`ping` / `get_project_state` / `execute_transaction` stay internal).

Canonical:

- "Check whether REAPER is connected." / `리퍼 연결 확인`
- Destructive bulk MCP writes: `apply_master` and `restore_project_version` require `confirm=true` (or `dryRun`). Without confirm → `CONFIRM_REQUIRED`, no REAPER write.
- Local-loop `"I like B. Use that."` remains an explicit restore ask and does not need a second confirm flag.

Disconnected `check_reaper` returns `connected: false` with `error.code` `REAPER_DISCONNECTED`. It never invents a session. Time-signature write remains `CAPABILITY_GAP`. Existing matchers are not stolen.

MCP: `check_reaper` (read; wraps Command IR `ping`), `get_last_observation` (process-local). Observation records tool, plan, Command IR, verification, error, `latencyMs`, `mutated`.

Natural Language REAPER OS 1.0 is judged by whether a user can express a normal production intention and have it safely resolved, executed, verified, and undone — not by phase count.

---


# 30. MVP Definition

The first useful MVP is not "generate a complete song from one sentence."

The MVP is a reliable conversational production loop.

It should support a conversation like:

```text
"Set the tempo to 92."

"Create a piano track."

"Create an 8-bar chord progression in D major."

"Add a simple drum pattern."

"Make the drums quieter."

"Duplicate this into a second section."

"Undo that."
```

Then the first audio-aware MVP should extend it with:

```text
[Record, import, or select a source part — audio or MIDI]

"Make drums that fit this."

"Make the kick follow the accents more."

"Add a simple bassline."

"Give me drums and bass for this."

"Make the last four bars build into a chorus."
```

A later sound-design MVP should extend it with:

```text
"Make this guitar dreamy and distant."
"Add distortion, chorus, delay, then reverb."
"Increase the reverb into the chorus."
"Copy this FX chain to the other guitar, with a little more distortion."
```

That sound-design MVP is not part of the first create-track milestone.

A later custom-DSP MVP should extend it with:

```text
"Create a dark unstable tape delay."
"Increase Instability."
"Use this same effect on Guitar 2."
"Whenever the kick hits, make the guitar temporarily darker."
```

That custom-DSP MVP is also not part of the first create-track milestone.

## Personal-use near-term MVP

The personal-use-first MVP is not mastering and not generated JSFX.

It is a highly capable personal production loop on REAPER, with external agents for reasoning:

```text
Reliable deterministic REAPER control (Phases 0–16)
+ canonical ProjectSnapshot / compact ProjectContext
+ thin MCP adapter
+ external high-capability advisor (read-only)
+ explicit Apply → Production IR → Command IR → transaction
+ before/after verification
+ undo
```

Advice and Apply remain separate operations. A custom in-repo LLM agent runtime is not required for this MVP. Codex / Hermes / similar MCP clients provide conversation, reasoning, tool selection, and model access.

---

# 31. First End-to-End Acceptance Test

The project must first prove the deterministic control path.

```text
1. Start REAPER.

2. Custom extension is loaded.

3. Start external test client.

4. Send:

{
  "type": "create_track",
  "name": "AI Test Track"
}

5. REAPER visibly creates the track.

6. Client sends:

{
  "type": "get_project_state"
}

7. Response contains the newly created track.

8. Client sends:

{
  "type": "undo"
}

9. Track is removed.

10. Project inspection confirms the previous state.
```

No manual REAPER edit should be needed during this test.

---

# 32. First Source-Analysis Acceptance Test

After the basic control engine is stable.

Audio variant:

```text
1. User records or imports a short audio clip (any instrument / loop).

2. User selects that item.

3. Client requests analysis.

4. System returns:
   - sourceKind: audio
   - estimated BPM
   - beat positions
   - onset positions
   - dynamic contour

5. Client sends:
   "Generate a simple drum accompaniment."
   (or CreateAccompaniment { roles: [drums] })

6. System creates a drum track and MIDI item.

7. Drum MIDI aligns to the analyzed musical timeline.

8. User says:
   "Make it sparser."

9. Only the generated accompaniment transaction is transformed.

10. Undo restores the previous generated version.
```

MIDI variant (same analysis schema, no audio render):

```text
1. Project contains a MIDI item with a known rhythm (for example a 4-bar chord stab pattern).

2. User selects that MIDI item.

3. Client requests analysis.

4. System returns:
   - sourceKind: midi
   - BPM / beats from the project tempo map
   - onsets equal to note start times
   - dynamics from note velocities

5. Same accompaniment + undo steps as the audio variant.
```

A later multi-role variant of this test requests `{ roles: [drums, bass] }` from the same source.

---

# 33. First Mixing Acceptance Test

```text
1. Project contains at least guitar, bass, drums.

2. Render or analyze relevant tracks.

3. User says:
   "The guitar is too forward. Move it back slightly."

4. Mixing Engine creates a high-level mix intent.

5. Mix intent compiles to deterministic actions.

6. REAPER executes the change.

7. State is verified.

8. Affected transaction is undoable.
```

---

# 34. First Sound Design Acceptance Test

This is the Phase 15 acceptance test. The create-track control slice does not include it.

```text
1. Project contains a guitar track with audio.

2. User says:
   "Make this guitar dreamy and distant."

3. System inspects current guitar / FX / send state
   and available installed plugins.

4. System creates a high-level sound / effect intent
   such as MakeDreamier + MoveInstrumentBackward.
   It does not jump to a hard-coded plugin parameter map.

5. Effect Planner chooses available plugins by capability
   and produces an FX Chain Plan and optional Automation Plan.

6. REAPER Command IR creates or modifies the FX chain
   and applies bound parameters / automation.

7. Project inspection verifies the resulting FX state
   (plugins present, order, enabled, parameters, automation).

8. The whole operation is one logical transaction.

9. Undo restores the previous FX state.
```

Named-plugin and ordered-chain variants, also future:

```text
"Use Valhalla VintageVerb and set the decay to around 6 seconds."
"Add distortion, chorus, delay, then reverb to this guitar."
"Copy the effect chain from Guitar 1 to Guitar 2, but add slightly more distortion."
```

---

# 35. First Custom DSP Acceptance Test

This is a completed milestone (Phase 25). It is not part of the first create-track control slice.

```text
User:
"Create a dark unstable tape delay."

→ Sound Intent
→ Effect Planner selects Custom Effect Synthesis
→ DSP Intent
→ DSP Graph
→ Validation
→ JSFX generation (compiler, not LLM source)
→ REAPER inserts generated effect
→ macro parameters are exposed (e.g. Melt, Instability, Darkness, Feedback, Mix)
→ user says "increase instability"
→ SetEffectMacro changes the bound parameter
→ project inspection verifies FX + macro values
→ undo restores previous FX / graph state
```

---

# 36. First Audio-Reactive DSP Acceptance Test

This is a completed milestone (Phase 26). It is not part of the first create-track control slice.

```text
User:
"Whenever the kick hits, make the guitar temporarily darker."

→ resolve kick and guitar
→ create sidechain / control relationship
→ generate DSP graph (envelope follower → lowpass / darkness macro)
→ create or configure effect
→ Command IR inserts FX and required routing
→ verify routing and parameters
→ undo restores previous routing / FX state
```

---

# 37. First Mastering Acceptance Test

This is a completed milestone (Phase 23).

```text
1. Render the current mix.

2. Analyze:
   - integrated loudness
   - true peak
   - spectral balance
   - dynamics

3. User says:
   "Create a streaming master while keeping dynamics."

4. Mastering Engine creates a plan.

5. REAPER applies the chain / parameters.

6. Render again.

7. Analyze again.

8. Return before/after measurements.

9. Entire mastering operation is undoable.
```

---

# 38. Non-Goals for Early Development

Do not prioritize:

- full custom DAW UI
- cloud deployment
- multi-user collaboration
- multi-agent framework
- MCP-first architecture
- a second REAPER execution architecture inside MCP
- a proprietary LLM agent runtime / tool-calling loop that duplicates Codex or Hermes before MCP exists
- binding the core to MCP or to any single LLM provider
- refactoring working Phase 0–16 systems solely because an external project uses another architecture
- Git-like snapshot semantics as a prerequisite for version comparison
- training a music generation model
- full audio source separation
- automated mastering perfection
- a huge universal plugin compatibility encyclopedia
- vector database
- complex semantic search
- custom waveform editor
- LLM-authored executable C++ or JSFX as the normal effect-creation path

MCP as a **thin adapter** (Phase 18) is in scope after Project Snapshot. MCP as the foundation is not.

Inspecting the plugins actually installed in this REAPER, and tagging them with capabilities, is in scope later. Scraping or hand-maintaining every commercial plugin on earth is not an early goal.

Natural-language → hard-coded vendor parameter tables are not an acceptable runtime design, even later.

Custom effect synthesis is in the long-term architecture (Phases 24–26). The first implementation of it must go through DSP Graph IR + validation + a JSFX compiler. Direct "LLM writes plugin source and we run it" is never in scope.

These can be added later if justified.

---

# 39. Immediate Priority Order

Work in this order:

```text
CONTROL (Phases 0–16; complete)
REAPER Extension
↓
Deterministic API Wrapper
↓
Command IR
↓
Validator
↓
Main-thread Executor
↓
Project Inspector
↓
IPC
↓
Stable IDs
↓
Transactions / Undo
↓
MIDI
↓
Timeline
↓
Basic Music Representation
↓
Basic Composition
↓
Natural Language
↓
Source Analysis MVP (audio + MIDI)
↓
Source-Fit Accompaniment (first role)
↓
Multi-Role / Pitch-Aware Parts
↓
Arrangement
↓
Frontend
↓
Mixing
↓
Plugin Registry / FX Inspection
↓
Sound Design / Effects Engine
↓
Effect Automation                  ← complete (0.15.0)
↓
Architectural Checkpoint           ← complete (docs/architecture.md, docs/debt.md)
↓
UNDERSTAND
Project Snapshot / Context Engine  ← Phase 17 complete (0.16.0)
↓
CONNECT
Thin MCP Adapter                   ← Phase 18 complete (0.16.0)
↓
CLOSE
Capability parity / MCP surface    ← CB-00 complete
↓
Generative MIDI composition        ← CB-01 complete
↓
Project authoring basics           ← CB-02 complete
↓
Target + musical context resolver  ← CB-03 complete
↓
Production macro layer             ← CB-04 complete
↓
ADVISE
Personal AI Advisor                ← Phase 19 complete
↓
ACT + VERIFY
Advice → Apply → Verify → Undo     ← Phase 20 complete
↓
Snapshot History / Version Compare ← Phase 21 complete
↓
Architecture + dogfooding checkpoint  ← complete (first audible melody)
↓
PRODUCE
Render / Mix Analysis              ← Phase 22 complete
↓
Mastering MVP                      ← Phase 23 complete
↓
EXTEND DSP
DSP Graph IR + Validation          ← Phase 24 complete
↓
JSFX Custom Effect Synthesis       ← Phase 25 complete
↓
Audio-Reactive Generated FX        ← Phase 26 complete
↓
Natural Language workflows         ← Phase 27 complete
↓
Reliability / Production OS 1.0    ← Phase 28 complete
```

The architectural checkpoint is complete. Phase 17–28 and CB-00–CB-04 are complete. The first-sound dogfooding checkpoint is complete. Personal Production OS 1.0 is the current surface. This PLAN has no numbered Phase 29.

---

# 40. Rules for Cursor / Coding Agents

When working on this repository:

1. Read this PLAN.md before proposing architectural changes.
2. Preserve separation between AI reasoning and deterministic REAPER execution.
3. Do not let the LLM generate arbitrary runtime C++ for REAPER control.
4. Keep REAPER-specific code isolated.
5. Prefer structured commands and typed data.
6. Do not add MCP until Phase 16 is complete, the architectural checkpoint is done, and Project Snapshot (Phase 17) can feed it. MCP is a thin adapter only; never a second REAPER execution architecture.
7. Do not build advanced composition before the basic control path works.
8. Do not build the full frontend before command/state plumbing is reliable.
9. Verify every REAPER mutation through project inspection where practical.
10. Use logical transactions for user-level operations.
11. Prefer simple, testable modules over large abstraction hierarchies.
12. Do not prematurely optimize.
13. Keep audio analysis modular so implementations can change later.
14. Keep LLM provider choice replaceable. Do not bind the core to MCP or to any single LLM provider.
15. Document important architectural decisions.
16. Every milestone must have an executable acceptance test.
17. Do not map natural-language sound descriptions directly to hard-coded plugin parameters. Compile through Sound / Effect Intent, then an Effect Planner, then Command IR.
18. Do not implement the Sound Design engine, Plugin Registry, effect automation, or custom DSP generation before the deterministic create-track control path is reliable.
19. The LLM must not emit executable DSP. It may emit a DSP Graph IR. A deterministic compiler produces JSFX or later backends.
20. This project is PERSONAL-USE-FIRST. Do not build a proprietary LLM agent runtime prematurely. External high-capability agents provide conversation, reasoning, tool selection, and model access.
21. MCP tools and any future custom API agent must reuse Production IR → Command IR → Validator → Executor → C++ extension.
22. Advice and Apply are separate operations. Advisor/read tools must not mutate REAPER.
23. Do not modify or rewrite completed Phase 0–16. Do not refactor working systems solely because external projects use another architecture. Bug fixes, missing MCP exposure, and narrowly scoped capability extensions are allowed.
24. Freeze Phase 0–16 at the architectural checkpoint before starting Phase 17.
25. If a backend capability is missing, report the gap. Do not use REAPER computer-use, piano-roll clicking, or mouse/keyboard automation as a fallback. Do not silently substitute another musical role.
26. Phase 19 advisor is read-only (`advise_project`). Phase 20 Apply is `apply_advice` only after an explicit user ask. Consult `docs/capability-matrix.md` instead of trusting PLAN/README claims about what Hermes can call.
27. `create_accompaniment` is source-conditioned drums/bass. Source-free composition is CB-01 `create_midi_part`.
28. One user-facing write should be one logical undo block. Verify with a new snapshot. Never claim success without inspection.

---

# 41. Current Session Goal

**Version:** 0.19.0 C++ / MCP 0.32.0  
**Completed:** Phase 0–16, Architectural Checkpoint, Phase 17, Phase 18, CB-00–CB-04, Phase 19, Phase 20, Phase 21, first-sound dogfood, Phase 22, Phase 23, Phase 24, Phase 25, Phase 26, Phase 27, Phase 28, allowlisted plugin install  
**Current milestone:** Phase 28 Reliability / Personal Production OS 1.0 plus allowlisted plugin install  
**Do not start:** a numbered Phase 29 — this PLAN stops at OS 1.0  
**Project mode:** PERSONAL-USE-FIRST

Do not attempt the full roadmap. Do not invent a numbered Phase 29.

Phase 28 added honest connectivity (`check_reaper`), confirm gates on `apply_master` / `restore_project_version`, and process-local observation (`get_last_observation`). Allowlisted plugin install adds Command IR `get_plugin_allowlist` / `install_plugin` (C++ 0.19.0, MCP 0.32.0, 44 tools). Missing plugins download only from pinned https+sha256 on the Windows allowlist. Do not search the web or click the FX browser. Do not create a second REAPER execution stack. Do not patch `~/.hermes` (Telegram / Todoist / Obsidian).

Milestones A–D (extension load, create_track, inspector, undo) were the original first-session slice. They are done. Do not reopen them.

---

# 42. Long-Term Product Vision

The ideal final experience is:

```text
[User records or imports a source part]

"Put drums under this."

"Make them looser."

"Add bass."

"Give me drums, bass, and simple keys."

"Give me a dreamy verse."

"Make the chorus explode."

"Add another guitar only in the second chorus."

"The kick and bass are fighting."

"Push the guitar backward."

"Make this guitar more dreamy and washed out."

"Make the vocal sound like it's coming through a telephone."

"Add distortion, chorus, delay, then reverb to this guitar."

"Increase the reverb gradually during the last 4 bars before the chorus."

"Only add delay to the last word of the vocal phrase."

"Copy the effect chain from Guitar 1 to Guitar 2, but add slightly more distortion."

"Create a dark unstable tape delay."

"Increase Instability."

"Whenever the kick hits, make the guitar temporarily darker."

"Design a custom distortion specifically for this recorded guitar tone."

"Make the whole mix warmer."

"Take out the drums for two bars before the final chorus."

"Actually undo that."

"Give me three versions of the final chorus."

"I like B. Use that."

"Master it, but don't crush the dynamics."

"Render a preview."
```

The user should retain full access to the underlying REAPER project at every step.

The system should augment the DAW, not hide it.

---

# 43. Final Architectural Principle

The target is not:

> AI that knows how to use REAPER.

The target is:

> **A Natural-Language Music Production Operating System where REAPER is the deterministic production engine, recorded audio and project state are understood as musical and sonic context, and composition, arrangement, sound design, custom effect synthesis, mixing, and mastering become programmable conversational operations.**
