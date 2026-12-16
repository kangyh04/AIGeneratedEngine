# 입력 (엔진 내부)

쓰는 법은 [usage/input.md](../usage/input.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 인터페이스 | `Input\InputModule.h`, `Pointer.h`, `CameraControls.h` | 컴포넌트가 보는 모듈. Win32 헤더 없이 쓴다 |
| 상태 | `Input\InputState.*` | 창 메시지와 Raw Input으로 만든 키·마우스 상태, 앱 활성 여부, 프레임 경계 |
| 게임패드 | `Input\Gamepad.*` | XInput 폴링(함수를 받아 시험에서 바꿔 끼운다), 원형 데드 존, 빈 슬롯 검사 간격 |
| 시스템 | `Input\InputSystem.*` | 메시지 받기, 오른쪽 버튼 동안 커서 숨김·고정(캡처·`ClipCursor`), 포인터, 카메라 조작 매핑 |
| 모듈 | `Modules\Win32Input.cpp` | `InputModule` + `AppModule`. 창 메시지를 받아 `InputSystem`에 넘긴다 |
| Null 모듈 | `Modules\NullInput.cpp` | 아무 입력도 주지 않는다. `-savecheck`가 쓴다([save-load.md](save-load.md)) |
| 카메라 | `Input\FreeCameraController.*`, `Scene\CameraController.h` | 조작 값으로 카메라 각도·위치 갱신 |

## 메시지와 프레임

- **메시지 전달:** 앱의 창 프로시저가 모든 메시지를 `AppModule::HandleWindowMessage`로 모듈에 넘기고, 그 뒤 `DefWindowProc`에도 넘긴다. `WM_INPUT`과 시스템 키에 `DefWindowProc`가 필요하기 때문이다.
- **Raw Input:** 마우스 이동은 Raw Input(`RegisterRawMouse`)으로 받는다. 창에 포커스가 있을 때 `WM_INPUT`으로 온다. 절대 좌표 이벤트는 무시한다.
- **커서:** 커서 위치는 `WM_MOUSEMOVE`로 받는다. `WM_MOUSELEAVE`(`TrackMouseEvent`)부터 다음 이동까지는 커서가 없다. 이동 메시지의 `MK_` 플래그가 뗀 것으로 알리는 버튼은 뗀 것으로 본다(창 밖에서 뗀 경우).
- **활성 여부:** `WM_ACTIVATEAPP`로 정한다. 비활성 동안 포인터와 게임패드를 쓰지 않는다.
- **프레임 경계:** 프레임은 `EndFrame`에서 다음 `EndFrame`까지다. 모듈의 `EndUpdate`가 부르므로, 모든 컴포넌트가 그 프레임의 눌림·이동을 읽은 뒤다.
- **클라이언트 크기:** 포인터의 클라이언트 크기는 읽을 때 잰다. 프레임 중에는 창 메시지가 오지 않으므로, 그래픽스 모듈이 프레임 시작에 쓴 크기와 같다.

## 카메라 조작

`GetCameraControls`가 키보드·마우스와 게임패드를 더한다.

- **이동:** 길이 1 이하로 자른다.
- **회전:** 마우스는 카운트당 라디안, 스틱은 초당 라디안 × 프레임 시간이다.
- **적용:** `FreeCameraController`가 `Scene::UpdateCamera`로 yaw·pitch를 갱신한다(피치 한도). 이동은 카메라 기준 x·z와 월드 y로 한다.
