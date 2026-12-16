# IK (엔진 내부)

쓰는 법은 [usage/ik.md](../usage/ik.md)에 있다.

## 나뉜 곳

| 위치 | 하는 일 |
|---|---|
| `Plugins\Animation\InverseKinematics.h` | `IKConstraint` 인터페이스(리플렉션 없음, `Solve(dt)`)와 컴포넌트 넷 |
| `Plugins\Animation\InverseKinematics.cpp` | 뼈대 공간 자세(`SkeletonPose`), 두 뼈 풀이(`SolveTwoBone`), FABRIK(`SolveChain`), 컴포넌트별 `Solve` |
| `Plugins\Animation\KeyframeAnimation.cpp` | `AnimateOne`이 클립 뒤·이벤트 앞에 `SolveConstraints`를 부른다 |
| `Plugins\Animation\AnimationModule.h` | 켜고 끄는 값(`SetInverseKinematics`). World 스냅숏에 넣지 않는다 |
| `Math\Quaternion.h` | `RotationBetween`(두 방향 사이 가장 작은 회전), `ToQuaternion`(행렬의 회전) |

엔진은 IK를 모른다. 애니메이션 플러그인 안에 있고, 물리는 `FootPlacement`가 `Physics::PhysicsModule::Raycast`를 부를 때만 쓴다.

## 호출

`AnimateOne`(Animator 하나)은 다음 순서로 한다.

1. `SetSkeletons`로 바인드 자세를 쓴다. 재생하는 클립이 없어도 한다. IK는 자세를 덮어쓰므로, 되돌리지 않으면 지난 프레임의 결과 위에 다시 풀게 된다.
2. 컨트롤러나 클립을 재생한다.
3. 모듈 값이 켜져 있으면 `SolveConstraints`를 부른다.
4. 이벤트를 보낸다.

`SolveConstraints`는 Animator의 게임오브젝트 컴포넌트를 두 번 훑는다.

- **첫째:** 시작했고 `CanTick`인 `FootPlacement`를 찾는다. 둘이면 `std::logic_error`를 던진다.
- **둘째:** 그 `FootPlacement`를 먼저 풀고, 나머지 `IKConstraint`를 컴포넌트 순서대로 푼다(`dynamic_cast`). 엉덩이를 내린 자세를 목·머리가 받게 하기 위해서다.

## 뼈대 공간

제약은 부모 없는 뼈의 공간(뼈대 공간)에서 푼다. 월드와 오가는 행렬은 `rootParent × 게임오브젝트 월드 행렬`과 그 역행렬이다.

- **전역 위치:** `PoseMatrix(로컬) × 부모 전역`을 뿌리까지 재귀로 곱한다. 묻을 때마다 계산하고 캐시하지 않는다.
- **전역 회전:** 쿼터니언을 뿌리까지 곱한다. 행렬에서 뽑지 않는다.
- **로컬로 되돌리기:** `SetRotation`은 원하는 전역 회전 × 부모 전역 회전의 켤레를 로컬 회전으로 쓴다. `Move`는 오프셋을 부모 전역의 역행렬로 옮겨 로컬 이동에 더한다.
- **길이:** m를 뼈대 공간으로 바꿀 때 월드→뼈대 행렬의 x축 길이를 곱한다(`ToSkeletonLength`).
- **배율 가정:** 회전·방향과 길이 하나로 바꾸는 것은 모든 축 배율이 같을 때만 맞다. 검사하지 않는다(`shortcut:`). 다른 배율이 필요하면 전역 행렬을 들고 회전을 행렬에서 뽑게 바꾼다.

## 가중치

- 풀기 전에 바꿀 뼈의 로컬 자세를 저장한다(`Save`, 뼈마다 한 번).
- 푼 뒤 저장한 자세와 섞는다(`Blend`): 이동은 `Lerp`, 회전은 `Slerp`. `weight`가 1이면 섞지 않는다.
- 로컬 자세를 섞으므로 부모 뼈의 섞기가 자식의 월드 위치에 이어진다.

## 두 뼈

`SolveTwoBone(root, mid, tip, goal, hint, hintWeight)`:

1. **법선:** 뼈 길이 `upper`·`lower`를 잰다. 둘 중 하나가 다리 길이의 `c_degenerateFraction` 배 이하이면 아무것도 하지 않는다. 평면 법선은 `(root − mid) × (tip − mid)`다.
   - 곧은 다리는 법선이 없으므로 `(tip − root) × (hint − root)`를 쓴다.
   - 그것도 없으면 `Perpendicular(tip − root)`(가장 덜 나란한 좌표축과의 외적)를 쓴다.
2. **mid:** 목표 거리를 `[|upper − lower|, upper + lower]`로 자르고, 코사인 법칙으로 `mid`의 각을 정해 법선 둘레로 돌린다. 양 끝(완전히 편 각 π와 완전히 접은 각 0)은 정확한 각을 쓴다. 끝에서 `acos`는 기울기가 너무 커서, 코사인의 반올림 오차가 각에서 크게 커지기 때문이다.
3. **root:** 지금 끝 위치에서 목표 쪽으로 `RotationBetween`만큼 `root`를 돌린다. 목표가 `root`에 있으면 방향을 바꾸지 않는다.
4. **힌트:** 힌트가 있으면 `root`→`tip` 축 둘레로, `mid`의 수직 성분에서 힌트의 수직 성분까지의 각 × `hintWeight`만큼 `root`를 돌린다.

`FootPlacement`의 뼈 셋 다리는 힌트 없이 이 함수를 쓴다(자세의 평면 유지).

## FABRIK

`SolveChain(path, goal, maxIterations, tolerance)`는 Aristidou·Lasenby의 FABRIK이다.

- **준비:** 관절 위치와 뼈 길이·방향을 모은다. 길이가 합의 `c_degenerateFraction` 배 이하인 뼈가 있으면 아무것도 하지 않는다.
- **닿지 않음:** 뿌리→목표 거리가 길이 합 이상이면 그 직선으로 편다. 반복하지 않는다.
- **반복:** 끝이 `tolerance` 안이 되거나 `maxIterations`번 돌 때까지 다음을 한다.
  - 뒤로: 끝을 목표에 두고, 각 관절을 다음 관절 쪽 직선 위로 뼈 길이만큼 옮긴다.
  - 앞으로: 뿌리를 제자리에 두고, 각 관절을 앞 관절에서 뼈 길이만큼 옮긴다.
  - 두 관절이 한 점에 겹쳐 방향이 없으면 자세의 뼈 방향을 쓴다.
- **회전:** 뿌리부터 아래로, 관절마다 지금 뼈 방향에서 새 위치의 뼈 방향으로 `RotationBetween`만큼 돌린다. 아래 관절이 위의 회전을 먼저 따라간 뒤 돈다. 가장 작은 회전이라 자세의 비틀림이 남는다.
- **다리 반복 수:** `FootPlacement`의 긴 다리는 `c_legIterations`·`c_legTolerance`를 쓴다. 구부린 다리로 발을 크게 들면 허용 오차에 드는 데 `ChainIK` 기본 반복 수보다 많이 걸려서다(그 상수의 주석). 허용 오차에 들면 그 전에 멈춘다.
- **`ChainIK` 기본 반복 수:** 논문 §5.1의 평균(닿는 목표에 15.4번)에 맞췄다.

## 바라보기

`LookAtIK::Solve`:

1. **거리:** 목표가 뼈에서 `c_minLookDistance`보다 가까우면 아무것도 하지 않는다.
2. **조준:** 자세의 앞 방향 `aim`과 목표 방향 `toward`의 외적 `side`가 있으면 그 둘레로 돈다. 각이 `maxAngle`을 넘으면 `aim`을 `side` 둘레로 `maxAngle`만큼 돌린 방향을 `toward`로 삼는다. `side`가 없으면(바로 앞·뒤) 돌지 않는다.
3. **회전:** 조준 회전은 `회전 × RotationBetween(aim, toward)`다.
4. **비틀기:** 월드 +y를 뼈대 공간으로 옮겨 `toward`에 수직한 성분을 구한다. 돌린 위 방향에서 그 성분까지의 각만큼 `toward` 둘레로 더 돈다. 수직 성분이 없으면(바로 위·아래) 비틀지 않는다.

## 발 맞추기

`FootPlacement::Solve(dt)`:

1. **바닥 높이:** 게임오브젝트 원점의 월드 y를 바닥 높이로 삼는다.
2. **레이:** 다리마다 자세의 발 월드 위치 + `rayHeight`에서 바닥 높이 − `maxDrop`까지 아래로 `Raycast(…, layerMask)`를 쏜다.
   - 맞으면 높이는 `clamp(맞은 y − 바닥, −maxDrop, maxRaise)`, 법선은 맞은 면의 것이다.
   - 안 맞으면 높이 0, 법선 +y다.
3. **부드럽게:** `keep = exp(−dt / smoothTime)`(`smoothTime`이 0이면 0)으로 `값 = 새 값 + (옛 값 − 새 값) × keep`. 지수 감쇠라서 같은 시간을 몇 프레임으로 나눠도 같다. 이 단계는 `weight`가 0이어도 한다.
4. **엉덩이:** 가장 낮은 높이와 0 중 작은 것만큼 `hips`를 월드 y로 옮긴다(`Move`).
5. **다리:** 발의 목표는 엉덩이를 옮기기 전 발 위치 + 높이다. 뼈 셋이면 `SolveTwoBone`, 넷 이상이면 `SolveChain`으로 푼다.
6. **발 회전:**
   - 자세의 발 전역 회전을 저장해 둔다.
   - 월드 +y → 법선의 `RotationBetween` 각(`2·acos|w|`)이 `maxFootAngle`을 넘으면 비율로 줄인다.
   - 줄인 비율 × `footRotationWeight`만큼 `Slerp`한 기울기를 저장한 회전 뒤에 곱한다.
7. **섞기:** 엉덩이와 다리 뼈 전부를 `weight`로 섞는다.

**상태:** 다리마다 `{height, normal}`이고 `SaveState`가 `legs` 배열로 쓴다.

- `LoadState`는 새로 만든 컴포넌트에만 불리므로 빈 목록 뒤에 붙인다.
- 개수가 `feet`와 다르면 다음 `Solve`가 0과 +y로 다시 시작한다. 저장한 뒤 `feet`를 바꾼 슬롯이 그 경우다.

## 수학 함수

- **`RotationBetween(from, to)`:** 두 단위 방향의 가장 작은 회전 `normalize(from × to, 1 + from·to)`다.
  - 거의 반대(코사인 < `c_nearOppositeCosine`)이면 `1 + cos`과 외적이 너무 작아 축이 정확하지 않다. 그래서 `from`에 수직한 축 둘레로 반 바퀴 돌아 `−from`으로 간 뒤, 거기서 `to`까지 가장 작게 돈다.
  - 정확히 반대이면 그 반 바퀴만 돈다.
- **`ToQuaternion(matrix)`:** 앞 세 행을 정규화해 배율을 빼고, 대각합과 대각 원소 넷 가운데 가장 큰 항으로 나머지를 나눈다. 결과는 단위 쿼터니언이다.
- `MathTests`가 둘 다 배정밀도 기대값과 비교하고, `ToQuaternion`은 DirectXMath(`XMQuaternionRotationMatrix`)와도 비교한다.

## 한계

- **배율:** 모든 축 배율이 같아야 각도가 맞다(`shortcut:`, 위 "뼈대 공간").
- **비용:** 전역 행렬·회전을 캐시하지 않는다. 묻는 횟수 × 뼈 깊이만큼 곱한다.
- **관절 제한:** 관절 각 제한이 없다(FABRIK도 제약 없는 형태). Unity Animation Rigging의 Chain Rotation Weight, Maintain Target Offset, Multi-Aim의 축별 제한·여러 소스도 없다.
- **바닥:** `FootPlacement`는 다리마다 레이 하나라 발 크기를 보지 않는다. 바닥 높이는 게임오브젝트 원점이다.

## 참고

- FABRIK: Aristidou, Lasenby, "FABRIK: A fast, iterative solver for the Inverse Kinematics problem", Graphical Models 73(5), 2011, DOI 10.1016/j.gmod.2011.05.003. https://www.andreasaristidou.com/FABRIK.php
- 속성 구성: Unity Animation Rigging 1.3 — Two Bone IK, Chain IK, Multi-Aim(https://docs.unity3d.com/Packages/com.unity.animation.rigging@1.3/manual/constraints/TwoBoneIKConstraint.html, `ChainIKConstraint.html`, `MultiAimConstraint.html`).
