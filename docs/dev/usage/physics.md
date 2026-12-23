# 물리 (사용법)

엔진이 직접 구현한 강체 물리다. 상자·구·메시 콜라이더, 동적·키네마틱 강체, 트리거, 충돌 레이어, 레이캐스트와 쓸기 질의, 연속 충돌 감지(CCD)가 있다. 같은 장면에 같은 프레임 시간을 주면 결과가 비트 단위로 같다.

캐릭터 컨트롤러는 [usage/character-controller.md](character-controller.md), 메시 콜라이더는 [usage/mesh-collider.md](mesh-collider.md)에 있다.

엔진 내부 구조는 [internals/physics.md](../internals/physics.md)에 있다.

## 쓰는 법

### 모듈

엔진 모듈이라 게임이 따로 넣지 않는다. 명령줄 `-physics=<이름>`으로 구현을, `-broadphase=<이름>`으로 넓은 단계 방식을 고른다. 이름과 기본값은 `App.cpp`의 `c_physicsModules`·`c_broadPhases`다. 넓은 단계 방식은 시간만 다르고 결과는 같다.

컴포넌트는 `Physics::PhysicsModule`로 물리를 쓴다.

```cpp
Physics::PhysicsModule& physics = GetGameObject().GetLevel().GetWorld().GetModule<Physics::PhysicsModule>();
physics.SetGravity({ 0.0f, -9.81f, 0.0f });
physics.SetLayersCollide(c_playerLayer, c_debrisLayer, false);
if (const std::optional<Physics::RaycastHit> hit = physics.Raycast(origin, direction, 10.0f, Physics::c_allLayers))
{
	// hit->collider, hit->point, hit->normal, hit->distance
}
```

- `SetGravity`: 기본값은 `c_defaultGravity`(`Physics\PhysicsModule.h`).
- `SetLayersCollide(a, b, collide)`: 레이어 쌍마다 충돌 여부. 처음에는 모든 쌍이 충돌한다. Level 파일에 쓰지 않으므로 Level을 읽은 뒤 코드로 정한다. 게임 세이브에는 담긴다([save-load.md](save-load.md)).
- `Raycast(origin, direction, maxDistance, layerMask)`: 단위 방향. 가장 가까운 콜라이더를 돌려준다. 맞히지 않는 콜라이더(트리거 등), 마스크, Transform을 읽는 시점은 `Physics\PhysicsModule.h`가 정본이다.
- `SweepSphere`·`SweepCapsule`·`SweepBox(..., direction, maxDistance, layerMask, ignored)`: 모양을 돌리지 않고 단위 방향으로 밀어, 처음 닿는 콜라이더(`SweepHit`: 콜라이더, 대상 표면의 점, 대상 바깥 법선, 거리)를 돌려준다. 시작에 겹친 콜라이더와 `ignored`(없으면 `nullptr`)는 맞지 않는다. 그 밖의 규칙은 `Raycast`와 같고, 정본은 `Physics\PhysicsModule.h`다.
- `OverlapSphere`·`OverlapBox`(회전 포함)·`OverlapCapsule(..., layerMask, colliders)`: 모양에 닿거나 안에 들거나 모양을 품은 콜라이더로 벡터를 바꿔 채운다. 순서는 물체를 넣은 순서다. 트리거와 마스크 밖 레이어는 빠진다. 삼각형 `MeshCollider`는 트리거 겹침과 같은 규칙(삼각형에 닿음, 닫힌 메시면 안에 듦)이다.
- `GetStats()`: 마지막 `Simulate`의 스텝 수와 시간, 넓은 단계 방식([usage/spatial.md](spatial.md)).

### 컴포넌트

| 컴포넌트 | 속성 | 뜻 |
|---|---|---|
| `Physics::Rigidbody` | `mass`(kg, > 0), `kinematic`, `continuous`, `upright` | 있으면 움직인다. 동적 물체는 중력과 접촉으로, 키네마틱 물체는 코드가 옮긴 Transform을 따라가며 동적 물체를 민다(밀리지 않는다). `continuous`는 동적 물체의 CCD. `upright`인 동적 물체는 월드 y축으로만 돌아 넘어지지 않는다(밀고 당기는 상자). 코드 전용 `linearVelocity`·`angularVelocity`(월드, m/s·rad/s) |
| `Physics::BoxCollider` | `size`(변 길이, m) | 상자 |
| `Physics::SphereCollider` | `radius`(m) | 구 |
| `Physics::MeshCollider` | `mesh`(에셋 경로), `convex` | 메시 파일의 볼록 껍질 또는 삼각형([usage/mesh-collider.md](mesh-collider.md)) |
| `Physics::CharacterController` | `radius`, `height`, `slopeLimit`, `stepOffset`, `skinWidth`, `pushSpeed` | 게임 코드가 `Move`로 움직이는 키네마틱 캡슐([usage/character-controller.md](character-controller.md)) |
| 콜라이더 공통(`Physics::Collider`) | `friction`, `restitution`(0~1), `trigger`, `layer`(0~`c_layerCount`−1) | 트리거는 밀지 않고 겹침만 알린다 |

- 콜라이더만 있으면 정적 물체다. 강체만 있으면 떨어지기만 하고 부딪히지 않는다.
- `Scene::MeshInstances`가 있는 게임오브젝트는 콜라이더가 물체마다 정적 콜라이더로 놓인다([usage/instancing.md](instancing.md)).
- 모양 크기에는 `Transform::scale`을 곱한다. 데모는 단위 상자 메시와 단위 상자 콜라이더에 `scale`로 크기를 준다(`TechDemo\PhysicsDemo.cpp`의 `AddBox`).

```cpp
Scene::GameObject* box = level.CreateGameObject("Box");
box->transform.position = { 0.0f, 3.0f, 0.0f };
box->AddComponent<Scene::MeshRenderer>();					// 빈 mesh는 1 단위 큐브
box->AddComponent<Physics::BoxCollider>();
box->AddComponent<Physics::Rigidbody>()->continuous = true;
```

### 충돌·트리거 이벤트

인터페이스 `Physics::ContactListener`를 함께 상속한 컴포넌트가 받는다.

```cpp
CLASS()
class HitSound : public Scene::Component, public Physics::ContactListener
{
	GENERATED_BODY()
public:
	void OnCollisionEnter(Physics::Collider& other) override;
};
```

`OnCollisionEnter`·`OnCollisionExit`·`OnTriggerEnter`·`OnTriggerExit`가 있다. 어느 쌍이 이벤트를 만드는지, 콜라이더가 없어지거나 비활성이 될 때의 규칙은 `Physics\ContactListener.h`가 정본이다. 캐릭터 컨트롤러의 `Move`가 닿은 것은 `OnControllerColliderHit`로 온다.

## 한도와 함정

- **부모 없는 게임오브젝트만:** 강체·콜라이더는 루트 게임오브젝트에만 붙이고, 게임오브젝트마다 콜라이더는 하나까지다. 어기거나 값이 잘못되면(질량, 크기, 유한하지 않은 위치 등) 예외를 던진다. Level 파일은 신뢰하지 않는 입력이다.
- **스텝:** 고정 간격 스텝을 돌고 프레임당 스텝 수에 상한이 있다(`c_fixedStepSeconds`·`c_maxStepsPerFrame`, `Physics\PhysicsModule.h`). 상한을 넘은 시간은 버리므로 프레임이 아주 느리면 물리가 느려진다.
- **비활성:** 비활성 게임오브젝트의 물체는 시뮬레이션·충돌·레이캐스트에서 빠지고, 다시 활성이 되면 남은 속도로 이어 간다.
- **컴포넌트만 끄기(`enabled`):** 콜라이더를 끄면 아무것도 닿지 않지만 강체는 계속 움직인다(중력으로 바닥을 뚫고 떨어진다). `Rigidbody`를 끄면 그 자리에 멈춘 정적 콜라이더가 된다. 둘 다 빼려면 둘 다 끄거나 게임오브젝트를 비활성으로 둔다.
- **이벤트 조건:** 쌍의 한쪽에 `Rigidbody`가 있거나 캐릭터 컨트롤러여야 이벤트가 난다. 정적 콜라이더끼리는 이벤트가 없다. 충돌 이벤트는 한쪽이 동적이고 둘 다 트리거가 아닐 때다.
- **레이어:** 충돌하지 않는 레이어끼리는 밀지도 이벤트를 만들지도 않는다. 레이캐스트는 레이어 표 대신 마스크를 받는다.
- **CCD:** 트리거는 CCD 대상이 아니라서 빠른 물체가 트리거를 지나칠 수 있다. 쌍당 충돌 횟수 상한, 빠른 회전, 아주 얇은 모양의 한계는 `Physics\Collision.h`의 `TimeOfImpact`와 `Physics\ImpulsePhysics.cpp`의 상수가 정본이다.
- **Null 물리:** `-physics=null`은 아무것도 움직이지 않고 광선·쓸기에 아무것도 맞지 않으며 겹침 질의는 빈 결과다. 캐릭터 컨트롤러도 움직이지 않는다. 메시 콜라이더는 메시를 읽지 않는다.

## 프레임 시점

- `Simulate`(`PrePhysics` 틱 그룹 뒤)에서 고정 간격 스텝을 돈다. UI·AI 모듈 다음이다.
- 이벤트는 그 프레임의 스텝이 모두 끝난 뒤 보낸다.
- 강체·콜라이더는 `Start`에서 모듈에 들어가고 `OnDestroy`에서 빠진다.

## 데모

`TechDemo\PhysicsDemo.cpp`가 바닥과 떨어지는 상자 프리팹(`Assets\Prefabs\FallingBox.json`)을 만든다. 상자의 충돌음은 `TechDemo\AudioDemo.h`의 `HitSound`가 `ContactListener`로 낸다. 캐릭터 컨트롤러 데모는 `TechDemo\CharacterDemo.cpp`, 메시 콜라이더 데모는 `TechDemo\HillDemo.cpp`다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Physics\PhysicsModule.h`, `Rigidbody.h`, `Collider.h`, `CharacterController.h`, `ContactListener.h` | 모듈 인터페이스, 컴포넌트, 이벤트 | `PhysicsTests` |
| `Physics\ImpulsePhysics.cpp`, `Collision.*`, `ConvexHull.*`, `TriangleMesh.*`, `BroadPhase.*`, `NullPhysics.cpp`, `Spatial\Bounds.h`, `Spatial\Octree.*` | 구현([internals/physics.md](../internals/physics.md)) | `PhysicsTests` |
