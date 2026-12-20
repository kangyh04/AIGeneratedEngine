# 입력 (사용법)

키보드·마우스(Raw Input)·게임패드(XInput) 입력이다. 게임의 조작은 액션 파일에 "이동", "점프" 같은 액션과 그 키로 적고, 컴포넌트는 키가 아니라 액션을 읽는다. UI 포인터, 자유 카메라 조작 값, 키 하나의 눌림도 읽을 수 있다.

엔진 내부 구조는 [internals/input.md](../internals/input.md)에 있다.

## 쓰는 법

엔진이 입력 모듈(Win32)을 늘 넣는다. 컴포넌트는 `Input::InputModule`로 읽는다.

```cpp
Input::InputModule& input = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>();
const Math::Vector3 move = input.GetActions().Get("Move").value;
if (input.GetActions().Get("Jump").triggered) { /* 이 프레임에 뛴다 */ }
if (const std::optional<Input::Pointer> pointer = input.GetPointer()) { /* pointer->down, pressed, released */ }
```

| 함수 | 돌려주는 것 |
|---|---|
| `GetActions()` | 게임의 액션과 매핑 컨텍스트. 아래 "액션" |
| `WasKeyPressed(key)` | 이 프레임에 키(가상 키 코드, 예: `'M'`, `VK_SPACE`)가 눌렸는지. 뗀 뒤라도 true. 컨텍스트와 상관없이 읽으므로 디버그 키에 쓴다 |
| `GetPointer()` | 커서 위치(클라이언트 영역 픽셀 중심, x 오른쪽·y 아래, `ScreenRect`와 같은 축), 그때의 클라이언트 크기, 왼쪽 버튼의 `down`·`pressed`·`released`. 아래 경우에는 없음 |
| `GetCameraControls(elapsedSeconds)` | 자유 카메라 이동(`move`)·회전(`look`)·빠르게(`fast`) |
| `SetCursorLocked(locked)`, `IsCursorLocked()` | 커서를 숨기고 창 가운데에 고정하거나 푼다. 지금 고정됐는지. 아래 "커서 고정" |

`GetPointer()`가 없음을 돌려주는 경우:

- 커서가 클라이언트 영역 밖에 있을 때
- 커서가 고정된 동안, 오른쪽 버튼으로 카메라를 돌리는 동안
- 앱이 비활성일 때
- 클라이언트 영역이 비었을 때(최소화)

### 액션

Unreal의 Enhanced Input과 같은 나눔이다. 액션은 플레이어가 하는 일이고, 매핑은 키 하나를 액션에 잇고, 컨텍스트는 걷기·메뉴처럼 상황마다 함께 켜고 끄는 매핑 묶음이다.

1. 액션 파일을 쓴다(데모: `TechDemo\Assets\Input\Actions.json`). 게임마다 하나다.
2. vcxproj에 `JsonSource` 항목으로 더하고, `Game::inputActions`에 에셋 경로를 준다([game-project.md](game-project.md)).
3. 컴포넌트가 컨텍스트를 켜고 액션을 읽는다.

```json
{
  "format": "CustomEngine.InputActions", "version": 1,
  "actions": [
    { "name": "Move", "maxLength": 1 },
    { "name": "Look" },
    { "name": "Interact", "trigger": "hold", "seconds": 0.5 }
  ],
  "contexts": [
    { "name": "Walking", "mappings": [
      { "action": "Move", "key": "D" },
      { "action": "Move", "key": "A", "scale": -1 },
      { "action": "Move", "key": "W", "axis": "y" },
      { "action": "Move", "key": "GamepadLeftX" },
      { "action": "Look", "key": "MouseX", "scale": 0.002, "while": "MouseRight" },
      { "action": "Look", "key": "GamepadRightX", "scale": 2, "perSecond": true },
      { "action": "Interact", "key": "E" },
      { "action": "Interact", "key": "GamepadX" }
    ] }
  ]
}
```

```cpp
Input::InputActions& actions = input.GetActions();
actions.AddContext("Walking", 0);	// 다음 프레임부터 듣는다
actions.AddContext("Menu", 1);		// 두 컨텍스트에 다 있는 키는 우선순위가 높은 메뉴만 받는다
actions.RemoveContext("Menu");
```

**액션의 멤버**

| 멤버 | 뜻 |
|---|---|
| `name` | 코드가 부르는 이름 |
| `trigger` | 언제 `triggered`가 되는지. 적지 않으면 `down` |
| `seconds` | `hold`·`tap`의 시간. 두 트리거에는 꼭 적고 다른 트리거에는 적지 않는다 |
| `maxLength` | 값의 길이를 여기까지 자른다. 1이면 두 키로 대각선을 가도 빨라지지 않는다. 적지 않으면 자르지 않는다 |

| `trigger` | `triggered`인 프레임 |
|---|---|
| `down` | 키가 눌려 있는 모든 프레임 |
| `pressed` | 키가 눌린 프레임 |
| `released` | 키를 모두 뗀 프레임 |
| `hold` | `seconds` 동안 누르고 있은 프레임, 한 번 |
| `tap` | `seconds` 안에 뗀 프레임 |

**매핑의 멤버**

| 멤버 | 뜻 |
|---|---|
| `action`, `key` | 액션 이름과 키 이름 |
| `axis` | 값의 어느 성분에 더하는지: `x`(기본), `y`, `z` |
| `scale` | 키 값에 곱한다(기본 1). 음수면 방향이 뒤집힌다 |
| `perSecond` | `true`면 프레임 시간도 곱한다. 스틱으로 카메라를 돌릴 때 쓴다. 마우스는 이미 프레임 동안 움직인 양이므로 쓰지 않는다 |
| `while` | 이 키를 누르고 있을 때만 매핑이 듣는다 |

**키 이름**(정본은 `Input\InputActions.cpp`의 `c_namedKeys`)

| 종류 | 이름 | 값 |
|---|---|---|
| 키보드 | `A`~`Z`, `0`~`9`, `F1`~`F12`, `Space`, `Enter`, `Escape`, `Tab`, `Backspace`, `Shift`, `Ctrl`, `Alt`, `Left`, `Right`, `Up`, `Down`, `Insert`, `Delete`, `Home`, `End`, `PageUp`, `PageDown` | 눌리면 1 |
| 마우스 버튼 | `MouseLeft`, `MouseRight`, `MouseMiddle`, `MouseBack`, `MouseForward` | 눌리면 1 |
| 마우스 축 | `MouseX`(오른쪽), `MouseY`(위), `MouseWheel`(앞으로) | 그 프레임의 카운트, 휠은 눈금 |
| 게임패드 버튼 | `GamepadA`, `GamepadB`, `GamepadX`, `GamepadY`, `GamepadLB`, `GamepadRB`, `GamepadLeftStick`, `GamepadRightStick`(스틱 누르기), `GamepadStart`, `GamepadBack`, `GamepadUp`, `GamepadDown`, `GamepadLeft`, `GamepadRight`(방향 패드) | 눌리면 1 |
| 게임패드 축 | `GamepadLeftX`, `GamepadLeftY`, `GamepadRightX`, `GamepadRightY` | 데드 존을 뺀 -1~1, y는 위 |
| 게임패드 트리거 | `GamepadLT`, `GamepadRT` | 데드 존을 뺀 0~1 |

**`Get(이름)`이 돌려주는 것**(`Input::ActionState`)

| 멤버 | 뜻 |
|---|---|
| `value` | 눌린 매핑의 합(`Math::Vector3`). 액션이 시작하지 않았으면 0 |
| `seconds` | 시작한 뒤 지난 시간. 끝나는 프레임에도 있다. `hold` 진행 표시에 쓴다 |
| `started` | 이 프레임에 시작했다(첫 키가 눌렸다) |
| `triggered` | 이 프레임에 트리거 조건이 맞았다 |
| `completed`, `canceled` | 이 프레임에 끝났다(키를 모두 뗐거나 컨텍스트가 꺼졌다). 그 사이 `triggered`였으면 `completed`, 아니면 `canceled` |

컨텍스트의 규칙:

- 시작할 때는 아무 컨텍스트도 켜져 있지 않다. `AddContext`와 `RemoveContext`는 다음 프레임부터 듣고, 켜진 컨텍스트를 다시 `AddContext`하면 우선순위만 바뀐다.
- 켜진 컨텍스트 여럿이 같은 키를 매핑하면 우선순위가 가장 높은 것만 듣는다. `while` 때문에 듣지 않는 매핑도 그 키를 가져간다. 우선순위가 같으면 모두 듣는다.
- 컨텍스트가 켜질 때 이미 눌려 있던 키는 새로 눌린 것이 아니다. `down` 액션만 바로 반응하고 나머지는 떼었다 다시 눌러야 한다. 그래서 메뉴를 연 키가 그 메뉴의 선택까지 누르지 않는다.
- 컨텍스트가 꺼져서 끝난 액션은 뗀 것이 아니다. `released`·`tap`은 `triggered`가 되지 않고 `canceled`다.
- 켜진 컨텍스트와 우선순위는 저장 슬롯에 담긴다. 눌린 키와 `hold` 진행은 담기지 않는다([save-load.md](save-load.md)).

### 커서 고정

버튼을 누르지 않고 마우스로 둘러보는 게임이 쓴다. 엔진은 커서를 고정하고 풀기만 하고, 언제 고정할지는 게임이 정한다(데모: `TechDemo\CharacterDemo.cpp`의 `UpdateCursor`).

1. 마우스 둘러보기 매핑(`MouseX`, `MouseY`, `while` 없이)을 별도 컨텍스트에 적는다.
2. 조작을 시작할 때 `SetCursorLocked(true)`를 부르고, `Esc`를 누르면 `SetCursorLocked(false)`로 푼다.
3. 풀려 있을 때 `GetPointer()`의 `released`로 다시 고정한다. `pressed`로 고정하면 커서 아래 UI 버튼의 클릭이 끊기고, 누르고 있는 왼쪽 버튼이 게임의 `MouseLeft` 액션에 들어온다.
4. 매 프레임 `IsCursorLocked()`에 맞춰 1의 컨텍스트를 켜고 끈다. 다른 창으로 가면 커서가 저절로 풀리므로, 2와 3에서만 켜고 끄면 커서가 풀린 채로 카메라가 돈다.

- 다른 창으로 갔다 돌아와도 다시 고정되지 않는다. 창이 맨 앞에 있지 않을 때 `SetCursorLocked(true)`는 아무 일도 하지 않는다.
- 고정한 동안 오른쪽 버튼을 눌렀다 떼도 풀리지 않는다.
- 고정한 동안에는 포인터가 없어서 UI 버튼을 누를 수 없다.
- 고정 상태는 저장 슬롯에 담기지 않는다.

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

- **게임패드:** 처음 연결된 게임패드 하나를 쓰고, 연결이 끊길 때까지 그것을 쓴다. 빈 슬롯은 몇 초마다만 검사한다(XInput 문서의 권장). 데드 존은 `Xinput.h`의 권장값이다. 앱이 비활성일 때는 게임패드를 세지 않는다.
- **액션 파일 오류:** 모르는 멤버·키·액션 이름, 겹친 이름, 빠진 `seconds`는 시작할 때 파일과 위치를 담은 `std::runtime_error`다. 코드가 파일에 없는 이름을 부르면 `std::logic_error`다.
- **없는 것:** 실행 중 키 재설정, 텍스트 입력(IME), 왼쪽·오른쪽 Shift 구분, 액션 하나에 트리거 여럿(액션을 둘로 나눈다), 알림 함수(매 프레임 `Get`으로 읽는다).
- **UI와 겹치는 왼쪽 버튼:** UI 버튼을 누른 클릭도 `MouseLeft` 액션에 들어온다. 메뉴가 열린 동안 게임 컨텍스트를 끄거나 메뉴 컨텍스트가 `MouseLeft`를 가져가게 한다.
- **커서:** 오른쪽 버튼을 누른 동안이나 `SetCursorLocked`로 고정한 동안에만 커서를 숨기고 고정한다. 고정하지 않고 `MouseX`로 둘러보면 커서가 창 밖으로 나갈 수 있다.
- **짧은 프레임 안의 두 번 누름:** 한 프레임 안에서 떼었다 다시 누른 키는 계속 눌린 것으로 본다(`Input\Key.cpp`의 `shortcut:`).
- **절대 좌표 마우스:** 펜이나 원격 데스크톱이 보내는 절대 좌표 Raw Input은 무시한다(카메라 회전에 쓰이지 않는다).
- **창 밖에서 뗀 버튼:** 창 밖에서 뗀 마우스 버튼은 다음 `WM_MOUSEMOVE`의 플래그로 뗀 것으로 본다.

## 프레임 시점

- 한 프레임의 눌림·뗌·마우스 이동은 갱신 동안 모인 창 메시지다.
- 입력 모듈의 `BeginUpdate`(모든 `Start`·`Update` 전)에서 게임패드를 읽고 그 프레임의 액션을 정한다.
- 입력 모듈의 `EndUpdate`에서 다음 프레임을 시작한다(누른 키는 계속 눌린 상태다).
- 프레임 안에서는 창 메시지가 오지 않으므로, 그 프레임 내내 같은 값을 읽는다.

## 데모

- TechDemo의 카메라가 `FreeCameraController`를 쓴다.
- 배경음 음소거 키는 `TechDemo\AudioDemo.h`의 `c_musicMuteKey`다.
- 캐릭터 데모의 걷기·둘러보기·점프는 액션이다(`Assets\Input\Actions.json`의 컨텍스트 `Character`와 `CharacterMouse`). 조작 전환 키 `c_controlKey`(`TechDemo\CharacterDemo.cpp`)가 `Character`를 켜고 끄고, `CharacterMouse`는 커서가 고정된 동안만 켜진다([usage/character-controller.md](character-controller.md)).
- UI 버튼은 `GetPointer`로 누른다([usage/ui.md](ui.md)).

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Input\InputModule.h`, `Pointer.h`, `CameraControls.*` | 모듈 인터페이스, 포인터, 카메라 조작 매핑 | `InputTests` |
| `Input\InputActions.*`, `Key.*` | 액션 파일 읽기(형식의 정본은 `InputActions.cpp` 머리 주석), 액션·컨텍스트, 키 값 | `InputTests`, `SaveTests`(`TestInputContexts`) |
| `Input\InputState.*`, `InputSystem.*`, `Gamepad.*` | 창 메시지·Raw Input 상태, 커서 고정, XInput | `InputTests` |
| `Modules\Win32Input.cpp` | Win32 입력 모듈(`InputSystem` 위임) | — |
| `Input\FreeCameraController.*`, `Scene\CameraController.h` | 자유 카메라 | `InputTests`(`UpdateCamera`) |
