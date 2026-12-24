# 성능 재기 (엔진 내부)

사용법은 [usage/frame-timing.md](../usage/frame-timing.md), 두 API의 대응은 [rhi-mapping.md](../rhi-mapping.md)에 있다.

## GPU 시간

- 프레임 명령 목록의 첫 명령과 마지막 명령으로 타임스탬프를 하나씩 쓴다. 항상 켜져 있다.
- 질의 힙과 읽기 버퍼는 프레임 슬롯(`c_frameCount`)마다 자기 자리 두 개를 가진다. 프레임 끝에 자기 자리만 읽기 버퍼로 옮긴다(`ResolveQueryData`).
- `BeginFrame`이 슬롯의 펜스를 기다린 뒤 그 자리를 읽는다. 기다림은 프레임 슬롯을 다시 쓰려고 원래 하던 것이다.
- 제출하지 못한 프레임은 자리에 값이 없으므로 표시(`HasTimestamps`)를 보고 건너뛴다. 디바이스를 잃으면 펜스가 모두 신호된 것으로 보이므로 그때도 읽지 않는다.
- 프레임 밖에서 따로 제출하는 업로드와 되읽기는 들어가지 않는다.

## 수직 동기

- 스왑체인을 만들 때 시스템이 tearing을 지원하는지 묻고, 지원하면 생성과 `ResizeBuffers`에 같은 플래그를 준다. 플래그가 있어도 `Present(true)`는 그대로 동기화된다.
- `Present(false)`는 간격 0으로 표시하고, 지원할 때만 tearing 플래그를 더한다. 독점 전체 화면은 엔진이 쓰지 않으므로(Alt+Enter 끔) 그 제약에는 걸리지 않는다.

## CPU 단계별 시간

- `Common::PhaseTimes`가 (단계 이름, 주인)마다 시간을 모은다. `App`이 `-frametimes`일 때만 만들어 `World::SetPhaseTimes`로 준다. 없으면 `PhaseTimer`는 시계도 읽지 않는다.
- `World::Update`가 모듈과 컴포넌트를 부를 때마다 잰다. 모듈이 자기 단계를 더 나누려면 `World::GetPhaseTimes()`로 받아 `PhaseTimer`를 쓰고, 이름을 `<앞 단계>/<부분>`으로 짓는다.
- 한 프레임에 같은 단계가 여러 번 나오면 더해서 그 프레임의 값으로 친다(`Render/Renderer/Cull`이 그렇다). `App::MeasureFrame`이 `EndFrame`으로 프레임을 끊는다.
- 최소화 전의 마지막 프레임은 프레임 시간이 없으므로 `DiscardFrame`으로 버린다. 그래서 두 파일의 프레임이 같다.
- 주인 이름은 `typeid`의 이름에서 네임스페이스를 뗀 것이다.

## 프레임 시간

`m_timer`의 값이 아니라 `App::Run`이 따로 잰 간격을 쓴다. `World`에 주는 시간에는 상한이 있어(`Common\StepTimer.h`의 `m_qpcMaxDelta`) 느린 프레임이 가려지기 때문이다.
