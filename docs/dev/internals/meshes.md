# 메시와 스켈레탈 (엔진 내부)

쓰는 법은 [usage/meshes.md](../usage/meshes.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 변환 도구 | `MeshConverter\GltfConverter.*`, `main.cpp` | glTF 읽기·검사, 노드 변환 굽기, 법선·탄젠트(MikkTSpace), 메시렛(meshoptimizer), 이미지의 텍스처 변환, 스킨·애니메이션 변환, 메시·텍스처·클립 파일 쓰기 |
| 빌드 규칙 | `Meshes\MeshConversion.props` | `MeshSource` 항목마다 변환 도구 실행, 증분 입력·출력, tlog |
| 파일 | `Meshes\MeshFile.*` | 메시 파일(`CEMS`) 읽기·쓰기, 한도 |
| 뼈대 | `Meshes\Skeleton.*` | 관절(부모 먼저), 관절 찾기, 관절 행렬 계산 |
| 컴포넌트 | `Scene\MeshRenderer.h`, `Scene\SkinnedMeshRenderer.h` | 메시 경로, 정적 메시의 방출 색, 스키닝 런타임 값(뼈대, 자세) |
| 렌더러 | `Renderer\MeshPass.*`, `MeshShader.hlsli`, `StaticMeshShader.hlsl`, `SkinnedMeshShader.hlsl`, `MeshPixelShader.hlsl`, `Mesh.hlsli` | 메시·텍스처 캐시, 관절 행렬 버퍼, 메시렛 그리기 |

meshoptimizer와 mikktspace(`ThirdParty\`)는 변환 도구와 `MeshTests`만 링크한다. 앱은 glTF를 읽지 않는다.

## 빌드 변환

- **실행:** `MeshConversion.props`가 `MeshSource` 항목마다 `MeshConverter`를 실행한다. 변환 도구 프로젝트는 먼저 빌드된다.
- **목록 파일:** 변환할 때마다 읽은 버퍼·이미지 목록과 쓴 파일(메시, 텍스처, 클립) 목록을 `$(IntDir)MeshConversion\`에 남긴다.
- **증분 빌드:** 빌드는 그 목록으로 다음 증분의 입력·출력과, VS 최신 여부 검사가 읽는 read/write `.tlog`를 만든다. 그래서 glTF·버퍼·이미지 중 하나만 바뀌어도 그 glTF를 다시 변환한다.
- **변환 순서:**
  1. 기본 장면의 메시 노드를 노드 변환으로 장면 공간에 굽는다. 스킨 메시는 굽지 않는다.
  2. 법선 행렬은 전역 변환의 역전치이고, 탄젠트 w는 행렬식 부호를 곱한다.
  3. 행렬식이 양수인 곳은 삼각형 감김을 뒤집는다(glTF 앞면은 반시계, 엔진은 시계).
  4. 다른 법선·탄젠트를 받는 꼭짓점을 나누고, 서브메시(프리미티브·재질)마다 meshoptimizer로 메시렛과 그 경계(구, 법선 원뿔)를 만든다.
- **메시렛 크기:** `c_maxMeshletVertices`·`c_maxMeshletTriangles`(`Meshes\MeshFile.h`)는 `Renderer\MeshShader.hlsli`의 상수와 같아야 한다.
- **스킨:**
  - 관절을 부모가 먼저 오게 정렬한다. 관절이 아닌 조상의 전역 변환은 뼈대의 root parent 행렬이 된다.
  - 정점의 관절 번호는 8비트 넷을 한 `uint32`에 담는다(`c_maxJoints`가 이 폭에서 나온다).
- **애니메이션:** 애니메이션마다 이진 뼈대 클립(`Animation\SkeletonClipFile`)을 쓴다. 엔진의 `Animation\`에 있어 변환 도구와 애니메이션 플러그인이 같은 코드를 쓴다.

## 메시 파일

리틀 엔디언 이진이다. 형식의 정본은 `Meshes\MeshFile.cpp` 머리 주석이고, 한도는 `Meshes\MeshFile.h`의 `c_max*`다. 다음 순서로 담는다.

1. 헤더
2. 정점(위치, UV, 법선, 탄젠트)
3. 메시렛 정점 번호
4. 삼각형(묶은 번호)
5. 메시렛
6. 메시렛 경계([internals/meshlet-culling.md](meshlet-culling.md))
7. 스키닝 메시만: 스킨 정점, root parent 행렬, 관절
8. 서브메시: 메시렛 범위, 재질 계수, 텍스처 다섯(경로와 u·v 반복 방식)

읽기는 신뢰하지 않는 입력으로 다루고, 파일 크기 상한(`c_maxMeshFileBytes`)으로 메모리를 제한한다.

## 그리기

- **로드:** `MeshPass`가 경로마다 메시를, (경로, 색인지 여부)마다 텍스처를 한 번 읽는다. 디바이스를 다시 만들면 새 패스가 다시 읽는다.
- **미리 올리기:** `WorldRenderer::PreloadLevels`가 `Render`의 맨 앞에서, 아직 보지 못한 Level의 모든 컴포넌트를 켜짐과 상관없이 훑어 `MeshPass::Preload`와 `SpritePass::GetSheet`를 부르고, `WorldPass::Preload`로 플러그인에 넘긴다(`ParticlePass`가 효과·텍스처를 올린다).
  - 새 Level은 `Level::GetNumber()`로 가린다. World 안에서 커지기만 하는 번호다. 주소는 지운 Level의 것이 다시 쓰일 수 있어 쓰지 않는다. 렌더러는 본 것 중 가장 큰 번호만 기억하고, 디바이스를 다시 만들면 렌더러도 새것이라 모두 다시 올린다.
  - `texture:`로 시작하는 시트 이름은 게임이 나중에 더할 수 있어 건너뛴다.
  - 공간 모듈도 경계를 구하려고 `.mesh`를 따로 읽으므로 같은 번호로 미리 읽는다([internals/spatial.md](spatial.md)).
- **텍스처:** 기본색·방출은 sRGB 형식, 메탈릭-거칠기·노멀·오클루전은 선형 형식의 텍스처 파일이어야 하고, 아니면 오류다. 텍스처마다 반복 방식에 맞는 비등방 샘플러를 쓴다. 변환과 형식은 [internals/textures.md](textures.md).
- **재질:** 서브메시 재질은 메시마다 `StructuredBuffer` 하나다(`Renderer\Mesh.hlsli`의 `Material`).
- **게임오브젝트의 방출 색:** `MeshRenderer::emissive`는 재질이 아니라 인스턴스에 담는다([internals/instancing.md](instancing.md)). 그래서 색이 달라도 같은 메시를 한 번에 그린다. 메시 셰이더가 풀어 `nointerpolation`으로 넘기고, 픽셀 셰이더가 재질의 방출 계수에 더한 뒤 방출 텍스처를 곱한다. 값은 `WorldRenderer::Prepare`가 큐브와 메시를 함께 검사한다.
- **그리는 순서:** 불투명 패스에서 큐브 다음에 메시렛마다 메시 셰이더 그룹 하나로 그린다. 같은 메시는 서브메시 그리기마다 한 번의 간접 그리기로 모든 인스턴스를 그린다([internals/instancing.md](instancing.md)). 정적 메시는 `StaticMeshShader.hlsl`, 스키닝 메시는 `SkinnedMeshShader.hlsl`이다. 픽셀 셰이더는 같고, 음영은 [internals/lighting.md](lighting.md).
- **스키닝:**
  - `MeshPass`가 렌더러마다 매 프레임 관절 행렬(inverseBind × 전역, 전치)을 `Meshes::ComputeJointMatrices`로 계산한다.
  - 행렬은 렌더러 순번별·프레임별 버퍼(`StructuredBuffer<float4x4>`, 원소 `c_maxJoints`개)에 쓰고, 셰이더가 관절 4개를 선형으로 섞는다.
  - 자세가 그 `mesh`의 것이 아니면(애니메이션 모듈이 아직 정하지 않았거나 경로가 바뀜) 바인드 자세를 그린다.
- **그림자:** 같은 메시를 그림자 맵에 깊이만 그린다.
- **오클루전:** 빨강 채널을 strength로 섞어 간접광(IBL)에만 곱한다(glTF 2.0 §3.9.3).
- **컬링:** GPU가 인스턴스(게임오브젝트, 대량 배치의 물체) 단위로 시점마다 절두체 컬링을 한다([internals/instancing.md](instancing.md)). 정적 메시는 증폭 셰이더가 시점 밖이나 뒷면뿐인 메시렛을 더 거르고([internals/meshlet-culling.md](meshlet-culling.md)), 스킨 메시는 모든 메시렛을 그린다.
