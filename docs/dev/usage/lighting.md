# 조명과 그림자 (사용법)

조명 컴포넌트는 KHR_lights_punctual의 세 종류(방향광·점광·스포트)다. 메시와 큐브는 glTF 2.0 표본 BRDF(PBR metallic-roughness)로 음영을 넣고, 환경(IBL)이 있으면 간접광을 더한다. 조명마다 그림자를 켤 수 있다. 방향광은 캐스케이드 그림자 맵, 스포트와 점은 원근 그림자 맵을 쓰고, 컷아웃 스프라이트도 그림자를 드리운다.

엔진 내부 구조는 [internals/lighting.md](../internals/lighting.md)에 있다. 환경광과 배경은 [usage/environment.md](environment.md)에 있다.

## 쓰는 법

### 컴포넌트

`Scene\LightComponents.h`에 있다.

| 컴포넌트 | 속성 |
|---|---|
| `Scene::DirectionalLightComponent` | `color`, `intensity`, `castShadows` |
| `Scene::PointLightComponent` | `color`, `intensity`, `range`, `castShadows` |
| `Scene::SpotLightComponent` | `color`, `intensity`, `range`, `innerConeAngle`, `outerConeAngle`, `castShadows` |

- `color`: 선형 색, 성분마다 0~1.
- `intensity`: 단위 없는 배율, 유한한 0 이상.
- `range`: 점·스포트에서 빛이 닿는 거리(m). 유한한 양수여야 한다.
- 원뿔 각: 축에서 잰 라디안이고 0 ≤ inner < outer ≤ π/2여야 한다. 둘 사이에서 빛이 줄어든다.
- 위치는 게임오브젝트의 월드 위치, 방향은 로컬 −z다. `scale`은 세기·범위를 바꾸지 않는다.

```cpp
Scene::GameObject* sun = level.CreateGameObject("Sun");
sun->transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -0.9f);	// −z가 빛 방향
Scene::DirectionalLightComponent* light = sun->AddComponent<Scene::DirectionalLightComponent>();
light->intensity = 3.0f;
light->castShadows = true;
```

### 그림자

- `castShadows`를 켠 조명의 직접광에만 그림자가 진다. 다른 조명과 환경광은 가리지 않는다.
- 그림자를 드리우는 것은 큐브, 정적·스키닝 메시, 컷아웃 월드 스프라이트, `castShadows`를 켠 파티클이다. 스키닝 메시(`SkinnedMeshRenderer`)와 `MeshInstances`는 `castShadows`를 끄면 그려지되 그림자는 드리우지 않는다.
- 스프라이트는 그림자를 받지 않는다. 반투명 월드 스프라이트와 화면 스프라이트는 그림자를 드리우지 않는다.
- 그림자를 드리우는 점·스포트 조명은 `range`가 `Scene::c_shadowNearZ`보다 커야 한다. 스포트는 바깥 원뿔 각이 π/2 미만이어야 한다.
- 빌보드 스프라이트는 그림자 맵에서만 조명 쪽으로 돈다. 그래서 카메라를 돌려도 그림자 모양이 같다. 조명이 바로 위나 아래에 있으면 그림자가 거의 없다.

### 조명 상한

조명의 최대 수는 게임이 `Scene::LightLimits`(`Scene\LightComponents.h`, 기본값도 여기)로 정한다.

| 멤버 | 뜻 |
|---|---|
| `directional`, `point`, `spot` | 종류별 조명 수. 빛을 받는 픽셀마다 모든 조명을 계산하므로 셰이더 비용의 상한이다 |
| `shadowSpot` | 그림자를 드리우는 스포트 수. 하나마다 그림자 맵이 한 장이다 |

그림자를 드리우는 방향광과 점광의 수는 게임이 바꾸지 못한다(`c_maxShadowDirectionalLights`·`c_maxShadowPointLights`).

시작할 때의 상한은 `Game::lightLimits`에 적는다. 적지 않은 멤버는 기본값이다.

```cpp
constexpr Game c_game = { .windowTitle = L"MyGame", .createScene = CreateScene, .plugins = c_plugins,
	.lightLimits = { .spot = 32, .shadowSpot = 12 } };
```

실행 중에는 컴포넌트가 그래픽스 모듈로 바꾼다. `createScene`은 그래픽스 모듈보다 먼저 불리므로 거기서는 부를 수 없다.

```cpp
CustomEngine::GraphicsModule& graphics = GetGameObject().GetLevel().GetWorld().GetModule<CustomEngine::GraphicsModule>();
Scene::LightLimits limits = graphics.GetLightLimits();
limits.shadowSpot = 4;
graphics.SetLightLimits(limits);
```

렌더러가 만들 수 없는 값이면 `std::invalid_argument`를 던지고 이전 상한을 유지한다(`Renderer\GraphicsModule.h`의 `CheckLightLimits`). `Game::lightLimits`가 그런 값이면 창을 띄우기 전에 오류로 끝난다.

## 한도와 함정

- **조명 수:** World의 활성 조명이 게임이 정한 상한(위의 "조명 상한")을 넘으면 그리는 프레임에서 게임오브젝트 이름을 담은 `std::runtime_error`다. 카메라에 보이지 않는 조명도 센다. 조명의 값이 범위 밖일 때도 같은 예외다.
- **상한을 낮출 때:** 다음 프레임부터 적용되므로, 그 전에 게임이 조명도 줄여야 한다.
- **상한을 바꾸는 비용:** 값이 달라지면 조명 버퍼와 스포트·점 그림자 맵을 다시 만든다. 이전 맵은 GPU가 다 쓸 때까지 함께 남는다. 매 프레임이 아니라 장면이나 옵션이 바뀔 때 부른다.
- **스포트 그림자의 비용:** 그림자를 켠 스포트마다 그림자 맵을 프레임마다 한 장 더 그린다. 카메라에 보이지 않는 조명도 그린다. 맵의 메모리는 조명이 없어도 `shadowSpot`만큼 든다.
- **환경이 없을 때:** 조명을 등진 면은 검다. 환경을 넣으면 간접광이 생긴다.
- **해를 두 번 세지 않기:** 환경의 HDRI에 해가 있으면 변환 도구가 그 해를 환경광에서 빼고 방향광 값을 출력한다. 그 값을 방향광으로 쓴다([usage/environment.md](environment.md)).
- **노출·톤 매핑:** 조명의 빛에 카메라의 노출을 곱하고 Khronos PBR Neutral로 톤 매핑한다. 노출과 자동 노출은 카메라의 `Scene::PostProcessComponent`에서 정한다([post-processing.md](post-processing.md)).
- **닫힌 메시 안의 광원:** 데모의 램프처럼 조명이 닫힌 메시 안에 있으면 그 메시는 자기 빛을 가리지 않는다(그림자 패스가 조명에서 보이는 뒷면을 컬링한다).
- **그림자 설정:** 해상도·캐스케이드 수·바이어스 같은 설정은 코드 상수다. `Renderer\WorldRenderer.cpp`의 `c_shadowSettings`·`c_shadowBias`·`c_spotPointShadowSettings`에 있다.

## 프레임 시점

그래픽스 모듈의 `Render`가 매 프레임 활성 게임오브젝트의 조명을 Level·게임오브젝트 순서로 모은다. 그림자 맵을 먼저 그리고 메인 패스를 그린다.

## 데모

`TechDemo\MeshDemo.cpp`가 방향광(태양)·점광(램프 안)·스포트를 두고, 셋 모두 그림자를 드리운다. 태양은 환경 변환 도구가 HDRI에서 뺀 해의 방향·색·세기를 상수로 쓴다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Scene\LightComponents.*`, `Scene\Light.h` | 컴포넌트, `CollectLights`, 셰이더 배치 | `SceneTests` |
| `Scene\ShadowCascades.h`, `Scene\SpotPointShadows.h` | 캐스케이드·스포트·점 그림자 행렬 | `MathTests` |
| `Sprites\Billboard.h` | 그림자 빌보드 회전 | `SpriteTests` |
| `Renderer\Lighting.hlsli`, `Frame.hlsli`, `WorldRenderer.*` | 음영, 프레임 상수, 그림자 패스 | `RHID3D12Tests` |
