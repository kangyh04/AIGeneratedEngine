# 애니메이션 (사용법)

키프레임 애니메이션이다. 클립(키프레임 트랙 묶음)을 `Animator`가 재생하고, 컨트롤러(상태 머신·블렌드 트리·레이어)가 있으면 매개변수로 상태를 바꾼다. Transform, 리플렉션 속성, 스프라이트 프레임, 스켈레탈 뼈를 같은 클립 형식으로 움직이고, 클립 이벤트를 컴포넌트에 보낸다.

엔진 내부 구조는 [internals/animation.md](../internals/animation.md)에 있다.

## 쓰는 법

### 플러그인

애니메이션은 플러그인이다. 게임이 `Animation::c_plugin`(`Plugins\Animation\AnimationPlugin.h`)을 넘기고 `AnimationPlugin.vcxproj`를 참조·`/WHOLEARCHIVE`로 링크한다([usage/game-project.md](game-project.md)). 플러그인이 트랙 종류 `sprite`를 등록하고 애니메이션 모듈을 넣는다.

### Animator

`Animation::Animator`를 움직일 게임오브젝트(트랙 대상의 기준)에 붙인다.

| 속성 | 뜻 |
|---|---|
| `speed` | 재생 속도 배율. 음수면 거꾸로 |
| `controller` | 컨트롤러 에셋 경로. 비면 클립을 직접 재생한다 |

컨트롤러가 없으면 클립을 직접 재생한다. 재생·컨트롤러 함수는 애니메이션 모듈을 쓰므로 컴포넌트의 `Start`·`Update` 같은 곳에서 부른다. `Game::createScene`은 플러그인 모듈보다 먼저 불려서, 거기서 부르면 모듈이 없다는 `std::logic_error`가 난다. 장면 함수에서는 `controller`만 정한다(`Start`에서 읽고 기본 상태를 재생한다).

```cpp
// 컴포넌트 안에서
Animation::Animator* animator = GetGameObject().GetComponent<Animation::Animator>();
animator->Play("Animations/Hop.json");				// 처음부터
animator->CrossFade("Animations/Sway.json", 0.2f);	// 0.2초 동안 섞어 바꾼다
float t = animator->GetTime();						// 초
```

컨트롤러가 있으면 매개변수와 상태로 재생한다.

```cpp
animator->controller = "Animations/DemoController.json";
animator->SetFloat("speed", 0.5f);
animator->SetTrigger("hop");
animator->CrossFadeState("Hop", 0.1f, 0);			// 상태, 초, 레이어 번호
animator->SetLayerWeight(1, 0.5f);				// 레이어 1 "Shake"
std::string_view state = animator->GetStateName(0);
float normalized = animator->GetNormalizedTime(0);
```

- 매개변수: `SetBool`·`SetInteger`·`SetFloat`·`SetTrigger`·`ResetTrigger`와 `Get*`. 없는 이름·다른 타입·없는 레이어나 상태는 `std::invalid_argument`다. trigger는 그것을 시험하는 전이를 타거나 `ResetTrigger`할 때까지 켜져 있다.
- 모드에 맞지 않는 호출(컨트롤러가 있는데 `Play`, 없는데 `SetFloat` 등)은 `std::logic_error`다.
- 컨트롤러는 `Start`나 그 전 첫 컨트롤러 호출 때 읽고, 그 뒤 `controller`를 바꿔도 다시 읽지 않는다.
- Level 파일에는 `speed`·`controller`만 쓴다. 재생 상태와 매개변수 값은 게임 세이브에만 담긴다([save-load.md](save-load.md)).

### 클립 파일

엔진 자체 JSON(`CustomEngine.AnimationClip`)이다. 형식의 정본은 `Plugins\Animation\Clip.cpp` 머리 주석, 트랙 종류별 멤버는 `Plugins\Animation\Tracks.h`다.

```json
{
  "format": "CustomEngine.AnimationClip", "version": 1,
  "length": 0.8, "loop": false,
  "tracks": [
    { "kind": "transform", "target": "Body", "channel": "position", "interpolation": "linear",
      "times": [0, 0.4, 0.8], "values": [[0, 0, 0], [0, 0.1, 0], [0, 0, 0]] },
    { "kind": "event", "events": [ { "time": 0.4, "name": "pulse", "float": 0.16 } ] }
  ]
}
```

| 트랙 종류 | 움직이는 것 |
|---|---|
| `transform` | 로컬 위치·회전·크기(`channel`) |
| `property` | 리플렉션 속성. 컴포넌트 타입과 선언 클래스로 부모·자식의 같은 이름 속성을 구분한다 |
| `event` | 이벤트(시각, 이름, 인자) |
| `sprite` | `Sprite` 컴포넌트의 프레임 이름(step 키). 애니메이션 플러그인이 등록한다([usage/sprites.md](sprites.md)) |
| `skeleton` | 스키닝 메시의 뼈. 빌드 때 glTF에서 변환한 이진 뼈대 클립(`.clip`)에 들어 있다([usage/meshes.md](meshes.md)) |

- **대상 경로:** Animator 게임오브젝트 기준의 자식 이름 경로다. `""`는 자기, `"Arm/Hand"`는 자손이고, 이름이 겹치면 첫 자식이다. 대상이 없으면 그 트랙만 건너뛴다.
- **곡선:** glTF 2.0(§3.11, 부록 C)의 `step`·`linear`·`cubicspline`이다. 키 시각은 0 이상이고 순증가하며, 끝 밖에서는 끝 값을 유지한다. bool·정수 속성은 step만 쓴다. 문자열·포인터 속성은 트랙이 없다.
- **에셋 경로:** 에셋 루트 아래 `/`로 구분한 상대 경로다(규칙은 `Scene\AssetPath.h`). 모듈은 경로마다 한 번 읽어 공유한다.
- **새 트랙 종류:** 게임이 `Animation::RegisterTrackKind(이름, 읽기 함수)`로 더한다. 앱을 만들기 전에 이름마다 한 번 부른다(게임 플러그인의 `registerGlobals`가 알맞은 자리). 같은 이름을 두 번 등록하면 `std::logic_error`다.

### 컨트롤러 파일

엔진 자체 JSON(`CustomEngine.AnimatorController`)이다. 형식의 정본은 `Plugins\Animation\Controller.cpp` 머리 주석이다.

```json
{
  "format": "CustomEngine.AnimatorController", "version": 1,
  "parameters": [ { "name": "speed", "type": "float", "value": 0 }, { "name": "hop", "type": "trigger", "value": false } ],
  "layers": [ {
    "name": "Base", "blending": "override", "weight": 1, "mask": [], "defaultState": "Patrol",
    "states": [
      { "name": "Patrol",
        "blendTree": { "type": "1d", "parameter": "speed", "children": [
          { "clip": "Animations/Sway.json", "threshold": 0 }, { "clip": "Animations/SwayWide.json", "threshold": 1 } ] },
        "transitions": [ { "to": "Hop", "duration": 0.15, "conditions": [ { "parameter": "hop", "mode": "set" } ] } ] },
      { "name": "Hop", "clip": "Animations/Hop.json", "transitions": [] }
    ],
    "anyStateTransitions": []
  } ]
}
```

- **매개변수:** `bool`·`int`·`float`·`trigger`와 초기값.
- **조건 모드:** bool은 `true`·`false`, trigger는 `set`. int·float는 `greater`·`less`(threshold 필요), int는 `equals`·`notEquals`도 된다.
- **전이:** `to`, `duration`(초), 종료 시각 `exitTime`(정규화 시간, 생략하면 없음), `conditions`. 종료 시각이 없으면 조건이 하나 이상 있어야 한다. Any State 전이는 `canTransitionToSelf`도 받는다.
- **멤버:** 상태의 `speed`는 생략하면 1이다. 모르는 이름의 멤버는 무시한다.
- **불러올 때 검사:** 모든 이름 참조를 검사하고, 틀리면 위치를 담은 예외로 거부한다.

### 이벤트 받기

인터페이스 `Animation::AnimationEventListener`를 Animator 게임오브젝트의 컴포넌트가 함께 상속한다.

```cpp
CLASS()
class FootstepSound : public Scene::Component, public Animation::AnimationEventListener
{
	GENERATED_BODY()
public:
	void OnAnimationEvent(const Animation::AnimationEvent& event) override;	// event.key(시각·이름·인자), clipPath, weight, layer, state
};
```

## 재생 규칙

- **섞기:** 대상마다 그 대상을 다루는 클립끼리 가중치를 다시 정규화하고, 아무도 다루지 않는 대상은 쓰지 않는다(기본값으로 되돌리지 않는다). float·벡터는 가중 평균, 쿼터니언은 반구를 맞춘 가중 nlerp, bool·정수·문자열은 가중치가 가장 큰 값(같으면 먼저 재생한 클립)이다.
- **상태 머신:**
  - 레이어마다 프레임 시작에 Any State 전이를 먼저, 그다음 현재 상태의 전이를 데이터 순서로 보고, 처음 통과한 하나(조건 전부와 종료 시각)를 고른다.
  - 고른 전이의 trigger는 꺼진다. 전환 중에는 전이를 평가하지 않는다.
  - 들어가는 상태는 정규화 시간 0에서 시작하고, 정규화 시간은 계속 늘어난다. 반복 상태는 바퀴 수만큼 늘고, 반복하지 않는 상태는 끝 자세를 유지한 채 1을 넘어서도 늘며, 거꾸로 재생하면 0 아래로 내려간다(Unity와 같다). 종료 시각은 이 값으로 잰다.
- **블렌드 트리:**
  - 1D는 임계값이 순증가하고, 양 끝 밖에서는 끝 자식만 쓰며, 이웃 둘을 선형으로 섞는다.
  - 2D는 freeform cartesian(gradient band interpolation, Johansen 2009 §6.3)이다.
  - 자식은 정규화 시간을 공유하고, 상태 길이는 자식 길이의 가중 평균이다. 중첩하지 않는다.
  - 자식 수 상한은 `c_maxBlendChildren`(`Plugins\Animation\Controller.h`)이다.
- **레이어:**
  - 아래부터 차례로 합친다. 첫 레이어의 가중치는 무시하고 1로 쓴다(Unity와 같다).
  - override는 레이어가 다루는 대상만 바꾼다. 아래 레이어도 다루는 대상은 가중치로 보간하고(bool·정수·문자열은 0.5 이상이면 레이어 값), 아래가 다루지 않는 대상은 레이어 값을 쓴다.
  - additive는 클립마다 첫 키 값과의 차이를 가중치만큼 더한다. 회전 차이는 대상의 로컬 축에서 적용하고, bool·정수·문자열은 쓰지 않는다.
  - 마스크는 대상 경로 목록이다. 경로마다 그 대상과 자손을 남기고, 빈 목록이면 전부 남긴다. 값만 거르고 이벤트는 거르지 않는다.
- **이벤트:**
  - 자세를 쓴 뒤 보낸다. 앞으로 재생하면 프레임 구간 (t0, t1], 거꾸로면 [t1, t0)의 키가 발생하고, 재생을 시작한 첫 프레임은 t0도 포함한다.
  - 반복 클립은 끝을 넘을 때마다 끝과 시작의 키가 모두 발생하고(프레임당 바퀴 수 상한 `c_maxLapsPerFrame`), 반복하지 않는 클립의 끝 키는 한 번 발생한다.
  - 크로스페이드·레이어·블렌드 트리로 섞이는 클립도 모두 보낸다. 받는 쪽은 그 클립의 가중치(레이어 안 가중치 × 레이어 가중치)와 레이어·상태 이름을 받는다.
  - 순서와 받을 수 있는 조건의 정본은 `Plugins\Animation\AnimationEventListener.h`다.

## 한도와 함정

- **시간이 흐르는 조건:** World가 그 Animator를 갱신할 때만 흐른다(비활성이면 멈춘다).
- **크로스페이드:** 레이어마다 `c_maxCrossFadeClips`개까지 재생하고, 넘으면 가중치가 가장 작은 것이 멈춘다.
- **전이 중단:** 전환·크로스페이드 중에는 레이어의 전이가 끼어들지 않는다(`KeyframeAnimation.cpp`의 `shortcut:`).
- **클립 파일:** 사람과 도구가 쓰고 엔진은 신뢰하지 않는 입력으로 읽는다. 오류는 출처(`Clip file <경로>`)와 데이터 안의 위치를 담은 `std::runtime_error`다.

## 프레임 시점

`Animate`(`DuringPhysics` 틱 그룹 뒤)에서 시작 순서대로 Animator를 재생한다. 순서는 다음과 같다.

1. 스키닝 렌더러를 바인드 자세로 되돌린다. 재생하는 클립이 없어도 한다.
2. 전이를 고른다.
3. 시간을 옮긴다.
4. 자세를 쓴다.
5. Animator 게임오브젝트의 IK 제약을 푼다([usage/ik.md](ik.md)).
6. 이벤트를 보낸다.

같은 지점의 다른 모듈보다 앞이다(TechDemo에서는 애니메이션 → 파티클 → 오디오).

## 데모

- `TechDemo\AnimationDemo.cpp`가 만든다. 클립과 컨트롤러는 `Assets\Animations\`에 있다.
- Fox는 `FoxController.json`이 1D 블렌드 트리로 Survey·Walk·Run을 섞는다. 두 번째 레이어가 이벤트만 있는 클립(`Fox*Steps.json`)으로 발소리를 보낸다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Plugins\Animation\` | 클립·트랙·컨트롤러·Animator·모듈·스프라이트 트랙·플러그인 서술자 | `AnimationTests` |
| `Animation\`(엔진) | 키·곡선(`Keys.h`, `Curve.h`), 이진 뼈대 클립 파일(`SkeletonClipFile`), JSON 읽기 보조(`JsonNode`) | `AnimationTests`, `MeshTests` |
