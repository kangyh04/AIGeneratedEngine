# 성능 재기 (사용법)

## 하는 일

프레임 하나에 걸린 시간과 GPU가 그 프레임을 그린 시간을 1초마다 로그와 파일에 남긴다. 기능 하나가 얼마나 무거운지는 켰을 때와 껐을 때의 차이로 잰다.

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

### 기능 하나의 무게 재기

1. Release로 빌드한다. Debug는 디버그 레이어와 최적화 없는 코드 때문에 값이 크게 다르다.
2. 카메라와 창 크기를 고정하고, 처음 몇 줄은 버린다(불러오기와 셰이더 준비가 섞인다).
3. 같은 장면에서 그 컴포넌트의 `enabled`를 켠 값과 끈 값을 비교한다.

## 한도와 함정

- GPU 시간은 프레임 전체만 나온다. 그림자·파티클 같은 패스별 값은 없다.
- GPU 시간은 몇 프레임 늦은 값이다. 구간 평균에는 영향이 거의 없지만 한순간의 값을 프레임과 짝지으면 틀린다.
- GPU는 할 일이 적으면 클럭을 낮춘다. 그래서 `-vsync=on`에서 잰 GPU 시간은 더 길게 나올 수 있다. 비교는 `-vsync=off`끼리 한다.
- 화면 갈라짐(tearing)을 지원하지 않는 시스템에서는 `-vsync=off`여도 화면 합성기가 표시 속도를 묶을 수 있다.
- `-graphics=null`이면 GPU 시간이 0이다. 최소화해 둔 동안은 재지 않는다. `-savecheck=`와 함께 쓰면 재지 않는다.

## 프레임 시점

프레임 시간은 `App::Run`이 `World::Update`를 부르는 간격이다. GPU 시간은 그래픽스 모듈의 `BeginFrame`에서 그 자리의 전 프레임이 끝난 것을 확인한 뒤 읽는다. 읽으려고 GPU를 따로 기다리지 않는다.

## 관련 소스와 시험

- `App.cpp`(명령줄과 기록), `Renderer\GraphicsModule.h`, `Modules\RhiGraphics.cpp`, `RHI\Device.h`(`GetGpuFrameSeconds`), `RHI\SwapChain.h`(`Present`).
- 엔진 내부: [internals/frame-timing.md](../internals/frame-timing.md)
