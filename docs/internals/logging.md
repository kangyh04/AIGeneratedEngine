# 로그와 콘솔 — 엔진 내부

사용법은 [usage/logging.md](../usage/logging.md).

## 줄 쓰기

- `LogLine`은 UTF-8을 UTF-16으로 바꾼다(`MultiByteToWideChar`, 플래그 없음이라 잘못된 바이트는 U+FFFD). 그다음 전역 잠금 안에서 `OutputDebugStringW`와, 콘솔이 열렸으면 `WriteConsoleW`를 부른다. 잠금 안에서 D3D를 부르지 않으므로 디버그 레이어 스레드와 잠금 순서가 엇갈리지 않는다.
- 콘솔 쓰기 결과는 무시한다. 로그가 게임을 끝내거나 보고하던 오류를 바꿔치면 안 되고, 같은 줄이 디버거 출력에 있다. `LogLine`은 `noexcept`라 메모리 할당 실패는 `std::terminate`다.
- `Log.h`에는 Windows 타입이 없다. `Scene\` 코어(`LevelFile.cpp`)도 로그를 부르므로, 그 소스를 컴파일하는 시험 프로젝트는 `Common\Log.cpp`도 컴파일한다.

## 콘솔

- `OpenLogConsole`이 `AllocConsole` 뒤 `CreateFileW("CONOUT$")`로 콘솔 화면 버퍼를 연다. 표준 출력이 다른 곳으로 가도 콘솔에 쓴다(`WriteConsole`은 리디렉션된 표준 핸들에서 실패한다). 핸들은 프로세스가 끝날 때까지 닫지 않는다.
- `RunApp`이 `try` 첫 줄에서 연다(Debug는 늘, Release는 `-console`). 그 전의 오류는 디버거 출력과 메시지 박스만 있다.

## 콘솔 신호와 정상 종료

`RunApp`이 콘솔을 연 뒤 `SetConsoleCtrlHandler(OnConsoleControl, TRUE)`로 처리기를 등록한다. 처리기는 시스템이 새로 만든 스레드에서 돈다.

- **처리 방식:** Ctrl+C·Ctrl+Break·콘솔 닫기(`CTRL_CLOSE_EVENT`)를 받는다. 받으면 `g_consoleCloseRequested`를 세우고, 게임 창이 있으면 그 창에 `WM_CLOSE`를 보낸다. 창을 닫는 것과 같은 정상 종료(`App::Shutdown`, `debug-layer.log`)로 이어진다. 로그오프·시스템 종료 신호는 FALSE를 돌려 기본 처리기에 넘긴다.
- **Ctrl+C·Ctrl+Break:** 곧바로 TRUE를 돌려준다. 그러면 다음 처리기(기본 처리기 `ExitProcess`)가 불리지 않는다. 이 두 신호에는 시간 한도가 없다.
- **콘솔 닫기:** 처리기가 돌아가면 시스템이 프로세스를 끝낸다. 그래서 `Sleep(INFINITE)`으로 기다리고, 그동안 주 스레드가 `wWinMain`에서 나가며 종료 코드 0으로 끝낸다. 시스템 한도(`SPI_GETHUNGAPPTIMEOUT`, 5000 ms)를 넘기면 시스템이 끝낸다(0xC000013A).
- **창이 아직 없을 때:** 창 핸들은 `std::atomic<HWND>`로 넘긴다. 창을 만들기 전(에셋 로드 중)에 신호가 오면 플래그만 남는다. `App` 생성자가 창을 만든 직후 핸들을 쓰고 플래그를 읽어 스스로 `WM_CLOSE`를 보낸다. 처리기는 플래그를 쓰고 핸들을 읽는다. 둘 다 seq_cst라 적어도 한쪽은 보낸다. 둘 다 보내도 `WM_QUIT`는 하나다.
- **창이 없어질 때:** `WindowDeleter`가 `DestroyWindow` 전에 핸들을 비운다. 없어진 창에 보낸 `PostMessageW`는 실패할 뿐이다.

근거: HandlerRoutine(https://learn.microsoft.com/en-us/windows/console/handlerroutine), SetConsoleCtrlHandler(https://learn.microsoft.com/en-us/windows/console/setconsolectrlhandler). 처리 중에는 콘솔 함수를 믿을 수 없다고 문서에 적혀 있다. `LogLine`이 콘솔 쓰기 실패를 무시하므로 영향이 없다.

## 디버그 레이어 메시지

- `RhiGraphics`가 `RHI::CreateD3D12Device(LogValidationMessage)`로 장치를 만든다. Debug 빌드의 D3D12 백엔드가 `ID3D12InfoQueue1::RegisterMessageCallback(..., D3D12_MESSAGE_CALLBACK_FLAG_NONE, ...)`으로 등록한다. 장치 소멸 바로 전에 `UnregisterMessageCallback`으로 해제한다(`m_validationCallback`을 `m_device` 바로 뒤에 선언). 해제는 진행 중인 콜백이 끝날 때까지 돌아오지 않는다.
- **레이어 규칙:** 백엔드는 엔진 로그를 모른다. RHI의 `ValidationMessageFunction`(함수 포인터)을 받고, 그 포인터 자체를 콜백 컨텍스트로 넘기므로 먼저 사라질 객체가 없다.
- **콜백 계약:** 디버그 레이어 내부 스레드에서도 불리고 D3D를 부르면 안 된다. 받는 쪽은 스레드 안전해야 한다.
- **`FLAG_NONE` 동작(실측):** 디버그 텍스트와 같이 거른다(INFO 제외). 콜백을 달아도 메시지는 정보 큐에 계속 저장되므로 `debug-layer.log`(`GetValidationMessages`)도 그대로다.
- **형식:** 저장 메시지와 같다(`FormatValidationMessage`).
- Vulkan 대응은 [rhi-mapping.md](../rhi-mapping.md)에 있다.

## 어댑터 이름

`D3D12Device::GetAdapterName`은 `IDXGIFactory4::EnumAdapterByLuid(ID3D12Device::GetAdapterLuid())` → `GetDesc1` → `Description`(UTF-16)을 UTF-8로 바꾼다.
