# 환경 조명과 배경 (사용법)

HDRI(Radiance `.hdr` 등장방형 파노라마)에서 빌드 때 만든 엔진 환경 파일(`.environment`)로 주변광(IBL: 확산 irradiance + 정반사)과 배경(스카이박스)을 그린다. HDRI에 해가 있으면 변환 도구가 해를 환경광에서 빼고, 그 빛을 방향광 값으로 알려 준다.

엔진 내부 구조는 [internals/environment.md](../internals/environment.md), 설계와 사양 근거는 [ibl-design.md](../ibl-design.md)에 있다.

## 쓰는 법

### 빌드 변환

게임 프로젝트에 `.hdr`마다 `EnvironmentSource` 항목을 적는다. 프로젝트는 `..\Environments\EnvironmentConversion.props`를 가져와야 한다.

```xml
<EnvironmentSource Include="Assets\Environments\aarfontein_dirt_road_1k.hdr" />
```

- **출력:** `$(OutDir)Assets\`의 같은 상대 경로에 `.environment`가 생긴다. 변환 결과는 git에 올리지 않는다.
- **증분 빌드:** 메시 변환과 같은 방식이다.
- **실패:** `.hdr`를 가리키는 오류로 빌드가 실패한다.
- **해 값:** 빌드 출력에 한 줄이 나온다. 그 값으로 방향광을 만든다.

```
...aarfontein_dirt_road_1k.hdr : sun of <N> pixels toward (x, y, z), color (r, g, b), intensity <i>
```

- `toward`: 해 쪽 단위 방향. 방향광의 −z가 이 반대 방향을 보게 돌린다(데모는 이 점에서 원점을 보게 한다).
- `color`·`intensity`: 방향광의 `color`·`intensity`로 쓴다.
- 해가 없으면 `no sun`이 나온다.

### 컴포넌트

```cpp
Scene::GameObject* sky = level.CreateGameObject("Sky");
Scene::EnvironmentComponent* environment = sky->AddComponent<Scene::EnvironmentComponent>();
environment->environment = "Environments/aarfontein_dirt_road_1k.environment";
environment->intensity = 1.0f;
```

- `environment`: 환경 파일 에셋 경로.
- `intensity`: 환경광과 배경의 단위 없는 배율, 유한한 0 이상.
- 렌더러는 활성인 첫 환경(`Scene::FindEnvironment`)을 쓴다. 없으면 환경광과 배경 없이 그린다(조명을 등진 면이 검다).

## 받는 HDRI

정본은 `Environments\Hdr.h`의 `LoadHdr` 주석이다.

- **헤더:** `#?RADIANCE` 또는 `#?RGBE`로 시작한다. `FORMAT`이 있으면 `32-bit_rle_rgbe`여야 한다(XYZE는 받지 않는다).
- **방향:** 해상도 줄은 `-Y <높이> +X <너비>`만 받는다(위에서부터, 왼쪽부터).
- **인코딩:** 새·옛 RLE와 평면 픽셀을 받는다.
- **크기:** `c_maxHdrWidth`·`c_maxHdrHeight`(`Environments\Hdr.h`)까지다. 등장방형이라 너비가 높이의 정확히 두 배여야 한다(아니면 변환 실패, `FilterEnvironment`).
- **데모:** Poly Haven의 1k HDR(CC0)을 그대로 쓴다.

## 한도와 함정

- **해 판정:** 해의 판정과 채움은 `Environments\EnvironmentFilter.h`의 `RemoveSun` 주석이 정본이다.
- **배경의 해:** 배경(정반사 mip 0)에는 해가 남는다. 해의 직접광은 방향광이 주므로, 방향광을 넣지 않으면 해가 보이는데 해 빛은 없다. 방향광을 넣으면 한 번만 센다.
- **파일 검사:** 환경 파일 형식의 정본은 `Environments\EnvironmentFile.cpp` 머리 주석이고, 한도는 `Environments\EnvironmentFile.h`의 `c_max*`다. 런타임 읽기도 신뢰하지 않는 입력으로 다루고, 오류의 출처는 `Environment file <경로>`다.
- **값의 범위:** `intensity`가 범위 밖이면 게임오브젝트 이름을 담은 `std::runtime_error`다.
- **환경 개수:** 한 번에 하나만 쓴다. 여러 환경을 섞거나 바꿀 때 보간하는 기능, 반사 프로브는 없다.

## 프레임 시점

그래픽스 모듈의 `Render`가 불투명 패스 전에 배경을 그리고, 메시·큐브 음영에 환경광을 더한다. 환경 파일은 처음 쓸 때 경로마다 한 번 읽는다.

## 데모

- 데모 환경은 `Assets\Environments\aarfontein_dirt_road_1k.hdr`(Poly Haven, CC0)다. 받은 곳은 옆의 `README.md`에 있다.
- `TechDemo\MeshDemo.cpp`의 태양은 변환 도구가 출력한 해 값을 상수로 쓴다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Scene\EnvironmentComponent.*` | 컴포넌트, `FindEnvironment` | `SceneTests` |
| `Environments\`, `EnvironmentConverter\` | `.hdr` 읽기, 큐브 변환·필터링, BRDF 표, 환경 파일, 변환 도구 | `EnvironmentTests` |
| `Renderer\EnvironmentPass.*`, `Background*.hlsl` | 배경 그리기, 큐브·BRDF 표 자원 | `RHID3D12Tests` |
