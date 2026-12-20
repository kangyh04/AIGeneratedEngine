# 물리 (엔진 내부)

쓰는 법은 [usage/physics.md](../usage/physics.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 인터페이스 | `PhysicsModule.h` | 모듈 추상 클래스, 레이캐스트 결과, 상수, 생성 함수 |
| 컴포넌트 | `Rigidbody`, `Collider`(`BoxCollider`·`SphereCollider`·`MeshCollider`·`CharacterController`) | 속성만 들고 `Start`·`OnDestroy`에서 모듈에 들어가고 빠진다 |
| 충돌 기하 | `Collision.*` | 월드 모양(`Shape`), 접촉 생성, 광선, 거리, 이동하는 모양(`Sweep`)과 처음 닿는 시각(`TimeOfImpact`), 모양 쓸기(`CastShape`). 모양은 상자·구·캡슐(캐릭터 컨트롤러 전용)·볼록 껍질·삼각형 메시 |
| 메시 | `ConvexHull.*`, `TriangleMesh.*`, `Spatial\Bounds.h` | 메시 콜라이더의 볼록 껍질·삼각형 메시와 경계 트리, 불러오기는 `ImpulsePhysics.cpp`([internals/mesh-collider.md](mesh-collider.md)) |
| 넓은 단계 | `BroadPhase.*` | 경계 상자가 겹치는 쌍 찾기와 상자·이동 상자 질의. 모든 쌍·정렬 훑기(sweep and prune)·AABB 트리·옥트리([internals/spatial.md](spatial.md)) |
| 시뮬레이션 | `ImpulsePhysics.cpp` | 스텝, 접촉 풀기, CCD, 이벤트, 레이캐스트·쓸기 질의, 캐릭터 컨트롤러 이동([internals/character-controller.md](character-controller.md)) |
| Null | `NullPhysics.cpp` | 컴포넌트 규칙만 검사하고 아무것도 움직이지 않는다 |

`Physics\`는 플랫폼과 무관하다. 시험 프로젝트가 같은 소스를 컴파일한다.

`Scene::MeshInstances`가 있는 게임오브젝트의 콜라이더는 물체마다 정적 바디 하나가 된다(`Body::place`). 스텝과 질의는 그때의 물체 자리를 읽는다([internals/instancing.md](instancing.md)).

## 스텝

`Simulate`가 프레임 시간을 누적해 `c_fixedStepSeconds`마다 `Step`을 돌고, `c_maxStepsPerFrame`을 넘은 몫은 버린다. 스텝이 끝나면 `SendEvents`로 이벤트를 보낸다.

스텝 하나의 순서:

1. 활성 게임오브젝트의 강체·콜라이더로 스텝 물체를 만든다. 루트 여부, 유한한 값, 단위 회전을 검사한다(Level 파일과 코드가 아무 값이나 넣을 수 있어서다). 키네마틱 물체(캐릭터 컨트롤러 포함)는 이전 스텝과 지금 Transform의 차이로 속도를 얻는다. 동적 볼록 메시는 모양을 질량 중심과 주축에 두고, 7에서 게임오브젝트 위치·회전으로 되돌린다. `upright` 물체는 월드 y축의 관성만 있어(`InverseInertiaTimes`) 충격이 다른 축으로 돌리지 못한다.
2. 넓은 단계에 경계 상자를 넣는다. 상자는 모양보다 `c_boundsMargin`만큼 넓다. 연속 물체는 스텝 동안 쓸고 지나가는 상자를 넣는다.
3. 겹치는 쌍마다 레이어 표를 보고 접촉을 만든다(`Collide`). 상자-상자는 분리축으로 기준 면을 고르고, 다른 상자의 면을 그 면의 네 변으로 잘라 접촉점을 얻는다. 볼록 껍질·삼각형이 낀 쌍은 [internals/mesh-collider.md](mesh-collider.md) "접촉"대로 만든다. 중력보다 먼저 하므로 반발은 이번 스텝 중력이 더해지지 않은 충돌 속도를 반사한다.
4. 동적 물체에 중력을 더한다.
5. 순차 충격량(sequential impulses)으로 접촉을 `c_velocityIterations`번 푼다. 이전 스텝의 같은 접촉점(`c_contactMatchDistance` 안)은 충격량을 이어받아 시작한다(warm starting). 겹침은 같은 반복에서 split impulse로 푼다. 의사 속도(pseudo velocity)로 위치만 옮기고 스텝 뒤 버리므로 에너지를 더하지 않는다. 겹침은 `c_allowedOverlap`만큼 남겨 쉬는 접촉이 다음 스텝에도 닿아 있게 한다(warm starting에 필요).
6. 연속 물체가 있으면 쌍마다 `TimeOfImpact`로 처음 닿는 시각을 구해 그 시각에서 접촉을 푼다(쌍당 `c_maxImpactsPerPair`번까지). 스텝 시작에 이미 닿은 쌍은 5에서 일반 접촉으로 풀고, CCD로 닿은 쌍도 그 스텝에 닿은 것으로 쳐서 이벤트를 만든다.
7. 이벤트 쌍을 모으고, 동적 물체를 옮겨 속도와 Transform을 컴포넌트에 쓰고, 다음 스텝을 위해 충격량을 보관한다.

근거는 Catto의 "Iterative Dynamics with Temporal Coherence"(2005), "Fast and Simple Physics using Sequential Impulses"(GDC 2006), "Modeling and Solving Constraints"(GDC 2009)이고, 상수 이름은 Box2D·Box2D-Lite의 대응 값을 주석에 적었다(`ImpulsePhysics.cpp` 앞부분).

## 결정성

같은 입력에 같은 결과가 나도록 순서를 고정한다.

- 넓은 단계가 준 쌍 키(작은 id가 위 32비트)를 정렬해 쓰므로, 방식이 달라도 같은 쌍을 같은 순서로 푼다. `PhysicsTests`의 `TestSameResultsWithEachBroadPhase`가 네 방식의 결과가 같은지 본다.
- 레이캐스트와 쓸기 질의는 넓은 단계가 준 후보를 물체 목록 순서대로 시험하고, 같은 거리면 나중에 넣은 물체를 돌려준다. 모든 물체를 시험할 때와 결과가 같다.

## 이벤트

스텝마다 닿은 쌍을 이전 스텝의 쌍과 비교해 시작·끝을 모으고, 프레임의 스텝이 끝난 뒤 스텝 순서대로 `ContactListener`에 보낸다. 콜라이더가 없어지거나 비활성이 된 쌍은 끝 이벤트 없이 끝난다. 규칙의 정본은 `ContactListener.h`다.

## 한계

- 물체를 찾을 때 목록을 훑으므로 물체 n개를 넣는 데 n²이 든다(`ImpulsePhysics.cpp`의 `shortcut:`).
- 질의 전에 질의 대상 콜라이더를 모두 읽어 바뀐 것의 넓은 단계 상자를 새로 고친다(`UpdateQueryBounds`의 `shortcut:`). 질의 가속은 [internals/spatial.md](spatial.md) "물리 질의 가속".
- 경계 여백이 고정 길이라 원점에서 수 km 안에서만 반올림을 덮는다(`shortcut:`).
