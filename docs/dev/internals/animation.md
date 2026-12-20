# 애니메이션 (엔진 내부)

쓰는 법은 [usage/animation.md](../usage/animation.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 키·곡선 | 엔진 `Animation\Keys.h`, `Curve.*` | step·linear·cubicspline 곡선 값 계산, 곡선 JSON 읽기·쓰기. 파티클 효과도 쓴다 |
| 뼈대 클립 파일 | 엔진 `Animation\SkeletonClipFile.*` | 변환 도구가 쓰는 이진 뼈대 클립(`CECL`) 읽기·쓰기. 변환 도구와 플러그인이 함께 쓴다 |
| JSON 보조 | 엔진 `Animation\JsonNode.*` | 위치를 담은 오류를 내는 JSON 읽기. 스프라이트 시트·입력 액션·플러그인 파일 형식이 함께 쓴다 |
| 트랙 | `Plugins\Animation\Tracks.*`, `SpriteTrack.*` | 트랙 인터페이스(`Track`)와 종류 `transform`·`property`·`event`·`skeleton`·`sprite` |
| 클립 | `Clip.*` | 트랙 묶음, 종류 이름 → 읽기 함수 등록표, JSON·이진 읽기와 JSON 쓰기 |
| 컨트롤러 | `Controller.*` | 매개변수·레이어·상태·블렌드 트리·전이. 불러올 때 이름 참조를 모두 풀어 둔다 |
| 자세 | `Pose.*`, `Fade.h` | 한 프레임의 대상별 값 모으기·섞기·레이어 합치기, 크로스페이드 가중치 |
| 컴포넌트 | `Animator.*` | 속성과 재생 상태(클립 재생 또는 컨트롤러 재생). 모듈의 friend |
| 모듈 | `AnimationModule.h`, `KeyframeAnimation.cpp` | 에셋 캐시, 프레임 재생, IK 제약 부르기, 이벤트 보내기 |
| IK | `InverseKinematics.*` | IK 제약 컴포넌트([internals/ik.md](ik.md)) |

엔진은 이 플러그인을 모른다. 엔진에 남은 셋(키·곡선, 뼈대 클립 파일, JSON 보조)은 엔진의 스프라이트·메시 변환과 플러그인이 함께 쓰는 것이다.

## 에셋 캐시

모듈은 경로마다 클립·컨트롤러·뼈대를 한 번 읽어 모듈이 살아 있는 동안 공유한다(`LoadClip`·`LoadController`·`LoadSkeleton`). 경로는 `Scene::AssetFilePath`로 검사한다. 클립은 앞 4바이트가 `CECL`이면 이진, 아니면 JSON으로 읽는다. 이진 뼈대 클립의 트랙은 대상이 `""`인 `skeleton` 트랙이 된다.

## 프레임 재생

`Animate`가 시작 순서대로, World가 갱신할(`CanTick`) Animator마다 다음을 한다.

1. Animator와 그 아래 게임오브젝트의 `SkinnedMeshRenderer`마다 뼈대를 정하고(메시 경로가 바뀌면 다시 읽음), 자세를 바인드 자세로 되돌린다. 그래서 이번 프레임에 트랙이 다루지 않는 뼈는 바인드 자세다. 재생하는 것이 없는 Animator도 한다. IK 결과가 다음 프레임에 쌓이지 않게 하기 위해서다.
2. 컨트롤러가 있으면 레이어마다 전이를 고른다. Any State 전이를 먼저, 그다음 현재 상태의 전이를 데이터 순서로 본다.
3. 재생 중인 클립·상태의 시간을 옮기며 지난 구간(바퀴마다)을 모은다. 상태는 정규화 시간을 옮기고, 블렌드 트리 자식은 그 시간을 공유한다.
4. 클립마다 트랙이 대상(Transform 값, 리플렉션 속성, 스프라이트 프레임 문자열, 뼈)에 값을 가중치와 함께 `Pose`에 더한다. 레이어는 레이어마다 `Pose`를 섞은 뒤 아래 결과에 합친다(override·additive, 마스크). additive는 각 값에서 첫 키 값을 뺀 차이로 바꿔 더한다.
5. 섞은 값을 대상에 쓴다.
6. 모듈의 IK가 켜져 있으면(`SetInverseKinematics`) Animator 게임오브젝트의 IK 제약을 푼다([internals/ik.md](ik.md)).
7. 지난 구간의 이벤트를 시각순(같으면 트랙순)으로 모아, 리스너 목록을 먼저 떠 둔 뒤 하나씩 보낸다. 리스너가 이벤트 중에 게임오브젝트를 없애거나 컴포넌트를 더할 수 있어서 호출마다 받을 수 있는지(`CanTick`) 다시 본다.

- `c_minWeight`(`Pose.h`)보다 작은 가중치는 0으로 친다. 그 클립은 시간이 흐르지 않고 값과 이벤트를 내지 않는다. 쿼터니언 섞기에 필요한 정밀도를 서브노멀 가중치가 잃기 때문이다.
- 크로스페이드는 레이어마다 `c_maxCrossFadeClips`개까지 재생 목록에 둔다(`Fade.h`).
- 프레임 사이 목록은 메모리를 다시 쓰도록 모듈이 들고 있다. 프레임이 예외로 끝나도 다음 프레임에 남지 않게 먼저 비운다.
- 같은 World에 같은 프레임 시간을 주면 결과가 같다.

## 트랙 종류 등록

`RegisterTrackKind`는 프로세스 전역 표에 이름 → 읽기 함수를 넣는다. 클립 파일이 어느 World에서나 같은 뜻이고 모듈 없이도 읽혀야 해서 전역이다. 애니메이션 플러그인의 `registerGlobals`가 `sprite`를 등록하고, 나머지 기본 종류는 `Clip.cpp`가 처음부터 안다. 트랙은 만든 뒤 바뀌지 않으므로 클립을 공유할 수 있다.

## 스켈레탈

- 뼈는 게임오브젝트가 아니다. `SkinnedMeshRenderer`가 가진 뼈대(`Meshes::Skeleton`)에 이름으로 있다.
- `skeleton` 트랙은 대상 경로의 렌더러에서 뼈를 이름으로 찾는다. 렌더러·뼈대·뼈가 없으면 건너뛴다.
- 마스크는 렌더러가 붙은 게임오브젝트 경로로 거른다(뼈 단위 마스크는 없다).
- 그리기 쪽 관절 행렬은 [internals/meshes.md](meshes.md).

## 한계

- 매 프레임 Animator 아래 게임오브젝트를 훑어 렌더러를 찾는다(`KeyframeAnimation.cpp`의 `shortcut:`).
- 전환 중 전이가 끼어들지 않는다(`shortcut:`, Unity의 interruption source에 해당하는 기능이 없다).
