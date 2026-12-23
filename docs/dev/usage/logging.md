# 로그와 콘솔 (사용법)

## 하는 일

엔진과 게임 코드가 텍스트 한 줄을 디버거 출력과 콘솔 창에 쓴다. 엔진은 시작 정보, Level·프리팹 읽기, D3D12 디버그 레이어 메시지, 최상위 오류를 쓴다.

## 콘솔 창

- Debug 빌드는 늘 연다. Release는 명령줄 `-console`일 때 연다(Debug에서 `-console`은 받아들이고 효과가 없다). `-console`을 두 번 주면 시작 오류다.
- 콘솔에 쓰는 줄은 모두 디버거 출력(`OutputDebugStringW`)에도 간다.
- 콘솔을 닫거나(닫기 단추, 작업 관리자의 작업 끝내기) 콘솔에서 Ctrl+C·Ctrl+Break를 누르면 게임 창을 닫은 것과 같이 정상 종료한다. Debug는 `debug-layer.log`를 쓰고 종료 코드 0으로 끝난다. 창을 만들기 전(장면을 읽는 중)이면 시작을 마친 뒤 첫 메시지 처리에서 닫는다.

## 쓰는 법

```cpp
#include "..\Common\Log.h"

CustomEngine::Log("상자 {}개를 다시 떨어뜨린다", count);	// std::format 형식, UTF-8
CustomEngine::LogLine(text);								// 이미 만든 std::string_view
```

- 줄 끝 줄바꿈은 함수가 붙인다.
- 수준(정보·경고)과 시각 표시는 없다.
- 여러 스레드에서 동시에 불러도 줄이 섞이지 않는다.
- 잘못된 UTF-8 바이트는 U+FFFD로 바뀌고 줄은 남는다.

## 엔진이 쓰는 줄

| 언제 | 줄 |
|---|---|
| 시작 | `Graphics module <이름> with sample count <표본 수> and vsync <on\|off>, physics module <이름> with broad phase <이름>, audio module <이름>`, `Asset root <경로>` |
| 프리팹 파일을 프로세스에서 처음 읽을 때(경로마다 한 번) | `First read of the prefab file <경로>` |
| Level 파일을 읽었을 때 | `Read the level file <경로> with <수> game objects` |
| 그래픽 디바이스를 만들 때마다(다시 만들 때 포함) | `Graphics adapter <GPU 이름>` |
| 창을 만든 뒤 | `Window client area <너비> x <높이> pixels` |
| `-frametimes`로 띄웠을 때 1초마다 | `Frame times: ...`([frame-timing.md](frame-timing.md)) |
| Debug, 디버그 레이어 메시지가 날 때 | `Validation layer: <심각도> #<ID>: <설명>`(`debug-layer.log`와 같은 형식) |
| 최상위 오류 | `Error: <메시지>`, 같은 내용의 메시지 박스와 함께 |

## 한도와 함정

- **콘솔을 열기 전의 오류:** CPU 검사 실패와 `-console` 두 번 오류는 콘솔에 나오지 않고 디버거 출력과 메시지 박스로만 나온다.
- **시험 실행 파일:** 콘솔을 열지 않으므로 표준 출력의 시험 결과에 로그가 섞이지 않는다.
- **디버거 출력의 한글:** 유니코드를 받지 않는 디버거 출력 수집기에서는 시스템 ANSI 코드 페이지로 바뀌어 한글이 `?`로 보인다. VS 디버거처럼 유니코드를 받는 디버거와 콘솔에서는 깨지지 않는다.
- **디버그 레이어 메시지 범위:** 디버그 텍스트와 같은 필터를 거친다(기본으로 INFO는 나오지 않는다). `debug-layer.log`는 지금처럼 종료할 때 쓴다.
- **5초 한도:** 콘솔을 닫았을 때 정상 종료가 5초 안에 끝나지 않으면 Windows가 프로세스를 끝낸다(종료 코드 0xC000013A). 시작 오류 메시지 박스가 떠 있을 때 콘솔을 닫으면 5초 뒤 이렇게 끝난다. 그때 Ctrl+Break는 박스를 그대로 두고, 박스를 닫으면 종료 코드 1이다.
- **Ctrl+C 무시 속성:** 부모 프로세스가 Ctrl+C를 무시하게 해 두었으면(그 속성은 자식에 상속된다) Ctrl+C가 게임에 오지 않는다. 그때도 Ctrl+Break는 온다.

## 관련 소스와 시험

- `Common\Log.h`·`Log.cpp`, `App.cpp`(`RunApp`의 콘솔·`-console`, `OnConsoleControl`).
- `Modules\RhiGraphics.cpp`(검증 메시지·어댑터 줄), `Scene\LevelFile.cpp`(Level·프리팹 줄).
- 시험 `RHID3D12Tests`(`TestValidationMessageFunction`, `TestAdapterName`).
