# reaper-ai

Natural-Language Music Production OS on REAPER. 장기 방향은 [PLAN.md](PLAN.md)를 따른다.

Phase 0–18와 Architectural Checkpoint 완료 (버전 0.16.0). CB-00–CB-04, Phase 19–21, first-sound dogfood, Phase 22–28 완료. Allowlisted plugin install 능력 확장 (C++ 0.19.0, MCP 0.32.0, 44 tools). **Phase 28 Reliability / Personal Production OS 1.0 is current.** There is no numbered Phase 29. 기능 실측은 [docs/capability-matrix.md](docs/capability-matrix.md). 첫 소리 절차는 [docs/first-sound.md](docs/first-sound.md). 아키텍처는 [docs/architecture.md](docs/architecture.md), 부채는 [docs/debt.md](docs/debt.md), Linux Hermes 배포는 [docs/linux-hermes-deployment.md](docs/linux-hermes-deployment.md). 이 저장소는 PERSONAL-USE-FIRST다. 가까운 목표는 REAPER 위에서 바로 쓰는 개인 AI 프로덕션 시스템이다. 고성능 대화·추론·에이전트 루프는 Codex / Hermes 같은 외부 에이전트에 맡기고, 이 저장소는 결정적 REAPER 제어, Project Snapshot, MIDI/오디오 이해, 프로덕션 연산, FX/오토메이션, 검증, 트랜잭션/undo를 소유한다. MCP는 기존 백엔드 위의 얇은 어댑터이며 두 번째 실행 스택이 아니다.

Phase 16까지 구현됨: 결정적 C++ Command IR, 첫 자연어 레이어, 소스 분석(그루브+화성), 선택된 오디오/MIDI에 맞춘 드럼/베이스 반주, 섹션 범위 Arrangement Engine, 로컬 채팅 프론트엔드, Mixing Engine MVP, 설치된 플러그인 레지스트리와 트랙 FX 검사/삽입/파라미터, capability로 플러그인을 고르는 Sound Design / Effects Engine MVP, 섹션·타임라인 기준 FX 오토메이션. LLM은 Production IR JSON만 내고, REAPER API/C++/JSFX를 직접 생성하지 않는다.

가까운 로드맵 (PLAN.md):

```text
17 Project Snapshot / Context     ← complete (0.16.0)
→ 18 Thin MCP Adapter             ← complete (0.16.0)
→ CB-00 Capability parity         ← complete
→ CB-01 Generative MIDI           ← complete (0.17.0)
→ CB-02 Project authoring         ← complete (0.18.0)
→ CB-03 Target / context resolver ← complete (MCP 0.19.0)
→ CB-04 Production macros         ← complete (MCP 0.20.0)
→ 19 Personal AI Advisor          ← complete (MCP 0.21.0)
→ 20 Advice → Apply → Verify → Undo ← complete (MCP 0.22.0)
→ 21 Snapshot History             ← complete (MCP 0.23.0)
→ Architecture + first sound      ← complete
→ 22 Render + Mix Analysis        ← complete (MCP 0.25.0)
→ 23 Mastering MVP                ← complete (MCP 0.26.0)
→ 24 DSP Graph IR + Validation    ← complete (MCP 0.27.0)
→ 25 JSFX Custom Effect Synthesis ← complete (MCP 0.28.0)
→ 26 Audio-reactive generated FX  ← complete (MCP 0.29.0)
→ 27 Natural-language workflows   ← complete (MCP 0.30.0)
→ 28 Reliability / Production OS 1.0 ← complete (MCP 0.31.0)
→ Allowlisted plugin install         ← complete (C++ 0.19.0 / MCP 0.32.0)
```

```text
Utterance
→ Production IR
→ Command compiler
→ JSON Command IR
→ TCP 127.0.0.1:19847
→ parse / validate
→ main-thread executor
→ REAPER
```

프론트엔드 V1은 그 위에 로컬 HTTP 레이어만 추가한다.

```text
Chat UI (localhost:19848)
→ Agent HTTP
→ 기존 agent 루프
→ Command IR TCP 19847
→ REAPER
```

## 요구 사항

공통:

- CMake 3.24+
- C++17 컴파일러 (Windows: MSVC / Linux: GCC 또는 Clang)
- REAPER x64 (Windows 또는 Linux 빌드, portable 가능)
- Python 3 (CLI / agent HTTP / 수락 테스트)
- Node.js (선택, `frontend/app` Vite 개발 서버)

Windows 추가: Visual Studio Build Tools (MSVC).

Linux 추가: `build-essential`, `cmake`, 헤드리스 e2e면 `xvfb`. 모니터 없는 서버는 `xvfb-run`으로 REAPER를 띄운다.

같은 Git, 같은 Command IR, 같은 `tests/e2e/*.py`이다. OS마다 달라지는 산출물은 플러그인 파일뿐이다 (`reaper_production_os.dll` / `reaper_production_os.so`).

## 빌드 / 설치

REAPER가 실행 중이면 플러그인이 잠겨 복사가 실패할 수 있다. 먼저 REAPER를 종료한다.

portable REAPER를 쓰면 빌드 전에 리소스 폴더를 지정한다. 지정하지 않으면 기본 사용자 플러그인 디렉터리로 복사한다.

```text
REAPER_RESOURCE_PATH=<portable REAPER 폴더>
```

### Windows

이 환경은 Visual Studio 2026 Build Tools를 쓰므로 NMake로 빌드한다.

로컬 Cursor 작업 뒤에 플러그인만 얹으려면 (Linux `deploy.sh`의 Windows 짝):

```powershell
cd D:\reaper-ai
.\scripts\windows\deploy.ps1 -QuitReaper
```

REAPER가 켜져 있으면 DLL이 잠기므로 `-QuitReaper`가 필요하다. 저장하지 않은 프로젝트는 먼저 저장한다. git pull은 기본으로 하지 않는다 (이 PC가 편집기이기 때문). 받기만 하는 Windows 상자에서는 `-Pull`을 추가한다.

수동 빌드:

```powershell
cd D:\reaper-ai
$vcvars = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
cmd /c "`"$vcvars`" && cmake -S . -B build -G `"NMake Makefiles`" -DCMAKE_BUILD_TYPE=Release && cmake --build build"
```

성공하면 `reaper_production_os.dll`이 `%APPDATA%\REAPER\UserPlugins` 또는 `$env:REAPER_RESOURCE_PATH\UserPlugins`로 복사된다. REAPER가 실행 중이면 복사가 실패한다.

### Linux Hermes remote (Windows REAPER)

개인 리눅스 서버에서 Telegram Hermes와 분리된 `reaper` 프로필 + MCP:

```bash
./scripts/linux/bootstrap.sh --install-deps
./scripts/linux/bootstrap.sh --install-service
# 이후 Windows에서 git push 한 뒤:
./scripts/linux/deploy.sh
```

자세한 절차는 [docs/linux-hermes-deployment.md](docs/linux-hermes-deployment.md). 기본 `~/.hermes` Telegram/Todoist/Obsidian 설정은 건드리지 않는다.

Windows 음악 PC:

```powershell
.\scripts\windows\deploy.ps1 -QuitReaper
.\scripts\windows\setup_reaper_remote.ps1 -Apply
.\scripts\windows\test_reaper_remote.ps1
```

C++ Command IR는 계속 `127.0.0.1:19847`이다. Tailscale Serve만 tailnet으로 포워드한다. Funnel 금지.

### Linux plugin / e2e

서버에서 pull 한 뒤 리눅스 REAPER 플러그인을 빌드할 때만:

```bash
git clone <repo> reaper-ai && cd reaper-ai
./scripts/linux/bootstrap.sh --plugin --install-deps   # Ubuntu/Debian, 최초 1회
./scripts/linux/bootstrap.sh --plugin --e2e            # REAPER 설치·빌드·단위 테스트·기동·e2e
```

`--plugin` 없이 `./scripts/linux/bootstrap.sh`만 하면 Hermes/`reaper` 프로필 쪽이다. portable REAPER 플러그인 빌드는 `--plugin`이 필요하다. portable REAPER는 `tools/reaper/`에 받고 git에 넣지 않는다. 라이선스는 `REAPER_LICENSE_FILE=/path/to/reaper-license.rk`를 지정하거나 그 폴더에 `reaper-license.rk`를 복사한다.

수동 빌드:

```bash
export REAPER_RESOURCE_PATH="$PWD/tools/reaper"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

성공하면 `reaper_production_os.so`가 `$REAPER_RESOURCE_PATH/UserPlugins` 또는 `~/.config/REAPER/UserPlugins`로 복사된다.

헤드리스에서 REAPER만 다시 띄우기:

```bash
./scripts/linux/run-reaper.sh
```

## 프로토콜 단위 테스트 (REAPER 불필요)

```powershell
ctest --test-dir build -C Release --output-on-failure
python tests/unit/test_agent.py
python tests/unit/test_range.py
python tests/unit/test_targets.py
python tests/unit/test_macros.py
python tests/unit/test_advisor.py
python tests/unit/test_apply_advice.py
python tests/unit/test_versions.py
python tests/unit/test_frontend_api.py
python tests/unit/test_mcp.py
python tests/unit/test_workflow.py
python tests/unit/test_reliability.py
python tests/unit/test_prototype_melody.py
python tests/unit/test_hermes_profile.py
python tests/unit/test_linux_deploy.py
python tests/unit/test_windows_deploy.py
```

Linux:

```bash
ctest --test-dir build --output-on-failure
python3 tests/unit/test_agent.py
python3 tests/unit/test_range.py
python3 tests/unit/test_targets.py
python3 tests/unit/test_macros.py
python3 tests/unit/test_advisor.py
python3 tests/unit/test_apply_advice.py
python3 tests/unit/test_versions.py
python3 tests/unit/test_frontend_api.py
python3 tests/unit/test_mcp.py
python3 tests/unit/test_workflow.py
python3 tests/unit/test_reliability.py
python3 tests/unit/test_prototype_melody.py
python3 tests/unit/test_hermes_profile.py
python3 tests/unit/test_linux_deploy.py
python3 tests/unit/test_windows_deploy.py
```

## REAPER에서 확장 로드 확인

1. REAPER를 시작한다.
2. 콘솔에 `reaper_production_os: loaded`가 보여야 한다.
3. 리소스 폴더의 `reaper_production_os.log`에 `loaded` / `IPC listening` 기록이 있어야 한다.
   Windows 기본: `%APPDATA%\REAPER\reaper_production_os.log`
   Linux 기본: `~/.config/REAPER/reaper_production_os.log`

## 수락 테스트

e2e는 OS를 가리지 않는다. 확장 로드된 REAPER가 `127.0.0.1:19847`에서 응답하면 같은 파일을 돌린다. 리눅스 서버 개발의 본선 게이트는 리눅스 REAPER + 이 테스트다. Windows REAPER 배포를 유지할 때만 같은 테스트를 Windows에서 한 번 더 돌린다.

REAPER가 프로젝트를 연 상태에서:

```powershell
python clients/cli/reaper_cmd.py ping
python tests/e2e/test_create_track_undo.py
python tests/e2e/test_track_ops.py
python tests/e2e/test_inspector.py
python tests/e2e/test_midi.py
python tests/e2e/test_transactions.py
python tests/e2e/test_music.py
python tests/e2e/test_midi_part.py
python tests/e2e/test_authoring.py
python tests/e2e/test_targets.py
python tests/e2e/test_macros.py
python tests/e2e/test_advisor.py
python tests/e2e/test_apply_advice.py
python tests/e2e/test_versions.py
python tests/e2e/test_nl.py
python tests/e2e/test_analysis.py
python tests/e2e/test_accompaniment.py
python tests/e2e/test_arrangement.py
python tests/e2e/test_frontend.py
python tests/e2e/test_mixing.py
python tests/e2e/test_fx.py
python tests/e2e/test_sound_design.py
python tests/e2e/test_automation.py
python tests/e2e/test_snapshot.py
python tests/e2e/test_mcp.py
python tests/e2e/test_prototype_melody.py
python tests/e2e/test_mix_analysis.py
python tests/e2e/test_mastering.py
python tests/e2e/test_dsp_graph.py
python tests/e2e/test_generated_fx.py
python tests/e2e/test_reactive_fx.py
python tests/e2e/test_workflow.py
python tests/e2e/test_reliability.py
```

Linux에서는 `python3`로 같은 명령을 실행한다.

자연어 (확장 로드된 REAPER):

```powershell
python -m agent "Set tempo to 92."
python -m agent "Create a sparse, melancholic 8-bar melody in A minor at 92 BPM."
python -m agent "Create a piano track."
python -m agent "Make drums that fit this."
python -m agent "Add a simple bass that follows this but stays out of the way."
python -m agent "Give me drums and bass for this."
python -m agent "Make the second chorus bigger."
python -m agent "Make the second asdf quieter."
python -m agent "The guitar is too forward. Move it back slightly."
python -m agent "Make this guitar more dreamy and washed out."
python -m agent "Make this guitar dreamy and distant."
python -m agent "Increase reverb into the chorus."
python -m agent "Only use the effect in the bridge."
python -m agent "Create a dark unstable tape delay."
python -m agent "Increase instability."
python -m agent "Whenever the kick hits, make the guitar temporarily darker."
python -m agent "Darken the guitar briefly whenever the kick hits."
python -m agent "Show me a plan to work this up."
python -m agent "Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
python -m agent "Check whether REAPER is connected."
python -m agent "save this as A"
python -m agent "I like A. Use that."
```

로컬 프론트엔드 (확장 로드된 REAPER):

```powershell
python -m agent.server --open
```

브라우저에서 `http://127.0.0.1:19848/` — 채팅, 연결 상태, 프로젝트 요약, 플랜, 실행 결과, Undo/Redo/Retry, 에러. DAW UI가 아니다. Node 없이 동작한다. React/TypeScript 소스는 `frontend/app`이며, 선택적으로:

```powershell
python -m agent.server
cd frontend/app
npm install
npm run dev
```

`npm run build` 후 `python -m agent.server`는 `frontend/app/dist`를 우선 서빙한다.

API 키 없이 `--mock`은 수락 문구에 대한 canned Production IR JSON을 쓴다. 라이브 LLM은 `RPOS_LLM_API_KEY` (선택 `RPOS_LLM_BASE_URL`, `RPOS_LLM_MODEL`).

수락 테스트는 다음을 검증한다.

1. `ping`
2. `create_track` → `"AI Test Track"`
3. `get_project_state`에 해당 트랙이 있다
4. `undo`가 트랙을 제거한다
5. 트랙 ID 집합이 생성 전과 같다
6. `rename_track` / `set_track_volume` / `set_track_pan` / `redo` / `delete_track`
7. `play` / `stop` 후 `transport.playing`
8. `create_midi_item` → 트랙 `items`에 MIDI 아이템
9. `create_marker` / `create_region` → `markers` / `regions`
10. `undo`가 리전·마커·아이템을 되돌린다
11. `delete_marker` / `delete_region`
12. 4마디 MIDI 아이템 + D major 코드 (`insert_midi_note`) → `get_midi_notes` / inspector `notes`에서 bar/beat/QN 위치 확인
13. `move_midi_note` / `set_midi_velocity` / `delete_midi_note` / `undo`
14. `execute_transaction`으로 트랙 + MIDI 아이템 + 섹션을 한 번에 생성
15. 한 번의 `undo`가 그 트랜잭션 전체를 되돌린다
16. `get_history` 상태 (`committed` / `undone`)
17. `create_section` / `delete_section`
18. `create_chord_progression`로 8마디 D major I–V–vi–IV MIDI
19. inspector / `get_midi_notes`에서 코드 피치·마디 위치 확인
20. 한 번의 `undo`가 진행 트랙·아이템·노트를 되돌린다
21. Production IR이 shell / 미등록 타입 / Command IR 이름을 거부한다
22. `"Set tempo to 92."` → `set_tempo` → inspector `tempo` ≈ 92
23. `"Create a piano track."` → `Piano` 트랙
24. `"Create an 8-bar D major chord progression."` → 그 트랙에 I–V–vi–IV MIDI
25. `"Make it quieter."` → 마지막 트랙 볼륨 절반
26. `"Undo that."` → 볼륨만 되돌린다
27. `analyze_source` MIDI: `sourceKind=midi`, 온셋=노트 시작, 다이나믹스=벨로시티, BPM=프로젝트 템포맵
28. `select_item` 후 `analyze_source` (id 없음)가 같은 MIDI 아이템을 분석한다
29. 클릭 WAV `create_audio_item` → `analyze_source`: `sourceKind=audio`, 추정 BPM/온셋/다이나믹스 (confidence < 1)
30. `create_accompaniment { roles: [drums] }`가 소스 길이에 맞는 Drums MIDI 트랙을 만든다 (kick/snare/hat)
31. 드럼 노트가 소스 온셋/비트 그리드에 정렬된다
32. 한 번의 `undo`가 생성된 반주만 되돌리고 소스는 남긴다
33. `analyze_source` MIDI 화성: 겹치는 3화음에서 key/chord events
34. `create_accompaniment { roles: [bass] }`가 코드 루트를 따르는 Bass MIDI를 만든다 (C2–E3, channel 0)
35. `roles: [drums, bass]`가 두 트랙을 만들고, 한 번의 `undo`가 둘 다 제거한다
36. `roles: [keys]`는 `VALIDATION_ERROR`
37. `"Make drums that fit this."` / `"Add a simple bass…"` / `"Give me drums and bass for this."` → `CreateAccompaniment`
38. `transform_section increase_energy`가 두 번째 chorus의 MIDI만 바꾸고 verse / 첫 chorus는 그대로 둔다
39. 한 번의 `undo`가 그 에너지 변경만 되돌린다
40. `add_layer` / `remove_layer`가 섹션 안의 `AI Layer`만 다루고, `duplicate_with_variation`은 원본 섹션을 유지한 채 뒤에 복사본을 만든다
41. `add_transition`은 대상 섹션 앞 1마디에만 필을 넣는다
42. `"Make the second chorus bigger."` → `IncreaseSectionEnergy` → `transform_section`
43. `python -m agent.server`가 `http://127.0.0.1:19848/`에서 채팅 UI를 연다
44. `GET /api/status`가 REAPER 연결·버전·프로젝트 요약을 반환한다
45. `POST /api/chat` `"Set tempo to 92."`가 Production IR 플랜과 `set_tempo` 결과를 반환한다
46. `GET /api/project`에 현재 템포/트랙 이름이 있다
47. `POST /api/undo`가 그 변경만 되돌린다
48. 지원하지 않는 발화는 `success: false`와 에러 코드를 보여 주고, 채팅 히스토리에 남는다
49. `apply_mix move_backward`가 기타 볼륨을 낮추고 `AI Reverb` 센드를 만들며, bass/drums 볼륨은 그대로 둔다
50. inspector `tracks[].fx` / `tracks[].sends`로 ReaEQ·리버브 버스를 확인한다
51. 한 번의 `undo`가 그 믹스 트랜잭션을 되돌린다
52. `set_pan` / `reduce_masking` / `increase_clarity` / `compress` / `set_reverb` / `create_send` / `balance`가 검사 가능한 상태 변경을 만든다
53. `"The guitar is too forward. Move it back slightly."` → `MoveInstrumentBackward` → `apply_mix`
54. `get_installed_plugins`에 스톡 ReaEQ가 있고 `pluginId` / `eq` capability가 있다
55. `insert_fx`가 트랙에 ReaEQ를 넣고 `get_project_state` `tracks[].fx`에 `id`가 있다
56. `get_fx_chain` / `get_fx_parameters`로 체인과 파라미터를 읽는다
57. `set_fx_parameter`가 값을 바꾸고, 한 번의 `undo`가 이전 FX 파라미터를 복구한다
58. `disable_fx` / `enable_fx` / `remove_fx`가 검사 가능한 상태 변경을 만들고 undo 된다
59. `apply_sound make_dreamier`가 capability로 리버브 플러그인을 골라 기타 트랙 FX에 넣고, bass는 그대로 둔다. mix `AI Reverb` 센드는 만들지 않는다
60. inspector `tracks[].fx`로 리버브(및 있으면 delay/EQ)를 확인한다
61. 한 번의 `undo`가 그 사운드 트랜잭션을 되돌린다
62. `increase_reverb` / `increase_distortion` / `create_telephone_effect` / `copy_fx_chain`가 검사 가능한 FX 변경을 만든다
63. `"Make this guitar more dreamy and washed out."` → `MakeDreamier` → `apply_sound`
64. `"Make this guitar dreamy and distant."` → `MakeDreamier` + `MoveInstrumentBackward` → `apply_sound` + `apply_mix` (한 트랜잭션)
65. `apply_effect_automation increase_reverb`가 기타 리버브 wet을 알려진 4마디 구간에 올리고, inspector `tracks[].automation`에 포인트가 있다
66. 한 번의 `undo`가 그 오토메이션을 되돌린다
67. 섹션 대상 `increase_reverb` / `only_in_section` / `rise_feedback`가 검사 가능한 엔벨로프를 만든다
68. `"Increase reverb into the chorus."` → `IncreaseReverbIntoSection` → `apply_effect_automation`
69. `compare_mix` verse vs chorus가 코러스가 최소 0.8 LU 더 크다고 측정한다
70. `apply_master` streaming+dynamic이 마스터 버스에 ReaLimit를 넣고 before/after를 반환하며, 한 번의 `undo`가 되돌린다
71. `validate_dsp_graph`가 Melting Echo 픽스처를 통과시키고, 알 수 없는 노드/무음 사이클/JSFX 필드는 `DSP_GRAPH_INVALID`로 거절하며 JSFX를 내지 않는다
72. `"Create a dark unstable tape delay."` → `InsertGeneratedFX` → namespaced JSFX insert; Melt/Instability/Darkness/Feedback/Mix 매크로가 보이고, `"Increase instability."` → `SetEffectMacro`가 값을 올리며, 한 번의 `undo`가 FX를 되돌린다. LLM/Command 결과는 JSFX 소스를 포함하지 않는다
73. `"Whenever the kick hits, make the guitar temporarily darker."` / `"Darken the guitar briefly whenever the kick hits."` → `InsertReactiveFX` → guitar에 generated JSFX, kick→guitar `destChannel` 2 사이드체인 센드. 한 번의 `undo`가 FX와 라우팅을 되돌린다. `sourceTrackId` 없으면 `VALIDATION_ERROR`. 결과는 JSFX 소스를 포함하지 않는다
74. `"Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."` / `"Show me a plan to work this up."` → `plan_production_workflow`로 inspect, `apply_production_workflow`로 Apply. Verse(없으면) + source-fit drums/bass + dreamy distant guitar, snapshot verify. 소스 없으면 `NO_SOURCE`, 기타 없으면 `TRACK_NOT_FOUND`. 한 번의 `undo`가 writes를 되돌린다. 새 C++ 타입이 아니다. `"Make drums that fit this."` / `"Make this guitar dreamy and distant."` / `"create an 8-bar dream pop verse"`는 기존 matcher를 유지한다
75. `"Check whether REAPER is connected."` / `"리퍼 연결 확인"` → `check_reaper`. 연결되면 version+latency, 끊기면 `connected: false` + `REAPER_DISCONNECTED` (세션을 꾸며내지 않음). `apply_master` / `restore_project_version` / `install_plugin` MCP write는 `confirm=true` 없이 변이하지 않고 `CONFIRM_REQUIRED`. `get_last_observation`이 마지막 tool/Command IR/verification/error/`latencyMs`를 반환. 한 user write = 한 undo.
76. 허용 목록 플러그인이 없으면 `list_plugin_allowlist` 후 `install_plugin`. inbox 파일이 없고 allowlist에 `url`+`sha256`이 있으면 Windows 호스트가 그 HTTPS만 받아 검증한다. 웹 검색, FX 브라우저 클릭, `.exe` 설치, 에이전트가 넘긴 URL은 `CAPABILITY_GAP` / validation. 설치는 REAPER undo로 되돌리지 않음. C++ 0.19.0 / MCP 0.32.0.

프로토콜 스키마는 [docs/protocol.md](docs/protocol.md)에 있다.

## Linux 서버에서 Cursor로 이어가기

Cursor 데스크톱은 [Linux 빌드](https://cursor.com/downloads) (AppImage / deb)가 있다. 무정전 서버에서는 데스크톱보다 CLI worker가 맞다. 노트북을 꺼도 에이전트가 서버에서 계속 돈다.

```bash
curl https://cursor.com/install -fsS | bash
cd /path/to/reaper-ai
agent login
agent worker start --name reaper-linux
```

지시는 [cursor.com/agents](https://cursor.com/agents) 또는 폰 앱에서 이 머신을 고르면 된다. Remote SSH로 노트북 Cursor만 열어 두면, 노트북이 끊길 때 에이전트도 끊긴다.

