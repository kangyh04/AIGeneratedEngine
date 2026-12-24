# 공간 분할 (엔진 내부)

쓰는 법은 [usage/spatial.md](../usage/spatial.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 상자 | `Spatial\Bounds.h` | 축 정렬 상자 `Bounds`, `Overlap`, `Union`. 물리(넓은 단계·삼각형 메시 BVH)와 공용 |
| 옥트리 | `Spatial\Octree.*` | 느슨한 옥트리, 상자·이동 상자·절두체 판정(`OverlapAlong`·`OverlapFrustum`), 절두체 평면(`ToFrustum`) |
| 공간 모듈 | `Spatial\SpatialModule.*` | 게임오브젝트 경계 계산, 옥트리 색인, 질의. 구현은 `SpatialIndex` 하나 |
| 렌더 컬링 | `Renderer\InstanceCulling.*`, `WorldRenderer.*`, `MeshPass.*`, `SpritePass.*` | 경계를 인스턴스에 실어 GPU가 시점마다 거른다 |
| 물리 넓은 단계 | `Physics\BroadPhase.*` | `BroadPhaseKind::Octree`가 `Spatial::Octree`를 감싼다. 네 방식 모두 상자 질의(`FindOverlapping`)·이동 상자 질의(`FindAlong`)를 가진다 |
| 물리 질의 | `Physics\ImpulsePhysics.cpp` | 질의 전 경계 새로 고침(`UpdateQueryBounds`), 넓은 단계 후보로 레이캐스트·쓸기·겹침 |

## 옥트리 (`Octree.cpp`)

Ulrich의 느슨한 옥트리(느슨함 계수 2)를 격자 위의 숲으로 둔다.

- **격자:** 모서리 `c_rootSize`인 정육면체가 공간을 덮는다. 항목이 있는 칸만 루트를 만든다(`std::map<Cell, int32_t>`). 미리 정한 월드 크기가 없다.
- **자리:** 상자의 가장 긴 변이 들어가는 가장 작은 칸의 레벨(최대 `c_maxDepth`)에서, 상자 중심이 든 칸에 둔다. 노드는 자기 칸을 같은 중심으로 두 배 늘린 느슨한 칸 안의 항목을 가진다.
- **이동:** 상자가 지금 노드의 느슨한 칸 안에 있고 크기로 정한 레벨이 같으면 노드를 바꾸지 않는다.
- **바깥 목록:** 유한하지 않은 상자, 루트보다 큰 상자, 원점에서 `c_maxRootIndex`칸보다 먼 상자는 트리 밖 목록에 두고 모든 질의가 훑는다.
- **정확성:** 판정은 `double`로 한다. 칸 좌표가 정수라 칸과 느슨한 칸이 정확하고 `float` 상자가 정확히 바뀐다. 그래서 상자와 만나는 질의는 그 상자를 담은 모든 느슨한 칸과도 만난다(가지치기가 항목을 놓치지 않는다).
- **질의:** `Visit`이 바깥 목록과 각 루트를 스택으로 내려가며 느슨한 칸이 만나지 않는 가지를 버린다. 결과 id는 오름차순으로 정렬한다.
  - 상자: 축마다 구간 겹침(닿음 포함).
  - 이동 상자·광선: 대상의 slab을 상자만큼 늘린 구간 교차(Ericson, *Real-Time Collision Detection* 5.3.3).
  - 절두체: 평면마다 법선 쪽으로 가장 먼 꼭짓점이 안쪽에 있어야 한다. 한 평면 밖에 통째로 있는 상자만 버리므로, 모서리·꼭짓점 근처의 바깥 상자는 남을 수 있다(보수적).
- **쌍:** `FindPairs`는 항목마다 질의해 쌍을 다시 찾는다(증분 없음, `shortcut:`).

## 절두체 (`ToFrustum`)

Gribb·Hartmann 방식으로 view-projection 행렬의 열에서 평면을 뽑는다. `Math`는 행 벡터이고 클립 공간은 x·y가 -w..w, 깊이가 0..w라서 평면은 w+x, w−x, w+y, w−y, z, w−z다. 정규화하지 않는다(부호만 쓴다).

## 공간 모듈 (`SpatialModule.cpp`)

### 갱신

- `EndUpdate`에서 `Refresh`가 Level·게임오브젝트 순서로 활성 게임오브젝트를 훑어, k번째 게임오브젝트를 자리 k에 둔다. 옥트리 id도 k다. 그래서 질의 결과(id 오름차순)가 World 순서다.
- 자리 k의 경계가 바뀌었을 때만 `Move`, 늘어난 자리는 `Add`, 줄어든 자리는 `Remove`한다.
- 질의마다 `World::GetDeleteCount()`를 마지막 갱신 때 값과 비교해 다르면 먼저 다시 갱신한다. `OnDestroy`나 앞 모듈의 `EndUpdate`에서 질의해도 지워진 포인터가 나오지 않는다.
- 갱신 중 예외가 나면 기록한 카운트를 비운다. 다음 질의가 다시 갱신한다(같은 원인이면 다시 던진다).

### 경계 계산

- **상자 옮기기:** Arvo 방식. 중심은 행렬로, 반폭은 행렬 성분의 절댓값으로 옮긴다.
- **반올림 여유:** 경계를 원점 거리에 비례해 `c_roundingMargin`만큼 넓힌다. GPU 변환의 반올림으로 정점이 경계 밖에 그려지지 않게 하기 위해서다.
- **메시:** 메시 파일을 경로마다 한 번 읽는다. 새 Level을 처음 본 갱신에서 꺼진 것의 메시까지 읽어([internals/meshes.md](meshes.md) "미리 올리기"), 게임 중에 켜는 프레임이 기다리지 않는다. 작은 시트 JSON은 처음 쓸 때 읽는다. 그래픽스 모듈과 따로 읽으므로 Null 그래픽스에서도 같은 경계가 나온다. `.mesh` 형식은 바꾸지 않는다.
- **스킨 메시:** 관절마다, 그 관절 가중치가 0보다 큰 정점의 바인드 공간 상자를 둔다. 자세의 관절 행렬(`Meshes::ComputeJointMatrices`)과 월드 행렬로 각 상자를 옮겨 합친다.
  - 셰이더는 정점을 Σwᵢ(p·Jᵢ)로 옮긴다(`Renderer\SkinnedMeshShader.hlsl`). 가중치 합이 1이라(메시 로더가 `c_weightSumTolerance`로 검사) 관절별 위치의 볼록 결합이므로, 관절 상자들의 합집합 안에 든다.
  - 자세 규칙은 `MeshPass::Prepare`와 같다. `poseMesh`가 `mesh`와 다르거나 자세 수가 관절 수와 다르면 바인드 자세다.
- **스프라이트:** 프레임 사각형은 `SpritePass`의 `LocalQuad`와 같은 규칙(피벗, y 위)이다. 빌보드는 회전과 무관하게, 위치에서 배율을 곱한 꼭짓점까지 거리를 반지름으로 한 상자다.
- **대량 배치:** `MeshInstances`가 있으면 `MeshRenderer`와 콜라이더 경계를 물체마다 구하고, 첫 `MeshRenderer`의 물체 경계를 `GetInstanceBounds`로 내준다. 게임오브젝트 경계는 모든 물체 경계의 합이다.
- **콜라이더:** 물리의 `GetWorldShape`는 부모가 있는 게임오브젝트에서 던지므로 쓰지 않고, 속성과 월드 행렬로 직접 구한다. `MeshCollider`는 불러온 `CollisionMesh` BVH 루트 상자를 옮긴다.

## 렌더 컬링 (`WorldRenderer.cpp`)

- `Render`가 공간 모듈의 `GetGameObjects()`로 프레임의 활성 게임오브젝트를 받는다. `WorldRenderer::Prepare`·`MeshPass::Prepare`·`MeshPass::AddInstances`·`SpritePass::AddInstances`가 그 순서대로 인스턴스를 만들고, 공간 모듈의 경계(`GetBounds`, 대량 배치는 `GetInstanceBounds`)를 인스턴스에 싣는다. 카메라도 이 목록에서 찾는다.
- `InstanceCulling::Cull`이 카메라와 그림자 시점마다 GPU에서 인스턴스를 거른다. 보이는 목록이 인스턴스 순서를 지켜 그리기 순서는 컬링과 상관없다([internals/instancing.md](instancing.md)).
- 카메라 통계(`DrawStats`)의 게임오브젝트 수만 CPU에서 `FindInFrustum(ToFrustum(viewProjection))`으로 센다.
- **그림자 시점:** 각 캐스케이드·스포트·점광원 면의 view-projection으로 거른다.
  - CSM 캐스케이드는 `Scene\ShadowCascades.h`의 `casterDistance`만큼 빛 쪽으로 늘어나 있어, 카메라 밖 투사체도 절두체 안에 든다.
  - RHI에 깊이 클램프가 없어 근평면 밖 물체는 그려도 그림자 맵에 남지 않는다. 그래서 같은 절두체로 걸러도 결과가 같다.
  - 점광원은 6면을 모두 그리고(`shortcut:`), 면마다 투사체만 거른다.
- **통계:** `DrawStats`는 그리는 게임오브젝트(`MeshRenderer`, 메시가 있는 `SkinnedMeshRenderer`, 시트가 있는 `SpriteRenderer`) 수와, 그중 카메라 가시 목록에 든 수다. 메시렛 수는 [internals/meshlet-culling.md](meshlet-culling.md).
- **스킨 자세:** `MeshPass::Prepare`는 가시 여부와 무관하게 모든 스킨 메시의 관절 행렬을 계산한다(`shortcut:`).

## 물리 질의 가속 (`ImpulsePhysics.cpp`)

- 넓은 단계 상자는 스텝마다 갱신되지만, 코드가 스텝 사이에 Transform을 옮길 수 있다. 그래서 질의 전에 `UpdateQueryBounds`가 질의 대상 콜라이더의 입력(위치·회전·배율, 트리거, 모양 속성, 메시)을 기록값과 비교해, 바뀐 것만 넓은 단계 상자를 다시 만든다.
- 레이캐스트·쓸기는 `FindAlong`, 겹침은 `FindOverlapping`으로 후보를 받는다. 쓸기 후보 상자는 스킨과 `c_castTolerance`만큼 늘린다.
- 후보 id를 물체로 되돌려 물체 순서대로 시험한다. 후보 밖 콜라이더는 맞을 수 없으므로, 결과(같은 거리일 때 고르는 물체 포함)가 모두 시험할 때와 같다.
- 캐릭터 컨트롤러 `Move`는 밀어내기(`Depenetrate`) 전에 동적이 아닌 물체를, 첫 쓸기 때 동적 물체를 새로 고친다.
- 정렬 훑기(SAP)와 모든 쌍 방식의 질의는 모든 물체를 시험한다(`shortcut:`).

## 결정성

- 공간 모듈 결과는 World 순서, 옥트리 결과는 id 오름차순이다. 넓은 단계 방식에 따라 물리 결과가 달라지지 않는다. `PhysicsTests`가 네 방식에서 같은 결과인지 본다.

## 한계

`shortcut:` 주석이 있는 곳:
- `SpatialModule.cpp`의 `ComputeBounds`: 매 프레임 모든 활성 게임오브젝트의 경계를 다시 계산한다.
- `SpatialModule.h`의 `FindNearest`: 최대 거리 안 후보를 모두 시험한다.
- `Octree.cpp`의 `Visit`: 질의마다 모든 루트와 바깥 목록을 본다. `FindPairs`: 증분 없음.
- `ImpulsePhysics.cpp`의 `UpdateQueryBounds`: 질의마다 대상 콜라이더를 모두 읽는다.
- `BroadPhase.cpp`: SAP 질의는 모든 물체를 시험한다.
- `WorldRenderer.cpp`의 `Render`: 매 프레임 활성 게임오브젝트를 훑어 컴포넌트를 캐스팅한다. 점광원 6면을 모두 그린다.
- `MeshPass.cpp`: 보이지 않는 스킨 메시도 자세를 계산한다. 그림자를 드리우지 않는 묶음도 그림자 시점에서 컬링 시험을 한다.

알려진 시험 빈틈: 반올림 여유를 0으로 바꿔도 CPU 시험은 실패하지 않는다. 여유는 GPU 반올림용이라 경계에 정확히 닿는 경우를 CPU에서 만들지 못한다.

## 근거

- T. Ulrich, "Loose Octrees", *Game Programming Gems*(2000). 설명 페이지: https://www.tulrich.com/geekstuff/partitioning.html
- G. Gribb, K. Hartmann, "Fast Extraction of Viewing Frustum Planes from the World-View-Projection Matrix"(2001).
- J. Arvo, "Transforming Axis-Aligned Bounding Boxes", *Graphics Gems*(1990).
- C. Ericson, *Real-Time Collision Detection*(2005) 5.3.3.
