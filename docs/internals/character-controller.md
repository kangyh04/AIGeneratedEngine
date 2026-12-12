# 캐릭터 컨트롤러 (엔진 내부)

쓰는 법은 [usage/character-controller.md](../usage/character-controller.md)에 있다. 물리 전체 구조는 [internals/physics.md](physics.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 컴포넌트 | `CharacterController.h/.cpp` | `Collider`의 하위 클래스. 속성과 `Move`, 마지막 닿음 결과만 든다. `Move`는 모듈의 `MoveController`를 부른다 |
| 알림 | `ContactListener.h` | `ControllerColliderHit`, `OnControllerColliderHit` |
| 캡슐 기하 | `Collision.*` | `ShapeType::Capsule`(y축 선분 + 반지름), 캡슐 접촉·광선, 쓸기 `CastShape` |
| 이동·질의 | `ImpulsePhysics.cpp` | `MoveController`와 그 단계들, 쓸기 질의, 시뮬레이션 안의 키네마틱 캡슐 |
| Null | `NullPhysics.cpp` | `Move`는 아무것도 하지 않고 쓸기는 맞지 않는다 |

## 시뮬레이션 안의 컨트롤러

- **물체 등록:** 컨트롤러는 콜라이더로 모듈에 들어가 물체 목록의 한 항목이 된다(`shapeType`이 `Capsule`). 같은 게임오브젝트에 `Rigidbody`가 있으면 붙이는 순서와 무관하게 `std::logic_error`다.
- **키네마틱 처리:** 스텝의 `GatherBodies`는 컨트롤러를 키네마틱 물체로 다룬다.
  - 회전은 늘 단위 회전이다(캡슐이 게임오브젝트와 함께 돌지 않는다).
  - 속도는 기존 키네마틱처럼 이전 스텝과 지금 Transform의 차이로 얻는다. 그 속도로 접촉 풀기와 CCD가 동적 물체를 민다.
- **이벤트 쌍:** 트리거 쌍은 한쪽이 `Rigidbody`이거나 컨트롤러면 만든다(`Moves`). 충돌 쌍은 기존처럼 한쪽이 동적이어야 한다. 그래서 컨트롤러끼리, 컨트롤러와 정적·키네마틱 물체 사이에는 시뮬레이션 접촉이 없다.
- **넓은 단계:** 스텝 끝에 컨트롤러도 강체처럼 쓸고 지나간 경계를 넓은 단계에 준다.
- **파티클 충돌:** 파티클 충돌 모양 목록(`ParticleColliders.cpp`)은 캡슐을 뺀다. 셰이더가 캡슐 모양을 모른다.

## Move의 단계 (`MoveController`)

1. **검사:** 변위가 유한한지, 루트인지 검사하고 캡슐을 읽는다(속성 검사 포함).
2. **발판 따라가기(`FollowPlatform`):** 마지막 이동이 기억한 발판이 있으면 캡슐을 옮긴다.
   - 따라가는 조건: 발판이 여전히 키네마틱 `Rigidbody`이고, 활성이고, 컨트롤러 위치가 마지막 이동이 남긴 위치(`riderPosition`)와 같다.
   - 옮기는 방법: 그때 발판 자세의 로컬 좌표로 바꾼 뒤 지금 자세로 월드에 되돌린다.
   - 게임오브젝트 회전: 발판 회전 변화에서 y축 비틀림(swing-twist 분해의 twist)만 곱한다.
3. **겹침 풀기(`Depenetrate`):** 정적 콜라이더, 키네마틱 물체, 다른 컨트롤러와 겹쳤으면 가장 깊은 것부터 스킨만큼 떨어지게 민다(`c_maxDepenetrationIterations`번까지). 동적 물체는 빼고, 스텝이 밀어내게 둔다.
4. **오르기 높이:** 접지 상태이고 위로 움직이지 않으며 옆으로 움직이면, `max(stepOffset, 옆 거리 × tan(slopeLimit))`만큼 먼저 오른다.
5. **세 부분 이동(`MoveInParts`):**
   - **위(`MoveUp`):** 위 변위 + 오르기 높이만큼 쓴다. 위 변위를 요청한 경우에만 막힘을 `above`로 알린다.
   - **옆(`MoveSideways`):** 쓸어서 닿으면 법선의 수평 성분을 벽으로 보고, 남은 이동에서 벽으로 들어가는 성분을 뺀다(`c_maxSlideIterations`번까지). 남은 이동이 원래 방향과 반대가 되면 멈춘다. 수평 벽으로만 미끄러지므로 옆 이동이 무엇을 타고 오르지 않는다. 오르기는 4가 맡는다.
   - **아래(`MoveDown`):** 오른 만큼 + 아래 변위만큼 쓴다. 땅(`IsGround`)에 닿으면 멈추고, 아니면 그 면을 따라 미끄러지며 `steep`을 표시한다.
6. **오르기 취소:** 오르기를 했는데 설 수 없는 면에 내려앉았으면(`steep`), 처음 위치에서 오르기 없이 5를 다시 한다.
7. **밀기(`Push`):** 옆 부분에서 닿은 동적 물체의 속도를 올린다. 이동 방향 수평 성분이 `pushSpeed`보다 작으면 `pushSpeed`까지 올린다.
8. **마무리:** 위치를 Transform에 쓰고, 땅이 키네마틱 물체면 발판으로 기억한다(`KeepPlatform`). 마지막으로 닿음을 알린다(`SendControllerHits`). 리스너가 컴포넌트를 더해 물체 목록이 옮겨질 수 있으므로 알림 뒤에는 목록을 쓰지 않는다.

## 땅 판정 (`IsGround`)

- **법선:** 닿은 법선의 y가 `cos(slopeLimit)` 이상이면 땅이다.
- **상자·메시 모서리:** 캡슐의 둥근 아래가 상자나 메시의 모서리에 닿으면 법선이 기운다. 그래서 상자·볼록 껍질·삼각형은 닿은 점이 놓인 면으로 판정한다(메시는 `HasFaceFacingUp`).
  - 조건: 그 면의 바깥 방향 y가 `cos(slopeLimit)` 이상이고, 점이 `maxGroundEdge` 이하.
  - `maxGroundEdge`: 이동 시작 때 캡슐 바닥 − 스킨 + `stepOffset`.
  - 높이 조건이 없으면 계단 높이보다 높은 턱의 모서리도 땅으로 봐서 오르게 된다.

## 쓸기 (`CastShape`)

- **알고리즘:** 보수적 전진(conservative advancement)이다.
  1. GJK가 core(구는 중심점, 캡슐은 선분, 상자는 상자) 사이 거리와 가장 가까운 점·방향을 준다.
  2. 그 방향으로 다가가는 속도(`Dot(direction, normal)`)로 나눠 목표 간격(스킨 + 허용 오차 절반)까지 한 번에 나아간다.
- **넘어가지 않는 이유:** 볼록한 두 모양 사이 거리는 직선 이동에 대해 볼록 함수다. 그래서 시작점의 기울기로 나아가면 목표를 넘지 않는다.
- **결과:** 간격이 스킨 + `c_castTolerance` 안에 들어오면 그 거리, 대상 표면의 점, 대상 바깥 법선을 돌려준다.
- **맞지 않는 경우:**
  - 시작에 겹친 모양. 상자끼리는 닿아 있기만 해도 맞지 않는다.
  - 시작에 스킨 안에 있으면서 다가가지 않는 모양(`c_minStartApproach`).
- **반복 상한:** 곡면을 스치는 쓸기는 `c_maxCastIterations` 안에 수렴하지 못해 놓칠 수 있다(`shortcut:`).
- **공개 질의:** `SweepSphere`·`SweepCapsule`·`SweepBox`는 스킨 0으로 `CastShape`를 부른다. 컨트롤러 이동은 `skinWidth`를 스킨으로 준다.

## 캡슐 접촉과 광선

- **접촉(`Collide`):** 캡슐 선분 위에서 상대 모양에 가장 깊이 들어간 점(또는 가장 가까운 점)을 찾아, 그 점을 중심으로 한 반지름의 구로 접촉을 만든다. 그래서 접촉점은 하나다.
  - 상대가 구: 선분 위 최근접점을 바로 구한다.
  - 그 밖: 볼록 모양까지의 부호 있는 거리가 선분을 따라 볼록하므로 3분 탐색(`c_segmentSearchIterations`)으로 찾는다.
  - 캡슐끼리: 떨어져 있을 때 거리 함수가 평평해 float로 순위를 못 매기므로, 점이 거리의 약 5e-4만큼 어긋날 수 있다(`shortcut:`).
- **광선(`CastRay`):** 무한 원기둥의 옆면(선분 범위 안)과 양 끝 구 가운데 먼저 닿는 것이다.

## 결정성

`Move`와 쓸기 질의는 넓은 단계가 준 후보를 물체 목록 순서대로 시험한다([internals/spatial.md](spatial.md) "물리 질의 가속"). 같은 거리의 닿음은 나중에 넣은 물체가 이긴다(레이캐스트와 같다). `PhysicsTests`가 넓은 단계 네 방식에서 컨트롤러가 있는 장면의 결과가 같은지 본다.

## 한계

`shortcut:` 주석이 있는 곳:
- `ImpulsePhysics.cpp`의 `MoveController`: 긴 옆 이동은 오르기 높이가 커져 더 높은 계단을 오른다.
- `ImpulsePhysics.cpp`의 `UpdateQueryBounds`: 질의마다 대상 콜라이더를 모두 읽는다.
- `Collision.cpp`의 `CastShape`: 반복 상한.
- `Collision.cpp`의 `SphereOfCapsule`: 캡슐끼리 정밀도.
- `ParticleColliders.cpp`: 파티클이 캡슐을 무시한다.

주석이 없는 한계:
- 접촉점이 하나라서, 캡슐이 민 상자가 돌 수 있다.
- 땅에 붙이기(snap)가 없다.
- AI 내비 메시 재료에서 컨트롤러가 빠진다(재료는 물리가 움직이지 않는 상자·구·메시 콜라이더).
