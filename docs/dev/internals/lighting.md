# 조명과 그림자 (엔진 내부)

쓰는 법은 [usage/lighting.md](../usage/lighting.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 컴포넌트·모으기 | `Scene\LightComponents.*` | 조명 컴포넌트, `CollectLights`(검사와 상한), 그림자 조명 번호 |
| 셰이더 배치 | `Scene\Light.h` | 종류별 조명 구조체(16바이트 정렬). `Renderer\Lighting.hlsli`와 같은 배치 |
| 그림자 행렬 | `Scene\ShadowCascades.h`, `Scene\SpotPointShadows.h` | 캐스케이드 분할과 직교 투영, 스포트·점 원근 투영. GPU 없이 `MathTests`가 시험 |
| 렌더러 | `Renderer\WorldRenderer.*` | 프레임 상수·조명 버퍼 쓰기, 그림자 맵 패스, 메인 패스 |
| 셰이더 | `Renderer\Frame.hlsli`, `Lighting.hlsli` | 프레임 상수 배치, BRDF·감쇠·그림자 필터·IBL·노출 |

## 프레임 흐름

1. **조명 모으기:** `Scene::CollectLights`가 활성 게임오브젝트의 조명을 Level·게임오브젝트 순서로 모은다. 게임이 정한 상한(`Scene::LightLimits`)과 값 범위를 넘으면 예외를 던진다. 모은 조명은 종류별 프레임별 버퍼에 쓴다.
2. **프레임 상수**(`Renderer\Frame.hlsli`)를 쓴다. 담는 것:
   - 뷰·투영, 카메라 위치, 조명 버퍼 번호와 개수
   - 환경: 정반사·irradiance 큐브와 BRDF 표 번호, 샘플러, 세기, 정반사 밉 수
   - 그림자: 종류별 그림자 조명 번호, 캐스케이드마다 행렬·끝 뷰 깊이·혼합 시작 깊이·텍셀 크기, 점 6면의 행렬·텍셀 배율, 스포트마다 행렬·텍셀 배율을 담은 버퍼 번호, 그림자 맵 둘과 비교 샘플러 번호. 스포트의 그림자 조명 번호는 프레임 상수가 아니라 조명마다 있는 `SpotLight::shadowMap`이다
3. **그림자 맵:** 그림자를 드리우는 조명이 있으면 메인 패스 전에 그린다.
   - 방향광: 캐스케이드마다 `RHI::DepthTexture` 하나의 슬라이스에 그린다.
   - 스포트(조명마다 한 장)와 점(여섯 면, 큐브 면 순서): 다른 `DepthTexture` 하나의 슬라이스들에 그린다. 스포트의 슬라이스가 `LightLimits::shadowSpot`개 먼저 오고, 조명의 슬라이스 번호가 `SpotLight::shadowMap`이다. 점의 첫 슬라이스 번호는 프레임 상수 `pointShadowFirstSlice`로 넘긴다. 슬라이스는 조명 수와 상관없이 모두 만들어 둔다.
   - 깊이를 그리는 것: 큐브, 정적·스키닝 메시, 컷아웃 스프라이트(`SpritePass::DrawShadows`), 플러그인 패스의 `DrawShadows`(파티클).
   - 깊이 바이어스를 건다. 그림자 패스는 뒷면을 컬링한다(스프라이트 그림자 패스는 컬링하지 않음).
4. **메인 패스:** 메시·큐브 픽셀 셰이더가 `Lighting.hlsli`로 음영을 넣는다.

## 조명 상한

- **흐름:** `GraphicsModule`이 상한을 검사해 갖고 있고, `RhiGraphics::Render`가 프레임마다 `WorldRenderer::SetLightLimits`에 넘긴다. 디바이스를 다시 만들어도 모듈의 값이 남는다.
- **다시 만들기:** 값이 달라졌을 때만 `CreateLightResources`가 조명 버퍼, 스포트 그림자 버퍼, 스포트·점 그림자 맵, 그림자 패스 상수 버퍼를 만든다. 프레임을 기록하는 중에 불리며, 이전 자원은 기록 중인 프레임까지 GPU가 끝낸 뒤에 풀린다(`D3D12Device::ReleaseAfterGpu`). 상한이 0인 종류도 버퍼는 원소 하나를 가진다.
- **디바이스 손실:** 손실된 디바이스는 자원을 만들지 못하므로 `RhiGraphics::Render`가 그 프레임을 그리지 않는다. 다음 `BeginFrame`이 새 디바이스를 만든다.
- **최댓값:** `CheckLightLimits`(`Renderer\GraphicsModule.h`)가 `RHI::c_maxPerFrameBufferSize`와 `RHI::c_maxTextureSlices`에서 구한다.

## 음영

- **직접광:** glTF 2.0 부록 B 표본 BRDF(GGX 분포, Smith 가시성, Schlick 프레넬, Lambert 확산, α = 거칠기²)에 KHR_lights_punctual 감쇠를 곱한다. α 하한 `c_minAlpha`는 사양에 없는 선택이다([ibl-design.md](../ibl-design.md)).
- **최소 거리:** 광원과 표면 사이 거리는 최소 `c_minLightDistance`로 본다.
- **그림자 값:** 그림자 조명의 직접광에만 곱한다.
- **간접광:** irradiance 확산 + split-sum 정반사이고, 재질의 오클루전과 화면 공간 주변 차폐를 곱한다([environment.md](environment.md), [post-processing.md](post-processing.md)).
- **방출:** 그대로 더한다.
- **출력:** 노출을 곱한 선형 빛을 장면 텍스처에 쓴다(`SceneLight`). 톤 매핑은 마지막 패스가 한다([post-processing.md](post-processing.md)).
- **법선:** (스키닝 ×) 모델 행렬의 역전치로 바꾸고, 탄젠트 w에는 행렬식 부호를 곱한다.

## 그림자

### 방향광 캐스케이드

- **분할:** `ComputeShadowCascades`가 카메라 시야를 뷰 깊이로 조각낸다(로그·균등 분할 혼합). 조각마다 경계 구를 덮는 직교 투영을 만들고, 텍셀 단위로 맞춰 카메라가 움직여도 텍셀이 월드에 고정되게 한다.
- **셰이더:** 뷰 깊이로 캐스케이드를 고르고, 조각 끝에서 다음 캐스케이드와 섞는다. 노멀 오프셋 뒤 비교 샘플러로 3×3번 읽는다(PCF).

### 스포트·점

- **투영:** `ComputeSpotShadow`·`ComputePointShadow`가 조명 위치에서 보는 정사각 원근 투영을 만든다. 둘 다 가장자리에 필터용 여백을 둔다.
  - 스포트: 조명마다 바깥 원뿔을 덮는 한 장.
  - 점: 축마다 한 장씩 여섯 장.
- **깊이 범위:** 먼 거리는 `range`, 가까운 거리는 `c_shadowNearZ`다.
- **셰이더:** 점 조명은 표면 쪽 방향의 가장 큰 성분으로 면을 고른다. 노멀 오프셋의 텍셀 크기는 깊이에 비례한다. 바이어스·필터는 캐스케이드와 같다.

### 컷아웃 스프라이트

메인 패스와 같은 텍스처·`alphaCutoff`·색 알파로 잘라 깊이를 그린다. 빌보드는 그림자 맵에서만 세로축으로 돌아 조명을 본다(`Sprites\Billboard.h`의 `ShadowBillboardRotation`). 그래서 점 조명의 여섯 면에서 방향이 같고, 서 있는 모양의 그림자 길이가 조명 높이를 따른다.

### 설정 위치

- 렌더러 쪽: `Renderer\WorldRenderer.cpp`의 `c_shadowSettings`·`c_shadowBias`·`c_spotPointShadowSettings`.
- 셰이더 쪽: `Renderer\Lighting.hlsli`.
