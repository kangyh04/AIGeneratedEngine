# 프리팹 (사용법)

게임오브젝트 하나와 그 자손을 JSON 파일로 저장해 두고, 실행 중에 복사본(인스턴스)을 만들거나 Level 파일에서 경로로 배치한다. 프리팹 파일을 고치면 그것을 배치한 모든 Level에 다음 불러오기부터 반영된다.

## 쓰는 법

### 실행 중에 만들기: `Scene::PrefabModule`

컴포넌트는 World의 프리팹 모듈로 인스턴스를 만든다. 모듈이 에셋 루트를 가지므로 컴포넌트는 기본 생성자를 유지하고, 그 컴포넌트가 붙은 Level도 저장·불러오기가 된다.

```cpp
Scene::Level& level = GetGameObject().GetLevel();
Scene::GameObject& box = level.GetWorld().GetModule<Scene::PrefabModule>().Instantiate(level, "Prefabs/FallingBox.json", nullptr);
box.name = "Falling box 1";
box.transform.position = { -1.3f, 0.5f, 0.2f };
```

| 인자 | 뜻 |
|---|---|
| `level` | 인스턴스를 넣을 Level. 모듈과 같은 World의 Level이어야 한다(Debug에서 assert) |
| `prefab` | 프리팹 파일의 에셋 경로(`Scene\AssetPath.h`의 규칙) |
| `parent` | 루트를 붙일 Transform. `nullptr`이면 루트로 둔다. 같은 Level이어야 한다(`Transform::SetParent`와 같음) |

- 반환값은 인스턴스의 루트다. 프리팹이 준 Transform·이름을 가지고 있으니 호출자가 바로 바꾼다.
- 프리팹 안의 포인터 속성은 그 인스턴스 안의 객체로 다시 이어진다. 같은 프리팹을 두 번 만들면 서로 독립이다.
- 앱은 실행 파일 폴더의 `Assets\`를 에셋 루트로 모듈을 만든다(`App.cpp`, `Scene::CreatePrefabModule`, 게임의 `createScene`보다 먼저). 모듈이 없는 World에서 `GetModule`은 예외를 던진다.
- 에셋 루트를 직접 넘기는 `Scene::LevelFile::Instantiate(level, assetRoot, prefab, parent)`도 있다. 모듈은 이것에 에셋 루트를 붙여 넘긴다.

### 프리팹 저장

```cpp
Scene::LevelFile::SavePrefabFile(root, path);            // 파일
std::vector<std::byte> data = Scene::LevelFile::SavePrefab(root);  // UTF-8 JSON 바이트
```

`root`와 그 자손을 저장하고 `root`는 부모 없는 게임오브젝트가 된다. 저장 규칙(속성, NaN·무한 거부, 기본 생성자 없는 컴포넌트 거부)은 Level 저장과 같다.

### Level에서 배치하고 불러오기

Level 파일에 선택 멤버 `"prefabs"`를 둔다. Level 형식과 버전(`CustomEngine.Level`, 1)은 그대로다.

```json
"prefabs": [
  { "id": 0, "prefab": "Prefabs/Campfire.json", "parent": null,
    "properties": { "Scene::GameObject": { "name": "Campfire", "active": true } },
    "transform": { "properties": { "Scene::Transform": { "position": [-0.5, -0.51, 0.7], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } } } }
]
```

| 멤버 | 뜻 |
|---|---|
| `id` | Level의 게임오브젝트·Transform·컴포넌트 id와 같은 공간. 겹치면 안 된다 |
| `prefab` | 프리팹 파일의 에셋 경로 |
| `parent` | `null`, Level 객체의 id, 또는 다른 인스턴스 안의 게임오브젝트(아래 참조 형식) |
| `properties` | 인스턴스 루트 게임오브젝트의 속성(이름·활성) |
| `transform.properties` | 인스턴스 루트의 Transform(위치·회전·크기) |

- 배치에 적지 않은 속성은 프리팹 값을 쓴다. 배치마다 다르게 둘 수 있는 것은 루트의 Transform·부모·이름·활성뿐이다.
- 참조 형식: 숫자 id는 Level 객체를 가리킨다. `[배치 id, 프리팹 안 id]`는 그 인스턴스의 게임오브젝트·Transform·컴포넌트를 가리킨다. Level 컴포넌트의 포인터 속성, Level 게임오브젝트의 `parent`, 배치의 `parent`에 쓸 수 있다. 배치 id만 쓰면 오류다.
- 배치가 있는 Level은 에셋 루트를 받는 오버로드로 읽는다: `LevelFile::Load(world, data, assetRoot)`, `LevelFile::LoadFile(world, path, assetRoot)`. 에셋 루트 없는 `Load`·`LoadFile`은 배치가 있으면 "the level places prefabs, which loading needs an asset root for"로 거부한다.
- `LevelFile::Save`·`SaveFile`은 인스턴스를 배치(경로 + 루트 값)로 쓴다. 인스턴스 안 객체를 가리키는 포인터와 부모는 `[배치 id, 프리팹 안 id]`로 쓴다. 배치가 없으면 `"prefabs"`를 쓰지 않는다.

### 프리팹 파일 형식

Level 파일과 같은 `gameObjects` 배열이고, 형식이 `"CustomEngine.Prefab"`, 버전이 1이다. 부모 없는 게임오브젝트(루트)가 정확히 하나여야 한다. 포인터는 프리팹 안만 가리킨다. 정본은 `Scene\LevelFile.cpp` 머리 주석이다.

```json
{
  "format": "CustomEngine.Prefab", "version": 1,
  "gameObjects": [
    { "id": 0, "parent": null,
      "properties": { "Scene::GameObject": { "name": "Campfire", "active": true } },
      "transform": { "id": 1, "properties": { "Scene::Transform": { "position": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } } },
      "components": [] },
    { "id": 2, "parent": 0,
      "properties": { "Scene::GameObject": { "name": "Flame", "active": true } },
      "transform": { "id": 3, "properties": { "Scene::Transform": { "position": [0, 0.01, 0] } } },
      "components": [ { "id": 4, "type": "Particles::ParticleSystem", "properties": { "Particles::ParticleSystem": { "effect": "Particles/Flame.json", "playOnStart": true } } } ] }
  ]
}
```

## 한도와 함정

- 인스턴스별 속성 덮어쓰기(루트의 Transform·부모·이름·활성 말고), 중첩 프리팹, 프리팹 변형은 없다.
- 실행 중 인스턴스 안에서 바꾼 것은 Level을 저장하면 남지 않는다: 속성 값, 더하거나 지운 컴포넌트, 파괴한 안쪽 게임오브젝트. 다시 읽으면 프리팹 그대로 나온다. 나중에 더한 컴포넌트나 파괴된 객체를 가리키는 포인터는 null로 저장된다.
- 실행 중 인스턴스 아래에 붙인 게임오브젝트는 Level 객체로 저장되고 부모는 `[배치 id, 프리팹 안 id]`가 된다.
- 루트가 파괴된 인스턴스는 저장되지 않고, 그 인스턴스를 가리키던 포인터는 null이 된다.
- 저장하려는 프리팹 계층 안에 다른 인스턴스가 있으면 `SavePrefab`이 거부한다("a prefab cannot hold prefab instances"). 프리팹 밖을 가리키는 포인터도 거부한다.
- Level이 `[배치 id, 프리팹 안 id]`로 가리키는 id가 프리팹에서 사라지면 그 Level을 읽지 못한다. `SavePrefab`은 저장할 때 id를 다시 매기므로 프리팹을 다시 저장하면 id가 바뀔 수 있다. Level이 가리키는 프리팹은 파일을 직접 고치는 편이 안전하다.
- 실행 중 인스턴스 안의 게임오브젝트를 인스턴스 밖으로 옮긴 뒤 Level을 저장하면, 다시 읽을 때 부모 순환("own ancestor")으로 거부될 수 있다.
- 파일은 호출마다 다시 읽는다(캐시 없음). 프레임마다 많이 만들면 파일 읽기 비용이 든다.
- 실패하면 `std::runtime_error`를 던진다. 메시지에 출처(`Prefab file <경로>`, `Level file <경로>`, `Level data`)와 위치(`prefabs[0]`, `gameObjects[1]` 등)가 있다. 실패한 `Instantiate`는 Level을, 실패한 `Load`는 World를 그대로 둔다.

## 프레임 시점

- `Instantiate`로 만든 게임오브젝트는 `Level::CreateGameObject`처럼 다음 프레임부터 `Start`·`Update`를 받는다. 컴포넌트의 `Update` 안에서 불러도 된다.
- 불러온 Level은 다음 프레임부터 돈다(Level 불러오기와 같다).

## 데모

- 모닥불: `Assets\Prefabs\Campfire.json`(불꽃·연기·불씨)을 `Assets\Levels\Campfire.json`이 두 곳에 배치하고, `TechDemo\ParticleDemo.cpp`가 그 Level을 읽는다.
- 떨어지는 상자: `TechDemo\PhysicsDemo.cpp`가 `Assets\Prefabs\FallingBox.json`(메시, 상자 콜라이더, 강체, 맞는 소리, 파편 파티클)을 네 번 만든다. '상자 다시 떨어뜨리기' 버튼은 있는 상자를 파괴하고 새로 만든다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Scene\LevelFile.h/.cpp` | 프리팹 저장, `Instantiate`, Level 배치 저장·불러오기 | `SceneTests` |
| `Scene\PrefabModule.h/.cpp` | 프리팹 모듈 | `SceneTests` |
| `Assets\Prefabs\Campfire.json`, `Assets\Levels\Campfire.json` | 모닥불 프리팹과 배치 | `ParticleTests` |
| `Assets\Prefabs\FallingBox.json` | 떨어지는 상자 | 앱 실행(시작할 때 만들지 못하면 앱이 오류로 끝난다). 데모 컴포넌트가 앱에만 있어 단위 시험이 없다 |
