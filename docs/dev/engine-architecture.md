# 엔진 구조 설계

엔진은 컴포넌트 구조다. 게임오브젝트에 컴포넌트를 붙이는 방식은 Unity를, 그 위의 World·Level 개념은 Unreal을 따른다. 컴포넌트 속성은 처음부터 리플렉션으로 등록해서 장면 저장·불러오기와 나중의 에디터가 같은 정보를 쓴다.

그래픽 API 추상화는 [rhi-design.md](rhi-design.md), 수학 타입은 [math-design.md](math-design.md)에 있다.

## 1. 개념

| 개념 | 가져온 곳 | 역할 |
|---|---|---|
| World | Unreal | 게임이 돌아가는 단위. 올린 Level들의 게임오브젝트를 갱신하고 그린다. 여러 World가 동시에 있을 수 있다(게임, 에디터 미리보기) |
| Level | Unreal | 게임오브젝트를 담는 장면 파일 단위(Unity의 Scene). 한 World에 여러 Level을 올리고 내릴 수 있다 |
| GameObject | Unity | 이름, 활성 여부, Transform, 컴포넌트 목록을 가진 객체. 상속하지 않는다 |
| Component | Unity | 게임오브젝트에 붙는 기능과 데이터. 게임 로직은 컴포넌트에 둔다 |
| Transform | Unity | 모든 게임오브젝트에 하나씩 있는 컴포넌트. 부모 기준 위치·회전·크기를 가지고, 게임오브젝트의 부모-자식 관계는 Transform끼리 맺는다 |
| Module | Unreal(World Subsystem) | World마다 하나씩 있는 엔진 기능(입력, 그래픽스, 물리·AI 등). 구현을 바꿔 끼울 수 있다 |

## 2. 게임오브젝트와 컴포넌트

```cpp
GameObject* player = level.CreateGameObject("Player");
player->transform.position = { 0.0f, 1.0f, 0.0f };
player->AddComponent<MeshRenderer>();
player->AddComponent<PlayerController>();

CLASS()
class PlayerController : public Component
{
    GENERATED_BODY()
public:
    void Start() override;
    void Update(float deltaSeconds) override;

private:
    PROPERTY() float moveSpeed = 1.5f;
};
```

- 컴포넌트는 `AddComponent<T>`로 붙이고 `GetComponent<T>`로 찾는다(부모 타입으로도 찾는다). 인터페이스(§4)로는 `GetComponent<T>`가 찾지 못하므로 `GetComponents()`를 `dynamic_cast`로 훑는다.
- 모든 컴포넌트에 `CLASS()`와 `GENERATED_BODY()`를 붙인다. 빠뜨리면 `AddComponent`가 컴파일 오류를 낸다.
- Level에 저장할 컴포넌트는 public 기본 생성자가 있어야 한다. 불러오기가 타입 이름으로 만들기 때문이다. 값은 생성자 인수가 아니라 속성으로 받고, 속성으로부터 구하는 상태는 `Start`에서 구한다(카메라 조작 컴포넌트는 회전에서 요·피치를 구한다).
- 게임오브젝트는 기능을 상속으로 늘리지 않는다. 다른 동작이 필요하면 컴포넌트를 만든다.
- 수명주기: `Start`(첫 `Update` 전에 한 번), `Update`(프레임마다), `OnDestroy`(없어지기 전에 한 번). 다른 단계는 쓰는 코드가 생길 때 넣는다.
  - 게임오브젝트나 그 조상 중 하나가 비활성이면 `Start`·`Update`를 받지 않는다.
  - 컴포넌트 하나만 끄려면 `enabled`를 false로 둔다. World와 모듈이 그 컴포넌트만 비활성 게임오브젝트에 있는 것처럼 다룬다(그리기·소리·충돌·조명 등에서도 빠진다). 다시 켜면 멈춘 데서 이어 가고, 한 번도 켜진 적이 없으면 켜진 뒤 `Start`를 받는다. `enabled`는 속성이라 Level·프리팹·세이브에 담기고, 파일에 없으면 켜진 것이다. 켜고 끌 때 불리는 함수는 없고, `GetComponent`는 끈 컴포넌트도 찾는다. 끄기가 듣지 않는 컴포넌트는 `Scene\Component.h`가 정본이다.
  - `OnDestroy`는 `Start`를 받은 컴포넌트만 받는다. Level을 내릴 때와 World가 없어질 때도 받는다.
  - 프레임 중에 만든 게임오브젝트·컴포넌트·올린 Level은 다음 프레임부터 `Start`·`Update`를 받는다.
- `Update`를 부르는 순서는 틱 그룹이 정한다(§3).
- 게임오브젝트는 Level이, 컴포넌트는 게임오브젝트가 소유한다.
- Transform은 게임오브젝트의 멤버(`transform`)이고 떼거나 없앨 수 없다. 부모를 바꿔도 부모 기준 값은 그대로다. 부모는 같은 Level 안에서만 고를 수 있다.
- 게임오브젝트와 컴포넌트는 서로를 포인터로 가리킨다.
- `Destroy`는 바로 없애지 않고 표시만 한다. 게임오브젝트와 컴포넌트(Transform 제외) 모두 된다. 게임오브젝트를 없애면 자식도 없어진다. 프레임 끝에 표시된 것의 `OnDestroy`를 부른 뒤 없앤다. 그래서 프레임 안에서는 포인터가 계속 유효하고, 갱신 중에 목록이 바뀌지 않는다.
- 없앤 객체를 가리키는 포인터는 엔진이 알아채지 못한다. 다른 객체를 가리키는 컴포넌트는 상대가 없어질 때 그 포인터를 지워야 한다(상대의 `OnDestroy`에서 알리는 등).

## 3. World와 Level

- World는 올린 Level들을 가지고 프레임마다 그 안의 게임오브젝트를 갱신하고 그린다.
- Level은 게임오브젝트의 묶음이고 JSON 텍스트 파일 하나로 저장·불러온다. 사람이 읽고 고치기 쉽게, 같은 Level은 늘 같은 글자로 쓰고 속성 하나를 한 줄에 쓴다. World에 Level을 올리면 그 게임오브젝트가 갱신·그리기에 참여하고, 내리면 빠진다.
- 앱은 창, 메시지 펌프, 프레임 타이머를 가진다. 입력·그래픽스·물리 같은 엔진 기능은 World의 모듈이다(아래 "모듈"). 앱 셸은 엔진 라이브러리에 있고, 게임 실행 파일은 장면 함수와 플러그인을 넘긴다([usage/game-project.md](usage/game-project.md)).
- Level 저장·불러오기는 `Scene::LevelFile`이 한다(UTF-8 JSON 텍스트를 담은 바이트 배열과 파일). JSON 읽기·쓰기는 `Json\`의 자체 구현이다(RFC 8259, 주석·중복 키 거부, 맨 앞 BOM 무시, 크기·중첩 깊이 상한은 `Json.h`가 정본). 같은 값을 담은 바이너리도 같은 함수로 읽으며, Release 빌드가 JSON 에셋을 그렇게 바꾼다([internals/json.md](internals/json.md)). 불러온 Level은 World에 새로 올라가고, 그 게임오브젝트는 다음 프레임부터 `Start`·`Update`를 받는다. 불러오다 실패하면 World는 그대로다. Level은 프리팹을 경로로 배치할 수 있다([usage/prefabs.md](usage/prefabs.md)).
- 게임 세이브는 Level 파일이 아니다. 실행 중 상태까지 담은 World 전체를 `Scene::SaveModule`이 슬롯에 저장하고 불러온다([usage/save-load.md](usage/save-load.md)).
- 그래픽스 모듈이 그래픽 디바이스를 다시 만들어도 World는 그대로다. 컴포넌트는 그래픽 자원을 갖지 않고, 메시의 GPU 자원은 렌더러가 갖는다.
- 한 프레임에 World는 모듈의 `BeginFrame`과 `BeginUpdate`, 기다리는 `Start`, 틱 그룹 순서의 `Update`(`PrePhysics`와 `DuringPhysics` 사이에 모듈의 `Simulate`, `DuringPhysics`와 `PostPhysics` 사이에 모듈의 `Animate`), 프레임 끝의 삭제, 모듈의 `EndUpdate`, `Render`, `EndFrame`을 차례로 부른다.

**틱 그룹.** Unreal의 틱 그룹처럼, 컴포넌트마다 속한 그룹이 있고 World는 그룹 순서대로 `Update`를 부른다.

| 그룹 | 쓰임 |
|---|---|
| `PrePhysics` | 물리보다 먼저 정해야 하는 것(입력에 따른 이동 의도 등) |
| `DuringPhysics` | 기본 그룹. 대부분의 게임 로직 |
| `PostPhysics` | 물리 결과를 보고 움직이는 것(따라가는 카메라 등) |
| `PostUpdateWork` | 모든 갱신이 끝난 뒤에 할 것 |

- 물리는 `PrePhysics` 그룹 뒤, `DuringPhysics` 그룹 앞에서 돈다(모듈의 `Simulate`). 그래서 `DuringPhysics`부터는 그 프레임의 물리 결과와 충돌 이벤트를 본다.
- 애니메이션은 `DuringPhysics` 그룹 뒤, `PostPhysics` 그룹 앞에서 돈다(모듈의 `Animate`). 그래서 기본 그룹에서 바꾼 재생 요청이 같은 프레임에 반영되고, `PostPhysics`부터는 그 프레임의 자세를 본다. 애니메이션이 옮긴 키네마틱 물체는 다음 물리 스텝에 따라간다.
- 컴포넌트의 그룹은 생성자에서 정하고 바뀌지 않는다.
- 같은 그룹 안의 순서는 정하지 않는다. 순서에 기대는 코드는 그룹을 나눠야 한다.
- 프레임 끝의 삭제(§2)는 마지막 그룹이 끝난 뒤에 한다.

**모듈.** Unreal의 World Subsystem처럼, 입력·그래픽스·물리 같은 엔진 기능은 World마다 하나씩 있는 모듈이다. AI도 모듈로 넣는다.

- World가 모듈을 소유한다. 앱이 `AddModule`로 넣고, `Update` 중에는 넣을 수 없다. 모듈은 넣은 반대 순서로, Level보다 나중에 없어진다. 그래서 World가 없어질 때 컴포넌트의 `OnDestroy`도 모듈을 쓸 수 있다.
- 컴포넌트는 `GetGameObject().GetLevel().GetWorld().GetModule<T>()`로 모듈을 찾고, 구현이 아니라 추상 클래스(`Input::InputModule` 등)로 쓴다. World에 없는 모듈을 찾으면 예외를 던진다.
- 프레임 지점: `BeginFrame`은 프레임 시간을 읽기 전이라 GPU를 기다릴 수 있다. `BeginUpdate`는 프레임 시간을 읽은 뒤, `Start`와 `Update` 전이다(입력 모듈이 게임패드를 읽고 그 프레임의 액션을 정한다). `EndUpdate`는 갱신과 삭제 뒤다(입력이 이번 프레임의 누름을 지운다). `Render`는 삭제 뒤라서 삭제된 객체를 그리지 않는다. `EndFrame`은 프레임이 끝난 뒤라 World를 통째로 바꿀 수 있다(저장 모듈이 저장하고 불러온다). `Simulate`는 `PrePhysics` 그룹 뒤에 프레임 시간을 받는다(UI 모듈이 클릭을 처리하고, AI 모듈이 행동 트리를 돌리고 에이전트를 옮기며, 물리 모듈이 고정 간격 스텝을 돈다). 같은 지점의 모듈은 넣은 순서로 불린다. `Animate`는 `DuringPhysics` 그룹 뒤에 프레임 시간을 받는다(애니메이션 모듈이 클립 시간을 옮기고 자세를 쓴 뒤 이벤트를 보낸다). 쓰는 모듈이 없는 지점은 만들지 않는다.
- 모듈은 자기 자원을 직접 가진다. 그래픽스 모듈이 디바이스·스왑체인·렌더러와 디바이스 재생성을, 입력 모듈이 입력 시스템을 가진다. 두 번째 World가 그릴 때 디바이스를 공유하는 방법과 입력 포커스는 그때 정한다.
- 플랫폼에 기대는 구현은 앱에(`Modules\`), 플랫폼과 무관한 구현은 자기 폴더(`Physics\`)에 두고 시험 프로젝트가 같은 소스를 컴파일한다. 구현마다 이름으로 고르는 생성 함수가 하나 있다. 창이 필요한 모듈은 앱 쪽 인터페이스 `AppModule`도 상속해 창 메시지와 정상 종료 때의 `Shutdown`을 받는다. `Scene\` 코어는 Win32를 모른다.
- 그래픽스 모듈은 명령줄 `-graphics=<이름>`, 물리 모듈은 `-physics=<이름>`, 물리의 넓은 단계는 `-broadphase=<이름>`, 오디오 모듈은 `-audio=<이름>`으로 고른다. 이름과 기본값은 `App.cpp`의 `c_graphicsModules`·`c_physicsModules`·`c_broadPhases`·`c_audioModules`가 정본이다. 모르는 이름이거나 같은 옵션이 두 번이면 오류를 보이고 끝내며, 다른 모듈로 바꿔 실행하지 않는다.
- UI 모듈, 프리팹 모듈, 공간 모듈, 저장 모듈은 구현이 하나라 명령줄로 고르지 않는다. 공간 모듈은 `EndUpdate`를 쓰는 다른 모듈보다 뒤에 들어가 그 뒤에 게임오브젝트 경계를 갱신한다([usage/spatial.md](usage/spatial.md)). 저장 모듈은 맨 마지막에 들어가 다른 모듈의 `EndFrame` 뒤에 저장하고 불러온다. 애니메이션·AI·네트워크·파티클 모듈은 플러그인이 만들고, 게임이 넘긴 플러그인 순서로 그래픽스 모듈 다음, 물리 모듈 앞에 들어간다([usage/game-project.md](usage/game-project.md)). 앱은 실행 파일 폴더의 `Assets\`를 에셋 루트로 준다. 게임의 `<게임>\Assets\` 파일은 빌드 때 하위 폴더째 `$(OutDir)Assets\`로 복사된다(VS의 Copy file 항목). vcxproj는 와일드카드를 쓰지 않으므로 에셋 파일마다 항목을 더한다.
- Null 그래픽스 모듈은 GPU 디바이스를 만들지 않고 아무것도 그리지 않는다. Null 물리 모듈은 아무것도 움직이지 않고 광선·쓸기·겹침에 아무것도 맞지 않으며 메시 콜라이더의 메시를 읽지 않는다. Null 오디오 모듈은 장치를 열지 않고 클립을 읽지도 재생하지도 않으며, 그룹 볼륨·음소거만 기억하고 소스·리스너 규칙을 검사하지 않는다. 네트워크 모듈(`Network::NetworkModule`)은 연산이 없고, Null 구현은 어디에도 연결하지 않는다. 연산과 실제 구현은 서버 쪽을 만들 때 gRPC로 만든다. D3D12와 Vulkan은 모듈이 아니라 RHI 그래픽스 모듈 안의 백엔드다([rhi-design.md](rhi-design.md) §1).
- 모듈은 정적 링크한다. DLL로 옮길 때는 생성 함수가 DLL의 내보내기 진입점이 되고, `Scene` 코어와 리플렉션 레지스트리를 공유 DLL로 옮기며, 모든 프로젝트가 공유 CRT(`/MD`)를 유지해야 한다.

**기능.** 모듈과 컴포넌트로 만든 기능(물리, 공간 분할, 애니메이션, 스프라이트, 메시, 조명, 환경, 오디오, UI, AI, 입력, 네트워크, 파티클, 프리팹, 저장 등)은 기능 문서에 있다. 목록은 [README.md](README.md)의 기능 문서 표다.

## 4. 리플렉션

Unreal의 UHT처럼 코드 생성기가 헤더를 읽어 등록 코드를 만든다. 생성기는 C++로 만든다.

- 리플렉션할 클래스에는 `CLASS()`와 `GENERATED_BODY()`, 속성에는 `PROPERTY()`를 붙인다. 실행 중 상태에는 `STATE()`를 붙인다. `STATE()`는 속성과 같은 타입을 받고, 게임 세이브에만 담기며 Level·프리팹 파일에는 쓰지 않는다([usage/save-load.md](usage/save-load.md)).
- 빌드 전에 생성기가 헤더를 읽어 타입 이름, 부모 타입, 속성(이름, 타입, 위치), 이름으로 객체를 만드는 함수를 담은 코드를 만든다.
- Level 저장·불러오기와 에디터의 속성 편집은 이 정보만 쓴다. 컴포넌트마다 저장 코드를 따로 쓰지 않는다.
- 저장할 때 다른 객체를 가리키는 포인터는 Level 안의 번호로 바꿔 쓰고, 불러올 때 다시 포인터로 잇는다.
- 속성은 선언한 클래스 이름 아래에 속성 이름을 키로 저장하고, 값은 타입에 맞는 JSON 모양(bool·숫자·문자열, 벡터·쿼터니언은 숫자 배열, 포인터는 id나 null, `std::vector` 속성은 원소 모양의 배열)으로 쓴다. 불러올 때 값의 모양이 속성 타입에 맞지 않으면(종류가 다름, 정수 범위 밖, 정수 자리에 소수) 그 속성을 건너뛴다. 그래서 컴포넌트에 속성을 더하거나 빼도 전에 저장한 Level을 읽을 수 있다(없어진 속성은 건너뛰고, 새 속성은 기본값). Level·프리팹에서 건너뛴 이름과 값은 로그에 파일·위치·이유를 한 줄씩 남긴다. 세이브는 게임을 고친 뒤 건너뛰는 것이 정상이라 남기지 않는다. 부모와 자식 클래스가 같은 이름의 속성을 가져도 된다. 클래스 이름을 바꾸면 그 클래스의 저장된 속성은 건너뛰고, 컴포넌트 타입 이름이 없으면 불러오기가 오류를 낸다.
- 포인터 속성은 같은 Level의 게임오브젝트·Transform·컴포넌트나 null만 가리킬 수 있다. 다른 Level이나 Level 밖을 가리키면 저장이 오류를 낸다. `Destroy` 표시된 게임오브젝트·컴포넌트는 저장하지 않고, 그것을 가리키는 포인터는 null로 저장한다.
- 파일은 신뢰하지 않는 입력으로 다룬다. JSON이 아니거나, 형식·버전이 다르거나, 필요한 멤버가 없거나 종류가 다르거나, id가 겹치거나, 없는 타입을 적은 데이터는 출처 이름(파일이면 `Level file <경로>`, 바이트면 `Level data`)·위치·이유를 적은 예외로 거절한다. 파일 모양은 `Scene\LevelFile.cpp` 머리 주석이 정본이다. JSON에 없는 값(유한하지 않은 실수, UTF-8이 아닌 문자열)은 저장이 오류를 낸다. `Reflection::PropertyType`에 타입을 더하면 `LevelFile.cpp`가 그 타입을 읽고 쓰기 전까지 빌드가 실패한다.
- 생성된 코드는 소스와 따로 두고 손으로 고치지 않는다.
- 생성기는 솔루션 안의 프로젝트다. 리플렉션을 쓰는 프로젝트를 컴파일하기 전에 먼저 빌드되고 실행된다. 생성된 파일은 중간 산출물 폴더에 두고 저장소에 넣지 않는다.
- 헤더는 생성기가 직접 읽는다. C++ 문법 전체가 아니라 표시(`CLASS()`, `PROPERTY()`, `STATE()` 등)가 붙은 선언만 알아본다. UHT도 자체 파서를 쓴다. 알아보지 못하는 형태의 선언에 표시가 붙어 있으면 파일과 줄을 적은 오류로 빌드를 멈춘다.

**쓰는 법.**
- 리플렉션을 쓰는 프로젝트는 `Reflection\Reflection.props`를 `Microsoft.Cpp.targets`보다 앞(`ExtensionSettings` 그룹)에서 가져온다. 생성기 빌드, 헤더 읽기, `$(IntDir)Reflection\<헤더 이름>.generated.cpp` 생성과 컴파일, Clean이 여기서 처리된다.
- 생성된 파일은 미리 컴파일된 헤더 없이 컴파일된다. 생성기가 읽는 헤더는 `pch.h`에 기대지 않고 쓰는 것을 스스로 포함한다(Windows 헤더가 필요한 타입은 전방 선언하고 정의는 `.cpp`에 둔다).
- 런타임은 `Reflection\Reflection.h` 헤더 하나다. `TypeInfo`(이름, 크기, 부모, 속성 목록, 상태 목록, 만들기), `PropertyInfo`(이름, 타입, 값 읽기·쓰기), `FindType(이름)`.
- `CLASS()` 클래스는 가상 함수를 가진 클래스이고, 부모는 리플렉션된 클래스 하나이거나 없다. Unreal 인터페이스처럼 부모 뒤에 인터페이스를 여러 개 둘 수 있다(`class X : public Parent, public I1, public I2`). 인터페이스는 리플렉션되지 않고, 데이터 없이 가상 함수만 가지며, 소멸자가 public이 아니다(그것으로 지우지 않는다). 리플렉션 사슬(부모 타입, 속성, Level 저장)은 첫 번째 기반만 따른다. 인터페이스를 가진 객체는 `dynamic_cast`로 찾는다. 생성된 코드가 이 조건을 `static_assert`로 검사해 헤더의 그 줄에서 빌드를 멈춘다(`Reflection::Interface`가 정본). 상속은 모두 `public`이고 템플릿·가상 상속은 받지 않는다. `GENERATED_BODY()`는 클래스 본문 맨 앞에 둔다.
- 속성 타입: `bool`, `int32_t`, `uint32_t`, `float`, `Math::Vector2/3/4`, `Math::Quaternion`, `std::string`, 리플렉션된 클래스를 가리키는 포인터, 포인터를 뺀 앞의 타입의 `std::vector`(`PropertyType::Array`, 원소 타입은 `PropertyInfo::element`). private 속성도 된다.
  - 배열은 `PROPERTY()`만 된다. `STATE()` 배열, 포인터 배열, 중첩 배열은 생성기가 오류로 멈춘다. 애니메이션 트랙은 배열 속성을 대상으로 받지 않는다. 불러올 때 원소 하나라도 모양이 맞지 않으면 그 속성 전체를 건너뛴다.
- 실행 시 타입 확인에 RTTI(`dynamic_cast`)를 쓴다.
- 정적 라이브러리에 `CLASS()` 클래스를 두면, 아무도 참조하지 않는 생성 파일은 링크에서 빠져 이름으로 찾을 수 없다. 그때는 그 라이브러리를 `/WHOLEARCHIVE`로 링크한다.

## 5. 지금 코드와의 관계

GameObject·Component·Transform·Level·World·LevelFile은 `Scene\`에 있고 `SceneTests`가 시험한다. 에셋 경로 검사는 `Scene\AssetPath`에 있다. 기능별 소스와 시험은 기능 문서마다 "관련 소스와 시험" 절에 있다. 데모 게임의 장면은 `TechDemo\TechDemo.cpp`의 `CreateScene`이 만든다.

| 지금 코드 | 이 구조에서 |
|---|---|
| `Scene::Camera`, `Scene::CameraController` | `CameraComponent`(시야각·가까운·먼 거리)와 그것을 입력으로 움직이는 `FreeCameraController`가 데이터·계산으로 쓴다 |
| `Scene::DirectionalLight` 등 조명 구조체 | `CollectLights`가 조명 컴포넌트를 이 배치로 모아 셰이더에 넘긴다(`Renderer\Lighting.hlsli`가 같은 배치) |
| `WorldRenderer` | `MeshRenderer`가 있는 활성 게임오브젝트마다 그 월드 행렬로 큐브(`mesh`가 빈 것)나 메시(`MeshPass`)를, `SkinnedMeshRenderer`가 있으면 스키닝 메시(`MeshPass`)를 그리고, 이어서 월드 스프라이트를 그린다(`SpritePass`). 그다음 깊이 버퍼를 읽기 전용으로 바꿔 플러그인 패스(`WorldPass`, 파티클 플러그인의 `ParticlePass`)를 그리고, 깊이 버퍼 없이 화면 스프라이트와 UI를 그린다. 표본이 여럿이면 플러그인 패스까지 멀티샘플 텍스처에 그리고 화면 스프라이트 전에 평균 낸다([internals/antialiasing.md](internals/antialiasing.md)). 매 프레임 조명을 모아 프레임 상수와 조명 버퍼에 쓴다. 그림자 맵 전에 파티클을 컴퓨트로 움직인다. 그림자를 드리우는 조명이 있으면 먼저 그 그림자 맵(방향광은 캐스케이드마다, 스포트는 한 장, 점은 여섯 면)에 큐브·메시·컷아웃 스프라이트·그림자를 켠 파티클의 깊이를 그린다. 활성인 첫 환경이 있으면 배경을 먼저 그린다(`EnvironmentPass`). 카메라는 활성인 첫 `CameraComponent`다. 데모의 큐브 회전은 `Rotator` 컴포넌트(`TechDemo\Rotator.h`)가 한다 |
| `Input`, `RHI` | 입력 모듈(`Modules\Win32Input.cpp`)과 RHI 그래픽스 모듈(`Modules\RhiGraphics.cpp`)이 쓴다. 컴포넌트는 입력을 `Input::InputModule`로 본다 |
| `Math` | 바뀌지 않는다 |
