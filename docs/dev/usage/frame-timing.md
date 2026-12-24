# 성능 재기 (사용법)

## 하는 일

프레임 하나에 걸린 시간과 GPU가 그 프레임을 그린 시간을 1초마다 로그와 파일에 남긴다. CPU 시간은 단계별로도 나눠 파일에 남긴다. 기능 하나가 얼마나 무거운지는 켰을 때와 껐을 때의 차이로 잰다.

## 쓰는 법

```
TechDemo.exe -vsync=off -frametimes
```

- **`-vsync=off`**: 모니터를 기다리지 않는다. 켜 두면 프레임 시간이 모니터 주사율보다 짧게 나오지 않는다.
- **`-frametimes`**: 1초마다 로그 한 줄, 실행 파일 옆 `frame-times.csv` 한 줄을 쓴다. 파일은 실행할 때마다 새로 쓴다.

| 값 | 뜻 |
|---|---|
| 프레임 수 | 그 구간에 끝난 프레임 |
| 평균·최대 프레임 시간(ms) | 한 프레임의 시작에서 다음 프레임의 시작까지. CPU와 GPU 중 느린 쪽을 따른다 |
| 평균 GPU 시간(ms) | GPU가 프레임의 명령을 처리한 시간. CPU가 느려도 이 값은 그대로다 |

코드에서는 `World::GetModule<CustomEngine::GraphicsModule>()`의 `SetVsync(bool)`과 `GetGpuFrameSeconds()`를 쓴다.

### 느린 CPU 단계 찾기

`-frametimes`는 실행 파일 옆 `frame-phases.csv`에 CPU 단계별 시간도 쓴다. 단계마다 한 줄이고, 구간 안에서는 평균이 큰 순서다.

| 열 | 뜻 |
|---|---|
| `second` | 구간 번호. `frame-times.csv`의 몇 번째 데이터 줄인지와 같다 |
| `phase` | 단계 이름(아래 표) |
| `owner` | 모듈 또는 컴포넌트의 클래스 이름. 컴포넌트는 같은 클래스를 모두 더한 값이다 |
| `average ms`, `max ms` | 한 프레임에 쓴 시간의 평균과 최대 |

| 단계 | 하는 일 |
|---|---|
| `Start`, `Update` | 컴포넌트의 `Start`, `Update` |
| `BeginFrame`, `BeginUpdate`, `Simulate`, `Animate`, `EndUpdate`, `Render`, `EndFrame` | 모듈의 같은 이름 함수. `BeginFrame`의 `RhiGraphics`에는 GPU를 기다린 시간이 들어간다 |
| `TickLists`, `DeleteDestroyed` | `World`가 갱신할 컴포넌트를 모으는 일, 파괴된 것을 지우는 일 |
| `Render/Renderer`, `Render/SubmitFrame`, `Render/Present` | `Render`의 `RhiGraphics` 안에서 명령 만들기, 제출, 화면 표시 |
| `Render/Renderer/...` | 명령 만들기의 부분: `Preload`(새 Level의 리소스 올리기), `Cull`(모으기·컬링), `WorldPassUpdate`(파티클 등 플러그인 패스), `ShadowMaps`, `Main`, `PostProcess`, `ScreenAndUI` |

1. `frame-times.csv`에서 느린 줄을 찾는다.
2. `frame-phases.csv`에서 `second`가 그 번호인 줄을 위에서부터 본다.
3. 평균은 작고 최대만 크면 가끔 튀는 일이다(실행 중에 만든 것의 메시를 올리는 일 등).

### 기능 하나의 무게 재기

1. Release로 빌드한다. Debug는 디버그 레이어와 최적화 없는 코드 때문에 값이 크게 다르다.
2. 카메라와 창 크기를 고정하고, 처음 몇 줄은 버린다(불러오기와 셰이더 준비가 섞인다).
3. 같은 장면에서 그 컴포넌트의 `enabled`를 켠 값과 끈 값을 비교한다.

## 한도와 함정

- GPU 시간은 프레임 전체만 나온다. 그림자·파티클 같은 패스별 값은 없다.
- 이름에 `/`가 있는 단계는 앞 단계의 일부다. 모두 더하면 같은 시간을 두 번 센다. `/`가 없는 단계만 더한 값도 프레임 시간보다 조금 작다(창 메시지 처리 등은 재지 않는다).
- 단계의 최대는 저마다 다른 프레임에서 나올 수 있다. 최대끼리 더하지 않는다.
- 평균과 최대가 모두 0.001 ms보다 짧은 단계는 쓰지 않는다.
- GPU 시간은 몇 프레임 늦은 값이다. 구간 평균에는 영향이 거의 없지만 한순간의 값을 프레임과 짝지으면 틀린다.
- GPU는 할 일이 적으면 클럭을 낮춘다. 그래서 `-vsync=on`에서 잰 GPU 시간은 더 길게 나올 수 있다. 비교는 `-vsync=off`끼리 한다.
- 화면 갈라짐(tearing)을 지원하지 않는 시스템에서는 `-vsync=off`여도 화면 합성기가 표시 속도를 묶을 수 있다.
- `-graphics=null`이면 GPU 시간이 0이다. 최소화해 둔 동안은 재지 않는다. `-savecheck=`와 함께 쓰면 재지 않는다.

## 프레임 시점

프레임 시간은 `App::Run`이 `World::Update`를 부르는 간격이다. GPU 시간은 그래픽스 모듈의 `BeginFrame`에서 그 자리의 전 프레임이 끝난 것을 확인한 뒤 읽는다. 읽으려고 GPU를 따로 기다리지 않는다.

## 관련 소스와 시험

- `App.cpp`(명령줄과 기록), `Renderer\GraphicsModule.h`, `Modules\RhiGraphics.cpp`, `RHI\Device.h`(`GetGpuFrameSeconds`), `RHI\SwapChain.h`(`Present`), `Common\PhaseTimes.h`(단계별 시간), `Scene\World.cpp`.
- 시험: `SaveTests`와 `SceneTests`의 `TestPhaseTimes`.
- 엔진 내부: [internals/frame-timing.md](../internals/frame-timing.md)
