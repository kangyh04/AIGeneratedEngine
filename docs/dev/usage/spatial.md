# 공간 분할 (사용법)

게임오브젝트를 위치로 찾고, 보이지 않는 물체를 그리지 않는다. 엔진은 세 곳에서 공간 분할을 쓴다.

- **게임오브젝트 질의:** `Spatial::SpatialModule`이 활성 게임오브젝트를 경계 상자로 찾는다. 콜라이더가 없는 게임오브젝트도 찾는다.
- **렌더 컬링:** 그래픽스 모듈이 카메라 패스와 그림자 패스마다 그 시야에 닿을 수 있는 게임오브젝트만 그린다. 따로 켜지 않는다.
- **물리:** 레이캐스트·쓸기·겹침 질의와 캐릭터 컨트롤러 이동이 넓은 단계로 후보를 줄인다(AABB 트리·옥트리 방식. 모든 쌍·정렬 훑기 방식은 모두 시험한다). 넓은 단계에 옥트리 방식(`-broadphase=octree`)이 있다. 쓰는 법은 [usage/physics.md](physics.md)에 있다.

엔진 내부 구조는 [internals/spatial.md](../internals/spatial.md)에 있다.

## 쓰는 법

### 모듈

엔진 모듈이라 게임이 따로 넣지 않는다. 구현이 하나라 명령줄로 고르지 않는다.

```cpp
Spatial::SpatialModule& spatial = GetGameObject().GetLevel().GetWorld().GetModule<Spatial::SpatialModule>();

std::vector<Scene::GameObject*> nearby;
spatial.FindInSphere(GetGameObject().transform.position, 10.0f, nearby);

Scene::GameObject* const enemy = spatial.FindNearest(GetGameObject().transform.position, 30.0f,
	[](const Scene::GameObject& gameObject) { return gameObject.GetComponent<Enemy>() != nullptr; });
```

| 함수 | 돌려주는 것 |
|---|---|
| `FindInSphere(center, radius, gameObjects)` | 경계가 구에 닿거나 구 안에 있는 게임오브젝트 |
| `FindInBox(box, gameObjects)` | 경계가 축 정렬 상자(`Spatial::Bounds`)에 닿거나 그 안에 있는 게임오브젝트. 회전한 상자는 물리의 `OverlapBox`로 찾는다 |
| `FindNearest(point, maxDistance, filter)` | `filter`가 `true`를 돌려주는 게임오브젝트 중, 점에서 경계까지 거리(경계 안이면 0)가 `maxDistance` 이하이고 가장 가까운 것. 없으면 `nullptr` |

- 결과 벡터는 비우고 다시 채운다. 순서는 Level 순서, 그 안에서 게임오브젝트 순서다. `FindNearest`는 같은 거리면 그 순서에서 앞선 것을 돌려준다.
- 비활성 게임오브젝트(`IsActiveInHierarchy`가 false)는 찾지 않는다.
- `GetGameObjects`와 `FindInFrustum`은 렌더러용이다. 인덱스를 돌려주며, 그 인덱스는 다음 갱신 전까지만 유효하다(`Spatial\SpatialModule.h`).

### 경계

게임오브젝트의 경계는 아래 컴포넌트 중 켜진 것(`enabled`)의 경계를 합친 것이다. 월드 행렬(부모 포함)로 옮긴 뒤 월드 축 상자로 만든다.

| 컴포넌트 | 경계 |
|---|---|
| `MeshRenderer` | 메시 파일 정점의 상자. `mesh`가 비면 1 m 큐브 |
| `SkinnedMeshRenderer` | 그래픽스 모듈이 그리는 자세의 메시를 감싸는 상자. 애니메이션이 자세를 정하기 전이면 바인드 자세 |
| `SpriteRenderer` | 프레임 사각형(`pixelsPerUnit`·피벗). 빌보드는 어느 쪽으로 돌아도 들어가는, 위치를 중심으로 한 상자 |
| `BoxCollider`, `SphereCollider` | 모양. 구 반지름은 가장 큰 배율로 늘린다 |
| `CharacterController` | 위치를 가운데로 세운 캡슐. 회전·배율은 무시한다 |
| `MeshCollider` | 불러온 충돌 메시의 상자. 콜라이더가 시작하기 전에는 빠진다 |
| `MeshInstances` | 위의 `MeshRenderer`와 콜라이더 경계를 게임오브젝트 자리 대신 물체마다 구한다([usage/instancing.md](instancing.md)) |

- 위 컴포넌트가 하나도 없는 게임오브젝트(빈 게임오브젝트, `ScreenSprite`·UI만 있는 것)는 위치 한 점이다.
- 경계는 넉넉하다. 실제 모양보다 클 수 있지만 작지는 않다.

### 그린 수와 물리 시간

| 함수 | 값 |
|---|---|
| `CustomEngine::GraphicsModule::GetDrawStats()` | 마지막 프레임에 경계가 카메라 절두체에 닿은, 그리는 게임오브젝트 수 / 그리는 게임오브젝트 전체(`DrawStats`), 그린 메시렛 수 / 메시렛 전체([usage/meshlet-culling.md](meshlet-culling.md)). 카메라가 없거나 Null 그래픽스면 0 |
| `Physics::PhysicsModule::GetStats()` | 마지막 `Simulate`의 고정 스텝 수, 스텝들에 든 시간(ms), 넓은 단계 방식(`PhysicsStats`) |

데모 화면의 FPS 줄이 이 두 값을 보여 준다(`TechDemo\UIDemo.cpp`).

## 렌더 컬링

- 각 패스는 자기 view-projection 행렬의 절두체로 거른다: 카메라 패스, 방향광 그림자 캐스케이드마다, 스포트 그림자, 점광원 그림자 6면마다.
- 그래서 카메라 밖에 있는 물체도 화면 안에 그림자를 드리우면 그 그림자 패스에서 그린다.
- 대상은 엔진의 큐브(`mesh`가 빈 `MeshRenderer`), 메시, 스킨 메시, 월드 스프라이트다. 플러그인 렌더 패스(파티클)는 거르지 않는다.
- GPU가 물체 단위(게임오브젝트, 대량 배치의 물체)로 거른다([usage/instancing.md](instancing.md)). 정적 메시는 메시렛 단위로도 거른다([usage/meshlet-culling.md](meshlet-culling.md)). 가림(occlusion) 컬링, LOD는 없다.

## 한도와 함정

- **한 프레임 늦은 위치:** 경계는 프레임마다 한 번 갱신한다. 같은 프레임에 만들거나 옮기거나 켜고 끈 게임오브젝트는 다음 갱신부터 질의에 반영된다. 프레임 중간의 질의는 지난 프레임 끝의 위치를 본다.
- **삭제:** 삭제된 게임오브젝트는 질의에 나오지 않는다. 삭제 뒤 첫 질의가 먼저 다시 갱신한다. 프레임 안에서 `Destroy`만 부른 게임오브젝트는 삭제될 때까지 나온다.
- **포인터 보관:** 결과 포인터를 다음 프레임까지 들고 있지 않는다. 삭제되면 남은 포인터가 무효가 된다.
- **비용:** 갱신이 매 프레임 활성 게임오브젝트 모두의 경계를 다시 계산한다. `FindNearest`는 `maxDistance` 안의 후보를 모두 시험한다. 큰 `maxDistance`는 느리다(`shortcut:`).
- **예외:** 갱신에서 읽을 수 없는 메시 파일·스프라이트 시트, 뼈대 없는 스킨 메시, 시트에 없는 프레임, 잘못된 `pixelsPerUnit`이면 `std::runtime_error`다(그래픽스 모듈과 같은 조건). 유한하지 않은 위치·크기나 음수 반지름·거리, 빈 필터는 `std::invalid_argument`다.
- **모듈 필수:** RHI 그래픽스 모듈의 렌더러는 공간 모듈이 없는 World를 그리면 `std::logic_error`다. 앱은 공간 모듈을 늘 넣는다.

## 프레임 시점

- 공간 모듈은 앱이 저장 모듈 앞, 다른 모듈 뒤에 넣는다. `EndUpdate`에서 경계를 갱신하므로 프레임 끝 삭제와 다른 모듈의 `EndUpdate` 뒤, 그래픽스 모듈의 `Render` 앞이다.
- 그래픽스 모듈의 `Render`가 그 갱신으로 컬링한다.

## 데모

`TechDemo\CullingDemo.cpp`가 다른 데모와 멀리 떨어진 곳에 바위·공·상자 수백 개의 Level을 만든다. 처음에는 비활성이라 다른 데모에 비용이 없다.

- **G:** 장면을 켜고 카메라를 장면 가장자리로 옮겨 안쪽을 본다 → 바깥쪽을 본다 → 처음 자리로 돌아오며 장면을 끈다. 자유 카메라일 때만 된다.
- 장면에 있는 동안 2초마다 콘솔에 그린 물체 수/전체, 물리 시간, 넓은 단계 방식을 적는다.
- `-broadphase=<이름>`으로 띄우면 넓은 단계 방식마다 물리 시간을 비교할 수 있다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Spatial\SpatialModule.*` | 공간 모듈, 경계 계산, 질의 | `SpatialTests`(`TestComponentBounds`, `TestSkinnedBounds`, `TestQueriesMatchTests`, `TestNearest`, `TestRefresh`, `TestNullGraphics`, `TestArgumentChecks`) |
| `Spatial\Octree.*`, `Spatial\Bounds.h` | 느슨한 옥트리, 상자·이동 상자·절두체 판정 | `SpatialTests`(`TestOctree`, `TestOverlapAlongAndFrustum`, `TestFrustums`) |
| `Renderer\InstanceCulling.*`, `WorldRenderer.*`, `MeshPass.*`, `SpritePass.*` | 시점별 GPU 컬링 | `SpatialTests`(`TestFrustums`), `RHID3D12Tests`(`TestInstanceCulling`, `TestRendererCulling`, `TestRendererShadowCulling`) |
| `Renderer\GraphicsModule.h`, `Physics\PhysicsModule.h` | `DrawStats`, `PhysicsStats` | `PhysicsTests`(`TestStats`), `RHID3D12Tests` |
| `Scene\World.h` | `GetDeleteCount` | `SceneTests`(`TestDeleteCount`) |
| `TechDemo\CullingDemo.*` | 컬링 데모 | 실행 확인 |
