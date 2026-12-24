# 메시와 스켈레탈 (사용법)

3D 모델이다. glTF 2.0을 빌드 때 엔진 메시 파일(`.mesh`)로 바꾸고, 엔진은 glTF를 읽지 않는다. 정적 메시(PBR 재질, 노멀·오클루전·방출 텍스처)와 스키닝 메시(뼈대, glTF 애니메이션에서 바꾼 뼈대 클립)가 있다.

엔진 내부 구조는 [internals/meshes.md](../internals/meshes.md)에 있다. 모델을 만드는 절차는 [art/blender-assets.md](../../art/blender-assets.md), 리소스 형식 전체는 [art/resources.md](../../art/resources.md)에 있다.

## 쓰는 법

### 빌드 변환

게임 프로젝트(vcxproj)에 glTF마다 `MeshSource` 항목을 적는다. 버퍼·이미지는 VS에 보이도록 `None`으로 적는다(변환이 읽으니 복사 항목이 아니다). 프로젝트는 `..\Meshes\MeshConversion.props`를 가져와야 한다.

```xml
<MeshSource Include="Assets\Meshes\Pedestal.gltf" />
<None Include="Assets\Meshes\Pedestal.bin" />
<None Include="Assets\Meshes\Pedestal.png" />
```

- **출력:** `$(OutDir)Assets\`의 같은 상대 경로에 `.mesh`와 그 메시가 쓰는 이미지의 텍스처 파일(`.texture`, 밉맵 포함)이 생긴다. 스킨에 애니메이션이 있으면 애니메이션마다 `<glTF 이름>.<애니메이션 이름>.clip`도 생긴다(예: `Meshes/Fox/Fox.Walk.clip`).
- **git:** 변환 결과는 올리지 않는다. 원본 glTF·버퍼·이미지만 올린다.
- **증분 빌드:** glTF·버퍼·이미지 중 하나만 바뀌어도 그 glTF를 다시 바꾼다.
- **실패:** 변환이 실패하면 glTF 파일을 가리키는 오류로 빌드가 실패한다.

### 정적 메시

```cpp
Scene::MeshRenderer* renderer = gameObject.AddComponent<Scene::MeshRenderer>();
renderer->mesh = "Meshes/Pedestal.mesh";	// Assets\Meshes\Pedestal.gltf에서 바꾼 것
renderer->emissive = { 2.0f, 1.0f, 0.2f };	// 이 게임오브젝트만 빛난다. 실행 중 언제든 바꾼다
```

| 속성 | 타입 | 뜻 |
|---|---|---|
| `mesh` | `std::string`, 기본 빈 문자열 | `.mesh`의 에셋 경로. 비면 내장 큐브 |
| `emissive` | `Math::Vector3`, 기본 `{ 0, 0, 0 }` | 재질의 방출 색에 더하는 색(선형, 0 이상, 1보다 커도 된다) |

- `mesh`가 비면 1 단위 내장 큐브를 그린다. 면마다 법선이 있고, 정점색이 기본색이며, 메탈릭 0·거칠기 0.5다.
- 게임오브젝트의 월드 행렬로 그린다. 불투명이고 뒷면을 버린다. 재질 계수는 glTF처럼 선형이다.
- **방출 색(`emissive`):** 화면에 나오는 방출은 (재질의 방출 계수 + `emissive`) × 방출 텍스처다.
  - 일부만 빛나게 하려면 빛날 곳만 밝은 방출 텍스처를 재질에 넣고 방출 계수를 0으로 둔다. 방출 텍스처가 없는 재질은 전체가 빛난다.
  - 메시의 모든 재질에 같은 색을 더한다. 대량 배치(`MeshInstances`)의 물체는 모두 같은 색이다. 스키닝 메시에는 없다.
  - 주변을 밝히지 않는다. 주변도 밝히려면 점광을 함께 둔다([usage/lighting.md](lighting.md)). 빛이 번져 보이는 것은 블룸이다([usage/post-processing.md](post-processing.md)).
- 같은 메시 파일을 쓰는 게임오브젝트는 방출 색이 달라도 함께 그린다. 같은 메시를 아주 많이 놓을 때는 `Scene::MeshInstances`를 쓴다([usage/instancing.md](instancing.md)).

### 스키닝 메시와 뼈대 애니메이션

```cpp
Scene::GameObject* fox = level.CreateGameObject("Fox");
fox->AddComponent<Scene::SkinnedMeshRenderer>()->mesh = "Meshes/Fox/Fox.mesh";
fox->AddComponent<Animation::Animator>()->controller = "Animations/FoxController.json";	// 블렌드 트리가 Fox.Survey·Walk·Run.clip을 섞는다
```

- 클립 하나만 재생하려면 그 클립을 기본 상태로 둔 컨트롤러를 쓰거나, 컴포넌트에서 `Play`를 부른다([usage/animation.md](animation.md)).
- 뼈는 게임오브젝트가 아니다. 메시의 뼈대에 이름으로 있다.
- 뼈대 클립의 트랙은 대상이 `""`이므로 `SkinnedMeshRenderer`가 Animator와 같은 게임오브젝트에 있어야 한다.
- 애니메이션 모듈이 매 프레임 자세를 바인드 자세로 되돌린 뒤 클립을 재생하고, IK 제약이 그 자세를 고친다([usage/ik.md](ik.md)). 그래서 그 프레임에 트랙과 제약이 다루지 않는 뼈는 바인드 자세다.
- `castShadows`를 끄면 메시는 그려지고 그림자만 드리우지 않는다(기본은 켜짐).
- 런타임 값(`poseMesh`·`skeleton`·`poses`)은 Level에 저장하지 않는다.
- 애니메이션 플러그인이 없으면 바인드 자세로 그린다.

## glTF가 받는 것

정본은 `MeshConverter\GltfConverter.cpp` 머리 주석이다. 요점은 다음과 같다.

- **파일:**
  - 받는 것: `.gltf` + 상대 URI의 버퍼·이미지 파일(glTF 폴더 아래).
  - 거부하는 것: GLB, data URI, 버퍼 뷰 안의 이미지, sparse accessor, `extensionsRequired`가 있는 파일.
- **기하:**
  - 기본 장면 메시 노드의 삼각형만 쓴다. 노드 변환을 구워 모델 공간 하나로 합친다.
  - 속성은 `POSITION`·`NORMAL`·`TANGENT`·`TEXCOORD_0`, 스킨이면 `JOINTS_0`·`WEIGHTS_0`만 읽는다. 다른 UV·정점색·모프 타깃은 무시한다.
- **법선·탄젠트:** `NORMAL`이 없으면 평면 법선을 만들고 `TANGENT`는 무시한다. 노멀 텍스처가 있는데 `TANGENT`가 없으면 MikkTSpace로 만든다.
- **재질:**
  - 쓰는 것: metallic-roughness 계수와 텍스처, 노멀(scale), 오클루전(strength), 방출(계수와 텍스처). 텍스처 좌표는 `TEXCOORD_0`만.
  - 무시하는 것: `alphaMode`·`alphaCutoff`·`doubleSided`·확장. 그래서 불투명·뒷면 컬링으로 그린다.
- **텍스처:**
  - 이미지는 확장자가 `.png`인 PNG만 받고, 한 변은 `RHI::c_maxTextureSize` 이하다. 가로·세로가 4의 배수면 압축한다.
  - UV는 0~1 밖이어도 된다. 밖은 샘플러의 `wrapS`·`wrapT`대로 반복·클램프·거울 반복한다. 샘플러가 없으면 반복이다. 필터 값은 무시하고 모두 비등방 필터로 읽는다([usage/textures.md](textures.md)).
- **스킨:**
  - 스킨이 있는 메시 노드는 기본 장면의 유일한 메시 노드여야 하고, 노드 변환을 굽지 않는다.
  - 관절 이름은 있어야 하고 서로 달라야 한다. 관절 수는 `Meshes::c_maxJoints`까지다.
  - 정점마다 관절 4개를 쓰고, 가중치는 합이 1이 되게 맞춘다(모두 0이면 거부).
- **애니메이션:**
  - 스킨 관절의 translation·rotation·scale 채널만 받는다. 다른 노드와 모프 가중치 채널은 거부한다.
  - 이름이 파일 이름이 되므로 `.`·`/`를 쓸 수 없고, 대소문자를 빼고 겹치면 안 된다.
  - 키와 보간은 그대로 옮긴다. 길이는 마지막 키 시각이고, 길이가 0보다 크면 반복한다.
- **좌표:** glTF와 엔진 모두 오른손, +y 위, 미터다. 위치는 그대로 쓴다.

## 한도와 함정

- **메시 파일 한도:** 정점·삼각형·서브메시 수 등의 정본은 `Meshes\MeshFile.h`의 `c_max*`다.
- **읽기 오류:** 런타임 읽기도 신뢰하지 않는 입력으로 다룬다. 읽을 수 없는 메시 파일이면 그래픽스 모듈이 `std::runtime_error`(출처 `Mesh file <경로>`)를 던진다.
- **방출 색의 값:** 음수이거나 유한하지 않으면 그릴 때 게임오브젝트 이름과 함께 `std::runtime_error`다. 65408보다 큰 채널은 65408로 그린다.
- **컬링·LOD:** 카메라·그림자 시야 밖의 게임오브젝트는 그리지 않는다([usage/spatial.md](spatial.md)). 정적 메시는 보이지 않는 메시렛도 거른다([usage/meshlet-culling.md](meshlet-culling.md)). LOD는 없다.
- **뼈 마스크:** 뼈 단위 레이어 마스크는 없다. 마스크는 렌더러가 붙은 게임오브젝트 경로로 거른다.

## 프레임 시점

- 애니메이션 모듈의 `Animate`에서 뼈 자세를 쓴다.
- 그래픽스 모듈의 `Render`에서 관절 행렬을 계산하고 그린다.
- 메시·텍스처는 경로마다 한 번 읽는다. Level이 처음 그려지는 프레임에 그 Level의 것을 모두 읽는다.

### 미리 올리기

Level이 처음 그려지는 프레임에, 꺼진 게임오브젝트·컴포넌트와 개수가 0인 `MeshInstances`까지 메시, 메시의 텍스처, 스프라이트 시트, 파티클 효과를 읽어 GPU에 올린다. 게임 중에 켜는 프레임이 이 일로 멈추지 않는다. 켜고 끄는 설정은 없다.

- **틀린 경로:** 꺼진 컴포넌트의 파일이 없거나 틀리면, 켤 때가 아니라 Level이 처음 그려지는 프레임에 예외가 난다. 경로가 비어 있으면 건너뛴다.
- **미리 올리지 않는 것:** Level이 처음 그려진 뒤에 만든 것(실행 중에 복사한 프리팹 등)과 바꾼 경로, UI의 글꼴·시트, 환경 파일. 처음 쓰는 프레임에 읽는다. 프리팹이 쓸 메시를 미리 올리려면 그 메시를 가진 꺼진 게임오브젝트를 Level에 둔다.
- **켤 때 남는 일:** `MeshCollider`의 충돌 메시와 `Animator`의 클립·뼈대는 컴포넌트가 시작할 때 읽는다.
- **비용:** 그만큼 Level을 여는 프레임이 길어지고, 켜지 않을 것도 GPU 메모리를 쓴다. 걸린 시간은 `-frametimes`의 `Render/Renderer/Preload` 단계다([frame-timing.md](frame-timing.md)).

## 데모

`TechDemo\MeshDemo.cpp`가 만든다. 원본 glTF는 `Assets\Meshes\`에 있다.

| 모델 | 내용 | 출처 |
|---|---|---|
| `Pedestal` | 텍스처가 있는 정적 메시 | 저장소에서 만든 데모 에셋 |
| `MaterialSpheres` | 메탈릭·거칠기 견본 | 저장소에서 만든 데모 에셋 |
| `NormalTile` | `TANGENT` 없는 노멀 맵 | 저장소에서 만든 데모 에셋 |
| `TileFloor` | `NormalTile`의 이미지를 반복하는 넓은 바닥(밉·비등방 필터 확인용). `TechDemo\CharacterDemo.cpp`가 놓는다 | 저장소에서 만든 데모 에셋 |
| `Lamp` | 방출 재질 | 저장소에서 만든 데모 에셋 |
| `Fox` | 스키닝·애니메이션. 컨트롤러 `Assets\Animations\FoxController.json`이 1D 블렌드 트리로 Survey·Walk·Run을 섞는다 | Khronos glTF Sample Assets. 라이선스·출처는 `Assets\Meshes\Fox\` |

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Scene\MeshRenderer.h`, `Scene\SkinnedMeshRenderer.h` | 컴포넌트 | `MeshTests`, `AnimationTests`(스키닝 자세) |
| `MeshConverter\`, `Meshes\MeshConversion.props` | glTF 변환 도구와 빌드 규칙 | `MeshTests` |
| `Meshes\MeshFile.*`, `Meshes\Skeleton.*` | 메시 파일, 뼈대·관절 행렬 | `MeshTests` |
| `Renderer\MeshPass.*`, `MeshShader.hlsli`, `StaticMeshShader.hlsl`, `SkinnedMeshShader.hlsl`, `MeshPixelShader.hlsl` | 그리기 | `RHID3D12Tests` |
