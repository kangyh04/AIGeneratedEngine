# 입력 (엔진 내부)

쓰는 법은 [usage/input.md](../usage/input.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 인터페이스 | `Input\InputModule.*`, `Pointer.h`, `CameraControls.h`, `InputActions.h` | 컴포넌트가 보는 모듈. Win32 헤더 없이 쓴다 |
| 액션 | `Input\InputActions.*` | 액션 파일 읽기, 컨텍스트, 매핑의 합과 트리거. 키 값을 함수로 받아 장치를 모른다 |
| 키 | `Input\Key.*` | 매핑이 읽는 키·버튼·축 하나의 값을 상태와 게임패드에서 |
| 상태 | `Input\InputState.*` | 창 메시지와 Raw Input으로 만든 키·마우스 상태, 앱 활성 여부, 프레임 경계 |
| 게임패드 | `Input\Gamepad.*` | XInput 폴링(함수를 받아 시험에서 바꿔 끼운다), 스틱의 원형 데드 존과 트리거의 데드 존, 빈 슬롯 검사 간격 |
| 시스템 | `Input\InputSystem.*` | 메시지 받기, 커서 숨김·고정(캡처·`ClipCursor`), 포인터, 카메라 조작 매핑 |
| 모듈 | `Modules\Win32Input.cpp` | `InputModule` + `AppModule`. 창 메시지를 받아 `InputSystem`에 넘긴다 |
| Null 모듈 | `Modules\NullInput.cpp` | 아무 입력도 주지 않는다. `-savecheck`가 쓴다([save-load.md](save-load.md)) |
| 카메라 | `Input\FreeCameraController.*`, `Scene\CameraController.h` | 조작 값으로 카메라 각도·위치 갱신 |

## 메시지와 프레임

- **메시지 전달:** 앱의 창 프로시저가 모든 메시지를 `AppModule::HandleWindowMessage`로 모듈에 넘기고, 그 뒤 `DefWindowProc`에도 넘긴다. `WM_INPUT`과 시스템 키에 `DefWindowProc`가 필요하기 때문이다.
- **Raw Input:** 마우스 이동은 Raw Input(`RegisterRawMouse`)으로 받는다. 창에 포커스가 있을 때 `WM_INPUT`으로 온다. 절대 좌표 이벤트는 무시한다.
- **커서:** 커서 위치는 `WM_MOUSEMOVE`로 받는다. `WM_MOUSELEAVE`(`TrackMouseEvent`)부터 다음 이동까지는 커서가 없다. 이동 메시지의 `MK_` 플래그가 뗀 것으로 알리는 버튼은 뗀 것으로 본다(창 밖에서 뗀 경우).
- **커서 고정:** 오른쪽 버튼과 `SetCursorLocked`가 같은 `HoldCursor`·`FreeCursor`를 쓴다. 버튼은 커서가 있던 자리에, `SetCursorLocked`는 창 가운데에 고정한다(게임을 켤 때 커서가 창 밖에 있을 수 있다). `WM_KILLFOCUS`와 `WM_CAPTURECHANGED`는 둘 다 풀고, `WM_RBUTTONUP`은 `m_cursorLocked`가 아닐 때만 푼다.
- **맨 앞 창만 고정:** `SetCursorLocked(true)`는 `GetForegroundWindow`가 이 창일 때만 고정한다. 아니면 다른 앱의 커서를 잡고, 고정을 푸는 `WM_KILLFOCUS`도 오지 않는다.
- **활성 여부:** `WM_ACTIVATEAPP`로 정한다. 비활성 동안 포인터와 게임패드를 쓰지 않는다.
- **프레임 시작:** 모듈의 `BeginUpdate`가 게임패드를 한 번 폴링하고 액션을 평가한다. 프레임 시간을 읽은 뒤이고 `Start`·`Update` 전이라, 모든 컴포넌트가 그 프레임 내내 같은 값을 본다.
- **프레임 경계:** 프레임은 `EndFrame`에서 다음 `EndFrame`까지다. 모듈의 `EndUpdate`가 부르므로, 모든 컴포넌트가 그 프레임의 눌림·이동을 읽은 뒤다.
- **클라이언트 크기:** 포인터의 클라이언트 크기는 읽을 때 잰다. 프레임 중에는 창 메시지가 오지 않으므로, 그래픽스 모듈이 프레임 시작에 쓴 크기와 같다.

## 액션 평가

`InputActions::Update`가 프레임마다 다음 순서로 한다.

1. 키마다, 그 키를 매핑하는 켜진 컨텍스트 중 가장 높은 우선순위를 구한다.
2. 컨텍스트의 매핑마다 키 값을 읽는다. 값이 0이 아니면 눌린 것이다(축도 같다). 앞 프레임과 달라졌으면 눌림이나 뗌이다.
3. 켜져 있고 우선순위가 1의 값과 같은 컨텍스트의 매핑만 액션에 더한다: 값의 합, 눌려 있는지, 눌림·뗌이 있었는지.
4. 액션마다 시작·트리거·끝을 정한다.

- **앞 프레임의 눌림:** 액션이 아니라 매핑마다, 꺼진 컨텍스트의 매핑까지 기억한다. 그래서 컨텍스트가 켜질 때 이미 눌려 있던 키가 새로 눌린 것으로 보이지 않는다.
- **뗌과 꺼짐의 구분:** 키를 떼면 3에 뗌이 있고, 컨텍스트만 꺼지면 없다. `released`·`tap`은 뗌이 있을 때만 트리거된다.
- **컨텍스트를 바꿔도 이어짐:** 두 컨텍스트가 같은 액션에 같은 키를 매핑하면, 한 프레임에 하나를 끄고 다른 것을 켜도 액션이 끝났다 다시 시작하지 않는다.
- **저장:** `InputModule`이 켜진 컨텍스트의 이름과 우선순위를 스냅샷의 `modules.input.contexts`에 쓴다([save-load.md](save-load.md)). 켜진 것이 없으면 쓰지 않고, 불러올 때 멤버가 없으면 모두 끈다. 액션 파일에 없는 이름이면 불러오기를 거절한다.

## 카메라 조작

`GetCameraControls`가 키보드·마우스와 게임패드를 더한다.

- **이동:** 길이 1 이하로 자른다.
- **회전:** 마우스는 카운트당 라디안, 스틱은 초당 라디안 × 프레임 시간이다.
- **적용:** `FreeCameraController`가 `Scene::UpdateCamera`로 yaw·pitch를 갱신한다(피치 한도). 이동은 카메라 기준 x·z와 월드 y로 한다.
