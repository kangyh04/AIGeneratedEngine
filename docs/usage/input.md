# 입력 (사용법)

키보드·마우스(Raw Input)·게임패드(XInput) 입력이다. 컴포넌트는 입력 모듈로 키 눌림, UI 포인터, 자유 카메라 조작 값을 읽는다.

엔진 내부 구조는 [internals/input.md](../internals/input.md)에 있다.

## 쓰는 법

엔진이 입력 모듈(Win32)을 늘 넣는다. 컴포넌트는 `Input::InputModule`로 읽는다.

```cpp
Input::InputModule& input = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>();
if (input.WasKeyPressed('M')) { /* 이 프레임에 M이 눌렸다 */ }
if (const std::optional<Input::Pointer> pointer = input.GetPointer()) { /* pointer->down, pressed, released */ }
```

| 함수 | 돌려주는 것 |
|---|---|
| `WasKeyPressed(key)` | 이 프레임에 키(가상 키 코드, 예: `'M'`, `VK_SPACE`)가 눌렸는지. 뗀 뒤라도 true |
| `GetPointer()` | 커서 위치(클라이언트 영역 픽셀 중심, x 오른쪽·y 아래, `ScreenRect`와 같은 축), 그때의 클라이언트 크기, 왼쪽 버튼의 `down`·`pressed`·`released`. 아래 경우에는 없음 |
| `GetCameraControls(elapsedSeconds)` | 자유 카메라 이동(`move`)·회전(`look`)·빠르게(`fast`). 게임패드도 이때 읽는다 |

`GetPointer()`가 없음을 돌려주는 경우:

- 커서가 클라이언트 영역 밖에 있을 때
- 오른쪽 버튼으로 카메라를 돌리는 동안
- 앱이 비활성일 때
- 클라이언트 영역이 비었을 때(최소화)

### 자유 카메라

`CustomEngine::FreeCameraController`를 카메라 게임오브젝트에 붙이면 자유 카메라가 된다.

| 동작 | 키보드·마우스 | 게임패드 |
|---|---|---|
| 이동 | WASD | 왼쪽 스틱 |
| 위·아래 | E·Q | RB·LB |
| 둘러보기 | 오른쪽 버튼을 누른 채 마우스(커서를 숨기고 고정) | 오른쪽 스틱 |
| 빠르게 | Shift | 왼쪽 스틱 누르기 |

- 키보드와 게임패드 입력은 더해진다.
- 속도·감도·피치 한도는 `Input\CameraControls.h`와 `Scene\CameraController.h`의 상수다.
- 시작할 때 게임오브젝트의 회전에서 시작하고, 롤은 버린다.

## 한도와 함정

- **게임패드:** 처음 연결된 게임패드 하나를 쓰고, 연결이 끊길 때까지 그것을 쓴다. 빈 슬롯은 몇 초마다만 검사한다(XInput 문서의 권장). 트리거는 읽지 않는다. 데드 존은 `Xinput.h`의 권장값이다. 앱이 비활성일 때는 게임패드를 세지 않는다.
- **입력 매핑 없음:** 액션 매핑, 키 재설정, 텍스트 입력(IME)은 없다. 마우스 휠과 키 뗌은 입력 상태(`Input\InputState.h`)에는 있지만, 모듈 인터페이스로 나오지 않는다.
- **절대 좌표 마우스:** 펜이나 원격 데스크톱이 보내는 절대 좌표 Raw Input은 무시한다(카메라 회전에 쓰이지 않는다).
- **창 밖에서 뗀 버튼:** 창 밖에서 뗀 마우스 버튼은 다음 `WM_MOUSEMOVE`의 플래그로 뗀 것으로 본다.

## 프레임 시점

- 한 프레임의 눌림·뗌·마우스 이동은 갱신 동안 모인 창 메시지다.
- 입력 모듈의 `EndUpdate`에서 다음 프레임을 시작한다(누른 키는 계속 눌린 상태다).
- 프레임 안에서는 창 메시지가 오지 않으므로, 그 프레임 내내 같은 값을 읽는다.

## 데모

- TechDemo의 카메라가 `FreeCameraController`를 쓴다.
- 배경음 음소거 키는 `TechDemo\AudioDemo.h`의 `c_musicMuteKey`다.
- 캐릭터 데모의 조작 전환·점프 키는 `TechDemo\CharacterDemo.cpp`의 `c_controlKey`·`c_jumpKey`다([usage/character-controller.md](character-controller.md)).
- UI 버튼은 `GetPointer`로 누른다([usage/ui.md](ui.md)).

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Input\InputModule.h`, `Pointer.h`, `CameraControls.*` | 모듈 인터페이스, 포인터, 카메라 조작 매핑 | `InputTests` |
| `Input\InputState.*`, `InputSystem.*`, `Gamepad.*` | 창 메시지·Raw Input 상태, 커서 고정, XInput | `InputTests` |
| `Modules\Win32Input.cpp` | Win32 입력 모듈(`InputSystem` 위임) | — |
| `Input\FreeCameraController.*`, `Scene\CameraController.h` | 자유 카메라 | `InputTests`(`UpdateCamera`) |
