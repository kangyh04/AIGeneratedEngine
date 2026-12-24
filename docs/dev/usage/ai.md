# AI (사용법)

AI 플러그인(`Plugins\AI`)이다. 내비 메시(정지 콜라이더를 복셀화해 만든 걷는 면)와 A* 길찾기, 행동 트리(JSON), 걷는 에이전트(키네마틱), 시야(시야각 + 가림 검사)가 있다.

엔진 내부 구조는 [internals/ai.md](../internals/ai.md)에 있다. 플러그인을 게임에 넣는 법은 [usage/game-project.md](game-project.md)에 있다.

## 쓰는 법

### 플러그인

AI 플러그인은 모듈을 만들 때 내비 메시 설정과 잎 종류를 게임이 정해야 한다. 그래서 고정된 `c_plugin`이 없고, 게임이 `createModule` 함수를 만든다.

```cpp
std::unique_ptr<Scene::Module> CreateMyAIModule(Scene::World& world, const std::filesystem::path& assetRoot)
{
	AI::GameObjectLeafTypes leafTypes;
	AI::RegisterNavigationLeaves(leafTypes);	// canSee, moveTo, chase, patrol
	// leafTypes.Register(...);					// 게임의 잎 종류
	return AI::CreateAIModule(world, assetRoot, c_navMeshSettings, std::move(leafTypes));
}

constexpr Plugin c_plugins[] = { { .createModule = CreateMyAIModule }, /* ... */ };
```

물리 모듈보다 먼저 들어가므로, 같은 프레임의 물리 스텝이 에이전트 이동을 반영한다.

### 내비 메시

내비 메시 타입은 네임스페이스 `Navigation`, 나머지는 `AI`다. `Navigation::Settings`(`Plugins\AI\NavMesh.h`)의 필드는 다음과 같다. 모두 미터다. 데모 게임의 값은 `TechDemo\AIDemo.h`의 `c_foxNavMeshSettings`다.

| 필드 | 뜻 |
|---|---|
| `cellSize`, `cellHeight` | 복셀 격자 칸의 가로(x·z)·세로 크기 |
| `agentRadius`, `agentHeight` | 에이전트 반지름·키. 벽과 턱에서 반지름만큼 떨어진, 키만큼 빈 곳만 걷는다 |
| `maxClimb` | 이어지는 계단 높이 |
| `maxSlopeDegrees` | 걷는 면의 최대 기울기 |

- **재료:** Level의 갱신 대상 `BoxCollider`·`SphereCollider`·`MeshCollider` 중 트리거가 아니고 Rigidbody가 없는 것(물리가 움직이지 않는 콜라이더)이다. 메시 콜라이더는 삼각형(볼록 방식은 껍질 면)을 표면으로 넣는다([usage/mesh-collider.md](mesh-collider.md)).
- **만드는 때:** 그 Level의 첫 `NavAgent`가 시작할 때 만든다. 그 뒤 콜라이더나 `NavExclusion`을 바꿔도 `RebuildNavMesh`를 부르기 전에는 메시가 그대로다. 만들 때 아직 시작하지 않은 `MeshCollider`가 있으면 `std::logic_error`이므로 메시 콜라이더를 `NavAgent`보다 먼저 만든다.
- **양자화:** 반지름·키는 칸 단위로 올림하고, `maxClimb`는 내림한다. 이웃 칸과 높이가 `maxClimb`보다 크게 다른 곳도 가파른 면으로 본다.

### 게임 중에 걷는 면 바꾸기

`NavExclusion`은 에이전트가 들어가지 않을 원이다. 속성은 `radius`(m, 양수) 하나이고, 원의 중심은 게임오브젝트의 월드 위치다. 켜거나 끄거나 옮긴 뒤 `AIModule::RebuildNavMesh`를 불러야 반영된다. 벽을 옮기거나 문을 연 뒤에도 같은 함수를 부른다.

```cpp
fire->GetComponent<AI::NavExclusion>()->enabled = true;
world.GetModule<AI::AIModule>().RebuildNavMesh(level);
```

- **걷던 에이전트:** 상태가 `Moving`이면 같은 요청·속력으로 새 길을 간다. 새 길이 없으면 `NoPath`가 되고 감속해 멈춘다. 도착했거나 취소된 에이전트는 그대로다.
- **원 안에 있던 에이전트:** 설 곳이 없어져 `NoPath`가 된다. 밖으로 내보내는 일은 게임이 한다.
- **원 안의 목적지:** `destinationSearch` 안에 걷는 면이 남아 있으면 그 가장자리로 가고, 없으면 `NoPath`다.
- **원의 크기:** 에이전트의 중심이 들어가지 않는 범위다. 에이전트 반지름을 더하지 않으므로 몸까지 막으려면 `radius`에 더한다. 메시 변을 단순화하므로 경로가 `cellSize`만큼까지 안으로 들어올 수 있다.
- **높이:** 원은 모든 높이에 듣는다. 위아래 층의 같은 자리도 막힌다. 게임오브젝트의 배율은 쓰지 않는다.
- **시간:** 메시 전체를 다시 만들고 나서 돌아오므로 그 프레임이 길어진다. 매 프레임 부르지 않는다. Debug는 Release보다 열 배 넘게 느리므로 시간은 Release로 판단한다(`NavigationTests`가 게임 크기의 예를 출력한다).
- **실패:** 재료가 잘못되면 예외를 던지고, 메시와 에이전트는 부르기 전 그대로다. 아직 메시가 없는 Level에서는 아무 일도 하지 않는다.

### NavAgent

| 속성 | 뜻 |
|---|---|
| `acceleration` | 가속·감속(m/s²), 양수 |
| `angularSpeed` | y축 회전 속도(rad/s), 양수 |
| `turnInPlaceAngle` | 가는 쪽과 이 각도(rad)보다 많이 어긋나면 걷지 않고 제자리에서 돈다, 양수. 기본값 π면 늘 걸으면서 돈다 |
| `destinationSearch` | 목적지 근처에서 메시 점을 찾는 상자의 반 크기(m), 각 0 이상 |

```cpp
AI::NavAgent* agent = fox->AddComponent<AI::NavAgent>();
// Start 뒤에
const uint64_t request = agent->SetDestination({ 2.0f, 0.0f, 1.0f }, 0.5f);	// 목적지, 최대 속력(m/s)
if (agent->GetStatus(request) == AI::MoveStatus::Arrived) { /* ... */ }
agent->Stop(request);	// 이 요청을 따르고 있을 때만 멈춘다
```

- **이동:** 땅을 따라 요청 속력까지 가속하고, 끝에서 멈추도록 감속한다. 가는 쪽으로 로컬 +z를 돌린다. 높이는 메시를 따르되 한 프레임에 `maxClimb` 단위로만 바뀐다.
- **제자리에서 돌기:** `turnInPlaceAngle`을 π보다 작게 주면, 걷던 중에는 `acceleration`으로 감속해 멈춘 뒤 돌고, 각도 안에 들어오면 나머지를 돌면서 걷는다. 도는 동안 상태는 `Moving`, 속력은 0이다.
- **도는 쪽:** 가까운 쪽으로 돈다. 정반대로 돌 때는 늘 yaw가 줄어드는 쪽이다(-x에서 +x로는 -z를, +x에서 -x로는 +z를 거친다). 반대쪽으로 돌게 하려면 들어오는 길을 1° 이상 비스듬하게 둔다.
- **상태:** `MoveStatus`는 `Moving`·`Arrived`·`NoPath`·`Canceled`다. 새 요청은 이전 요청을 `Canceled`로 만들고, 이전 속력을 이어받는다.
- **남은 길:** `GetRemainingDistance()`는 지금 자리에서 경로 끝까지 땅을 따라 잰 거리(m)다. 경로가 없으면 0이므로, 0을 도착으로 읽지 말고 상태를 함께 본다. 멈추느라 감속하는 동안에는 따라가던 경로의 나머지다.
- **조건:** 게임오브젝트는 루트여야 한다. Rigidbody가 있으면 키네마틱이어야 물리가 이동을 따른다. 그래서 에이전트는 상자를 밀지만 상자에 밀리지 않는다.

### Sight

| 속성 | 뜻 |
|---|---|
| `target` | 볼 게임오브젝트 |
| `range` | 거리(m), 0 이상 |
| `fieldOfView` | 로컬 +z 둘레 원뿔의 전체 각(rad), 0~2π |
| `eyeHeight` | 눈 높이(월드 y, m) |
| `layerMask` | 가림으로 볼 콜라이더 레이어 |

`CanSeeTarget()`은 대상이 거리와 시야각 안에 있고, 그 사이에 마스크 레이어의 콜라이더(대상 자신의 것은 빼고)가 없으면 true다. `Sight`가 꺼져 있으면(`enabled`) false다. 물리 모듈이 필요하다. 자기 게임오브젝트의 콜라이더는 그 레이어를 마스크에서 빼야 가리지 않는다.

### 행동 트리

`BehaviorTreeComponent`의 `tree`에 트리 JSON 에셋 경로를 적는다. 순찰 경로는 `Waypoint` 컴포넌트(`next`로 다음 점)로 잇는다.

```json
{
  "format": "CustomEngine.BehaviorTree",
  "version": 1,
  "keys": [ { "name": "lastSeen", "type": "vector3" } ],
  "root": {
    "type": "reactiveSelector",
    "children": [
      { "type": "reactiveSequence", "children": [
        { "type": "canSee", "seen": "lastSeen" },
        { "type": "chase", "target": "lastSeen", "speed": 0.5 } ] },
      { "type": "sequence", "children": [
        { "type": "hasValue", "key": "lastSeen" },
        { "type": "forceSuccess", "child": { "type": "moveTo", "destination": "lastSeen", "speed": 0.5 } },
        { "type": "clearValue", "key": "lastSeen" } ] },
      { "type": "patrol", "speed": 0.35 }
    ]
  }
}
```

- **키:** 블랙보드 값이다. `type`은 `bool`·`int`·`float`·`vector3`이고, `value`로 처음 값을 줄 수 있다.
- **내장 노드:**

| 노드 | 동작 |
|---|---|
| `sequence` | 자식을 차례로. 실행 중이던 자식부터 잇는다. 하나 실패하면 실패, 모두 성공하면 성공 |
| `reactiveSequence` | 매 틱 첫 자식부터 다시 본다(앞 조건을 다시 검사) |
| `reactiveSelector` | 매 틱 첫 자식부터. 우선순위 높은 자식이 실행 중인 낮은 자식을 넘겨받는다 |
| `forceSuccess` | 자식이 끝나면 결과와 상관없이 성공 |
| `hasValue`, `clearValue` | 키에 값이 있는지 검사, 값 지우기 |

- **내비 잎**(`RegisterNavigationLeaves`, 정본은 `Plugins\AI\NavigationLeaves.h`):

| 잎 | 매개변수 | 동작 |
|---|---|---|
| `canSee` | `seen`(vector3 키) | Sight가 대상을 보면 키에 대상 위치(자기 높이)를 쓰고 성공 |
| `moveTo` | `destination`(vector3 키), `speed` | 키 값으로 한 번 요청한다. 도착하면 성공 |
| `chase` | `target`(vector3 키), `speed` | 매 틱 키 값으로 다시 요청한다 |
| `patrol` | `speed` | 가장 가까운 Waypoint부터 차례로 간다. `next`가 없는 점에서 성공 |

### 게임의 잎 종류

```cpp
class WaitLeaf : public AI::Leaf
{
public:
	WaitLeaf(Scene::GameObject& gameObject, const AI::Parameters& parameters) : m_seconds(parameters.Get<float>("seconds")) {}
	AI::Status Tick(AI::Blackboard& blackboard) override { /* Running·Success·Failure */ }
	void Halt() noexcept override { /* 이 잎이 시작한 것만 되돌린다 */ }
private:
	float m_seconds;
};

leafTypes.Register("wait", { { "seconds", AI::ValueType::Float, false } }, {},
	[](Scene::GameObject& gameObject, const AI::Parameters& parameters) { return std::make_unique<WaitLeaf>(gameObject, parameters); });
```

- **매개변수 선언:** `{ 이름, 타입, 키 여부 }`. 키 매개변수는 JSON에 키 이름을 적고, 잎은 `parameters.GetKey<T>(이름)`로 받아 `blackboard.Get`·`Set`·`Clear`에 쓴다.
- **검사 함수:** 세 번째 인수인 검사 함수가 매개변수를 거부하면, 트리를 읽을 때 오류가 난다.

## 한도와 함정

- **트리 한도:** 노드 수·깊이·자식 수·키 수·이름 길이(`c_max*`, `Plugins\AI\BehaviorTree.h`)를 넘거나 형식이 틀리면, 읽을 때 위치를 담은 `std::runtime_error`다. 모르는 멤버도 거부한다.
- **내비 메시 한도:** 격자 크기(`c_maxGrid*`·`c_maxSpans`, `NavMesh.h`)를 넘으면 `std::runtime_error`다.
- **부모가 있는 콜라이더:** 재료 콜라이더가 부모 있는 게임오브젝트에 있으면 `std::logic_error`다(물리도 지원하지 않는다).
- **동적 장애물:** 피하지 않는다. 메시는 전체를 다시 만들 수만 있고(`RebuildNavMesh`), 일부만 갱신하는 기능은 없다.
- **군중:** 에이전트끼리 피하는 군중 시뮬레이션이 없다.
- **경로 형태:** A*가 폴리곤 통로를 고르고(공유 변 중점으로 거리를 잰다), 그 통로 안의 최단 경로를 funnel로 구한다. 그래서 전체 최단 경로가 아닐 수 있다.
- **저장:** 블랙보드·실행 중 노드·경로·요청은 Level 파일에 쓰지 않는다(속성만 쓴다). 게임 세이브에는 담긴다([save-load.md](save-load.md)). 상태를 가진 잎을 만들면 `Leaf::SaveState`·`LoadState`를 재정의한다.
- **결정성:** 같은 World와 같은 프레임 시간이면 결과가 같다.

## 프레임 시점

- AI 모듈의 `Simulate`(PrePhysics 갱신 뒤)에서 동작한다.
- 먼저 모든 트리를 틱하고, 그다음 모든 에이전트를 움직인다. 각각 시작한 순서다.
- UI 모듈 다음, 물리 모듈 전이다.

## 데모

`TechDemo\AIDemo.cpp`가 만든다.

- 순찰 경로를 도는 여우: 키네마틱 Rigidbody, NavAgent, Sight(대상: 카메라), 트리 `Assets\AI\FoxTree.json`
- 경사로, 계단, 높은 단
- 카메라가 보이면 쫓고, 놓치면 마지막 본 곳에 갔다가 순찰로 돌아온다.
- `FoxDemoDriver`(`TechDemo\AIDemo.h`)가 NavAgent 속력을 Animator 매개변수로 넘겨, 걷기·달리기 클립의 발이 미끄러지지 않게 한다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Plugins\AI\NavMesh.*`, `NavMeshQuery.cpp` | 내비 메시 생성, 가까운 점, 길찾기 | `NavigationTests` |
| `Plugins\AI\BehaviorTree.*` | 트리 에셋, 실행, 잎 종류 | `AITests` |
| `Plugins\AI\AIModule.*`, `BehaviorTreeComponent.*`, `NavAgent.*`, `Sight.*`, `NavigationLeaves.*` | 모듈, 컴포넌트, 내비 잎 | `AITests` |
