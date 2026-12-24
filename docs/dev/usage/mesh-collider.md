# 메시 콜라이더 (사용법)

`Physics::MeshCollider`는 메시 파일(`.mesh`)의 모양으로 충돌한다. 렌더링하는 메시와 같은 파일을 읽는다. 두 가지 방식이 있다.

- **볼록(`convex = true`):** 메시 정점의 볼록 껍질. 동적 강체에도 붙고, 쌓이고 구른다.
- **삼각형(`convex = false`, 기본):** 삼각형 그대로. 지형·건물 같은 오목한 모양에 쓴다. 정적·키네마틱 물체에만 붙는다.

물리 공통 규칙(레이어, 이벤트, 스텝)은 [usage/physics.md](physics.md)에 있다. 엔진 내부 구조는 [internals/mesh-collider.md](../internals/mesh-collider.md)에 있다.

## 쓰는 법

| 속성 | 뜻 |
|---|---|
| `mesh` | 에셋 경로(예: `Meshes/Hill/Hill.mesh`). `MeshRenderer::mesh`와 같은 형식이다. 콜라이더가 시작할 때 읽는다 |
| `convex` | `true`면 볼록 껍질, `false`면 삼각형. 시작할 때 읽는다 |
| 콜라이더 공통 | `friction`, `restitution`, `trigger`, `layer`([usage/physics.md](physics.md)) |

```cpp
Scene::GameObject* hill = level.CreateGameObject("Hill");
hill->AddComponent<Scene::MeshRenderer>()->mesh = "Meshes/Hill/Hill.mesh";
hill->AddComponent<Physics::MeshCollider>()->mesh = "Meshes/Hill/Hill.mesh";

Scene::GameObject* rock = level.CreateGameObject("Rock");
rock->AddComponent<Scene::MeshRenderer>()->mesh = "Meshes/Hill/Rock.mesh";
Physics::MeshCollider* collider = rock->AddComponent<Physics::MeshCollider>();
collider->mesh = "Meshes/Hill/Rock.mesh";
collider->convex = true;
rock->AddComponent<Physics::Rigidbody>()->continuous = true;
```

- **메시 파일:** 빌드가 glTF를 `.mesh`로 바꾼다. 모델을 만드는 법은 [art/blender-assets.md](../../art/blender-assets.md)와 [usage/meshes.md](meshes.md)에 있다. 충돌용으로 단순한 모델이 필요하면 따로 만들어 `mesh`에 그 경로를 준다.
- **크기:** `Transform::scale`을 정점에 곱한다. 축마다 달라도 되고, 음수면 거울상이 된다. 거울상이어도 삼각형의 앞면은 정점 법선 쪽 그대로다.
- **공유:** 같은 경로·같은 방식의 콜라이더는 한 번 읽은 것을 함께 쓴다. 모듈이 있는 동안 남는다.

### 삼각형 방식의 규칙

- **한쪽 면:** 삼각형은 앞면(정점 법선 쪽) 쪽에서 오는 것만 막는다. 뒤에서 오는 물체는 지나가고, 레이캐스트·쓸기도 앞면에만 맞는다. 지형은 법선이 위를 향하게 만든다.
- **매끄러운 이음매:** 한 메시 안의 이웃 삼각형 사이 모서리에서는 미끄러지거나 구르는 물체가 걸려 튀지 않는다.
- **물체 종류:** 정적(Rigidbody 없음)이나 키네마틱 물체에만 붙는다. 키네마틱 메시는 다른 키네마틱처럼 코드가 옮긴 대로 따라가며 위의 물체와 캐릭터를 싣는다.
- **삼각형끼리:** 삼각형 방식 콜라이더끼리는 충돌하지 않는다.
- **트리거:** 닫힌 메시(모든 모서리를 두 삼각형이 반대 방향으로 공유, 구멍 없음)만 트리거가 된다. 안에 완전히 들어간 물체도 겹침으로 친다.

### 볼록 방식의 규칙

- **껍질:** 정점에서 볼록 껍질을 만든다. 같은 위치의 정점은 하나로 친다.
- **질량:** 동적 강체는 껍질을 균일한 밀도의 속이 찬 물체로 보고 그 질량 중심을 축으로 돈다. `Rigidbody::linearVelocity`는 질량 중심의 속도다.
- **트리거:** 볼록 방식은 그대로 트리거가 된다.

### 다른 기능과 함께

- **캐릭터 컨트롤러:** 두 방식 위를 걷는다. 경사 한도는 삼각형 면의 기울기로 본다([usage/character-controller.md](character-controller.md)).
- **CCD:** `continuous` 강체(구·상자·볼록 메시)는 얇은 메시도 뚫지 않는다.
- **AI 내비 메시:** 정적 메시 콜라이더의 삼각형(볼록 방식은 껍질 면)이 내비 메시 재료가 된다([usage/ai.md](ai.md)).
- **파티클:** 충돌을 켠 파티클은 메시 콜라이더의 삼각형 앞면에 튄다(볼록 방식은 껍질 면, [usage/particles.md](particles.md)).

## 한도와 함정

- **예외:** 다음은 시작이나 첫 스텝에서 예외다. Level 파일은 신뢰하지 않는 입력이다.
  - 읽을 수 없는 경로·파일: `std::runtime_error`(게임오브젝트와 경로를 적는다)
  - 스킨 메시(뼈대가 있는 파일), 부피가 없는 볼록 껍질(평평하거나 점·선), 한도를 넘는 볼록 껍질: `std::invalid_argument`
  - 삼각형 방식을 동적 강체에 붙임, 닫히지 않은 메시를 삼각형 방식 트리거로 씀: `std::invalid_argument`
  - 한 축이라도 0인 배율: `std::invalid_argument`
- **볼록 껍질 한도:** 정점·면 수 한도는 `c_maxConvexVertices`·`c_maxConvexFaces`(`Physics\ConvexHull.h`)다. 넘으면 자동으로 줄이지 않고 예외다. 충돌용으로 단순한 메시를 따로 만든다.
- **콜라이더 사이 이음매:** 이음매를 매끄럽게 하는 처리는 한 메시 안에서만 된다. 지형을 여러 메시 콜라이더로 나누면 그 경계에서 물체가 걸려 튈 수 있다. 지형은 한 메시로 만든다.
- **시작 시간:** 메시는 콜라이더가 시작할 때 읽고 경계 트리를 만든다. 시간은 삼각형 수에 거의 비례한다. 큰 지형은 Level을 여는 프레임이 길어진다.
- **내비 메시와 순서:** 내비 메시는 Level의 첫 `NavAgent`가 시작할 때와 `AIModule::RebuildNavMesh`를 부를 때 만든다. 같은 Level에서 그때 아직 시작하지 않은 메시 콜라이더가 있으면 `std::logic_error`다. 메시 콜라이더를 `NavAgent`보다 먼저 만든다(데모 `TechDemo\HillDemo.cpp`).
- **질량 계산:** 동적 볼록 강체는 스텝마다 질량 중심과 주축을 다시 계산한다. 아주 많이 두면 시간이 든다.
- **Null 물리:** `-physics=null`이면 메시를 읽지 않고 아무것도 충돌하지 않는다. 내비 메시와 파티클도 메시 콜라이더를 건너뛴다.

## 프레임 시점

- 메시는 콜라이더의 `Start`에서 읽는다(물리 모듈이 `AddCollider`에서 읽음). `mesh`·`convex`를 그 뒤에 바꾸면 다음 스텝에서 `std::logic_error`다.
- 나머지는 다른 콜라이더와 같다([usage/physics.md](physics.md) "프레임 시점").

## 데모

`TechDemo\HillDemo.cpp`가 캐릭터 코스 오른쪽에 언덕 Level을 만든다.

- 언덕(삼각형 방식, 한 메시): 캐릭터가 오르내리고, 가파른 둔덕은 오르지 못한다.
- 고리(닫힌 삼각형 방식 트리거): 캐릭터가 드나들면 콘솔에 들어옴·나감을 적는다.
- 바위(볼록 방식, 동적·연속), 공, 떨어지는 상자 프리팹: 언덕을 굴러 내려간다. 상자 프리팹의 파편 파티클이 지형에 튄다.
- 여우: 내비 메시로 언덕을 넘어 순찰한다. 발을 언덕에 맞추고, 캐릭터가 가까이 오면 머리를 돌린다([usage/ik.md](ik.md)).
- 에셋은 `Assets\Meshes\Hill`. Blender로 만들었고, 다시 만드는 스크립트는 그 폴더의 `README.md`에 있다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Physics\Collider.h` | `MeshCollider` 컴포넌트 | `PhysicsTests` |
| `Physics\ConvexHull.*` | 볼록 껍질, 질량 중심·주축 | `PhysicsTests`(`TestQuickhull`, `TestHullMass`, `TestHullContacts`) |
| `Physics\TriangleMesh.*`, `Spatial\Bounds.h` | 삼각형 메시, 경계 트리, 이웃·닫힘 | `PhysicsTests`(`TestTriangleMeshes`, `TestOneSidedMeshes`, `TestConcaveGround`, `TestConcaveRules`) |
| `Physics\Collision.*`, `ImpulsePhysics.cpp` | 접촉, 광선·쓸기, CCD, 트리거, 불러오기 | `PhysicsTests`(`TestMeshQueries`, `TestControllerOnMeshes`, `TestMeshTunneling`, `TestMeshTriggers`, `TestMeshLoading`, `TestMeshSameResultsWithEachBroadPhase`, `TestMeshSurfaceForOtherModules`, `TestNullModuleWithMeshes`) |
| `Plugins\AI\NavMesh.*`, `AIModule.cpp` | 내비 메시 재료 | `NavigationTests`(`TestTriangles`), `AITests`(`TestNavMeshFromMeshColliders`) |
| `Plugins\Particles\ParticleColliders.*`, `ParticleSimulation.*`, `ParticleSimulateComputeShader.hlsl` | 파티클 충돌 | `ParticleTests`(`TestMeshColliders`), `RHID3D12Tests`(`TestParticleMeshCollision`) |
