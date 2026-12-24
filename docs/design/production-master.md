# 게임 제작 마스터 문서

게임 디자이너를 위한 문서다. Level과 프리팹을 배치하고, AI 행동 트리와 애니메이션 상태 머신을 짜고, 파티클 값을 정하고, 게임 규칙의 값을 데이터로 정하는 데 필요한 것을 한곳에 모았다. 세부 규칙은 각 절이 가리키는 기능 문서에 있다. 리소스 제작은 [art/README.md](../art/README.md), 빌드와 코드는 [dev/README.md](../dev/README.md)에 있다.

## 1. 게임을 이루는 것

| 개념 | 하는 일 |
|---|---|
| World | 게임이 돌아가는 단위. 올린 Level들의 게임오브젝트를 프레임마다 갱신하고 그린다 |
| Level | 게임오브젝트를 담은 장면 파일(JSON). World에 여러 Level을 올리고 내릴 수 있다 |
| 게임오브젝트 | 이름, 활성 여부, Transform, 컴포넌트 목록을 가진 물체. 부모-자식으로 묶는다 |
| 컴포넌트 | 게임오브젝트에 붙는 기능과 값. 보이는 것(메시·스프라이트), 움직임(물리·애니메이션·AI), 소리, UI, 게임 규칙이 모두 컴포넌트다. 하나씩 켜고 끌 수 있다(`enabled`) |
| Transform | 모든 게임오브젝트에 하나씩 있는 위치·회전·크기. 부모 기준 값이다 |
| 프리팹 | 게임오브젝트 하나와 그 자손을 저장한 파일. Level에 경로로 배치하거나 실행 중에 복사본을 만든다 |
| 모듈 | World마다 하나씩 있는 엔진 기능(입력, 그래픽스, 물리, 오디오, UI, 저장 등). 게임이 골라 켜는 것은 플러그인(AI, 애니메이션, 파티클, 네트워크)이다 |

- **좌표:** 오른손 좌표, +y가 위, 길이는 미터, 시간은 초다.
- **값의 이름:** 컴포넌트의 값(속성)은 개발자가 코드에 `PROPERTY()`로 선언한 것이다. Level·프리팹 파일에는 이 속성만 저장된다.
- **구조의 자세한 설명:** [dev/engine-architecture.md](../dev/engine-architecture.md).

## 2. 데이터로 하는 것과 코드로 하는 것

에디터와 스크립트 언어가 없다. 기획 데이터는 JSON 파일로 쓰고, 규칙의 동작은 C++ 컴포넌트가 한다. 개발자가 규칙 컴포넌트에 속성을 두면, 그 값은 기획자가 Level·프리팹에서 정한다.

| 하는 일 | 데이터(기획) | 코드(개발) |
|---|---|---|
| 장면 배치 | Level 파일: 게임오브젝트, 컴포넌트, 속성 값, 프리팹 배치 | 어떤 Level을 언제 불러올지(`Scene::LevelFile::LoadFile`) |
| 반복해서 쓰는 물체 | 프리팹 파일. 같은 메시가 수천 개면 대량 배치 컴포넌트(`Scene::MeshInstances`)의 배열 | 실행 중에 복사본 만들기(`Scene::PrefabModule::Instantiate`) |
| AI | 행동 트리 파일(내장 노드와 내비 잎의 조합), 순찰 경로(`AI::Waypoint`), 시야 값(`AI::Sight`) | 새 잎 종류, 내비 메시 설정 |
| 애니메이션 | 클립 파일, 컨트롤러 파일(상태 머신·블렌드 트리·레이어·매개변수) | 매개변수 바꾸기(`SetFloat`·`SetBool`·`SetInteger`·`SetTrigger`), 이벤트 받기 |
| 효과 | 파티클 효과 파일 | 재생 시점(`ParticleSystem::Play`·`Stop`). `playOnStart`를 켜면 시작할 때 재생한다 |
| 2D 그림 | 스프라이트 시트 파일, 프레임 애니메이션 클립 | — |
| 소리 | `Audio::AudioSource`의 클립·볼륨·반복·3D 여부. `playOnStart`를 켜면 시작할 때 재생한다 | 재생 시점(`Play`·`Stop`) |
| UI | `UI::ScreenRect`·`UI::Text`·`UI::Button`의 위치·글자·색 | 버튼을 눌렀을 때(`OnButtonClicked`) |
| 게임 규칙(점수, 문, 승패 등) | 규칙 컴포넌트의 속성 값 | 규칙 컴포넌트. 충돌·트리거(`OnCollisionEnter`·`OnTriggerEnter`), 입력, 애니메이션 이벤트를 받아 동작한다 |
| 조작 | 액션 파일: 액션(이동, 점프 등), 키·게임패드 매핑, 상황별 컨텍스트 | 어떤 컨텍스트를 언제 켤지(`AddContext`·`RemoveContext`), 액션을 받아 하는 일 |
| 저장 | — | 저장·불러오기 시점과 슬롯 이름(`Scene::SaveModule`) |

데모 게임의 규칙 컴포넌트(`CustomEngine\TechDemo\`의 `HitSound`, `DebrisBurst` 등)가 이 나눔의 예다. `Assets\Prefabs\FallingBox.json`은 메시·충돌체·강체·소리·파티클과 함께 이 두 컴포넌트를 붙인 프리팹이다.

## 3. Level 하나를 만드는 순서

1. 쓸 컴포넌트를 정한다. 엔진 컴포넌트는 5절에 있고, 규칙 컴포넌트는 개발자와 이름·속성을 정한다.
2. Level 파일을 쓴다(4절). 에디터가 없으므로 값은 손으로 쓰거나, 개발자가 코드로 장면을 만들어 `Scene::LevelFile::SaveFile`로 저장한 파일을 고친다. 같은 Level은 늘 같은 글자로 저장되어 변경 비교(diff)가 쉽다.
3. 게임 프로젝트(vcxproj)에 파일마다 `JsonSource` 항목을 더한다([art/resources.md](../art/resources.md)).
4. 게임 코드가 그 Level을 불러오게 한다.
5. 빌드하고 실행한다. JSON 에셋도 빌드가 출력 폴더로 옮기므로, 파일을 고친 뒤에는 다시 빌드한다. 파일이 틀리면 파일 경로·위치·이유를 담은 오류로 멈춘다(콘솔 로그와 오류 메시지 박스).

## 4. 데이터 파일

### 공통 규칙

- UTF-8 JSON이고, `format`·`version` 멤버로 파일 종류와 판을 밝힌다. 주석은 쓸 수 없다.
- 다른 파일은 에셋 경로로 가리킨다. 에셋 루트 기준 상대 경로이고 폴더 구분은 `/`다(예: `Particles/Flame.json`). 빌드가 바꾸는 리소스는 결과의 확장자로 가리킨다(`.mesh`, `.texture`).
- 파일은 신뢰하지 않는 입력으로 읽는다. 형식이 틀리면 파일 경로와 데이터 안의 위치를 담은 오류를 낸다.
- Release 빌드는 JSON 에셋을 같은 내용의 바이너리로 바꾼다. 고치는 것은 늘 JSON 원본이다([dev/internals/json.md](../dev/internals/json.md)).

### 종류

| 파일 | `format` | 하는 일 | 데모 예 | 자세히 |
|---|---|---|---|---|
| Level | `CustomEngine.Level` | 게임오브젝트·컴포넌트·속성, 프리팹 배치 | `Assets\Levels\Campfire.json`, `Meadow.json` | 아래 "Level과 프리팹의 모양", [dev/usage/prefabs.md](../dev/usage/prefabs.md) |
| 프리팹 | `CustomEngine.Prefab` | 루트 게임오브젝트 하나와 그 자손 | `Assets\Prefabs\Campfire.json`, `FallingBox.json` | [dev/usage/prefabs.md](../dev/usage/prefabs.md)의 "프리팹 파일 형식" |
| 행동 트리 | `CustomEngine.BehaviorTree` | 블랙보드 키와 노드 트리 | `Assets\AI\FoxTree.json`, `HillFoxTree.json` | [dev/usage/ai.md](../dev/usage/ai.md)의 "행동 트리" |
| 애니메이터 컨트롤러 | `CustomEngine.AnimatorController` | 매개변수, 레이어, 상태, 전이, 블렌드 트리 | `Assets\Animations\DemoController.json`, `FoxController.json`, `Assets\Sprites\SpriteDemoController.json` | [dev/usage/animation.md](../dev/usage/animation.md)의 "컨트롤러 파일" |
| 애니메이션 클립 | `CustomEngine.AnimationClip` | 위치·회전·크기, 컴포넌트 속성, 스프라이트 프레임의 키프레임과 이벤트 | `Assets\Animations\Hop.json`, `Assets\Sprites\Walk.json` | [dev/usage/animation.md](../dev/usage/animation.md)의 "클립 파일" |
| 파티클 효과 | `CustomEngine.ParticleEffect` | 방출 모양, 수명, 색·크기 곡선, 섞기, 충돌·깊이 페이드·그림자 | `Assets\Particles\Flame.json` 등 | [dev/usage/particles.md](../dev/usage/particles.md)의 "효과 파일" |
| 스프라이트 시트 | `CustomEngine.SpriteSheet` | 그림과 프레임(사각형·기준점) | `Assets\Sprites\WorldSprites.json` 등 | [dev/usage/sprites.md](../dev/usage/sprites.md)의 "시트 파일" |
| 입력 액션 | `CustomEngine.InputActions` | 액션과 트리거, 키 매핑, 매핑 컨텍스트. 게임마다 하나 | `Assets\Input\Actions.json` | [dev/usage/input.md](../dev/usage/input.md)의 "액션" |

스켈레탈 애니메이션 클립(`.clip`)은 빌드가 glTF에서 만들므로 손으로 쓰지 않는다. 컨트롤러는 그 클립도 경로로 가리킨다.

파일마다 다른 규칙이 있다. 예를 들어 Level·스프라이트 시트·컨트롤러는 모르는 멤버를 무시하지만, 파티클 효과는 모든 멤버를 적어야 하고 모르는 멤버를 거부한다. 각 "자세히" 문서를 본다.

### Level과 프리팹의 모양

형식의 정본은 `CustomEngine\Scene\LevelFile.cpp` 머리 주석이다. 아래는 모양을 보이는 예다.

```json
{
  "format": "CustomEngine.Level", "version": 1,
  "gameObjects": [
    { "id": 0, "parent": null,
      "properties": { "Scene::GameObject": { "name": "Crate", "active": true } },
      "transform": { "id": 1, "properties": { "Scene::Transform": { "position": [0, 2, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } } },
      "components": [
        { "id": 2, "type": "Scene::MeshRenderer", "properties": { "Scene::MeshRenderer": { "mesh": "" } } },
        { "id": 3, "type": "Physics::BoxCollider", "properties": { "Physics::BoxCollider": { "size": [1, 1, 1] } } },
        { "id": 4, "type": "Physics::Rigidbody", "properties": { "Physics::Rigidbody": { "mass": 1, "kinematic": false } } } ] }
  ],
  "prefabs": [
    { "id": 5, "prefab": "Prefabs/Campfire.json", "parent": null,
      "properties": { "Scene::GameObject": { "name": "Campfire", "active": true } },
      "transform": { "properties": { "Scene::Transform": { "position": [3, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } } } }
  ]
}
```

- **id:** 0부터의 정수다. 게임오브젝트, Transform, 컴포넌트, 프리팹 배치가 같은 번호 공간을 쓰고 서로 겹치면 안 된다.
- **부모:** `parent`는 부모 게임오브젝트의 id이거나 `null`(루트)이다.
- **컴포넌트 `type`:** 네임스페이스를 포함한 클래스 이름이다(5절). 없는 이름이면 읽기가 실패한다.
- **속성:** 속성을 선언한 클래스 이름 아래에 속성 이름을 키로 쓴다. 적지 않은 속성은 기본값이다. 모양이 맞지 않는 값(종류가 다름, 정수 자리의 소수)과 없는 이름은 건너뛰고, 로그에 파일과 위치를 적은 `skipped` 줄을 남긴다. 값을 고쳤는데 그대로면 이 줄을 먼저 본다.
- **값 모양:** bool·숫자·문자열은 그대로 쓴다. 벡터는 x부터의 숫자 배열이다. 회전은 쿼터니언 `[x, y, z, w]`이고, 회전 없음은 `[0, 0, 0, 1]`이다. 다른 객체를 가리키는 값은 그 객체의 id나 `null`이다. 배열 속성은 원소 모양의 배열이다.
- **프리팹 배치:** 배치마다 바꿀 수 있는 것은 루트의 Transform, 부모, 이름, 활성뿐이다. 나머지는 프리팹 파일의 값이다. 프리팹 안의 객체는 `[배치 id, 프리팹 안 id]`로 가리킨다.
- **같은 모양의 프리팹:** 프리팹 파일은 `"CustomEngine.Prefab"`이고 `prefabs` 멤버가 없으며, 부모 없는 게임오브젝트가 정확히 하나다.

## 5. 컴포넌트 목록

Level·프리팹의 `type`에 쓰는 이름이다. 속성 이름과 뜻은 "문서"의 속성 표에 있고, 정본은 헤더의 `PROPERTY()` 선언이다.

**엔진(늘 있음)**

| `type` | 하는 일 | 문서 |
|---|---|---|
| `Scene::CameraComponent` | 화면을 그리는 카메라. 활성인 첫 카메라가 그린다 | [dev/engine-architecture.md](../dev/engine-architecture.md) §5 |
| `Scene::PostProcessComponent` | 카메라의 노출, 블룸, 주변 차폐, 피사계 심도, 색 보정, 비네트 | [dev/usage/post-processing.md](../dev/usage/post-processing.md) |
| `CustomEngine::FreeCameraController` | 입력으로 움직이는 자유 카메라 | [dev/usage/input.md](../dev/usage/input.md) |
| `Scene::MeshRenderer` | 메시를 그린다. 메시가 비면 큐브. 게임오브젝트마다 방출 색(스스로 빛나는 색)을 더하고 실행 중 바꿀 수 있다 | [dev/usage/meshes.md](../dev/usage/meshes.md) |
| `Scene::SkinnedMeshRenderer` | 스켈레탈 메시를 그린다. 그림자를 드리울지 고를 수 있다(`castShadows`) | [dev/usage/meshes.md](../dev/usage/meshes.md) |
| `Scene::MeshInstances` | 게임오브젝트 하나의 메시·충돌체를 많은 물체에 복제한다(풀, 자갈) | [dev/usage/instancing.md](../dev/usage/instancing.md) |
| `Scene::DirectionalLightComponent`, `PointLightComponent`, `SpotLightComponent` | 방향광·점광·스포트. 조명마다 그림자를 켤 수 있다 | [dev/usage/lighting.md](../dev/usage/lighting.md) |
| `Scene::EnvironmentComponent` | 하늘 배경과 주변광(HDRI에서 만든 환경) | [dev/usage/environment.md](../dev/usage/environment.md) |
| `Physics::Rigidbody` | 동적(중력·부딪힘으로 움직임)이나 키네마틱(코드·애니메이션이 옮김) 강체 | [dev/usage/physics.md](../dev/usage/physics.md) |
| `Physics::BoxCollider`, `SphereCollider` | 상자·구 충돌체. 트리거와 충돌 레이어를 정한다 | [dev/usage/physics.md](../dev/usage/physics.md) |
| `Physics::MeshCollider` | 메시 모양 충돌체. 볼록(동적 가능)과 삼각형(지형·건물) | [dev/usage/mesh-collider.md](../dev/usage/mesh-collider.md) |
| `Physics::CharacterController` | 코드가 움직이는 캡슐 캐릭터. 경사·계단 한도, 밀기, 발판 | [dev/usage/character-controller.md](../dev/usage/character-controller.md) |
| `Sprites::SpriteRenderer` | 월드에 놓는 스프라이트(빌보드, 컷아웃·반투명) | [dev/usage/sprites.md](../dev/usage/sprites.md) |
| `Sprites::ScreenSprite` | 화면 픽셀 위치의 스프라이트 | [dev/usage/sprites.md](../dev/usage/sprites.md) |
| `UI::ScreenRect` | UI의 화면 위치와 크기, 창 모서리·가운데 기준점 | [dev/usage/ui.md](../dev/usage/ui.md) |
| `UI::Text`, `UI::Button` | 글자, 마우스로 누르는 버튼 | [dev/usage/ui.md](../dev/usage/ui.md) |
| `Audio::AudioSource` | 소리를 낸다. 3D, 효과음·배경음 그룹, 스트리밍 | [dev/usage/audio.md](../dev/usage/audio.md) |
| `Audio::AudioListener` | 3D 소리를 듣는 위치. 활성인 것은 하나만 둔다 | [dev/usage/audio.md](../dev/usage/audio.md) |

**플러그인(게임이 켠 것만)**

| `type` | 하는 일 | 문서 |
|---|---|---|
| `Animation::Animator` | 클립이나 컨트롤러를 재생한다 | [dev/usage/animation.md](../dev/usage/animation.md) |
| `Animation::TwoBoneIK`, `ChainIK`, `LookAtIK`, `FootPlacement` | 팔·다리 끝 맞추기, 사슬, 바라보기, 발을 바닥에 맞추기 | [dev/usage/ik.md](../dev/usage/ik.md) |
| `AI::BehaviorTreeComponent` | 행동 트리 파일을 돌린다 | [dev/usage/ai.md](../dev/usage/ai.md) |
| `AI::NavAgent` | 내비 메시 위를 걷는다 | [dev/usage/ai.md](../dev/usage/ai.md) |
| `AI::NavExclusion` | 에이전트가 들어가지 않을 원. 게임 중에 켜고 끄면 코드가 내비 메시를 다시 만들어야 반영된다 | [dev/usage/ai.md](../dev/usage/ai.md) |
| `AI::Sight` | 대상을 시야각·거리·가림으로 본다 | [dev/usage/ai.md](../dev/usage/ai.md) |
| `AI::Waypoint` | 순찰 경로의 점. `next`로 다음 점을 잇는다 | [dev/usage/ai.md](../dev/usage/ai.md) |
| `Particles::ParticleSystem` | 파티클 효과를 재생한다 | [dev/usage/particles.md](../dev/usage/particles.md) |

## 6. 기능 목록

할 수 있는 것과 기획에서 걸리기 쉬운 한도다. 한도 값은 "문서"가 가리키는 상수가 정본이다.

| 기능 | 할 수 있는 것 | 한도·주의 | 문서 |
|---|---|---|---|
| 물리 | 상자·구·메시 충돌체, 동적·키네마틱 강체, 트리거, 충돌 레이어, 레이캐스트·쓸기, 빠른 물체의 연속 충돌 감지. 같은 입력이면 같은 결과 | 강체·충돌체는 루트 게임오브젝트에만, 게임오브젝트마다 충돌체 하나. 정적 충돌체끼리는 이벤트가 없다. 트리거는 빠른 물체가 지나칠 수 있다 | [dev/usage/physics.md](../dev/usage/physics.md) |
| 캐릭터 | 막히면 미끄러지고, 경사·계단을 오르고, 상자를 밀고, 움직이는 발판을 따라간다 | 캡슐은 늘 세워져 있다. 루트에만 붙이고 강체·다른 충돌체와 같이 둘 수 없다 | [dev/usage/character-controller.md](../dev/usage/character-controller.md) |
| 메시 충돌 | 지형·건물(삼각형), 굴러가는 바위(볼록) | 삼각형 방식은 정적·키네마틱에만. 큰 지형은 Level을 여는 시간이 늘어난다 | [dev/usage/mesh-collider.md](../dev/usage/mesh-collider.md) |
| 대량 배치 | 풀·자갈 수만 개를 게임오브젝트 몇 개로 | 물체의 충돌체는 정적이고, 충돌체가 있으면 물체 수는 시작할 때 정해진다. 스켈레탈 메시와 함께 쓸 수 없다 | [dev/usage/instancing.md](../dev/usage/instancing.md) |
| 공간 질의 | 위치로 게임오브젝트 찾기, 보이지 않는 물체 자동으로 빼고 그리기 | 같은 프레임에 옮긴 물체는 다음 프레임부터 질의에 반영된다 | [dev/usage/spatial.md](../dev/usage/spatial.md) |
| 애니메이션 | 클립 재생·크로스페이드, 상태 머신, 1D·2D 블렌드 트리, 레이어·마스크, 이벤트, 스프라이트 프레임, 스켈레탈 | 비활성 게임오브젝트의 애니메이션은 멈춘다. 전환 중에는 다른 전이가 끼어들지 않는다 | [dev/usage/animation.md](../dev/usage/animation.md) |
| IK | 손·발 끝 맞추기, 머리 돌리기, 경사에 발 맞추기 | 관절 한계가 없다(무릎이 반대로 꺾일 수 있다). 각도는 배율이 세 축 같을 때만 맞다 | [dev/usage/ik.md](../dev/usage/ik.md) |
| AI | 걷는 면(내비 메시) 자동 생성, 게임 중에 다시 만들기(들어가지 못할 원, 옮긴 벽), 길찾기, 행동 트리, 시야 | 움직이는 장애물을 피하지 않고, 에이전트끼리 피하지 않는다. 다시 만드는 프레임은 길어진다 | [dev/usage/ai.md](../dev/usage/ai.md) |
| 파티클 | GPU 입자, 방출 모양 4종, 곡선, 시트 애니메이션, 충돌, 깊이 페이드, 그림자 | 입자는 태어난 뒤 게임오브젝트를 따라가지 않는다. 최대 수를 넘으면 오래된 입자를 덮어쓴다. 조명을 받지 않는다 | [dev/usage/particles.md](../dev/usage/particles.md) |
| 스프라이트 | 월드 스프라이트(컷아웃·반투명·빌보드), 화면 스프라이트, 프레임 애니메이션 | 조명을 받지 않는다 | [dev/usage/sprites.md](../dev/usage/sprites.md) |
| 조명·그림자 | 방향광(캐스케이드 그림자), 점광, 스포트, PBR 재질 | 종류별 조명 수와 그림자 스포트 수의 상한을 게임이 정하고 실행 중에 바꿀 수 있다. 그림자를 드리우는 방향광·점광의 수는 고정이다. 그림자 해상도는 코드 상수다 | [dev/usage/lighting.md](../dev/usage/lighting.md) |
| 환경 | HDRI 하늘 배경과 주변광 | 한 번에 하나. 섞기, 바꿀 때의 보간, 반사 프로브는 없다 | [dev/usage/environment.md](../dev/usage/environment.md) |
| 후처리 | 노출·자동 노출, 블룸, 주변 차폐, 피사계 심도, 색 보정, 비네트 | 화면을 그리는 카메라의 게임오브젝트에 붙인다. 주변 차폐가 가장 비싸다 | [dev/usage/post-processing.md](../dev/usage/post-processing.md) |
| 안티앨리어싱 | MSAA(컷아웃 스프라이트 윤곽 포함) | 화면 스프라이트·UI에는 걸리지 않는다 | [dev/usage/antialiasing.md](../dev/usage/antialiasing.md) |
| 오디오 | 3D 소리(거리 감쇠·패닝·도플러), 효과음·배경음 그룹 볼륨·음소거, 긴 소리 스트리밍 | WAV·Ogg Vorbis만. 활성 리스너는 하나 | [dev/usage/audio.md](../dev/usage/audio.md) |
| UI | 글자(한글), 버튼, 창 모서리 기준 배치 | 9-slice, 잘라내기, 키보드·게임패드 포커스 이동, 텍스트 입력 칸, 레이아웃 컨테이너가 없다 | [dev/usage/ui.md](../dev/usage/ui.md) |
| 입력 | 키보드, 마우스, 게임패드 하나. 액션 매핑, 누르고 있기·짧게 누르기, 상황별 컨텍스트와 우선순위 | 실행 중 키 재설정, 텍스트 입력이 없다. 커서를 숨기고 고정하는 것은 마우스 오른쪽 버튼이나 코드(`SetCursorLocked`)로 한다 | [dev/usage/input.md](../dev/usage/input.md) |
| 프리팹 | Level에 경로로 배치, 실행 중 복사, 파일을 고치면 배치한 모든 Level에 반영 | 배치마다 루트의 Transform·부모·이름·활성만 바꿀 수 있다. 중첩 프리팹·프리팹 변형이 없다 | [dev/usage/prefabs.md](../dev/usage/prefabs.md) |
| 저장 | World 전체를 슬롯에 저장하고 그 순간부터 이어서 불러오기 | 저장·불러오기 프레임은 잠깐 멈춘다. 프리팹을 고쳐도 전에 저장한 슬롯의 인스턴스는 그대로다 | [dev/usage/save-load.md](../dev/usage/save-load.md) |
| 네트워크 | 없음(아무것에도 연결하지 않는 모듈만 있다) | — | [dev/usage/network.md](../dev/usage/network.md) |

## 7. 테크데모

데모 게임 `TechDemo.exe`는 위 기능을 한 장면에 모았다. 장면을 만드는 코드는 `CustomEngine\TechDemo\TechDemo.cpp`의 `CreateScene`이다.

| 자리 | 보이는 것 | 소스 |
|---|---|---|
| 처음 카메라가 내려다보는 곳 | 도는 큐브, 그 둘레의 물리(떨어지는 상자, 부딪히는 소리, 파편), 그 위의 애니메이션 | `PhysicsDemo.cpp`, `AnimationDemo.cpp` |
| 장면 곳곳 | 스프라이트(장면 둘레와 화면 위), 여우와 재질 구(메시), 여우의 순찰·추적(AI), 배경음과 지나가는 소리, 모닥불(파티클) | `SpriteDemo.cpp`, `MeshDemo.cpp`, `AIDemo.cpp`, `AudioDemo.cpp`, `ParticleDemo.cpp` |
| 카메라 뒤쪽 | 조작하는 캐릭터의 코스, 그 오른쪽 언덕(IK 여우), 그 뒤 풀밭(`I` 키로 켠다) | `CharacterDemo.cpp`, `HillDemo.cpp`, `MeadowDemo.cpp` |
| 멀리 | 물체가 많은 장면(`G` 키로 켠다, 컬링·물리 시간 확인) | `CullingDemo.cpp` |
| 화면 | 조작 안내, FPS 줄, 버튼, 저장 슬롯 목록 | `UIDemo.cpp`, `SaveDemo.cpp` |

조작은 화면 왼쪽 아래 안내가 정본이다(`TechDemo\UIDemo.cpp`의 `c_guide`).

| 입력 | 동작 |
|---|---|
| W A S D, E/Q, 마우스 오른쪽 버튼 + 움직이기, Shift | 카메라 이동, 위·아래, 둘러보기, 빠르게(게임패드도 된다) |
| C, Space(게임패드 A) | 캐릭터 조작 켜고 끄기, 뛰기. 캐릭터를 조작하는 동안에는 버튼 없이 마우스로 둘러본다 |
| Esc, 창 안 클릭 | 캐릭터를 조작하는 동안 커서 풀기, 다시 고정하기 |
| M, 오른쪽 위 버튼 | 배경음 끄기·켜기 |
| G | 물체 많은 장면을 켜고 둘러본 뒤 돌아온다 |
| I | 풀밭을 켜고 둘러본 뒤 돌아온다 |
| F5, F9, F6 | 새 슬롯에 저장, 마지막 슬롯 불러오기, 슬롯 목록 |
| P | 후처리 묶음 바꾸기 |
| L | 메시렛 컬링 켜고 끄기 |
| K | IK 켜고 끄기 |

## 8. 없는 것

기획할 때 기대하기 쉬운데 엔진에 없는 것이다.

- **에디터:** Level 편집기, 속성 편집 창, 미리보기가 없다. JSON을 고치고 빌드해서 실행으로 본다.
- **스크립트:** 스크립트 언어가 없다. 규칙의 동작은 C++ 컴포넌트다.
- **프리팹:** 배치별 속성 덮어쓰기(루트의 Transform·부모·이름·활성 말고), 중첩 프리팹, 프리팹 변형.
- **AI:** 움직이는 장애물 피하기, 군중 시뮬레이션, 내비 메시 부분 갱신.
- **UI·입력:** 9-slice, 스크롤·잘라내기, 포커스 이동, 텍스트 입력, 실행 중 키 재설정.
- **네트워크:** 연결하는 모듈.
- **그래픽:** 그래픽 백엔드는 D3D12다. Vulkan 백엔드는 없다.
