# 후처리 (사용법)

카메라가 그린 월드의 그림에 노출, 블룸, 주변 차폐, 피사계 심도, 색 보정, 비네트를 건다. 카메라 게임오브젝트에 컴포넌트 하나를 붙이면 된다. 그려지는 방식은 [internals/post-processing.md](../internals/post-processing.md)에 있다.

## 쓰는 법

```cpp
Scene::GameObject* camera = level.CreateGameObject("Camera");
camera->AddComponent<Scene::CameraComponent>();
Scene::PostProcessComponent* settings = camera->AddComponent<Scene::PostProcessComponent>();
settings->bloomIntensity = 0.05f;
settings->ambientOcclusionIntensity = 1.0f;
settings->vignette = 0.2f;
```

- 컴포넌트가 없거나 꺼져 있으면(`enabled`) 기본값으로 그린다. 기본값에서는 노출과 톤 매핑만 걸리고 다른 효과는 꺼져 있다.
- 세기가 0인 효과는 패스를 돌리지 않는다.
- 속성은 매 프레임 읽으므로 게임 코드나 속성 애니메이션으로 바꿀 수 있다.
- 기본값과 속성마다의 자세한 뜻은 `Scene\PostProcessComponent.h`가 정본이다.

### 속성

| 속성 | 하는 일 |
|---|---|
| `exposure` | 톤 매핑 전의 빛에 곱하는 배율 |
| `autoExposure` | 켜면 그림의 밝기에 맞춰 배율 하나를 더 곱한다. `exposure`도 그대로 곱한다 |
| `autoExposureMin`, `autoExposureMax` | 자동 배율의 최소와 최대 |
| `autoExposureSpeed` | 자동 배율이 따라가는 빠르기. 1 / 속도 초마다 남은 차이가 1/e로 준다. 0이면 멈춘다 |
| `bloomIntensity` | 밝은 곳에서 번지는 빛의 세기 |
| `bloomThreshold` | 노출을 곱한 뒤 이 밝기를 넘는 만큼만 번진다. 1보다 작으면 스프라이트의 색도 번진다 |
| `ambientOcclusionIntensity` | 구석과 물체가 맞닿은 곳에서 환경 빛을 줄이는 정도 |
| `ambientOcclusionRadius` | 그 영향이 미치는 거리(미터) |
| `depthOfFieldBlur` | 초점 밖이 흐려지는 정도. 무한히 먼 것이 퍼지는 원의 반지름이고, 그림 높이에 대한 비율이다 |
| `focusDistance` | 선명하게 보이는 거리(미터). 카메라가 보는 방향으로 잰다 |
| `contrast`, `saturation` | 대비와 채도. 1이면 그대로 |
| `temperature` | 양수는 따뜻하게, 음수는 차갑게. 0이면 그대로 |
| `colorFilter` | 결과에 곱하는 선형 색 |
| `vignette` | 모서리를 어둡게 하는 정도. 1이면 모서리가 검다 |

유한하지 않은 값이나 0보다 작은 값(`temperature`는 음수도 된다), 0이거나 `autoExposureMax`보다 큰 `autoExposureMin`은 게임오브젝트 이름을 담은 `std::runtime_error`다.

### 무엇에 걸리나

| 대상 | 노출·톤 매핑 | 블룸·색 보정·비네트 | 주변 차폐 | 피사계 심도 |
|---|---|---|---|---|
| 큐브·메시·스켈레탈 메시 | 걸린다 | 걸린다 | 환경 빛에만 걸린다 | 걸린다 |
| 환경 배경 | 걸린다 | 걸린다 | 안 걸린다 | 걸린다(가장 먼 것으로) |
| 컷아웃 월드 스프라이트 | 안 걸린다(색 그대로) | 걸린다 | 안 걸린다 | 걸린다 |
| 반투명 월드 스프라이트·파티클 | 안 걸린다(색 그대로) | 걸린다 | 안 걸린다 | 뒤에 있는 것의 거리로 걸린다 |
| 더하기(`additive`) 파티클 | 노출은 안 걸리고, 뒤의 빛과 더해진 뒤 톤 매핑된다 | 걸린다 | 안 걸린다 | 뒤에 있는 것의 거리로 걸린다 |
| 화면 스프라이트, UI | 안 걸린다 | 안 걸린다 | 안 걸린다 | 안 걸린다 |

스프라이트의 색은 화면에 낼 색 그대로이므로 노출을 바꿔도 변하지 않는다. 화면 전체를 어둡게 하려면 `exposure`가 아니라 `colorFilter`를 낮춘다.

## 한도와 함정

- **해와 블룸:** 환경 배경의 해는 매우 밝아서, 다른 면에 알맞은 세기도 해 둘레에서는 큰 흰 원이 된다. 해가 보이는 장면에서는 세기를 낮게 잡는다.
- **더하기 파티클의 색:** 빛으로 톤 매핑되므로 겹쳐서 밝아질수록 흰색으로 간다. 하늘 앞과 어두운 곳 앞에서 모두 보고 색을 정한다. 밝은 배경 앞에서도 색이 짙어야 하는 불꽃 같은 것은 `translucent`를 쓴다(데모의 `Flame.json`).
- **밝은 배경 앞의 반투명 스프라이트:** 배경이 흰색보다 훨씬 밝으면 스프라이트의 매끄러운 가장자리에 얇은 흰 선이 남는다.
- **자동 노출:**
  - 노출이 걸리는 것만 잰다. 스프라이트가 화면을 덮어도 배율이 바뀌지 않는다. 더하기 파티클은 빛과 구별되지 않아 함께 잰다.
  - 켠 첫 프레임은 배율 1이고 다음 프레임에 바로 맞춘다. 검은 화면으로 시작하면 빛이 들어올 때까지 1이고, 그 뒤 `autoExposureSpeed`로 따라간다.
  - 배율은 저장 슬롯에 들어가지 않는다. 불러온 뒤 다시 맞춘다.
  - 켜면 컴퓨트 패스를 기다리느라 일부 프레임이 조금 늦어진다.
- **주변 차폐:**
  - 화면에 보이는 것만 안다. 화면 밖이나 앞 물체 뒤에 숨은 면은 빛을 가리지 않고, 보는 각도에 따라 어둡기가 달라진다.
  - 조명의 직접광과 자체 발광은 어두워지지 않는다. 환경이 없는 장면에서는 아무것도 바뀌지 않는다.
  - 카메라에 아주 가까운 면에서는 반지름이 화면 높이의 일정 비율로 줄어든다(`AmbientOcclusionPixelShader.hlsl`의 `c_maxRadius`).
- **피사계 심도:**
  - 반투명 스프라이트와 파티클은 깊이를 쓰지 않으므로 뒤에 있는 것만큼 흐려진다. 초점에 있는 반투명 판도 뒤가 멀면 흐리다.
  - 초점은 거리로 직접 정한다. 물체를 따라가려면 게임 코드가 매 프레임 `focusDistance`를 바꾼다.
  - 초점 앞의 물체는 무한히 먼 것보다 더 흐려지지 않고, 아무리 키워도 원의 크기에 위 한도가 있다(`DepthOfFieldPass.cpp`의 `c_largestCircle`).
  - 흐린 그림은 절반 크기라서 흐린 물체의 윤곽에 1픽셀보다 작은 물결이 남는다.
- **비용:** 모든 효과가 화면 픽셀 수에 비례한다. 주변 차폐가 가장 비싸다. 효과용 텍스처는 꺼져 있어도 화면 크기에 맞춰 만든다.

## 프레임 시점

그래픽스 모듈의 `Render` 안에서 주변 차폐는 장면을 그리기 전에, 나머지는 장면을 다 그린 뒤 화면 스프라이트와 UI 앞에서 돈다. 자동 노출은 이번 프레임의 그림을 재서 다음 프레임에 쓴다.

## 데모

`TechDemo\PostProcessDemo.cpp`가 데모 카메라에 컴포넌트를 붙인다. **P**를 누를 때마다 설정 묶음이 바뀌고 이름이 잠시 보인다: 기본(블룸·차폐·비네트) → 기본 + 피사계 심도 → 기본 + 자동 노출 → 모두 끔.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Scene\PostProcessComponent.*` | 속성과 검사 | `SceneTests` |
| `Renderer\ToneMap.hlsli`, `ToneMap*PixelShader.hlsl` | 톤 매핑, 색 보정, 비네트 | `RHID3D12Tests`(`TestPostProcess`) |
| `Renderer\BloomPass.*`, `Bloom*.hlsl*` | 블룸 | `RHID3D12Tests`(`TestBloom`) |
| `Renderer\AutoExposurePass.*`, `AutoExposure.hlsli`, `Histogram*`·`AdaptExposureComputeShader.hlsl` | 자동 노출 | `RHID3D12Tests`(`TestAutoExposure`) |
| `Renderer\AmbientOcclusionPass.*`, `AmbientOcclusion*.hlsl*` | 주변 차폐 | `RHID3D12Tests`(`TestAmbientOcclusion`) |
| `Renderer\DepthOfFieldPass.*`, `DepthOfField*.hlsl*`, `CircleOfConfusion.hlsli`, `ShownColor.hlsli` | 피사계 심도 | `RHID3D12Tests`(`TestDepthOfField`) |
