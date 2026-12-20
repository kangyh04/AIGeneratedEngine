# GPU 인스턴싱과 대량 배치 (사용법)

엔진 내부는 [internals/instancing.md](../internals/instancing.md)에 있다.

## 하는 일

- **묶어 그리기:** 같은 메시를 쓰는 물체를 메시마다 그리기 한 번으로 그린다. 대상은 큐브(`mesh`가 빈 `MeshRenderer`), 메시, 스킨 메시, 월드 스프라이트다. 게임 코드가 할 일은 없다.
- **GPU 컬링:** 카메라와 그림자 맵 슬라이스마다 GPU가 물체의 경계 상자로 절두체 밖의 물체를 거른다. 물체마다 거르므로 대량 배치의 물체도 하나씩 걸러진다.
- **대량 배치(`Scene::MeshInstances`):** 게임오브젝트 하나의 메시와 충돌체를 많은 물체에 복제한다. 물체는 자기 게임오브젝트가 없다. 풀, 자갈, 바위처럼 같은 것이 수천~수만 개 놓이는 곳에 쓴다.

## 쓰는 법

### 묶어 그리기

| 대상 | 함께 그리는 것 | 그리는 순서 |
|---|---|---|
| 큐브 | 모든 큐브. 그림자를 드리우지 않는 대량 배치의 큐브는 따로 | World 순서 |
| 메시 | 같은 메시 파일, 같은 그림자 설정 | 메시가 처음 나온 순서, 그 안에서 World 순서 |
| 스킨 메시 | 같은 메시 파일. 관절 행렬은 물체마다 | 위와 같다 |
| 월드 스프라이트 | 불투명 스프라이트 모두 / 반투명 스프라이트 모두 | 불투명은 World 순서, 반투명은 카메라에서 먼 것부터(같으면 World 순서) |

화면 스프라이트와 UI, 파티클은 묶지 않는다.

### 대량 배치

게임오브젝트에 `MeshRenderer`(메시 또는 큐브)와 `Scene::MeshInstances`를 붙인다. 충돌체(`BoxCollider`, `SphereCollider`, `MeshCollider`)를 붙이면 충돌체도 물체마다 놓인다.

| 속성 | 타입 | 뜻 |
|---|---|---|
| `positions` | `std::vector<Math::Vector3>` | 물체마다 게임오브젝트 기준 위치 |
| `rotations` | `std::vector<Math::Quaternion>` | 물체마다 게임오브젝트 기준 회전(단위 길이) |
| `scales` | `std::vector<Math::Vector3>` | 물체마다 게임오브젝트 기준 배율 |
| `castShadows` | `bool`, 기본 `true` | 물체를 그림자 맵에 그릴지 |

- 세 배열의 i번째가 물체 i다. 물체의 Transform은 자식 게임오브젝트처럼 게임오브젝트에 대한 상대값이다. 게임오브젝트를 옮기면 물체가 모두 따라간다.
- 메시는 물체마다 그리고, 게임오브젝트 자리에는 그리지 않는다. `MeshRenderer`의 방출 색은 모든 물체에 걸린다. 다른 컴포넌트(`SpriteRenderer` 등)는 게임오브젝트 자리에 그대로 있다.
- 충돌체는 물체마다 정적 콜라이더다. 접촉, 레이캐스트, 겹침 결과는 게임오브젝트와 그 콜라이더를 가리키고, 몇 번째 물체인지는 알려 주지 않는다.
- 내비 메시(AI)와 파티클 충돌도 물체마다 충돌체를 읽는다.
- 공간 모듈은 게임오브젝트의 경계를 물체 경계의 합으로 계산한다. 질의는 게임오브젝트를 돌려준다.

Level 파일에서는 배열 속성이 원소의 JSON을 담은 배열이다.

```json
{ "type": "Scene::MeshInstances", "properties": { "Scene::MeshInstances": {
    "positions": [[0, 0, 0], [2, 0, 1]],
    "rotations": [[0, 0, 0, 1], [0, 0.7071068, 0, 0.7071068]],
    "scales": [[1, 1, 1], [0.5, 0.5, 0.5]],
    "castShadows": false } } }
```

코드에서는 배열을 채운다.

```cpp
Scene::GameObject& stones = *level.CreateGameObject("Stones");
stones.AddComponent<Scene::MeshRenderer>()->mesh = "Meshes/Meadow/Pebble.mesh";
Scene::MeshInstances& objects = *stones.AddComponent<Scene::MeshInstances>();
for (const Math::Vector3& position : places)
{
    objects.positions.push_back(position);
    objects.rotations.push_back({ 0.0f, 0.0f, 0.0f, 1.0f });
    objects.scales.push_back({ 1.0f, 1.0f, 1.0f });
}
```

`std::vector` 배열 속성은 다른 컴포넌트에도 쓸 수 있다. 원소 타입과 제약은 [engine-architecture.md](../engine-architecture.md)의 리플렉션 절에 있다.

## 한도와 함정

- **물체 수는 물리가 정한다:** 물리는 충돌체가 시작할 때 물체 수를 읽는다. 그때 물체가 0개면 `std::logic_error`다. 그 뒤 수가 바뀌거나 `MeshInstances`가 없어지면 다음 스텝이나 질의에서 `std::logic_error`다. 충돌체 없는 대량 배치는 수를 언제든 바꿔도 된다.
- **움직이는 것은 게임오브젝트로:** 물체의 충돌체는 정적이다. `Rigidbody`나 `CharacterController`와 함께 쓰면 `std::logic_error`다.
- **배율:** 충돌체가 있으면 게임오브젝트의 배율이 세 축 모두 같아야 한다(아니면 `std::invalid_argument`). 물체의 배율은 축마다 달라도 된다.
- **스킨 메시와 함께 쓸 수 없다:** `SkinnedMeshRenderer`가 있는 게임오브젝트에 붙이면 그릴 때 `std::logic_error`다.
- **배열 길이:** 세 배열의 길이가 다르면 읽는 모듈이 게임오브젝트 이름과 함께 `std::logic_error`를 던진다. 그래픽스와 공간 모듈은 매 프레임, 물리는 충돌체 시작과 스텝·질의에서 읽는다.
- **한 프레임의 물체 수:** 묶어 그리는 물체(게임오브젝트와 대량 배치의 물체)는 하나에 96바이트를 프레임 버퍼에 쓴다. 합이 `RHI::c_maxPerFrameBufferSize`를 넘으면 `std::runtime_error`다.
- **통계:** `GetDrawStats()`의 게임오브젝트 수에서 대량 배치 하나는 물체 수와 상관없이 하나다. 메시렛 수는 물체마다 센다([usage/meshlet-culling.md](meshlet-culling.md)).
- **Level 크기:** Level 텍스트는 `Json::c_maxTextBytes`까지 읽는다. 물체가 아주 많으면 Level을 나누거나 대량 배치를 여러 게임오브젝트로 나눈다. Release 빌드가 만드는 바이너리 Level은 소수가 많으면 텍스트보다 클 수 있다. Debug에서는 큰 JSON Level을 읽는 데 시간이 걸린다.
- **애니메이션:** 애니메이션 트랙은 배열 속성을 대상으로 할 수 없다.

## 프레임 시점

- 그래픽스 모듈은 `Render`에서, 공간 모듈은 `EndUpdate`에서 배열을 읽는다. 게임 코드가 `Update`에서 바꾼 배열은 그 프레임에 그려진다.
- 물리는 충돌체가 시작할 때 수를 읽고, 스텝과 질의마다 물체 자리를 읽는다.

## 데모

`TechDemo`의 **I** 키가 캐릭터 코스 뒤의 풀밭을 켜고, 카메라를 가장자리 → 위 → 처음 자리(풀밭 끔) 순으로 옮긴다. 풀밭은 게임오브젝트 몇 개에 풀, 자갈, 바위 수만 개를 둔 Level(`Assets\Levels\Meadow.json`)이다. 켠 뒤 **C**로 캐릭터를 몰면 바위에 막힌다. 에셋과 Level을 만드는 스크립트는 `Assets\Meshes\Meadow\README.md`에 있다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Scene\MeshInstances.*` | 대량 배치 컴포넌트 | `SaveTests`(`TestMeshInstances`, `TestSceneSnapshotPlaces`), 아래 모듈별 시험 |
| `Renderer\InstanceCulling.*`, `CullInstancesComputeShader.hlsl`, `PlaceInstancesComputeShader.hlsl`, `Instancing.hlsli` | 물체 컬링과 묶어 그리기 | `RHID3D12Tests`(`TestInstanceCulling`, `TestInstancedCubeOrder`) |
| `Renderer\WorldRenderer.*`, `MeshPass.*`, `SpritePass.*`, `WorldSprite*.hlsl*` | 큐브·메시·스프라이트 묶음 | `RHID3D12Tests`(`TestInstancedMeshes`, `TestInstancedCubes`, `TestInstancedMeshlets`, `TestMeshInstancesPicture`, `TestMeshInstancesErrors`, `TestWorldSpriteValues`, `TestTranslucentSpriteOrder`, `TestBillboardSprites`, `TestSpriteShadows`, `TestSpriteCounts`) |
| `Physics\Collider.h`(`GetPlacements`), `ImpulsePhysics.cpp` | 물체마다 정적 콜라이더 | `PhysicsTests`(`TestInstancedPlacements`, `TestInstancedQueries`, `TestInstancedBodies`, `TestInstancedErrors`, `TestInstancedLifetime`) |
| `Spatial\SpatialModule.*`(`GetInstanceBounds`) | 물체 경계 | `SpatialTests`(`TestInstanceBounds`, `TestBoundsInOrder`) |
| `Plugins\AI\AIModule.cpp`, `Plugins\Particles\ParticleColliders.cpp` | 내비 메시, 파티클 충돌 | `AITests`(`TestNavMeshShapesAtObjects`, `TestPathAroundObject`), `ParticleTests`(`TestCollidersAtObjects`) |
| `Reflection\Reflection.h`, `ReflectionGenerator\Parser.cpp`, `Scene\SceneJson.h` | 배열 속성 | `ReflectionTests`(`TestParseArrays`, `TestParseArrayErrors`, `TestArrays`), `SceneTests`(`TestSaveAndLoadArrays`, `TestArrayCompatibility`) |
| `TechDemo\MeadowDemo.*` | 풀밭 데모 | 실행 확인 |
