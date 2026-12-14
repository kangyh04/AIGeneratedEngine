# 환경 조명과 배경 (엔진 내부)

쓰는 법은 [usage/environment.md](../usage/environment.md), 설계 결정과 사양 근거(식, 해 빼기, 노출)는 [ibl-design.md](../ibl-design.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| HDR 읽기 | `Environments\Hdr.*` | Radiance `.hdr`을 신뢰하지 않는 입력으로 읽어 선형 RGB로 |
| 필터링 | `Environments\EnvironmentFilter.*`, `Ggx.h`, `Half.h` | 등장방형 → 큐브, 해 빼기(`RemoveSun`), GGX 정반사 밉, irradiance, half 변환 |
| BRDF 표 | `Environments\EnvironmentBrdf.*` | split-sum BRDF 표(CPU 계산) |
| 파일 | `Environments\EnvironmentFile.*` | 환경 파일 읽기·쓰기, 한도 |
| 변환 도구 | `EnvironmentConverter\main.cpp`, `Environments\EnvironmentConversion.props` | `EnvironmentSource`마다 변환, 해 값 출력, 증분 빌드 |
| 컴포넌트 | `Scene\EnvironmentComponent.*` | 경로·세기, `FindEnvironment` |
| 렌더러 | `Renderer\EnvironmentPass.*`, `Background.hlsli`, `BackgroundMeshShader.hlsl`, `BackgroundPixelShader.hlsl` | 큐브·BRDF 표 자원, 배경 그리기 |
| 셰이더 | `Renderer\Lighting.hlsli`, `Frame.hlsli` | IBL 항, 프레임 상수의 환경 번호 |

## 빌드 변환

`EnvironmentConverter`는 다음 순서로 변환한다.

1. `.hdr`을 읽는다.
2. `FilterEnvironment`로 정반사 큐브(밉 여러 단)와 irradiance 큐브를 만든다. 큐브 크기·밉 수·샘플 수는 `EnvironmentConverter\main.cpp` 앞부분 상수다.
3. 환경 파일을 쓴다.

- **해 빼기:** 해는 irradiance와 정반사 mip 1 이상에서 뺀다(mip 0은 배경이라 남긴다). 뺀 빛의 방향·색·세기를 표준 출력에 한 줄로 쓴다.
- **오류:** `<파일> : error : <메시지>` 형식으로 써서 MSBuild가 오류로 잡고 빌드를 멈춘다.
- **증분 빌드:** 입력·출력과 read/write tlog는 메시 변환과 같은 방식이다(`EnvironmentConversion.props`).

## 그리기

- **자원:** `EnvironmentPass`가 경로마다 환경 파일을 한 번 읽어 큐브 둘(`R16G16B16A16Float`)로 가진다. BRDF 표(`R16G16Float`)는 패스를 만들 때 CPU로 계산한다. 디바이스를 다시 만들면 새 패스가 다시 읽는다.
- **배경:** 불투명 패스 전에 화면 전체 삼각형으로 깊이 없이 그리고, 메시와 같은 노출을 곱한다. 톤 매핑은 마지막 패스가 한다([post-processing.md](post-processing.md)).
- **IBL:** 프레임 상수가 큐브·BRDF 표 번호와 샘플러, 세기, 정반사 밉 수를 담는다. `Lighting.hlsli`의 `EnvironmentLight`는 glTF 2.0 부록 B.3.5처럼 섞는다.
  - 정반사 값: 거칠기로 밉을 고른 정반사 큐브 값(prefiltered). BRDF 표는 x축이 n·v, y축이 거칠기이고 (A, B)를 준다.
  - 유전체: lerp(irradiance × 기본색, prefiltered, 유전체 F0 × A + B)
  - 금속: (기본색 × A + B) × prefiltered
  - 결과: metallic으로 둘을 보간하고, 환경 세기와 오클루전(재질의 텍스처와 주변 차폐)을 곱한다.
- **환경이 없을 때:** 간접광 항은 0이고 배경을 그리지 않는다.
