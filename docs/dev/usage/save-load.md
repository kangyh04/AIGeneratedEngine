# 저장과 불러오기 (사용법)

게임이 도는 World 전체를 이름 붙인 슬롯에 저장하고, 저장한 순간부터 그대로 이어서 불러온다.
- **담는 것:** 모든 Level의 게임오브젝트·컴포넌트와 실행 중 상태, 물리·AI·애니메이션·파티클(GPU 입자 포함)·오디오 모듈의 상태.
- **이어지는 정도:** 같은 실행 파일에서 같은 프레임 시간을 주면 물리·애니메이션·AI·파티클이 비트까지 같게 이어진다. 소리는 재생 위치만 되살린다.
- **슬롯:** `Saved Games\<게임 이름>\<슬롯>.json` 파일 하나다. 저장 시각, 게임이 준 설명, 화면 썸네일, World가 들어 있다. 확장자는 `.json`이지만 내용은 바이너리이고, 같은 값을 텍스트 JSON으로 적은 슬롯도 읽는다.

Level 파일(에디터·장면 데이터)과는 다르다. Level 파일은 `PROPERTY()`만 담고 사람이 고치는 파일이고, 슬롯은 실행 중 상태까지 담는 게임 세이브다.

엔진 내부 구조는 [internals/save-load.md](../internals/save-load.md)에 있다.

## 쓰는 법

### 저장하고 불러오기

앱이 `Scene::SaveModule`을 World에 넣어 둔다. 게임 컴포넌트는 요청만 한다.

```cpp
Scene::SaveModule& saves = GetGameObject().GetLevel().GetWorld().GetModule<Scene::SaveModule>();
saves.RequestSave("slot-1", "동굴 입구, 2시간 10분", "1.0.3");	// 슬롯 이름, 설명, 게임 버전
saves.RequestLoad("slot-1");
```

- 요청은 그 프레임의 끝에 처리된다. 한 번에 하나만 기다릴 수 있고, 기다리는 중에 또 요청하면 `std::logic_error`다.
- 결과는 다음 프레임부터 `GetLastResult()`로 본다(`request`, `slot`, `succeeded`, `error`). 파일을 못 쓰거나, 슬롯이 깨졌거나, World에 맞지 않는 것은 예외가 아니라 이 결과와 로그로 온다.
- 저장이 실패하면 슬롯 파일이, 불러오기가 실패하면 World가 전과 같다.
- **불러오면 World의 Level이 모두 바뀐다.** 요청한 컴포넌트도 없어진다. 결과를 보여 줄 컴포넌트는 "결과를 기다린다"는 값을 `STATE()`로 두면 불러온 World에서 이어받는다(`TechDemo\SaveDemo.h`의 `m_waiting`).
- 슬롯 이름은 ASCII 글자·숫자·`_`·`-`만 되고 Windows 장치 이름(`NUL` 등)은 안 된다. 길이 한도는 `Scene\SaveModule.h`의 `c_maxSlotNameLength`다. 규칙을 어기면 `std::invalid_argument`다. 게임 이름(`Game::windowTitle`)도 폴더 이름으로 쓰이므로 같은 규칙을 따른다.

### 슬롯 목록

```cpp
for (const Scene::SlotInfo& slot : saves.ListSlots())	// 이름순
{
	// slot.name, slot.savedAt(UTC), slot.summary, slot.gameVersion, slot.thumbnail(PNG), slot.error
}
saves.DeleteSlot("slot-1");	// 바로 지운다. 되돌릴 수 없다
```

- 읽을 수 없는 슬롯은 빠지지 않고 `error`에 이유가 담겨 나온다.
- 썸네일은 저장한 프레임의 화면(UI 포함)이다. 저장을 요청하기 전에 메뉴를 닫으면 메뉴가 찍히지 않는다. GPU 없이 돌거나, 그 프레임을 그리지 못했거나, 화면을 읽는 중에 디바이스를 잃으면 비어 있다.
- 썸네일을 화면에 그리려면 PNG를 풀어 실행 중 텍스처로 올린다([usage/sprites.md](sprites.md) "실행 중에 만든 텍스처").
- 목록은 슬롯마다 World 앞까지만 읽는다. 잘린 파일은 `error`로 나오지만, World 부분이 깨진 슬롯은 오류 없이 나오고 불러올 때 실패한다. 텍스트 JSON 슬롯은 통째로 읽으므로 느리다.
- 목록을 부를 때마다 슬롯 파일을 모두 연다. 매 프레임 부르지 않는다.

### 내 컴포넌트의 상태 담기

속성(`PROPERTY()`)은 따로 할 일이 없다. 실행하면서 바뀌는 멤버는 `STATE()`를 붙인다.

```cpp
CLASS()
class PatrolGuard : public Scene::Component
{
	GENERATED_BODY()
public:
	void Update(float deltaSeconds) override;

	PROPERTY() float speed = 1.0f;

private:
	STATE() float m_waitSeconds = 0.0f;
	STATE() Scene::GameObject* m_chased = nullptr;
};
```

- `STATE()`는 `PROPERTY()`와 같은 타입을 받고, 슬롯에만 담기며 Level·프리팹 파일에는 쓰지 않는다. 포인터는 World의 어느 Level에 있는 것이든 가리킬 수 있다.
- **빠뜨리면:** 불러온 뒤 그 멤버는 기본값이다. 불러온 컴포넌트는 이미 시작했으면 `Start`를 다시 받지 않으므로 `Start`에서 구한 값도 `STATE()`가 있어야 한다.
- 매 프레임 다시 구하는 값, 한 프레임만 쓰는 값은 붙이지 않는다.

목록처럼 `STATE()`로 못 담는 것은 `SaveState`·`LoadState`를 재정의한다(`Scene\Component.h`).

```cpp
void Inventory::SaveState(Json::Object& state, const Scene::StateWriter& writer) const
{
	Json::Array items;
	for (const Item* const item : m_items)
	{
		items.push_back(writer.Reference(item));	// 컴포넌트·게임오브젝트·Transform을 번호로
	}
	state.push_back({ "items", std::move(items) });
}

void Inventory::LoadState(const Json::Object& state, const Scene::StateReader& reader)
{
	const Json::Value* const items = Scene::StateReader::Find(state, "items");
	if (items == nullptr)
	{
		return;	// 이 상태가 생기기 전에 저장한 슬롯
	}
	for (const Json::Value& item : reader.Array(*items, "items"))
	{
		if (Item* const found = reader.Resolve<Item>(item, "items"))
		{
			m_items.push_back(found);
		}
	}
}
```

- `LoadState`는 모든 객체의 속성과 `STATE()`가 채워진 뒤, 컴포넌트가 World에 들어가기 전에 불린다. 다른 객체의 포인터를 받아 둘 수는 있지만 그 객체의 `LoadState`가 끝났다고 기대하지 않는다.
- 슬롯은 신뢰하지 않는 입력이다. 맞지 않는 값은 `reader`의 읽기 함수나 `reader.Fail`로 거절한다. 그러면 불러오기만 실패하고 World는 그대로다.

### 내 모듈의 상태 담기

다음 프레임의 결과에 영향을 주는 것을 가진 모듈은 `Module::SaveState`·`LoadState`를 재정의한다(`Scene\Module.h`).
- `LoadState`는 값을 읽고 검사만 하고, 실제로 넣는 일은 돌려주는 함수에 담는다. 그 함수는 Level이 바뀐 뒤에 불린다.
- 시작한 컴포넌트의 목록을 가진 모듈은 `StateReader::GetStartedList`로 저장된 순서 그대로 다시 만든다. 불러온 컴포넌트는 `Start`를 받지 않아 스스로 등록하지 않는다.

### 내 상태가 빠지지 않았는지 확인하기

```
MyGame.exe -savecheck=120,60
```

K 프레임 뒤 저장하고 M 프레임을 더 돈 World와, 불러와서 M 프레임을 돈 World를 비교한다. 같으면 종료 코드 0, 다르면 1이고 로그에 처음 다른 자리(게임오브젝트·컴포넌트·멤버)가 나온다.
- 빠진 상태가 M 프레임 안에 저절로 맞아지면 잡히지 않는다. K와 M을 바꿔 가며, 작은 M도 넣어 여러 번 돌린다.
- 검사 중에는 키보드·마우스·게임패드를 받지 않는다. 입력이 있어야 생기는 상태(점프 중, 메뉴 등)는 검사하지 못한다.
- 소리는 오디오 장치의 시계로 재생되어, 반복하지 않는 소리가 비교 시점 근처에서 끝나면 `modules.audio.sources[…].playing`이 다르다고 나올 수 있다. 그 자리만 다르면 `-audio=null`을 더해 다시 돌린다.

## 한도와 함정

- **슬롯 크기:** 슬롯 파일이 `Json\Json.h`의 `c_maxTextBytes`를 넘으면 저장이 실패한다. 입자가 아주 많은 파티클 효과가 크기를 키운다.
- **멈춤:** 저장하는 프레임은 GPU를 기다리고 파일을 다 쓸 때까지 끝나지 않는다. 불러오기와 목록 읽기도 그 프레임 안에서 끝난다. 장면이 크면 눈에 띄게 멈춘다.
- **저장하지 않는 것:** 입력 상태(켜진 매핑 컨텍스트는 저장한다), 누르고 있던 버튼, 실행 중 텍스처, 도플러용 속도 기록, 그래픽스 통계(`GetDrawStats`는 불러온 직후 한 프레임 동안 전 값이다).
- **게임을 고친 뒤:** 없어진 컴포넌트 타입과 멤버는 건너뛰고, 새 멤버는 기본값이다. 파티클 효과·행동 트리·애니메이션 컨트롤러 파일의 값이나 멤버 순서가 바뀌었으면 그 컴포넌트만 처음부터 다시 시작한다. 공백·줄바꿈만 고친 것과 빌드가 바이너리로 바꾼 것은 바뀐 것이 아니다. 게임 버전(`gameVersion`)은 엔진이 검사하지 않으므로, 막고 싶으면 게임이 `ListSlots`의 값을 비교한다.
- **물리 모듈을 바꿔 불러오기:** `-physics=null`로 저장한 슬롯은 물리 상태가 없어 기본 물리 모듈이 거절한다.
- **프리팹:** 슬롯은 프리팹 파일을 읽지 않고 인스턴스를 통째로 담는다. 프리팹을 고쳐도 전에 저장한 슬롯의 인스턴스는 그대로다.

## 프레임 시점

1. `Update` 중: `RequestSave`·`RequestLoad`.
2. `Render`: 저장이 기다리면 그린 화면을 읽어 썸네일로 줄인다.
3. `EndFrame`(모든 모듈의 `Render` 뒤): 저장 모듈이 저장하거나 불러온다.
4. 다음 프레임: 시작 전이던 컴포넌트만 `Start`를 받고 이어서 돈다.

## 데모

TechDemo에서 F5는 새 슬롯에 저장, F9는 마지막에 저장한 슬롯 불러오기, F6은 슬롯 목록(썸네일·불러오기·삭제)이다.

## 관련 소스와 시험

- `Scene\SaveModule.*`(슬롯), `Scene\WorldSnapshot.*`(World 스냅샷, `StateWriter`·`StateReader`), `Scene\SaveCheck.*`(이어하기 검사), `TechDemo\SaveDemo.*`(데모).
- `SaveTests`, GPU 입자와 화면 읽기는 `RHID3D12Tests`.
