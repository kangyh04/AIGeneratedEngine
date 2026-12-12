# 메시 콜라이더 (엔진 내부)

쓰는 법은 [usage/mesh-collider.md](../usage/mesh-collider.md)에 있다. 물리 공통 구조는 [internals/physics.md](physics.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 컴포넌트 | `Collider.h`의 `MeshCollider` | `mesh`·`convex` 속성과 물리가 넣어 준 `CollisionMesh`(공유 포인터) |
| 불러오기 | `ImpulsePhysics.cpp`의 `LoadCollisionMesh` | `.mesh`를 읽어 껍질이나 삼각형 메시를 만들고 (경로, 방식)으로 모듈 수명 동안 캐시 |
| 볼록 껍질 | `ConvexHull.*` | quickhull, 면·모서리, 부피·중심·공분산, 질량 중심·주축(`ComputeMassFrame`) |
| 삼각형 메시 | `TriangleMesh.*`, `Spatial\Bounds.h` | 정점 합치기, 이웃·모서리 종류, 닫힘, 경계 트리(BVH)와 질의 |
| 충돌 기하 | `Collision.*` | `ShapeType::ConvexHull`·`Triangle`·`TriangleMesh`의 접촉·광선·쓸기·거리·TOI·겹침, 다른 모듈용 `MeshMap`·`GetWorldTriangle` |
| 소비자 | `Plugins\AI\NavMesh.*`, `Plugins\Particles\ParticleSimulation.*`·`ParticleSimulateComputeShader.hlsl` | 내비 메시 표면 복셀화, 파티클 GPU 충돌 |

## 불러오기

1. `AddCollider`(콜라이더 `Start`)가 `LoadCollisionMesh`를 부른다. 물체를 만들기 전에 불러, 실패하면 아무것도 남지 않는다.
2. 경로는 `Scene::AssetFilePath`(에셋 루트는 물리 모듈 생성 인자), 파일은 `Meshes::LoadMeshFile`로 읽는다. 뼈대가 있는 메시는 거부한다(스킨 정점은 모델 공간이 아니다).
3. 메시 파일은 화면에서 시계 방향인 쪽이 앞면이다. 물리 삼각형은 반시계 방향인 쪽이 앞면이라 두 번째·세 번째 꼭짓점을 바꿔 넣는다. `TestOneSidedMeshes`가 변환된 캡슐 모델의 정점 법선 쪽이 앞면인지 확인한다.
4. 볼록이면 `BuildConvexHull`, 아니면 `BuildTriangleMesh`. 볼록도 껍질 면을 첫 꼭짓점에서 부채꼴로 자른 `TriangleMesh`를 함께 만든다(물리는 충돌에 쓰지 않고, 내비 메시·파티클이 쓴다).
5. 콜라이더는 `CollisionMesh`를 공유 포인터로 받는다. 스텝은 경로·방식이 시작 때와 같은지 매번 확인한다(`ReadMesh`).

## 볼록 껍질 (`ConvexHull.cpp`)

- **Quickhull:** Barber·Dobkin·Huhdanpaa(1996). 계산은 double로 한다. 같은 위치의 점은 하나로 치고, 정점은 입력 점의 부분집합이다. 한 평면에 있는 삼각형은 한 면으로 합친다. 네 점으로 부피를 만들 수 없으면 거부한다.
- **한도:** 정점·면 수가 `c_maxConvexVertices`·`c_maxConvexFaces`(PhysX 볼록 메시 한도와 같음)를 넘으면 거부한다. 단순화는 하지 않는다.
- **질량:** 껍질을 사면체로 나눠 부피·중심·공분산을 구한다. `ComputeMassFrame`이 배율을 적용해 관성 텐서를 만들고, 순환 Jacobi로 대각화해 주축(오른손)과 주관성을 낸다.
- **동적 물체:** `ReadHullMass`가 스텝 모양을 질량 중심에 두고 주축으로 돌린다(`meshAxes`·`meshOffset`이 메시 점을 그 틀로 옮긴다). 관성은 주축을 따른 대각이라 상자·구와 같은 풀이를 탄다. `MoveBodies`가 결과를 게임오브젝트 위치·회전으로 되돌린다. 상자·구 물체는 이 경로를 타지 않아 결과가 바뀌지 않는다.

## 삼각형 메시 (`TriangleMesh.cpp`)

- **이웃:** 모서리마다 반대 방향으로 그 모서리를 가진 삼각형을 찾는다. 정확히 하나면 이웃이고, 없거나 둘 이상이면 열린 모서리(`EdgeKind::Open`)다.
- **모서리 종류:** 이웃이 거의 같은 평면(`c_flatEdgeCosine`)이거나 앞쪽으로 접히면 `Inner`, 뒤로 꺾이면 `Convex`다. 접촉이 이 정보를 쓴다(아래).
- **닫힘:** 모든 모서리에 이웃이 있으면 `closed`다. 닫힌 메시만 삼각형 트리거가 된다.
- **경계 트리:** 삼각형 중심의 가장 긴 축으로 중앙값 분할(`nth_element`, 같으면 인덱스 순)하고, 잎은 `c_maxLeafTriangles`개까지다. 개수로 반씩 나누므로 깊이는 삼각형 수의 log2 정도이고 순회 스택은 `c_maxTreeDepth`다. 질의(`FindTriangles`, `FindTrianglesAlongRay`)는 삼각형 번호를 오름차순으로 돌려준다(결정성).

## 접촉

- **다면체끼리(상자·볼록 껍질):** 분리축 검사. 면 축은 각 면의 지지점, 모서리 축은 가우스 맵에서 민코프스키 면이 되는 모서리 쌍만 본다(Gregorius, GDC 2013). 면이 이기면 다른 쪽 면을 기준 면의 옆면들로 잘라 점을 얻고(`ClipFaces`), 많으면 넷으로 줄인다(Gregorius, GDC 2015). 상자끼리는 기존 `BoxBox`를 그대로 쓴다.
- **볼록 껍질과 구:** GJK 거리로 정하고, 중심이 껍질 안이면 가장 가까운 면으로 내보낸다. 캡슐은 기존처럼 한 점의 구(`SphereOfCapsule`)로 바꾼다.
- **여유 점:** 볼록 껍질·삼각형이 낀 쌍은 닿은 면의 점 중 `c_clipSkin` 안으로 떨어진 점도 음의 깊이로 접촉에 넣는다. 풀이는 그 틈을 한 스텝 안에 닫는 만큼만 다가오게 한다. 정확히 닿은 순간 점이 빠져 물체가 흔들리는 것을 막는다.
- **삼각형 메시:** 상대 모양의 경계(여유 포함)로 트리에서 후보 삼각형을 찾아 삼각형마다 접촉을 만든다(`CollideMesh`). 법선이 `c_sameNormalCosine` 안인 접촉은 하나로 묶고, 점이 많으면 넷으로 줄인다. 쌍 하나가 접촉 여러 개를 가질 수 있다(`AddManifolds`).
- **한쪽 면:** 삼각형은 상대 중심이 앞쪽에 있을 때만 접촉하고, 앞쪽으로만 민다.
- **이음매(`CanPush`):** 모서리·꼭짓점에서 나온 밀기 방향이 `Inner` 모서리를 넘어 이웃 쪽으로 기울면 받지 않고, 상대 중심이 삼각형 위에 있으면 면 법선으로 민다. 그래서 한 메시의 평평하거나 오목한 이음매를 지나는 물체가 걸리지 않는다. 다른 콜라이더의 삼각형은 이웃이 아니라 이 처리가 없다.
- **삼각형 메시끼리:** 접촉도 겹침도 없다.

## 질의

- **광선:** 트리를 광선 방향으로 내려가 후보를 찾고, Möller–Trumbore로 앞면만 맞힌다. 볼록 껍질은 면 평면으로 광선을 자른다(Cyrus–Beck).
- **쓸기·거리:** 삼각형을 둥글기 0인 볼록 모양으로 보고 기존 GJK 코어 거리와 보수적 전진(`CastShape`)을 쓴다. 메시 대상은 쓸어 지나가는 경계로 후보를 고른다. 움직이는 쪽이 삼각형 메시인 쓸기는 거부한다.
- **캐릭터 컨트롤러 땅 판정:** 볼록 껍질·삼각형은 닿은 점이 놓인 면의 바깥 법선으로 판정한다(`HasFaceFacingUp`, 상자와 같은 `maxGroundEdge` 높이 조건, [internals/character-controller.md](character-controller.md)).

## CCD

- `TimeOfImpact`가 삼각형 메시를 만나면 `MeshTimeOfImpact`로 간다. 스텝 동안 쓸어 지나가는 경계(도는 메시는 회전 호만큼 넓힘)로 후보를 찾고, 상대가 앞쪽에서 시작하는 삼각형마다 기존 보수적 전진으로 가장 이른 시각을 구한다.
- 볼록 껍질·삼각형은 둥글기가 없어 TOI가 `c_allowedOverlap`만큼 떨어진 자리에서 멈춘다. 그래서 충격 접촉은 그 거리의 `c_impactMarginOverlaps`배까지 음의 깊이 점을 받는다.

## 트리거 겹침 (`Overlap`)

삼각형 메시는 다음 중 하나면 겹친다.

- 삼각형 하나가 상대와 닿는다(트리거는 양쪽 면).
- 닫힌 메시이고 상대의 한 점이 메시 안이다. 안쪽은 광선 홀짝으로 판정하고, 광선이 모서리를 스치면 다른 방향으로 다시 쏜다(`IsInside`).
- 닫힌 메시이고 메시 정점이 상대 안이다(상대가 메시를 감쌈).

## 다른 모듈에 주는 표면

- `GetMeshMap(shape)`: 메시 점 `p`를 월드로 옮기는 `origin + columns·p`와 행렬식. 행렬식이 음수면 거울상이다.
- `GetWorldTriangle(map, mesh, i)`: 물리가 충돌하는 앞면 그대로의 월드 꼭짓점. 거울상이면 꼭짓점 0·2·1로 돌려준다.
- **내비 메시:** `AIModule`이 정적 메시 콜라이더의 월드 삼각형을 `NavMesh`에 넘긴다. `RasterizeTriangle`이 열마다 삼각형을 잘라 그 높이 범위를 단단한 칸으로 넣는다(Recast `rasterizeTri`). 걸을 수 있는지는 법선 y가 `cos(maxSlopeDegrees)` 이상인지로 정한다. 상자·구는 기존처럼 속이 찬 도형으로 넣는다.
- **파티클:** `ParticleMeshes`가 메시마다 노드·삼각형 버퍼를 한 번 올린다(경로·방식 키, 패스 수명). 삼각형은 트리 잎 순서로 놓고 모서리마다 `Inner` 비트를 담는다. `GpuCollider`는 메시 맵(중심·축 셋)과 두 버퍼의 바인드리스 번호를 담는다. 셰이더는 입자의 프레임 경로 경계를 메시 공간으로 옮겨 트리를 순회한다. 삼각형마다 앞면에서 구로 닿거나, 이번 프레임에 앞면을 넘어왔으면 그 면으로 민다. `Inner` 모서리에서는 면 법선으로만 민다. 거울상이면 꼭짓점과 모서리 비트를 물리와 같이 바꾼다.

## 결정성

- 후보 삼각형은 오름차순, 메시 캐시는 `std::map`이고 메시 하나의 접촉도 같은 순서로 만든다. `TestMeshSameResultsWithEachBroadPhase`가 넓은 단계 네 방식의 결과가 같은지 본다.
- 상자·구·캡슐 쌍은 이전 코드 경로를 그대로 탄다.

## 한계

`shortcut:` 주석이 있는 곳:
- `Collision.cpp`의 `IsInside`: 모든 광선이 모서리를 스치면 마지막 광선의 홀짝을 쓴다(하나 틀릴 수 있음).
- `Collision.cpp`의 `MeshTimeOfImpact`: 돌면서 움직이는 메시의 후보는 회전 호만큼만 넓힌다.
- `Collision.cpp`의 `Distance`: 메시의 모든 삼각형을 잰다.

주석이 없는 한계:
- 콜라이더 사이 이음매는 매끄럽게 하지 않는다.
- 모서리 종류는 메시 공간에서 정하므로, 축마다 다른 배율이 평평함 판정을 바꿀 수 있다.
- 다면체 분리축 검사의 모서리 쌍 검사는 두 껍질 모서리 수의 곱만큼 든다. 성능은 재지 않았다.
- 동적 볼록 물체는 스텝마다 `ComputeMassFrame`을 다시 계산한다.
- 메시는 `Start`에서 동기로 읽는다.
- 메시 콜라이더의 Level 파일 저장·불러오기 왕복은 시험하지 않는다.
