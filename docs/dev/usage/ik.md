# IK (사용법)

클립이 만든 스켈레탈 자세를 프레임마다 고친다. 애니메이션 플러그인의 컴포넌트 넷이다(`Plugins\Animation\InverseKinematics.h`).

| 컴포넌트 | 하는 일 |
|---|---|
| `TwoBoneIK` | 팔·다리처럼 뼈 둘의 끝을 목표에 닿게 한다 |
| `ChainIK` | 여러 뼈의 끝을 목표에 닿게 한다(FABRIK) |
| `LookAtIK` | 뼈 하나가 목표를 보게 한다 |
| `FootPlacement` | 다리마다 레이를 쏴 발을 바닥에 맞추고, 엉덩이를 내린다 |

엔진 내부 구조는 [internals/ik.md](../internals/ik.md)에 있다. 클립·컨트롤러는 [usage/animation.md](animation.md), 스켈레탈 메시는 [usage/meshes.md](meshes.md)에 있다.

## 쓰는 법

### 붙이기

`Animator`와 `SkinnedMeshRenderer`가 함께 있는 게임오브젝트에 붙인다. 뼈는 메시 뼈대의 이름으로 적는다.

```cpp
Animation::TwoBoneIK* arm = character->AddComponent<Animation::TwoBoneIK>();
arm->root = "UpperArm_L";
arm->mid = "LowerArm_L";
arm->tip = "Hand_L";
arm->target = handle;		// 손이 갈 게임오브젝트
arm->hint = elbowHint;		// 팔꿈치가 향할 쪽. 없어도 된다
```

속성은 Level·프리팹 파일에 저장된다. 목표·힌트 포인터도 다른 포인터 속성처럼 저장된다. 기본값은 `InverseKinematics.h`에 있다. 목표 회전에 맞추는 가중치(`targetRotationWeight`, `tipRotationWeight`)는 처음에 0이다.

### 공통 규칙

- **목표:** 목표 게임오브젝트의 월드 위치다. 회전 가중치를 쓰면 월드 회전도 쓴다. 다른 점을 노리려면 빈 자식 게임오브젝트를 그 점에 두고 목표로 삼는다. 목표 게임오브젝트를 없애기 전에 포인터를 비운다.
- **아무것도 안 할 때:** 목표가 없거나 `weight`가 0이면 자세를 바꾸지 않는다.
- **`weight`:** 제약이 바꾸는 뼈마다 로컬 자세를 받은 자세(0)에서 푼 자세(1)로 섞는다. 이동은 선형, 회전은 `Math::Slerp`다.
- **단위:** 각도는 라디안, 길이는 월드의 m다.
- **순서:** `FootPlacement`를 먼저 풀고, 나머지는 컴포넌트 순서대로 푼다. 뒤 제약은 앞 제약이 남긴 자세를 받는다. 그래서 엉덩이를 내린 뒤 목·머리가 목표를 본다.
- **켜고 끄기:** `AnimationModule::SetInverseKinematics(false)`가 World의 IK를 모두 끈다. 처음은 켜져 있고, 슬롯에 저장하지 않는다.

### TwoBoneIK

| 속성 | 뜻 |
|---|---|
| `root`, `mid`, `tip` | 뼈 이름. `mid`는 `root` 아래, `tip`은 `mid` 아래. 사이 뼈는 로컬 자세를 그대로 둔다 |
| `target`, `hint` | 목표와 힌트(선택). `root`→목표 직선 위의 힌트는 없는 것과 같다 |
| `weight` | 0~1 |
| `targetPositionWeight` | `tip`이 갈 곳: 자세의 위치(0) → 목표(1) |
| `targetRotationWeight` | `tip`의 회전: 푼 다리의 회전(0) → 목표의 월드 회전(1) |
| `hintWeight` | 다리가 구부러지는 평면: 자세의 평면(0) → 힌트 쪽(1) |

- 코사인 법칙으로 `mid`·`root`를 돌린다. 다리는 자세에서 구부러진 평면 안에서 구부러진다.
- 닿지 않는 목표 쪽으로는 쭉 편다. 두 뼈 길이의 차보다 가까운 목표에는 끝까지 접는다.
- 자세에서 곧게 편 다리는 평면이 없어서 힌트 쪽으로 구부린다. 힌트가 없으면 임의의 수직 방향으로 구부린다.

### ChainIK

| 속성 | 뜻 |
|---|---|
| `root`, `tip` | 뼈 이름. `tip`은 `root` 아래 |
| `target` | 목표 |
| `weight` | 0~1 |
| `tipRotationWeight` | `tip`의 회전: 푼 사슬의 회전(0) → 목표의 월드 회전(1) |
| `maxIterations` | 1 이상 |
| `tolerance` | m, 0 이상 |

- FABRIK으로 `root`부터 `tip`까지의 관절을 옮긴다. `tip`이 목표에서 `tolerance` 안에 들거나 `maxIterations`번 돌면 멈춘다. 닿지 않는 목표 쪽으로는 쭉 편다.
- 관절마다 옛 뼈 방향에서 새 뼈 방향으로 가장 작게 돈다. 그래서 자세의 비틀림이 남는다.

### LookAtIK

| 속성 | 뜻 |
|---|---|
| `bone` | 돌릴 뼈 |
| `target` | 볼 목표 |
| `weight` | 0~1 |
| `aimAxis` | 뼈 축으로 적은 앞 방향. 길이는 0만 아니면 된다 |
| `upAxis` | 뼈 축으로 적은 위 방향. `aimAxis`와 나란하면 안 된다 |
| `maxAngle` | 자세의 앞 방향에서 목표 쪽으로 도는 최대 각. 0~π |

- 앞 방향을 목표 쪽으로 돌린 뒤, 위 방향을 앞 방향 둘레로 돌려 월드 +y 쪽에 둔다(비틀림).
- 바로 뒤의 목표는 앞 방향을 돌리지 않는다. 바로 위·아래의 목표는 비틀지 않는다.
- **목·머리처럼 여러 뼈:** 뼈마다 하나씩 붙이고 앞의 것(목)의 `weight`를 작게 둔다. 뒤의 것(머리)이 남은 만큼 돈다.

### FootPlacement

| 속성 | 뜻 |
|---|---|
| `hips` | 내릴 뼈. 각 다리 뿌리이거나 그 위 |
| `legRoots`, `feet` | 다리마다 뿌리 뼈와 발 뼈. 개수가 같고, 발은 뿌리보다 두 뼈 이상 아래 |
| `weight` | 0~1 |
| `layerMask` | 레이가 맞을 콜라이더 레이어 |
| `rayHeight`, `maxRaise`, `maxDrop` | m, 0 이상 |
| `smoothTime` | 초. 0이면 바로 따라간다 |
| `footRotationWeight` | 발을 바닥 기울기로 얼마나 눕힐지. 0~1 |
| `maxFootAngle` | 발을 눕히는 최대 각. 0~π |

- **전제:** 클립이 게임오브젝트 원점 높이의 평평한 바닥에 맞춰 발을 둔다고 본다. 그래서 원점은 발바닥 높이에 둔다(내비 메시 위의 에이전트, 캐릭터의 발).
- **높이:** 다리마다 자세의 발에서 `rayHeight` 위부터 원점 높이 − `maxDrop`까지 아래로 레이를 쏜다(`Physics::PhysicsModule::Raycast`).
  - 맞은 점이 원점 높이보다 높은 만큼 발을 올리고, 낮은 만큼 내린다. 위로 `maxRaise`, 아래로 `maxDrop`까지다.
  - 클립이 든 발은 든 채로 오르내린다.
  - 아무것도 안 맞으면 높이 0이다.
- **엉덩이:** 가장 크게 내린 발만큼 `hips`를 내린다. 올리지는 않는다.
- **다리 풀기:** 뼈 셋인 다리는 `TwoBoneIK`처럼 자세의 평면에서 구부리고, 더 긴 다리는 FABRIK으로 옮긴다.
- **발 회전:** 발은 자세의 월드 회전을 그대로 두고, 월드 +y에서 바닥 법선 쪽으로 눕힌다. 눕히는 각은 `maxFootAngle`까지이고, `footRotationWeight`를 곱한다.
- **부드럽게:** 높이와 법선은 `smoothTime`을 시간 상수로 지수 감쇠하며 맞은 값을 따라간다. 같은 시간을 프레임으로 어떻게 나눠도 결과가 같다.
- **저장:** 따라가는 높이·법선은 슬롯에 저장된다. 불러오면 저장할 때처럼 이어서 따라간다.

```cpp
Animation::FootPlacement& feet = *fox->AddComponent<Animation::FootPlacement>();
feet.hips = "b_Hip_01";
feet.legRoots = { "b_LeftUpperArm_09", "b_RightUpperArm_06", "b_LeftLeg01_015", "b_RightLeg01_019" };
feet.feet = { "b_LeftHand_011", "b_RightHand_08", "b_LeftFoot02_018", "b_RightFoot02_022" };
feet.layerMask = Physics::c_allLayers & ~(1u << c_characterLayer);	// 캐릭터 위에는 서지 않는다
```

## 한도와 함정

- **게임오브젝트 규칙:**
  - `Animator`와 `SkinnedMeshRenderer`가 같은 게임오브젝트에 있어야 한다. 아래 게임오브젝트의 렌더러는 보지 않는다.
  - 둘 중 하나라도 없으면 `Start`가 `std::logic_error`를 던진다.
  - `FootPlacement`는 게임오브젝트마다 하나다. 둘 이상이면 애니메이션 모듈이 `std::logic_error`를 던진다.
- **풀 때 나는 오류:** 범위 밖 속성, 뼈대에 없는 뼈, 있어야 할 자리에 없는 뼈(예: `tip`이 `root` 아래가 아님)는 그 프레임의 `Animate`에서 `std::invalid_argument`를 던진다. 메시지에 게임오브젝트 이름이 들어간다.
- **배율:** 위치는 어떤 배율에서도 맞다. 각도는 게임오브젝트·뼈대의 `rootParent`·뼈의 배율이 모든 축에서 같을 때만 맞다(`InverseKinematics.cpp`의 `shortcut:`).
- **관절 한계 없음:** 무릎이 반대로 꺾이는 것을 막지 않는다. 구부러지는 쪽은 자세의 평면과 힌트가 정한다. `LookAtIK`는 `maxAngle`만 본다.
- **길이 0인 뼈:** 다리나 사슬 길이에 비해 아주 짧은 뼈가 있으면 그 제약은 자세를 그대로 둔다.
- **FootPlacement의 레이:**
  - 레이는 시작점을 품은 콜라이더를 건너뛴다. 오르막에서 발이 바닥 아래로 묻히지 않도록 `rayHeight`를 `maxRaise` 이상으로 둔다.
  - 트리거와 `layerMask` 밖 레이어도 건너뛴다. 캐릭터처럼 발을 올리면 안 되는 콜라이더는 레이어를 나눠 마스크에서 뺀다.
  - 물리 모듈이 없는 World에서는 `std::logic_error`를 던진다. `-physics=null`이면 레이가 맞지 않아 발이 그대로다.
- **켜고 끌 때:** `weight`가 0이어도 `FootPlacement`는 바닥을 계속 따라간다. `SetInverseKinematics(false)` 동안은 풀지 않으므로 따라가는 값이 멈춘다.
- **비용:** 뼈 위치·회전을 물을 때마다 뼈대 뿌리부터 곱한다. 캐릭터 몇에 제약 몇 개를 가정한 구현이다.

## 프레임 시점

`Animate`(`DuringPhysics` 틱 그룹 뒤)가 Animator마다 다음 순서로 한다.

1. 바인드 자세로 되돌린다.
2. 클립 자세를 쓴다.
3. IK를 푼다.
4. 클립 이벤트를 보낸다.

- **재생하지 않는 Animator:** 클립이 없어도 바인드 자세로 되돌리고 IK를 푼다. 그래서 IK 결과가 프레임마다 쌓이지 않는다.
- **풀리는 제약:** 시작했고 World가 갱신할(`Scene::World::CanTick`) 제약만 푼다.
- **값을 읽는 때:** 목표·힌트의 Transform과 레이캐스트는 `Animate` 때 읽는다. 그래서 `Update`에서 바꾼 가중치·목표는 같은 프레임에 반영된다. `PostPhysics`에서 옮긴 목표는 다음 프레임에 반영된다.

## 데모

`TechDemo\HillDemo.cpp`의 언덕 여우(`CreateHillDemo`).

- **발:** `FootPlacement`가 네 다리의 발을 언덕에 맞춘다. 앞다리는 뼈 셋(`TwoBoneIK` 방식), 뒷다리는 뼈 넷(FABRIK)이다.
- **목·머리:** `LookAtIK` 둘이 캐릭터를 본다. 목은 머리의 절반 가중치다.
- **가중치:** `FoxLookDriver`가 캐릭터와의 수평 거리로 가중치를 정한다. 멀면 0, 가까우면 1이다. 거리는 `HillDemo.cpp`의 `c_lookDistance`·`c_fullLookDistance`다.
- **캐릭터 레이어:** 캐릭터 컨트롤러는 `c_characterLayer`(`CharacterDemo.h`)에 있고, 여우 발의 레이 마스크에서 빠진다.
- **조작:** `K`로 IK를 켜고 끈다. 위쪽 상태 줄에 `IK 켬/끔`이 나온다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Plugins\Animation\InverseKinematics.h/.cpp` | 제약 컴포넌트와 풀이 | `AnimationTests`(`TestTwoBoneIK`, `TestTwoBoneDegenerate`, `TestChainIK`, `TestLookAtIK`, `TestFootPlacement`, `TestFootSmoothing`, `TestIKOverClip`, `TestIKScale`, `TestIKErrors`, `TestIKLevelRoundTrip`) |
| `Plugins\Animation\KeyframeAnimation.cpp`, `AnimationModule.h` | 푸는 순서, 켜고 끄기 | `AnimationTests` |
| `Math\Quaternion.h` | `RotationBetween`, `ToQuaternion` | `MathTests`(`TestRotationBetween`, `TestToQuaternion`) |
| `FootPlacement` 상태 | 슬롯 저장 | `SaveTests`(`TestFootPlacementState`) |
| `TechDemo\HillDemo.*`, `UIDemo.cpp` | 데모, `K` 키 | — |
