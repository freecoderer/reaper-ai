# reaper-ai

Natural-Language Music Production OS on REAPER. 장기 방향은 [PLAN.md](PLAN.md)를 따른다.

이번 마일스톤은 결정적 C++ 제어 경로만 구현한다. LLM, MCP, 프론트엔드, 오디오 분석은 포함하지 않는다.

```text
External client
→ JSON Command IR
→ TCP 127.0.0.1:19847
→ parse / validate
→ main-thread executor
→ REAPER
```

## 요구 사항

- Windows x64
- CMake 3.24+
- Visual Studio Build Tools (MSVC)
- REAPER x64
- Python 3 (CLI / 수락 테스트)

## 빌드 / 설치

REAPER가 실행 중이면 DLL이 잠겨 복사가 실패할 수 있다. 먼저 REAPER를 종료한다.

이 환경은 Visual Studio 2026 Build Tools를 쓰므로 NMake로 빌드한다.

```powershell
cd D:\reaper-ai
$vcvars = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
cmd /c "`"$vcvars`" && cmake -S . -B build -G `"NMake Makefiles`" -DCMAKE_BUILD_TYPE=Release && cmake --build build"
```

성공하면 `reaper_production_os.dll`이 `%APPDATA%\REAPER\UserPlugins`로 복사된다.

## 프로토콜 단위 테스트 (REAPER 불필요)

```powershell
ctest --test-dir build -C Release --output-on-failure
```

## REAPER에서 확장 로드 확인

1. REAPER를 시작한다.
2. 콘솔에 `reaper_production_os: loaded`가 보여야 한다.
3. `%APPDATA%\REAPER\reaper_production_os.log`에 `loaded` / `IPC listening` 기록이 있어야 한다.

## 수락 테스트

REAPER가 프로젝트를 연 상태에서:

```powershell
python clients/cli/reaper_cmd.py ping
python tests/e2e/test_create_track_undo.py
```

수락 테스트는 다음을 검증한다.

1. `ping`
2. `create_track` → `"AI Test Track"`
3. `get_project_state`에 해당 트랙이 있다
4. `undo`가 트랙을 제거한다
5. 트랙 ID 집합이 생성 전과 같다

프로토콜 스키마는 [docs/protocol.md](docs/protocol.md)에 있다.
