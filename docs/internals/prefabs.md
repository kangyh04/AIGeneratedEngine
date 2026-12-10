# 프리팹 (엔진 내부)

쓰는 법은 [usage/prefabs.md](../usage/prefabs.md). 파일 형식의 정본은 `Scene\LevelFile.cpp` 머리 주석이다.

## 나뉜 곳

| 위치 | 맡는 일 |
|---|---|
| `Scene\LevelFile` | Level과 프리팹의 읽기·쓰기. 읽기는 `LevelFile::Reader`, 쓰기는 `LevelFile::Writer`(둘 다 `LevelFile`의 중첩 클래스라 GameObject·Component·World의 private 멤버를 쓴다) |
| `Scene\PrefabModule` | 추상 클래스 `PrefabModule`과 `CreatePrefabModule(assetRoot)`. 구현은 에셋 루트를 붙여 `LevelFile::Instantiate`로 넘기기만 한다. 프레임 지점이 없다 |
| `GameObject` private | `m_prefabInstance`(속한 인스턴스, 인스턴스마다 하나인 `shared_ptr<const PrefabInstance>`), `m_prefabId`(프리팹 안 id). Level 객체면 null |
| `Component` private | `m_prefabId`(프리팹 안 id). 인스턴스가 만들어진 뒤 더한 컴포넌트는 값이 없다 |

`PrefabInstance`(`LevelFile.cpp`)는 프리팹 에셋 경로와 루트의 프리팹 안 id를 가진다. 인스턴스 정보는 리플렉션 속성이 아니라 Level에 일반 속성으로 저장되지 않는다. 전역 상태와 파싱 캐시는 없다.

## Instantiate

1. `AssetFilePath(assetRoot, prefab)`로 경로를 검사하고, JSON 크기 상한(`Json::c_maxTextBytes`) 안에서 파일을 읽는다.
2. `Reader::ReadPrefab`: 파싱, 형식·버전 검사, `PrefabInstance`를 만든다. 게임오브젝트를 Level의 `m_gameObjects` 끝에 붙이고 인스턴스 정보를 넣는다. 부모를 찾고(순환 검사), 루트가 하나인지 검사하고, 포인터를 이 프리팹의 id로만 잇는다.
3. 프리팹 안 부모를 정하고, 되돌리기를 끝낸 뒤 루트를 `parent` 아래에 붙인다.

- 되돌리기: 함수 안의 RAII 객체가 실패하면 덧붙인 게임오브젝트를 `m_gameObjects`에서 지운다. 아직 `Start`를 받지 않았으므로 `OnDestroy`도 부르지 않는다.
- 프레임 중 호출: `World`는 프레임 시작에 시작·갱신할 컴포넌트를 포인터 목록(`m_starting`, `m_ticking`)으로 떠 두므로, 프레임 중 `m_gameObjects`에 덧붙이거나 되돌리며 지워도 그 목록과 겹치지 않는다. 새 객체는 다음 프레임 목록에 들어간다.

## Level 불러오기

1. 파싱, 형식·버전 검사. World 밖에서 새 Level을 만든다.
2. Level의 `gameObjects`를 읽는다.
3. `ReadPlacements`: 배치마다 id 중복과 경로를 검사하고 프리팹 파일을 읽는다. 하위 Reader가 같은 Level에 `ReadPrefab`한다. 루트의 부모는 배치의 `parent` 참조로 미루고, 나머지 부모는 프리팹 안에서 정한다. 배치의 범위(프리팹 안 id → 객체)를 `[배치 id, 프리팹 안 id]` 해석용으로 남기고, 배치의 이름·활성·Transform을 루트에 적용한다.
4. 부모 참조(Level id와 `[p, i]`)를 풀고 순환을 검사한 뒤 부모를 정하고, Level 포인터를 잇는다.
5. 다 읽은 뒤에만 World에 넣는다. 실패하면 새 Level을 버리므로 World는 그대로다.

## Level 저장

1. Level 객체(인스턴스가 아닌 것)에 순서대로 id를 매긴다(게임오브젝트 → Transform → 컴포넌트). 인스턴스는 Level에 처음 나온 순서로 모은다.
2. 루트가 파괴되지 않은 인스턴스에 배치 id를 매긴다.
3. 인스턴스의 객체를 `[배치 id, m_prefabId]`로 이름 붙인다. 배치가 없거나, 파괴됐거나, `m_prefabId`가 없는 컴포넌트는 이름이 없어 null로 쓰인다.
4. `gameObjects`, 그다음 `prefabs`(id, 경로, 부모, 루트 게임오브젝트 속성, 루트 Transform 속성)를 쓴다.

- 부모는 지금 상태 그대로 쓴다. 인스턴스 밖으로 옮긴 안쪽 게임오브젝트는 다시 읽을 때 프리팹이 제자리에 두므로 순환이 될 수 있다(코드의 `shortcut:` 주석).

## 프리팹 저장

1. 루트(또는 조상)가 파괴됐으면 거부한다.
2. Level 순서로 루트와 자손을 고른다. 인스턴스에 속한 것이 있으면 거부한다(중첩 없음).
3. Level 저장과 같은 Writer로 번호를 매기고, 루트의 부모를 null로 쓴다. 고른 것 밖을 가리키는 포인터는 거부한다.

## 시험

- `SceneTests` "Prefabs" 절: 저장·Instantiate, 두 인스턴스의 독립과 포인터 재연결, 배치 왕복(루트 값, `[p, i]` 포인터·부모), 프리팹을 고친 뒤 다시 읽기, 실패 경로(형식, 루트 둘 이상, 밖을 가리키는 포인터, 중첩 인스턴스 저장, 없는 파일, 에셋 루트 없는 Load, 잘못된 `[p, i]`, 실패 뒤 World·Level 그대로), 다음 프레임 합류, 프리팹 모듈(성공·실패, 다른 World assert), 프리팹을 만드는 기본 생성자 컴포넌트가 붙은 Level의 저장·불러오기.
- `ParticleTests`: 모닥불 프리팹 Instantiate, 데모 Level의 두 배치와 그 파티클 시스템.
- 떨어지는 상자 프리팹은 데모 컴포넌트(`HitSound`, `DebrisBurst`)가 앱 프로젝트에만 있어 앱 실행으로 확인한다.
