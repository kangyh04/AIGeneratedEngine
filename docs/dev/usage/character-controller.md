# 캐릭터 컨트롤러 (사용법)

`Physics::CharacterController`는 게임 코드가 `Move`로 움직이는 키네마틱 캡슐이다.
- **이동:** 막히면 면을 따라 미끄러지고, 경사 한도보다 완만한 면과 계단 높이 이하의 턱을 오른다. 마지막 이동이 땅에서 끝났는지(접지) 알려 준다.
- **다른 물체와:** 옆으로 닿은 동적 강체를 밀고, 서 있는 키네마틱 발판을 따라간다.
- **나머지 물리:** 시뮬레이션에 키네마틱 물체로 들어간다. 그래서 동적 강체, 트리거, 레이캐스트, 쓸기 질의가 캐릭터를 본다.

엔진 내부 구조는 [internals/character-controller.md](../internals/character-controller.md)에 있다. 물리 전반은 [usage/physics.md](physics.md)에 있다.

## 쓰는 법

### 붙이기

```cpp
Scene::GameObject* player = level.CreateGameObject("Player");
player->transform.position = { 0.0f, 0.94f, 0.0f };	// 캡슐 중심: 바닥 + 높이 절반 + 스킨
player->AddComponent<Physics::CharacterController>();
player->AddComponent<Scene::MeshRenderer>()->mesh = "Meshes/Capsule/Capsule.mesh";
player->AddComponent<PlayerDriver>();	// Move를 부르는 게임 컴포넌트
```

| 속성 | 뜻 |
|---|---|
| `radius`, `height` | 캡슐 반지름과 아래 끝에서 위 끝까지의 높이(m). 높이는 반지름의 두 배 이상 |
| `slopeLimit` | 도(°). 이보다 가파른 면은 땅이 아니라서 오르지 못하고 미끄러져 내려온다 |
| `stepOffset` | 이 높이(m) 이하의 턱은 걸어서 오른다. 0~`height` |
| `skinWidth` | 닿은 것과 이만큼(m) 떨어져 멈춘다. 0보다 크게 |
| `pushSpeed` | 옆으로 닿은 동적 강체를 적어도 이 속도(m/s)로 민다. 0이면 밀지 않는다 |
| `layer`, `friction`, `restitution` | 콜라이더 공통. 마찰·반발은 동적 강체와의 접촉에 쓴다 |

기본값은 `Physics\CharacterController.h`에 있다. Level 파일에 저장된다.

### 움직이기

중력·점프는 컨트롤러가 하지 않는다. 게임 코드가 매 프레임 변위에 넣는다.

```cpp
void PlayerDriver::Update(float deltaSeconds)	// DuringPhysics 틱 그룹(기본)
{
	Physics::CharacterController& controller = *GetGameObject().GetComponent<Physics::CharacterController>();
	if (controller.IsGrounded())
	{
		m_verticalSpeed = -c_groundPressSpeed;	// 땅에 있어도 아래로 눌러야 다음 Move도 땅에서 끝난다
		if (m_jumpPressed)
		{
			m_verticalSpeed = c_jumpSpeed;
		}
	}
	else
	{
		m_verticalSpeed += Physics::c_defaultGravity.y * deltaSeconds;
	}
	const Physics::ControllerCollisions collisions = controller.Move(Math::Vector3{ walk.x, m_verticalSpeed, walk.z } * deltaSeconds);
	if (collisions.above && m_verticalSpeed > 0.0f)
	{
		m_verticalSpeed = 0.0f;	// 머리가 막혔다
	}
}
```

- **Move가 돌려주는 것:** `Move(displacement)`는 월드 변위(m)만큼 움직이고 `ControllerCollisions`를 돌려준다.
  - `below`: 땅에 섰다.
  - `sides`: 옆으로 막혔거나, 가파른 면을 미끄러졌다.
  - `above`: 위로 가다 막혔다.
- **접지:** `IsGrounded()`는 마지막 `Move`의 `below`다. `Move(0)`은 땅에 닿지 않으므로 접지가 풀린다.
- **이동 순서와 계단:** 위로 → 옆으로(미끄러짐) → 아래로 순서로 움직인다.
  - 접지 상태로 옆으로 움직이면 먼저 계단 높이만큼 올라갔다가 내려온다. 그래서 계단과 완만한 경사를 오른다.
  - 그렇게 올라가서 내려앉은 곳이 설 수 없는 면이면, 올라가지 않고 다시 움직인다.
- **내리막:** 접지 중 아래로 누르는 속도가 작으면 내리막에서 공중에 뜬다. 데모는 `걷는 속도 × tan(slopeLimit)`으로 눌러 경사 한도까지의 내리막을 따라간다.
  - 계단을 내려갈 때는 몇 프레임 접지가 풀릴 수 있다. 땅에 붙이는 기능(snap)은 없다.

### 닿은 것 알림

`Physics::ContactListener`를 함께 상속한 같은 게임오브젝트의 컴포넌트가 `OnControllerColliderHit`를 받는다.

```cpp
void PlayerSounds::OnControllerColliderHit(const Physics::ControllerColliderHit& hit)
{
	// hit.collider, hit.point, hit.normal(콜라이더 바깥쪽), hit.moveDirection(그때 움직이던 방향)
}
```

- **시점:** `Move`가 돌아오기 전에, 닿은 순서대로 부른다.
- **조건:** 리스너가 갱신될 수 있을 때만이고, 충돌 이벤트와 같다(`Physics\ContactListener.h`).
- **빠지는 것:** 계단을 오르려고 올라갈 때 머리 위에 닿은 것은 알리지 않는다.

### 밀기와 발판

- **밀기:** 옆으로 움직이다 닿은 동적 강체의 수평 속도를, 이동 방향으로 적어도 `pushSpeed`가 되게 올린다. 질량은 보지 않는다. 그다음 물리 스텝이 상자를 움직이고, 그 상자가 다른 것을 민다. 컨트롤러는 밀리지 않는다.
- **발판:**
  - **따라가기:** 마지막 `Move`가 키네마틱 `Rigidbody` 위에서 끝났으면, 다음 `Move`는 먼저 그 물체가 그동안 옮겨 가고 돈 만큼 캡슐을 옮긴다. y축 회전은 게임오브젝트도 돌린다.
  - **내리기:** 다음 때 발판을 따라가지 않는다.
    - 뛰어서 발판을 떠났을 때
    - 코드가 컨트롤러의 Transform을 바꿨을 때
    - 발판이 키네마틱이 아니게 됐거나 비활성이거나, 발판의 `Rigidbody`나 콜라이더가 꺼졌을 때(`enabled`)
- **프레임 안 순서:** 발판을 옮기는 컴포넌트 → `Move` → 따라가는 카메라 순서로 둔다. 예를 들면 발판은 `PrePhysics`, `Move`는 `DuringPhysics`, 카메라는 `PostPhysics`다.

### 다른 물리와 함께

- **동적 강체:** 캐릭터에 부딪혀 밀려난다. 떨어지는 상자는 머리 위에 얹힌다. 동적 강체와는 충돌 이벤트가 난다.
- **트리거:** 키네마틱 `Rigidbody`처럼 트리거 이벤트를 낸다.
- **메시 콜라이더:** 볼록·삼각형 방식 위를 걷는다. 경사 한도는 삼각형 면의 기울기로 보고, 삼각형 뒷면 쪽에서는 지나간다([usage/mesh-collider.md](mesh-collider.md)).
- **레이캐스트·쓸기:** `Raycast`와 쓸기 질의는 캐릭터에 맞는다. 자기 캡슐을 빼려면 쓸기의 `ignored`에 컨트롤러를 넘긴다.
- **컨트롤러끼리:** `Move`에서 서로 막는다. 키네마틱끼리라서 시뮬레이션 접촉은 없다.
- **레이어:** `Move`는 컨트롤러 레이어와 충돌하지 않는 레이어(`SetLayersCollide`)의 콜라이더를 지나간다.
- **무시하는 것:** 파티클 충돌과 AI 내비 메시는 캡슐을 무시한다.

## 한도와 함정

- **게임오브젝트 규칙:** 루트 게임오브젝트에만 붙인다. `Rigidbody`나 다른 콜라이더와 같이 둘 수 없고(`std::logic_error`), 트리거로 만들 수 없다. 잘못된 속성은 첫 스텝이나 `Move`에서 `std::invalid_argument`다. Level 파일은 신뢰하지 않는 입력이다.
- **캡슐 자세:** 캡슐은 월드 y축으로 서고, 게임오브젝트 위치가 캡슐 중심이다. Transform의 회전·크기는 캡슐에 쓰지 않는다. 메시만 돈다.
- **긴 이동과 계단:** 한 번의 `Move`가 옆으로 `stepOffset / tan(slopeLimit)`보다 멀리 가면, 그만큼 높은 계단도 오른다. 프레임이 길어 이동이 길면 여러 번 나눠 부른다(`ImpulsePhysics.cpp`의 `shortcut:`).
- **계단 높이 경계:** 높이가 `stepOffset`과 거의 같은 계단은 오르지 못할 수 있다. 쓸기 허용 오차(`Physics\Collision.h`의 `c_castTolerance`) 때문이다.
- **상자·메시 모서리:** 모서리 위 면이 땅이고, 모서리가 서 있던 높이 + `stepOffset` 이하이면 상자 모서리 위에 선다.
- **밀린 상자의 회전:** 캡슐과 상자는 한 점으로 닿아서 밀린 상자가 돌 수 있다.
- **콜백 안의 접지:** `OnControllerColliderHit` 안의 `IsGrounded()`는 이전 `Move`의 값이다.
- **성능:** `Move`와 쓸기 질의는 넓은 단계로 후보를 줄인다. 정렬 훑기·모든 쌍 방식(`-broadphase=`)에서는 모든 콜라이더를 시험한다. 어느 방식이든 질의마다 콜라이더를 모두 읽어 바뀐 것을 확인한다(`shortcut:`).
- **Null 물리:** `-physics=null`에서 `Move`는 움직이지 않고 모든 닿음이 false다.

## 프레임 시점

- `Move`는 부른 때 Transform들을 읽고, 위치를 곧바로 쓴다.
- 물리 스텝은 `PrePhysics` 틱 그룹 뒤에 돈다. 그래서 `DuringPhysics`에서 옮긴 캐릭터를 동적 강체가 보는 것은 다음 프레임 스텝부터다. 스텝은 Transform 차이로 캐릭터 속도를 얻어 동적 강체를 민다.
- `OnControllerColliderHit`는 `Move` 안에서, 충돌·트리거 이벤트는 그 프레임의 스텝들이 끝난 뒤 온다.

## 데모

`TechDemo\CharacterDemo.cpp`가 시작 카메라 뒤쪽 별도 Level에 코스를 만든다.

- **시작과 전환:** 자유 카메라로 시작한다. `C`로 캐릭터 조작과 자유 카메라를 바꾼다. 바꿀 때 `FreeCameraController`와 `OrbitCamera`를 서로 바꿔 붙인다.
- **조작:** 입력 액션(`Assets\Input\Actions.json`의 컨텍스트 `Character`와 `CharacterMouse`)을 읽는다([usage/input.md](input.md)). `Move`(WASD·왼쪽 스틱)는 카메라 기준 수평 이동, `Jump`(Space·게임패드 A)는 점프, `Look`(마우스·오른쪽 스틱)은 캐릭터 주위로 카메라 돌리기다.
- **커서:** 캐릭터를 조작하는 동안 커서를 고정하고 버튼 없이 둘러본다. `Esc`나 다른 창으로 가면 풀리고, 창 안을 클릭하면 다시 고정된다. 화면의 버튼은 커서를 풀고 누른다.
- **코스**(크기·각도는 `CharacterDemo.cpp` 앞부분 상수):
  - 오를 수 있는 경사와 경사 한도보다 가파른 경사
  - 계단 높이 이하의 계단과 그보다 높은 턱
  - 떨어질 수 있는 고원
  - 움직이며 도는 키네마틱 발판(`PlatformMover`)
  - 밀 수 있는 상자
  - 들어가면 로그를 남기는 트리거(`TriggerLog`)
- **떨어졌을 때:** 코스 밖으로 떨어지면 시작점으로 돌아온다.
- **캡슐 메시:** `Assets\Meshes\Capsule`. [art/blender-assets.md](../../art/blender-assets.md) 절차로 만들었고, 다시 만드는 스크립트는 그 폴더의 `README.md`에 있다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Physics\CharacterController.h/.cpp`, `ContactListener.h` | 컴포넌트, 닿음 알림 | `PhysicsTests` |
| `Physics\ImpulsePhysics.cpp`, `Collision.*`, `NullPhysics.cpp` | 이동·쓸기·캡슐 기하 구현 | `PhysicsTests`(`TestController*`, `TestSweeps`, `TestCapsuleShapes`, `TestCastShape`) |
| `TechDemo\CharacterDemo.*` | 데모 | — |
