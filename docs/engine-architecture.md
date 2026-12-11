# 엔진 구조 설계

엔진은 컴포넌트 구조다. 게임오브젝트에 컴포넌트를 붙이는 방식은 Unity를, 그 위의 World·Level 개념은 Unreal을 따른다. 컴포넌트 속성은 처음부터 리플렉션으로 등록해서 장면 저장·불러오기와 나중의 에디터가 같은 정보를 쓴다.

그래픽 API 추상화는 [rhi-design.md](rhi-design.md), 수학 타입은 [math-design.md](math-design.md)에 있다.

## 1. 개념

| 개념 | 가져온 곳 | 역할 |
|---|---|---|
| World | Unreal | 게임이 돌아가는 단위. 올린 Level들의 게임오브젝트를 갱신하고 그린다. 여러 World가 동시에 있을 수 있다(게임, 에디터 미리보기) |
| Level | Unreal | 게임오브젝트를 담는 저장·불러오기 단위(Unity의 Scene). 한 World에 여러 Level을 올리고 내릴 수 있다 |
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
- Level 저장·불러오기는 `Scene::LevelFile`이 한다(UTF-8 JSON 텍스트를 담은 바이트 배열과 파일). JSON 읽기·쓰기는 `Json\`의 자체 구현이다(RFC 8259, 주석·중복 키 거부, 맨 앞 BOM 무시, 크기·중첩 깊이 상한은 `Json.h`가 정본). 불러온 Level은 World에 새로 올라가고, 그 게임오브젝트는 다음 프레임부터 `Start`·`Update`를 받는다. 불러오다 실패하면 World는 그대로다. Level은 프리팹을 경로로 배치할 수 있다([usage/prefabs.md](usage/prefabs.md)).
- 그래픽스 모듈이 그래픽 디바이스를 다시 만들어도 World는 그대로다. 컴포넌트는 그래픽 자원을 갖지 않고, 메시의 GPU 자원은 렌더러가 갖는다.
- 한 프레임에 World는 모듈의 `BeginFrame`, 기다리는 `Start`, 틱 그룹 순서의 `Update`(`PrePhysics`와 `DuringPhysics` 사이에 모듈의 `Simulate`, `DuringPhysics`와 `PostPhysics` 사이에 모듈의 `Animate`), 프레임 끝의 삭제, 모듈의 `EndUpdate`와 `Render`를 차례로 부른다.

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
- 프레임 지점: `BeginFrame`은 프레임 시간을 읽기 전이라 GPU를 기다릴 수 있다. `EndUpdate`는 갱신과 삭제 뒤다(입력이 이번 프레임의 누름을 지운다). `Render`는 마지막이라 삭제된 객체를 그리지 않는다. `Simulate`는 `PrePhysics` 그룹 뒤에 프레임 시간을 받는다(UI 모듈이 클릭을 처리하고, AI 모듈이 행동 트리를 돌리고 에이전트를 옮기며, 물리 모듈이 고정 간격 스텝을 돈다). 같은 지점의 모듈은 넣은 순서로 불린다. `Animate`는 `DuringPhysics` 그룹 뒤에 프레임 시간을 받는다(애니메이션 모듈이 클립 시간을 옮기고 자세를 쓴 뒤 이벤트를 보낸다). 쓰는 모듈이 없는 지점은 만들지 않는다.
- 모듈은 자기 자원을 직접 가진다. 그래픽스 모듈이 디바이스·스왑체인·렌더러와 디바이스 재생성을, 입력 모듈이 입력 시스템을 가진다. 두 번째 World가 그릴 때 디바이스를 공유하는 방법과 입력 포커스는 그때 정한다.
- 플랫폼에 기대는 구현은 앱에(`Modules\`), 플랫폼과 무관한 구현은 자기 폴더(`Physics\`)에 두고 시험 프로젝트가 같은 소스를 컴파일한다. 구현마다 이름으로 고르는 생성 함수가 하나 있다. 창이 필요한 모듈은 앱 쪽 인터페이스 `AppModule`도 상속해 창 메시지와 정상 종료 때의 `Shutdown`을 받는다. `Scene\` 코어는 Win32를 모른다.
- 그래픽스 모듈은 명령줄 `-graphics=<이름>`, 물리 모듈은 `-physics=<이름>`, 물리의 넓은 단계는 `-broadphase=<이름>`, 오디오 모듈은 `-audio=<이름>`으로 고른다. 이름과 기본값은 `App.cpp`의 `c_graphicsModules`·`c_physicsModules`·`c_broadPhases`·`c_audioModules`가 정본이다. 모르는 이름이거나 같은 옵션이 두 번이면 오류를 보이고 끝내며, 다른 모듈로 바꿔 실행하지 않는다.
- UI 모듈과 프리팹 모듈은 구현이 하나라 명령줄로 고르지 않는다. 애니메이션·AI·네트워크·파티클 모듈은 플러그인이 만들고, 게임이 넘긴 플러그인 순서로 그래픽스 모듈 다음, 물리 모듈 앞에 들어간다([usage/game-project.md](usage/game-project.md)). 앱은 실행 파일 폴더의 `Assets\`를 에셋 루트로 준다. 게임의 `<게임>\Assets\` 파일은 빌드 때 하위 폴더째 `$(OutDir)Assets\`로 복사된다(VS의 Copy file 항목). vcxproj는 와일드카드를 쓰지 않으므로 에셋 파일마다 항목을 더한다.
- Null 그래픽스 모듈은 GPU 디바이스를 만들지 않고 아무것도 그리지 않는다. Null 물리 모듈은 아무것도 움직이지 않고 광선에 아무것도 맞지 않는다. Null 오디오 모듈은 장치를 열지 않고 클립을 읽지도 재생하지도 않으며, 그룹 볼륨·음소거만 기억하고 소스·리스너 규칙을 검사하지 않는다. 네트워크 모듈(`Network::NetworkModule`)은 연산이 없고, Null 구현은 어디에도 연결하지 않는다. 연산과 실제 구현은 서버 쪽을 만들 때 gRPC로 만든다. D3D12와 Vulkan은 모듈이 아니라 RHI 그래픽스 모듈 안의 백엔드다([rhi-design.md](rhi-design.md) §1).
- 모듈은 정적 링크한다. DLL로 옮길 때는 생성 함수가 DLL의 내보내기 진입점이 되고, `Scene` 코어와 리플렉션 레지스트리를 공유 DLL로 옮기며, 모든 프로젝트가 공유 CRT(`/MD`)를 유지해야 한다.

**물리.** 엔진이 직접 구현한 강체 물리다(`Physics\`). 컴포넌트는 `Physics::PhysicsModule`(중력, 레이어 충돌 표, 레이캐스트)과 아래 컴포넌트로만 물리를 쓴다.

- `Rigidbody`가 있으면 움직인다. 동적 물체는 중력과 접촉으로, 키네마틱 물체는 코드가 옮긴 Transform을 따라가며 동적 물체를 민다. 콜라이더(`BoxCollider`·`SphereCollider`)만 있으면 정적이다. 모양 크기에는 `Transform::scale`을 곱한다.
- 부모 없는 게임오브젝트만 지원하고 콜라이더는 하나까지다. 이를 어기거나 값이 잘못되면(질량, 크기, 유한하지 않은 위치 등) 예외를 던진다. Level 파일은 신뢰하지 않는 입력이다.
- 고정 시간 간격으로 스텝을 돌고 프레임당 스텝 수에 상한이 있다(값은 `Physics\PhysicsModule.h`). 같은 장면에 같은 프레임 시간을 주면 결과가 비트 단위로 같다.
- 비활성 게임오브젝트의 물체는 시뮬레이션·충돌·레이캐스트에서 빠지고, 다시 활성이 되면 남은 속도로 이어 간다.
- 트리거 콜라이더(`trigger`)는 밀지 않고 겹침만 알린다. 충돌·트리거의 시작·끝 이벤트는 인터페이스 `Physics::ContactListener`(§4)를 함께 상속한 컴포넌트가 받는다(`class X : public Scene::Component, public Physics::ContactListener`). 이벤트는 그 프레임의 스텝이 끝난 뒤 보낸다. 어느 쌍이 이벤트를 만드는지, 콜라이더가 없어지거나 비활성이 될 때의 규칙은 `Physics\ContactListener.h`가 정본이다.
- 레이캐스트 규칙(맞히지 않는 콜라이더, 레이어 마스크, Transform을 읽는 시점)은 `Physics\PhysicsModule.h`가 정본이다.
- 넓은 단계가 경계가 겹치는 콜라이더 쌍을 고르고, 그 쌍만 정확히 검사한다. 방식(모든 쌍, 정렬 훑기, AABB 트리)은 시간만 다르고 결과는 비트 단위로 같다(`Physics\BroadPhase.h`). 기본 방식은 물체 수천 개에서 가장 빠른 것으로 정했다.
- 콜라이더는 충돌 레이어 하나에 속한다(`Collider::layer`, Level 파일에 저장). 레이어 쌍마다 충돌 여부는 `PhysicsModule::SetLayersCollide`로 정하고 Level 파일에 저장하지 않는다. 충돌하지 않는 레이어끼리는 밀지도 이벤트를 만들지도 않는다. 레이캐스트는 이 표 대신 레이어 마스크를 받는다.
- `Rigidbody::continuous`를 켠 동적 물체는 스텝 사이에 얇은 콜라이더를 뚫고 지나가지 않는다. 트리거가 아닌 모든 콜라이더(움직이는 것 포함)와 처음 닿는 시각을 구해 그 시각에서 접촉을 푼다(연속 충돌 감지, CCD). 스텝 시작에 이미 닿은 쌍은 일반 접촉으로 푼다. CCD로 닿은 쌍은 그 스텝에 닿은 것으로 쳐서 이벤트를 만든다. 트리거는 CCD 대상이 아니다. 한계(쌍당 충돌 횟수 상한, 빠른 회전, 아주 얇은 모양)는 `Physics\Collision.h`의 `TimeOfImpact`와 `Physics\ImpulsePhysics.cpp`의 상수가 정본이다.
- 데모 게임의 물리 데모는 `TechDemo\PhysicsDemo.cpp`가 만들고 `CreateScene`이 부른다.
- 데모 게임의 애니메이션 데모는 `TechDemo\AnimationDemo.cpp`가 만들고 `CreateScene`이 부른다. 클립과 컨트롤러는 `CustomEngine\TechDemo\Assets\Animations\`에 있다.

**애니메이션.** 키프레임 애니메이션은 공통 층(클립·트랙·곡선·섞기·이벤트) 위에 트랙 종류를 붙이는 구조다. 애니메이션 플러그인(`Plugins\Animation\`)이고, 키·곡선·뼈대 클립 파일은 엔진의 `Animation\`에 있다. 컴포넌트는 `Animation::Animator`와 `Animation::AnimationModule`(클립 불러오기)로만 애니메이션을 쓴다.

- 클립은 엔진 자체 JSON 파일이다(형식·버전, 길이, 반복 여부, 트랙). 사람과 도구가 쓰고 엔진은 신뢰하지 않는 입력으로 읽는다. 오류는 출처 이름(파일이면 `Clip file <경로>`, 바이트면 `Clip data`)과 데이터 안의 위치를 담은 `std::runtime_error`이고, 같은 클립은 같은 글자로 저장된다. 파일 모양은 `Plugins\Animation\Clip.cpp` 머리 주석이 정본이다. 변환 도구가 만드는 뼈대 클립은 같은 메모리 모델의 이진 파일이다. `Clip::Load`는 앞 4바이트가 `CECL`이면 이진(형식은 `Animation\SkeletonClipFile.cpp` 머리 주석, 한도는 `Animation\SkeletonClipFile.h`가 정본), 아니면 JSON으로 읽고, 오류 출처 이름은 같다. 컨트롤러는 어느 쪽이든 경로로 가리킨다.
- 트랙은 종류 이름으로 등록하는 인터페이스(`Animation::Track`)다. 기본 종류는 `transform`(로컬 위치·회전·크기), `property`(리플렉션 속성, 컴포넌트 타입과 선언 클래스로 부모·자식의 같은 이름 속성을 구분), `event`, `skeleton`(아래 메시 절)이다. 애니메이션 플러그인과 게임 코드가 `RegisterTrackKind`로 종류를 더한다(플러그인의 `registerGlobals`처럼 앱을 만들기 전, 이름마다 한 번). 등록은 프로그램 전역이다(클립 파일은 어느 World에서나 같은 뜻이고, 모듈 없이도 읽힌다).
- 트랙 대상은 Animator 게임오브젝트 기준의 자식 이름 경로다(`""`는 자기, `"Arm/Hand"`는 자손, 이름이 겹치면 첫 자식). 대상이 없으면 그 트랙만 건너뛴다.
- 곡선은 glTF 2.0(§3.11, 부록 C)의 step·linear·cubicspline이다. 키 시각은 0 이상이고 순증가하며, 끝 밖에서는 끝 값을 유지한다. bool·정수 속성은 step만 쓰고, 문자열·포인터 속성은 트랙이 없다.
- 에셋은 에셋 루트 아래 `/`로 구분한 상대 경로로 가리킨다. `Scene::AssetFilePath`가 루트를 벗어나거나 Windows가 다르게 읽는 경로를 거부한다(규칙은 `Scene\AssetPath.h`가 정본). 모듈은 경로마다 클립을 한 번 읽어 공유한다.
- `Animator`는 `speed` 속성(음수면 거꾸로)을 갖고 컨트롤러가 없으면 `Play`·`CrossFade`·`GetTime`·`SetTime`으로 클립을 재생한다. `controller` 속성(에셋 경로, 비면 없음)이 있으면 매개변수, `PlayState`·`CrossFadeState`, 레이어 가중치, 상태 조회로 재생하고, 모드에 맞지 않는 호출은 `std::logic_error`다. 컨트롤러는 `Start`나 그 전 첫 컨트롤러 호출 때 읽고, 그 뒤 속성을 바꿔도 다시 읽지 않는다. Level에는 `controller` 경로만 저장하고 재생 상태와 매개변수 값은 저장하지 않는다. 시간은 World가 그 Animator를 갱신할 때만 흐른다.
- 섞기: 대상마다 그 대상을 다루는 클립끼리 가중치를 다시 정규화하고, 아무도 다루지 않는 대상은 쓰지 않는다(기본값으로 되돌리지 않는다). float·벡터는 가중 평균, 쿼터니언은 반구를 맞춘 가중 nlerp, bool·정수·문자열(스프라이트 프레임 이름)은 가중치가 가장 큰 값(같으면 먼저 재생한 클립)이다.
- 컨트롤러는 엔진 자체 JSON 파일(`CustomEngine.AnimatorController`)이다. 매개변수(bool·int·float·trigger와 초기값)와 아래부터 쌓는 레이어로 이뤄진다. 레이어는 이름, 섞기 방식(override·additive), 초기 가중치, 마스크, 기본 상태, 상태, Any State 전이를 갖는다. 클립과 같은 규칙으로 신뢰하지 않는 입력으로 읽고, 모든 이름 참조를 불러올 때 검사한다. 파일 모양은 `Plugins\Animation\Controller.cpp` 머리 주석이 정본이다. 모듈은 경로마다 컨트롤러를 한 번 읽고, 클립은 모듈 캐시에서 받는다.
- 상태 머신: 레이어마다 프레임 시작에 Any State 전이를 먼저, 그다음 현재 상태의 전이를 데이터 순서로 보고 처음 통과한 하나를 고른다(조건 전부와 종료 시각). 고른 전이의 trigger는 꺼진다. 전환 중에는 전이를 평가하지 않는다. 들어가는 상태는 정규화 시간 0에서 시작한다. 정규화 시간은 모든 상태에서 계속 늘어난다. 반복 상태는 바퀴 수만큼 늘고, 반복하지 않는 상태는 끝 자세를 유지한 채 1을 넘어서도 늘며, 거꾸로 재생하면 0 아래로 내려간다(Unity와 같다). 종료 시각은 이 값으로 잰다.
- 블렌드 트리: 1D는 임계값이 순증가하고, 양 끝 밖에서는 끝 자식만 쓰며, 이웃 둘을 선형으로 섞는다. 2D는 freeform cartesian(gradient band interpolation, Johansen 2009 §6.3)이다. 자식은 정규화 시간을 공유하고 상태 길이는 자식 길이의 가중 평균이다. 중첩하지 않는다. 자식 수 상한은 `Plugins\Animation\Controller.h`의 `c_maxBlendChildren`이 정본이다. 2D는 불러올 때와 프레임마다 자식 수의 제곱만큼 일하기 때문이다.
- 레이어: 레이어 안에서는 위의 섞기 규칙을 쓰고, 그 결과를 아래 레이어 결과에 차례로 합친다. 첫 레이어의 가중치는 무시하고 1로 쓴다(Unity와 같다). override는 레이어가 다루는 대상만 바꾼다. 아래 레이어도 다루는 대상은 가중치로 보간하고(bool·정수·문자열은 0.5 이상이면 레이어 값), 아래 레이어가 다루지 않는 대상은 가중치와 상관없이 레이어 값을 쓴다(레이어 안 재정규화와 같은 규칙). additive는 클립마다 첫 키 값과의 차이를 가중치만큼 더한다. 회전 차이는 대상의 로컬 축에서 적용하고, bool·정수·문자열은 쓰지 않는다. 마스크는 대상 경로 목록이다. 경로마다 그 대상과 자손을 남기고, 빈 목록이면 전부 남긴다. 마스크는 값만 거르고 이벤트는 거르지 않는다.
- 이벤트는 자세를 쓴 뒤 Animator 게임오브젝트에서 인터페이스 `Animation::AnimationEventListener`를 구현한 컴포넌트에 보낸다. 앞으로 재생하면 프레임 구간 (t0, t1], 거꾸로면 [t1, t0)의 키가 발생하고, 재생을 시작한 첫 프레임은 t0도 포함한다. 반복 클립은 끝을 넘을 때마다 끝과 시작의 키가 모두 발생하고(프레임당 바퀴 수 상한은 `c_maxLapsPerFrame`), 반복하지 않는 클립의 끝 키는 한 번 발생한다. 크로스페이드로 섞이는 클립도 모두 보내며 받는 쪽은 그 클립의 가중치를 받는다. 컨트롤러가 있으면 가중치가 있는 모든 레이어·상태·블렌드 트리 자식 클립에서 아래 레이어부터 보낸다. 가중치는 레이어 안 가중치에 레이어 가중치를 곱한 값이고, 받는 쪽은 레이어 이름과 상태 이름도 함께 받는다. 받을 수 있는지는 호출마다 다시 확인한다.

**스프라이트.** 2D 그림은 스프라이트 시트의 프레임을 그리는 컴포넌트다(`Sprites\`).

- 컴포넌트는 월드의 `Sprites::SpriteRenderer`와 화면의 `Sprites::ScreenSprite`다. 둘 다 `Sprites::Sprite`(시트 경로, 프레임 이름, 색)를 상속하고, `Sprite`는 직접 만들 수 없다. 게임오브젝트가 비활성이거나 시트가 비면 그리지 않는다. 시트에 없는 프레임이면 그래픽스 모듈이 시트 경로와 프레임 이름을 담은 `std::runtime_error`를 던진다.
- 월드 스프라이트는 프레임의 피벗을 게임오브젝트 원점에 두고, 한 픽셀을 `1 / pixelsPerUnit` 단위로 그린다. 빌보드는 카메라 회전을 따르고(그림자 맵에서는 조명 쪽, 아래 **조명**의 컷아웃 스프라이트 그림자) 게임오브젝트의 월드 위치와 크기를 쓴다. 빌보드가 아니면 월드 행렬 전체를 쓰고 양면이 보인다. 불투명 스프라이트는 `alphaCutoff` 아래 픽셀을 버리고, 반투명 스프라이트는 미리 곱한 알파로 섞는다.
- 화면 스프라이트는 창 클라이언트 영역의 픽셀 좌표(왼쪽 위 원점)에 피벗을 두고, 프레임 한 픽셀을 창 `scale`픽셀로 그린다. 렌더 타깃이 창보다 작으면(고해상도 화면의 절반 해상도 정책) 그만큼 흐려진다. 변환 정본은 `Sprites\ScreenTransform.h`다. `order`가 큰 것이 위에 온다. Transform은 쓰지 않는다.
- 그리기 순서: 그림자 맵(그림자를 드리우는 조명이 있을 때 큐브·메시·컷아웃 스프라이트·그림자를 켠 파티클의 깊이만: 방향광 캐스케이드 → 스포트 → 점 6면) → 배경(환경이 있을 때, 깊이 끔) → 불투명(큐브, 컷아웃 스프라이트, 깊이 테스트+쓰기) → 반투명 월드 스프라이트(뷰 깊이가 먼 것부터, 깊이 테스트만) → 파티클(깊이 버퍼 읽기 전용, [usage/particles.md](usage/particles.md)) → 화면 스프라이트(`order` 오름차순, 깊이 끔). 같으면 World 안의 순서다. 정렬 정본은 `Sprites\SpriteOrder.h`다.
- 시트는 엔진 자체 JSON(`CustomEngine.SpriteSheet`)이고 그림은 PNG다. 둘 다 신뢰하지 않는 입력으로 읽고, 오류는 출처와 위치를 담은 `std::runtime_error`다. 시트 형식 정본은 `Sprites\SpriteSheet.cpp` 머리 주석이다. PNG는 WIC로 디코드하고, 그 전에 시그니처·모든 청크의 CRC·IEND 뒤에 데이터가 없는지를 검사한다. 스프라이트는 색을 선형에서 알파와 곱해 sRGB로 다시 인코딩한 RGBA8(`PngAlpha::Premultiplied`, 알파는 그대로)로, 메시 텍스처는 파일의 바이트 그대로(`PngAlpha::Straight`) 쓴다. 남은 한계는 `Sprites\Png.h`의 `shortcut:`이다. 앱은 창 스레드에서 COM을 초기화한다(`RunApp`).
- 렌더러(`Renderer\SpritePass`)가 시트와 텍스처를 경로마다 한 번 읽어 가지고, 디바이스를 다시 만들면 다시 읽는다. Null 그래픽스 모듈은 아무것도 읽지 않는다. 텍스처는 `R8G8B8A8Srgb`, 백 버퍼는 `B8G8R8A8Srgb`라 필터와 섞기가 선형 공간에서 일어난다. `Sprite::color`는 선형 색이다.
- 애니메이션: 트랙 종류 `sprite`(`Sprites::SpriteTrack`, `Plugins\Animation\SpriteTrack.h`)가 대상 경로의 `Sprite` 컴포넌트의 프레임 이름을 step 키로 바꾼다. 애니메이션 플러그인의 `registerGlobals`가 `RegisterTrackKind`로 등록한다. 애니메이션 층은 그래픽스와 시트를 모른다.
- 데모 게임의 스프라이트 데모는 `TechDemo\SpriteDemo.cpp`가 만들고 `CreateScene`이 부른다. 에셋은 `CustomEngine\TechDemo\Assets\Sprites\`에 있다.

**메시.** 모델은 glTF 2.0에서 빌드 때 만든 엔진 메시 파일(`.mesh`)이고, 엔진은 glTF를 읽지 않는다.

- `Scene::MeshRenderer`의 `mesh`는 메시 파일의 에셋 경로다. 비어 있으면 1 단위 내장 큐브(면마다 법선, 정점색이 기본색, 메탈릭 0·거칠기 0.5)를 그린다. 그리기는 게임오브젝트의 월드 행렬을 쓰고, 아래 **조명**으로 음영을 넣으며 불투명하고 뒷면을 버린다. 재질 계수는 glTF처럼 선형이다. 읽을 수 없는 메시 파일이면 그래픽스 모듈이 `std::runtime_error`를 던진다.
- 변환: 게임 프로젝트(`TechDemo.vcxproj`)의 `MeshSource` 항목(`Assets\` 아래 `.gltf`)마다 `Meshes\MeshConversion.props`가 `MeshConverter`를 실행한다. 출력은 `$(OutDir)Assets\`의 같은 상대 경로에 `.mesh`와, 그 메시가 쓰는 이미지 사본이다. 변환 결과는 git에 올리지 않고 원본 glTF만 올린다. 변환할 때마다 읽은 버퍼·이미지 목록과 쓴 파일 목록을 `$(IntDir)MeshConversion\`에 남기고, 빌드는 그 목록으로 다음 증분의 입력·출력과 Visual Studio 최신 여부 검사가 읽는 read/write `.tlog`를 만든다. 그래서 glTF·버퍼·이미지 중 하나만 바뀌어도 그 glTF가 다시 변환된다. 변환이 실패하면 glTF 파일을 가리키는 오류로 빌드가 실패한다.
- 변환이 받는 것과 거부하는 것의 정본은 `MeshConverter\GltfConverter.cpp` 머리 주석이다. glTF 파일은 신뢰하지 않는 입력으로 읽는다. 스킨이 없으면 기본 장면의 메시 노드를 노드 변환을 구워 모델 공간 하나로 합치고, 삼각형만, 속성은 위치·`NORMAL`·`TANGENT`·`TEXCOORD_0`만, 재질은 metallic-roughness 입력(계수와 텍스처)·노멀(scale)·오클루전(strength)·방출(계수와 텍스처)을 쓰고 텍스처 좌표는 `TEXCOORD_0`만 받는다. `NORMAL`이 없으면 평면 법선을 만들고 `TANGENT`는 무시한다(glTF 2.0 §3.7.2.1). 노멀 텍스처가 있는데 `TANGENT`가 없으면 MikkTSpace(`ThirdParty\mikktspace`, 변환 도구와 `MeshTests`만 링크)로 만든다. 텍스처는 밉 없이 선형 클램프로 샘플링하므로 UV가 0~1 밖이면 거부한다. 메시렛은 meshoptimizer(`ThirdParty\meshoptimizer`, 변환 도구와 `MeshTests`만 링크)로 만든다.
- 메시 파일 형식의 정본은 `Meshes\MeshFile.cpp` 머리 주석이고, 한도는 `Meshes\MeshFile.h`의 `c_max*` 상수다. 메시렛 크기는 `Renderer\MeshShader.hlsli`의 상수와 같아야 한다. 런타임 읽기도 신뢰하지 않는 입력으로 다루고, 오류는 `std::runtime_error`(출처 "Mesh file <경로>")다.
- 스킨 변환: 스킨이 있는 메시 노드는 기본 장면의 유일한 메시 노드여야 하고, 노드 변환을 굽지 않고 자기 공간에 남는다. 관절은 부모가 먼저 오게 정렬하고, 관절이 아닌 조상의 전역 변환은 뼈대의 root parent 행렬이 된다. 정점마다 관절 4개와 합이 1인 가중치를 둔다. 관절 수 상한은 `Meshes::c_maxJoints`(정점의 관절 번호가 8비트)다. 애니메이션마다 같은 폴더에 `<glTF 이름>.<애니메이션 이름>.clip`(이진 뼈대 클립)을 쓰고 출력 목록에 넣는다. 그래서 애니메이션 이름에는 `.`과 `/`를 쓸 수 없다. 키와 보간은 그대로 옮기고, 길이는 마지막 키 시각이며, 길이가 0보다 크면 반복한다.
- 스키닝 메시: `Scene::SkinnedMeshRenderer`의 `mesh`(리플렉션 속성)는 뼈대가 있는 메시 파일의 에셋 경로다. 뼈는 게임오브젝트가 아니고 메시의 뼈대(`Meshes::Skeleton`)에 이름으로 있다. 런타임 값(`poseMesh`·`skeleton`·`poses`)은 Level에 저장하지 않는다. 애니메이션 모듈은 매 프레임 클립을 재생하기 전에, Animator와 그 아래 게임오브젝트의 렌더러마다 뼈대를 정하고(경로가 바뀌면 다시 읽음) 자세를 바인드 자세로 되돌린다. 그래서 그 프레임에 트랙이 다루지 않는 뼈는 바인드 자세다. 그래픽스는 자세가 `mesh`의 것이 아니면 바인드 자세를 그린다.
- 트랙 종류 `skeleton`은 `target`·`joint`·`channel`(translation·rotation·scale)·곡선으로 이뤄진다. 대상 경로의 렌더러에서 뼈를 이름으로 찾고, 렌더러·뼈대·뼈가 없으면 건너뛴다. 섞기·레이어는 위 공통 규칙을 따르고, 마스크는 렌더러가 붙은 게임오브젝트 경로로 거른다(뼈 단위 마스크는 없다). 뼈대 클립의 트랙은 대상이 `""`이므로 렌더러가 Animator와 같은 게임오브젝트에 있어야 한다.
- 렌더러(`Renderer\MeshPass`)가 경로마다 메시와 텍스처를 한 번 읽어 가지고, 디바이스를 다시 만들면 다시 읽는다. 불투명 패스에서 큐브 다음에 메시렛마다 메시 셰이더 그룹 하나로 그린다. 스키닝 메시는 같은 패스·같은 픽셀 셰이더로 그린다. `MeshPass`가 렌더러마다 매 프레임 관절 행렬(inverseBind × 전역, 전치)을 계산해 렌더러 순번별 프레임별 버퍼(`StructuredBuffer<float4x4>`, 원소 `c_maxJoints`개)에 쓰고, `SkinnedMeshShader.hlsl`이 관절 4개를 선형으로 섞는다. 메시렛 컬링은 없다. 텍스처는 (경로, 형식)마다 한 번 읽는다. 기본색·방출은 `R8G8B8A8Srgb`, 메탈릭-거칠기·노멀은 `R8G8B8A8Unorm`이다. 서브메시 재질은 메시마다 `StructuredBuffer` 하나(`Renderer\Mesh.hlsli`의 `Material`)다. 오클루전 텍스처는 `R8G8B8A8Unorm`으로 읽고, 빨강을 strength로 섞어 간접광(IBL)에만 곱한다(glTF 2.0 §3.9.3).
- 데모 게임의 메시 데모는 `TechDemo\MeshDemo.cpp`가 만들고 `CreateScene`이 부른다. 원본 glTF는 `CustomEngine\TechDemo\Assets\Meshes\`에 있다. Fox(Khronos glTF Sample Assets)는 원본·라이선스·출처 README가 `Assets\Meshes\Fox\`에 있고, 컨트롤러 `Assets\Animations\FoxController.json`이 1D 블렌드 트리로 Survey·Walk·Run을 섞는다.

**조명.** 조명 컴포넌트는 KHR_lights_punctual의 세 종류 `Scene::DirectionalLightComponent`·`PointLightComponent`·`SpotLightComponent`(`Scene\LightComponents.h`)다.

- 위치는 게임오브젝트의 월드 위치, 방향은 로컬 −z이고, 크기는 세기·범위를 바꾸지 않는다. 속성은 `color`(선형 0~1), `intensity`(단위 없는 배율), `range`(점·스포트, 유한한 양수), `innerConeAngle`·`outerConeAngle`(0 ≤ inner < outer ≤ π/2), `castShadows`(기본 false)이다.
- 렌더러가 매 프레임 `Scene::CollectLights`로 활성 게임오브젝트의 조명을 Level·게임오브젝트 순서로 `Scene\Light.h` 구조체에 모아 종류별 프레임별 버퍼에 쓴다. 종류별 상한(`Scene\LightComponents.h`의 `c_max*Lights`)이나 그림자를 드리우는 조명의 종류별 상한(`c_maxShadow*Lights`)을 넘거나 값이 범위 밖이면 게임오브젝트 이름을 담은 `std::runtime_error`다.
- 프레임 상수(`Renderer\Frame.hlsli`)는 뷰·투영·카메라 위치·조명 버퍼 번호와 개수, 환경(정반사·irradiance 큐브와 BRDF 표 번호, 샘플러, 세기, 정반사 밉 수), 그림자(종류별로 그림자를 드리우는 조명 번호, 캐스케이드마다 행렬·끝 뷰 깊이·혼합 시작 깊이·텍셀 크기, 스포트와 점 6면의 행렬·텍셀 배율, 그림자 맵 둘과 비교 샘플러 번호)이다.
- 음영(`Renderer\Lighting.hlsli`, 메시·큐브 공용)은 glTF 2.0 부록 B 표본 BRDF(GGX, Smith, Schlick, Lambert, α = 거칠기²)에 KHR 감쇠를 곱한 직접광, IBL(irradiance 확산 + split-sum 정반사, × 오클루전), 방출의 합이다. 그림자를 드리우는 조명의 직접광에만 그림자 값을 곱하고, 다른 조명과 IBL은 가리지 않는다. 광원과 표면 사이 거리는 최소 `c_minLightDistance`로 본다. 환경이 없으면 조명을 등진 면은 검다.
- 노출 상수 뒤 Khronos PBR Neutral(`ThirdParty\PBR_Neutral`, Apache-2.0)로 톤 매핑하고, sRGB 렌더 타깃이 인코딩한다. 노출 값과 근거는 `Renderer\Lighting.hlsli`의 `c_exposure`에 있다.
- 그림자(방향광 캐스케이드 그림자 맵): `Scene::ComputeShadowCascades`(`Scene\ShadowCascades.h`)가 카메라 시야를 뷰 깊이로 조각내고(로그·균등 분할 혼합), 조각마다 경계 구를 덮는 직교 투영을 텍셀 단위로 맞춰 카메라가 움직여도 텍셀이 월드에 고정되게 한다. 렌더러는 조각마다 `RHI::DepthTexture`의 슬라이스 하나에 큐브·정적 메시·스키닝 메시·컷아웃 스프라이트(아래)의 깊이를 깊이 바이어스와 함께 그린다. 셰이더는 뷰 깊이로 캐스케이드를 고르고, 조각 끝에서 다음 캐스케이드와 섞으며, 노멀 오프셋 뒤 비교 샘플러로 3×3번 읽는다. 값은 `Renderer\WorldRenderer.cpp`의 `c_shadowSettings`·`c_shadowBias`, 셰이더 쪽 값은 `Renderer\Lighting.hlsli`에 있다.
- 그림자(스포트·점 원근 그림자 맵): `Scene::ComputeSpotShadow`·`ComputePointShadow`(`Scene\SpotPointShadows.h`)가 조명 위치에서 보는 정사각 원근 투영을 만든다. 스포트는 바깥 콘을 덮는 한 장, 점은 축마다 한 장씩 여섯 장(큐브 텍스처의 면 순서)이고, 둘 다 가장자리에 필터용 여백을 둔다. 먼 거리는 `range`, 가까운 거리는 `Scene::c_shadowNearZ`이므로 그림자를 드리우는 조명은 `range`가 그보다 커야 하고, 스포트는 바깥 콘 각이 π/2 미만이어야 한다. 렌더러는 두 종류를 `RHI::DepthTexture` 하나의 슬라이스에 그리고, 깊이 바이어스·노멀 오프셋·필터는 캐스케이드와 같다(노멀 오프셋의 텍셀 크기는 깊이에 비례). 셰이더는 점 조명에서 표면 쪽 방향의 가장 큰 성분으로 면을 고른다. 값은 `Renderer\WorldRenderer.cpp`의 `c_spotPointShadowSettings`에 있다. 조명이 닫힌 메시 안에 있으면(데모의 램프) 조명 쪽에서는 그 메시의 뒷면만 보이고 그림자 패스가 뒷면을 컬링하므로, 그 메시는 자기 빛을 가리지 않는다.
- 그림자(컷아웃 스프라이트): 불투명(컷아웃) 월드 스프라이트는 모든 그림자 맵(캐스케이드, 스포트, 점 6면)에 메인 패스와 같은 텍스처·`alphaCutoff`·색 알파로 잘라 깊이를 그린다(`SpritePass::DrawShadows`). 반투명 월드 스프라이트와 화면 스프라이트는 드리우지 않고, 스프라이트는 그림자를 받지 않는다. 빌보드는 그림자 맵에서만 세로축으로 돌아 조명 쪽을 본다(방향광은 빛이 오는 방향, 스포트·점은 조명 위치. `Sprites\Billboard.h`의 `ShadowBillboardRotation`). 그래서 카메라를 돌려도 그림자 모양이 같고 점 조명의 여섯 면에서 방향이 같으며, 서 있는 모양의 그림자 길이가 조명 높이를 따른다. 조명이 바로 위나 아래에 있으면 옆에서 보는 셈이라 그림자가 거의 없다. 빌보드가 아닌 스프라이트는 월드 행렬 그대로 드리우고, 조명에 뒷면을 보일 수 있으므로 스프라이트 그림자 패스는 컬링하지 않는다.
- 법선은 (스키닝 ×) 모델 행렬의 역전치로 바꾸고, 탄젠트 w에는 행렬식 부호를 곱한다.
- 스프라이트는 조명을 받지 않는다.
- 데모(`TechDemo\MeshDemo.cpp`)는 조명 셋과 `MaterialSpheres`·`NormalTile`(`TANGENT` 없음)·`Lamp`(방출)를 둔다. 태양은 환경 변환 도구가 HDRI에서 뺀 해의 방향·색·세기(변환 도구가 출력하는 값)를 상수로 쓴다. 조명 셋 모두 그림자를 드리운다. 해의 빛은 환경이 아니라 이 방향광이 주므로 한 번만 센다.

**환경(IBL).** 주변광과 배경은 빌드 때 HDRI에서 만든 엔진 환경 파일(`.environment`)이다. 설계와 근거는 [ibl-design.md](ibl-design.md)다.

- `Scene::EnvironmentComponent`(`Scene\EnvironmentComponent.h`)의 `environment`는 환경 파일의 에셋 경로, `intensity`는 단위 없는 배율(유한한 0 이상)이다. 범위 밖이면 게임오브젝트 이름을 담은 `std::runtime_error`다. 렌더러는 `Scene::FindEnvironment`가 주는 활성인 첫 환경을 쓰고, 없으면 환경광과 배경 없이 그린다.
- 변환: 게임 프로젝트(`TechDemo.vcxproj`)의 `EnvironmentSource` 항목(`Assets\` 아래 `.hdr`)마다 `Environments\EnvironmentConversion.props`가 `EnvironmentConverter`를 실행해 `$(OutDir)Assets\`의 같은 상대 경로에 `.environment`를 쓴다. 증분 입력·출력과 read/write tlog는 메시 변환과 같은 방식이고, 결과는 git에 올리지 않는다. 실패하면 `.hdr`를 가리키는 오류로 빌드가 실패한다.
- 해: 변환 도구가 파노라마의 해를 irradiance와 정반사 mip 1 이상에서 빼고, 뺀 빛을 방향광 값(해 쪽 방향, 색, 세기)으로 출력한다. 판정과 채움은 `Environments\EnvironmentFilter.h`의 `RemoveSun` 주석이 정본이다. 정반사 mip 0(배경)에는 해가 남는다.
- 정본: `.hdr`가 받는 것·거부하는 것은 `Environments\Hdr.cpp` 머리 주석, 환경 파일 형식은 `Environments\EnvironmentFile.cpp` 머리 주석, 한도는 `Environments\EnvironmentFile.h`의 `c_max*` 상수다. 런타임 읽기도 신뢰하지 않는 입력으로 다루고, 오류의 출처는 "Environment file <경로>"다.
- 렌더러(`Renderer\EnvironmentPass`)가 경로마다 한 번 읽어 큐브 둘(`R16G16B16A16Float`)로 가지고, BRDF 표(`R16G16Float`)는 만들 때 CPU로 계산한다. 디바이스를 다시 만들면 다시 읽는다. 배경은 불투명 패스 전에 화면 전체 삼각형으로 깊이 없이 그리고, 메시와 같은 노출·톤 매핑을 거친다.
- 데모 환경은 `Assets\Environments\aarfontein_dirt_road_1k.hdr`(Poly Haven, CC0)이고, 받은 곳은 옆의 README에 있다.

**오디오.** 소리는 miniaudio(`ThirdParty\miniaudio`) 위의 오디오 모듈이다(`Audio\`). 컴포넌트는 `Audio::AudioModule`(효과음·배경음 두 그룹의 볼륨·음소거)과 아래 컴포넌트로만 소리를 쓴다.

- `Audio::AudioSource`는 클립(WAV·Ogg Vorbis 파일의 에셋 경로)을 재생한다. 속성은 그룹(`music`), 스트리밍, 시작 때 재생, 반복, 볼륨, 피치이고, `Play`(처음부터)·`Stop`·`IsPlaying`으로 다룬다. 클립은 `Start`에서 그 자리에서 읽는다. 범위 밖 속성, `Scene::AssetFilePath`가 거부하는 경로, 읽거나 디코드할 수 없는 파일은 게임오브젝트 이름과 클립을 담은 `std::runtime_error`다. 스트리밍하는 클립은 miniaudio의 작업 스레드가 재생하면서 앞부분을 디코드한다.
- `spatial`인 소스는 게임오브젝트 위치에서 들린다. 거리 감쇠는 miniaudio inverse 모델(`minDistance`·`maxDistance`·`rolloff`, 식은 `Audio\AudioSource.h`)이고, 좌우 패닝과 도플러(`dopplerFactor`)가 있다. 도플러 속도는 모듈이 프레임마다 월드 위치 차이로 구한다. 첫 프레임과 다시 활성이 된 첫 프레임은 0이고, 순간이동이 음높이를 무한히 올리지 않도록 속력에 상한이 있다(`Audio\MiniaudioAudio.cpp`의 `c_maxSpeedShare`).
- `Audio::AudioListener`는 듣는 위치다(게임오브젝트의 −z가 앞, +y가 위, 카메라와 같다). 활성인 리스너만 세고, 둘 이상이거나 리스너 없이 3D 소스가 재생 중이면 모듈이 `EndUpdate`에서 `std::runtime_error`를 던진다.
- 비활성 게임오브젝트의 소리는 그 자리에 멈추고 다시 활성이 되면 이어서 재생한다. 멈춘 동안 `IsPlaying`은 true다. 그동안의 `Play`·`Stop` 규칙은 `Audio\AudioSource.h`가 정본이다.
- 모듈은 miniaudio를 World 스레드에서만 부르고, 매 프레임 넣는 값은 오디오 스레드를 기다리지 않는 저장만 쓴다. 근거는 `Audio\MiniaudioAudio.cpp` 클래스 주석이다. 리스너의 위쪽 방향 설정은 그렇지 않아서 소스를 리스너 기준 상대 위치로 넘긴다.
- 받아들인 miniaudio 동작: 피치를 바꾸는 리샘플러 때문에 소리가 1프레임 늦게 시작하고 마지막 1프레임이 나오지 않는다. 재생 중이거나 막 멈춘 소리의 `Play`는 믹서가 미리 읽은 한 주기 뒤에 처음부터 들린다. 스트림의 처음 두 페이지 뒤에 나는 디코드 오류는 알려지지 않고 소리가 일찍 끝난다.
- 디코더는 WAV와 Vorbis(stb_vorbis)만 켠다(FLAC·MP3·인코딩 끔, `ThirdParty\miniaudio\MiniaudioLibrary.c`). 소리 파일은 신뢰하지 않는 입력이다. 시험은 잘린·손상된 파일이 예외나 정상 결과로 끝나는지만 확인하며, 디코더에 퍼징 수준의 보장은 없다(miniaudio 보안 정책은 문제를 공개 이슈로 다루고 처리가 늦을 수 있다고 적는다).
- 기본 오디오 모듈이 재생 장치를 열지 못하면 `-audio=null` 안내를 담은 예외로 끝나고, Null 모듈로 바꿔 실행하지 않는다.
- `AudioTests`는 장치 없는 miniaudio 엔진(`Audio\MiniaudioOffline.h`)으로 믹스 결과를 읽어 시험한다.
- 데모 게임의 오디오 데모는 `TechDemo\AudioDemo.cpp`가 만든다: 스트리밍 배경음과 배경음 그룹 음소거 키(`c_musicMuteKey`), 카메라 뒤를 빠르게 오가는 도플러용 엔진 소리, 물리 데모 상자의 충돌음(`ContactListener`), 여우의 발소리. 발소리는 Fox 컨트롤러의 두 번째 레이어가 첫 레이어와 같은 블렌드 트리로 이벤트만 있는 클립(`Assets\Animations\Fox*Steps.json`)을 재생해 보낸다. 소리의 출처와 라이선스는 `CustomEngine\TechDemo\Assets\Sounds\README.md`에 있다.

**게임 UI.** 화면 픽셀 위의 텍스트와 마우스 버튼이다(`UI\`). 그래픽스 모듈이 화면 스프라이트 위에 그리고, UI 모듈(`UI::UIModule`)이 클릭을 처리한다.

- 글꼴: 게임 프로젝트(`TechDemo.vcxproj`)의 `FontSource` 항목마다 `Fonts\FontConversion.props`가 `FontConverter`를 실행해 `$(OutDir)Assets\`의 같은 상대 경로에 `.font`를 쓴다. 변환 결과는 git에 올리지 않는다. 글꼴 파일은 글리프마다 부호 있는 거리장(SDF)을 단일 채널 아틀라스(`RHI::Format::R8Unorm`)에 담고, 커닝 쌍을 함께 담는다. 변환 도구가 담는 글자는 ASCII 출력 문자와 KS X 1001 한글 완성형(Windows 코드 페이지 949에서 디코드), 그리고 없는 글자를 대신하는 `.notdef`다. 커닝은 ASCII 쌍만 담는다.
- 변환 도구는 stb_truetype(`ThirdParty\stb_truetype`)로 윤곽을 읽고 곡선을 평탄화한다. 거리와 안팎(nonzero 감김)은 직접 계산하므로 CFF(3차 곡선) 글꼴도 된다. 출력 규약은 `stbtt_GetGlyphSDF`와 같다. stb_truetype은 신뢰하는 글꼴에만 쓰므로 빌드 도구에서만 쓰고 앱은 링크하지 않는다. 변환 매개변수(em 픽셀, 패딩, 아틀라스 폭 등)의 정본은 `FontConverter\FontConversion.cpp` 앞부분의 상수다.
- 앱은 글꼴 파일을 신뢰하지 않는 입력으로 읽는다. 형식은 `Fonts\FontFile.cpp` 머리 주석, 한도는 `Fonts\FontFile.h`의 `c_max*` 상수가 정본이다.
- `UI::ScreenRect`는 창 클라이언트 영역의 사각형이다. 창의 기준점(`anchor`)에서 `position` 픽셀 떨어진 곳에 사각형의 피벗(`pivot`)을 두므로, 창 크기가 바뀌어도 그 기준점에 대한 자리를 지킨다. 축은 `Sprites::ScreenSprite`와 같다(x 오른쪽, y 아래). `order`가 큰 것이 위에 그려지고, 같으면 나중 게임오브젝트가 위다. 한 게임오브젝트에서는 버튼 위에 텍스트가 그려진다.
- `UI::Text`는 사각형 안의 UTF-8 텍스트다. 글꼴(에셋 경로), 크기(em 픽셀), 색, 정렬, 줄바꿈이 있다. 배치는 `UI\TextLayout.h`가 정본이다. 픽셀 셰이더는 화면 미분으로 SDF 경계를 약 1픽셀에 걸쳐 섞으므로 크기에 상관없이 경계가 같다.
- `UI::Button`은 사각형 안의 버튼이다. 상태(Normal·Hover·Pressed)의 색으로 사각형을 칠하거나, 스프라이트 시트의 프레임에 그 색을 곱해 늘려 그린다. 클릭은 같은 게임오브젝트의 `UI::ButtonListener` 컴포넌트(§4의 `ContactListener`처럼 함께 상속한다)가 받는다. 어떤 버튼이 포인터 아래인지, 누름·떼기·취소의 규칙은 `UI\UIModule.h`가 정본이다.
- 포인터는 입력 모듈의 `GetPointer`가 준다(창 클라이언트 픽셀, 왼쪽 버튼만). 커서가 창 밖이거나, 오른쪽 버튼으로 둘러보는 중이거나, 앱이 비활성이거나, 창이 최소화됐으면 없다. 포인터가 없어지면 누름은 클릭 없이 끝난다. 키보드·게임패드로 버튼을 고르는 기능과 DPI 배율은 없다.
- 데모 게임의 UI 데모는 `TechDemo\UIDemo.cpp`가 만든다. 초당 프레임 수와 프레임 시간, 한글 조작 안내, 배경음 음소거 버튼(M 키와 같은 상태를 쓴다), 물리 데모 상자를 다시 떨어뜨리는 버튼이다. 글꼴은 Noto Sans KR Regular(SIL OFL 1.1)이고, 출처는 `CustomEngine\TechDemo\Assets\Fonts\README.md`에 있다.

**AI.** 내비 메시 길찾기와 행동 트리다. AI 플러그인(`Plugins\AI\`)이고, 내비 메시는 네임스페이스 `Navigation`, 나머지는 `AI`다. 컴포넌트는 `AI::AIModule`과 아래 컴포넌트로만 AI를 쓴다.

- 내비 메시(`Navigation::NavMesh`)는 박스·구를 복셀로 나누는 Recast 방식으로 만든다. 경사 한도, 오를 수 있는 높이(계단), 에이전트 반지름·키를 반영한다. 길찾기는 다각형 A*로 하고 funnel로 편다. 설정은 `Navigation::Settings`이고, 데모 게임의 값은 `TechDemo\AIDemo.h`의 `c_foxNavMeshSettings`가 정본이다. 입력 한도는 `Plugins\AI\NavMesh.h`의 `c_max*` 상수가 정본이다.
- AI 모듈은 Level의 첫 `NavAgent`가 시작할 때 그 Level의 내비 메시를 한 번 만든다. 입력은 Rigidbody가 없고 트리거가 아닌 `BoxCollider`·`SphereCollider`, 곧 물리가 움직이지 않는 콜라이더다(`AI::CollectNavMeshShapes`). 그 뒤 콜라이더가 바뀌어도 내비 메시는 그대로다.
- 행동 트리는 JSON 에셋이다. 블랙보드 키는 bool·int·float·Vector3이고 값이 없을 수 있다. 내장 노드는 `sequence`(실행 중이던 자식부터 이어 감), `reactiveSequence`·`reactiveSelector`(매 tick 첫 자식부터 보고, 앞 가지가 이기면 실행 중인 뒤 가지를 멈춤), `forceSuccess`, `hasValue`·`clearValue`다. 실행 규칙과 halt 순서는 `Plugins\AI\BehaviorTree.h` 머리 주석, 형식은 `Plugins\AI\BehaviorTree.cpp` 머리 주석, 한도는 `Plugins\AI\BehaviorTree.h`의 `c_max*` 상수가 정본이다. 모르는 멤버가 있는 에셋은 거부한다.
- 잎(행동·조건) 종류는 게임이 이름으로 등록해 AI 모듈을 만들 때 준다(`AI::GameObjectLeafTypes`, 데모 게임은 `TechDemo\AIDemo.cpp`의 `CreateFoxAIModule`). 잎은 자기 게임오브젝트의 컴포넌트를 쓴다. 기본 잎 `canSee`·`moveTo`·`chase`·`patrol`의 정본은 `Plugins\AI\NavigationLeaves.h`다. 트리 에셋은 경로마다 한 번 읽어 여러 에이전트가 공유하고, 노드 상태와 블랙보드는 에이전트마다 따로 가진다.
- `AI::BehaviorTreeComponent`는 `tree` 에셋의 트리를 돌린다. `OnDestroy`에서 같은 게임오브젝트의 다른 컴포넌트가 아직 있을 때 트리를 멈춘다. `AI::Waypoint`는 순찰 경로의 한 점이고, `next`로 다음 점을 가리킨다.
- `AI::NavAgent`는 목적지 요청마다 식별자를 돌려주고, 경로를 따라 게임오브젝트를 키네마틱으로 옮긴다. 가속·감속·도착 판정을 하고, 진행 방향으로 돈다. 높이는 내비 메시를 따르지만, 한 프레임에 바뀌는 양은 수평 이동에 비례한 한도까지만 허용한다. 그래서 다각형 경계 근처에서 메시 높이가 튀어도 순간이동하지 않는다. `Stop`은 자기 요청만 멈추므로, 잎이 halt될 때 다른 잎의 요청을 지우지 않는다. 루트 게임오브젝트여야 하고 Rigidbody가 있으면 키네마틱이어야 하므로, 상자를 밀고 상자에 밀리지 않는다.
- `AI::Sight`는 거리, 시야각, `PhysicsModule::Raycast` 가림으로 대상 게임오브젝트를 본다. 자기 콜라이더는 레이어 마스크로 뺀다.
- 데모 게임의 AI 데모는 `TechDemo\AIDemo.cpp`가 만든다. 여우가 단상·경사로·계단을 지나는 순찰점을 돌다가 카메라를 보면 쫓고, 놓치면 마지막에 본 곳에 갔다가 순찰로 돌아간다. 트리는 `Assets\AI\FoxTree.json`이다. `FoxDemoDriver`가 `NavAgent`의 속도를 애니메이터 `speed`로 바꿔 넣어, 걷기·달리기 클립의 발이 바닥에서 미끄러지지 않는 속도에 맞춘다.

## 4. 리플렉션

Unreal의 UHT처럼 코드 생성기가 헤더를 읽어 등록 코드를 만든다. 생성기는 C++로 만든다.

- 리플렉션할 클래스에는 `CLASS()`와 `GENERATED_BODY()`, 속성에는 `PROPERTY()`를 붙인다.
- 빌드 전에 생성기가 헤더를 읽어 타입 이름, 부모 타입, 속성(이름, 타입, 위치), 이름으로 객체를 만드는 함수를 담은 코드를 만든다.
- Level 저장·불러오기와 에디터의 속성 편집은 이 정보만 쓴다. 컴포넌트마다 저장 코드를 따로 쓰지 않는다.
- 저장할 때 다른 객체를 가리키는 포인터는 Level 안의 번호로 바꿔 쓰고, 불러올 때 다시 포인터로 잇는다.
- 속성은 선언한 클래스 이름 아래에 속성 이름을 키로 저장하고, 값은 타입에 맞는 JSON 모양(bool·숫자·문자열, 벡터·쿼터니언은 숫자 배열, 포인터는 id나 null)으로 쓴다. 불러올 때 값의 모양이 속성 타입에 맞지 않으면(종류가 다름, 정수 범위 밖, 정수 자리에 소수) 그 속성을 건너뛴다. 그래서 컴포넌트에 속성을 더하거나 빼도 전에 저장한 Level을 읽을 수 있다(없어진 속성은 건너뛰고, 새 속성은 기본값). 부모와 자식 클래스가 같은 이름의 속성을 가져도 된다. 클래스 이름을 바꾸면 그 클래스의 저장된 속성은 건너뛰고, 컴포넌트 타입 이름이 없으면 불러오기가 오류를 낸다.
- 포인터 속성은 같은 Level의 게임오브젝트·Transform·컴포넌트나 null만 가리킬 수 있다. 다른 Level이나 Level 밖을 가리키면 저장이 오류를 낸다. `Destroy` 표시된 게임오브젝트·컴포넌트는 저장하지 않고, 그것을 가리키는 포인터는 null로 저장한다.
- 파일은 신뢰하지 않는 입력으로 다룬다. JSON이 아니거나, 형식·버전이 다르거나, 필요한 멤버가 없거나 종류가 다르거나, id가 겹치거나, 없는 타입을 적은 데이터는 출처 이름(파일이면 `Level file <경로>`, 바이트면 `Level data`)·위치·이유를 적은 예외로 거절한다. 파일 모양은 `Scene\LevelFile.cpp` 머리 주석이 정본이다. JSON에 없는 값(유한하지 않은 실수, UTF-8이 아닌 문자열)은 저장이 오류를 낸다. `Reflection::PropertyType`에 타입을 더하면 `LevelFile.cpp`가 그 타입을 읽고 쓰기 전까지 빌드가 실패한다.
- 생성된 코드는 소스와 따로 두고 손으로 고치지 않는다.
- 생성기는 솔루션 안의 프로젝트다. 리플렉션을 쓰는 프로젝트를 컴파일하기 전에 먼저 빌드되고 실행된다. 생성된 파일은 중간 산출물 폴더에 두고 저장소에 넣지 않는다.
- 헤더는 생성기가 직접 읽는다. C++ 문법 전체가 아니라 표시(`CLASS()`, `PROPERTY()` 등)가 붙은 선언만 알아본다. UHT도 자체 파서를 쓴다. 알아보지 못하는 형태의 선언에 표시가 붙어 있으면 파일과 줄을 적은 오류로 빌드를 멈춘다.

**쓰는 법.**
- 리플렉션을 쓰는 프로젝트는 `Reflection\Reflection.props`를 `Microsoft.Cpp.targets`보다 앞(`ExtensionSettings` 그룹)에서 가져온다. 생성기 빌드, 헤더 읽기, `$(IntDir)Reflection\<헤더 이름>.generated.cpp` 생성과 컴파일, Clean이 여기서 처리된다.
- 생성된 파일은 미리 컴파일된 헤더 없이 컴파일된다. 생성기가 읽는 헤더는 `pch.h`에 기대지 않고 쓰는 것을 스스로 포함한다(Windows 헤더가 필요한 타입은 전방 선언하고 정의는 `.cpp`에 둔다).
- 런타임은 `Reflection\Reflection.h` 헤더 하나다. `TypeInfo`(이름, 크기, 부모, 속성 목록, 만들기), `PropertyInfo`(이름, 타입, 값 읽기·쓰기), `FindType(이름)`.
- `CLASS()` 클래스는 가상 함수를 가진 클래스이고, 부모는 리플렉션된 클래스 하나이거나 없다. Unreal 인터페이스처럼 부모 뒤에 인터페이스를 여러 개 둘 수 있다(`class X : public Parent, public I1, public I2`). 인터페이스는 리플렉션되지 않고, 데이터 없이 가상 함수만 가지며, 소멸자가 public이 아니다(그것으로 지우지 않는다). 리플렉션 사슬(부모 타입, 속성, Level 저장)은 첫 번째 기반만 따른다. 인터페이스를 가진 객체는 `dynamic_cast`로 찾는다. 생성된 코드가 이 조건을 `static_assert`로 검사해 헤더의 그 줄에서 빌드를 멈춘다(`Reflection::Interface`가 정본). 상속은 모두 `public`이고 템플릿·가상 상속은 받지 않는다. `GENERATED_BODY()`는 클래스 본문 맨 앞에 둔다.
- 속성 타입: `bool`, `int32_t`, `uint32_t`, `float`, `Math::Vector2/3/4`, `Math::Quaternion`, `std::string`, 리플렉션된 클래스를 가리키는 포인터. private 속성도 된다.
- 실행 시 타입 확인에 RTTI(`dynamic_cast`)를 쓴다.
- 정적 라이브러리에 `CLASS()` 클래스를 두면, 아무도 참조하지 않는 생성 파일은 링크에서 빠져 이름으로 찾을 수 없다. 그때는 그 라이브러리를 `/WHOLEARCHIVE`로 링크한다.

## 5. 지금 코드와의 관계

GameObject·Component·Transform·Level·World·LevelFile은 `Scene\`에 있고 `SceneTests`가 시험한다. 물리 모듈과 물리 컴포넌트는 `Physics\`에 있고 `PhysicsTests`가 시험한다. 오디오 모듈과 `AudioSource`·`AudioListener`는 `Audio\`에 있고 `AudioTests`가 시험한다. UI 모듈과 `ScreenRect`·`Text`·`Button`·텍스트 배치는 `UI\`, 글꼴 파일 읽기·쓰기는 `Fonts\`, 글꼴 변환 도구는 `FontConverter\`에 있고 모두 `UITests`가 시험한다. 애니메이션 모듈과 `Animator`는 `Plugins\Animation\`에 있고 `AnimationTests`가 시험한다. 내비 메시 생성과 길찾기는 `Plugins\AI\`(네임스페이스 `Navigation`)에 있고 `NavigationTests`가 시험한다. AI 모듈, 행동 트리, `NavAgent`·`Sight`·`BehaviorTreeComponent`·`Waypoint`는 `Plugins\AI\`에 있고 `AITests`가 시험한다. 네트워크 모듈은 `Plugins\Network\`에 있고 `NetworkTests`가 시험한다. 파티클은 기능 문서([usage/particles.md](usage/particles.md), [internals/particles.md](internals/particles.md))에 있다. 프리팹도 기능 문서([usage/prefabs.md](usage/prefabs.md), [internals/prefabs.md](internals/prefabs.md))에 있다. 스프라이트 컴포넌트·시트·PNG 읽기는 `Sprites\`, 스프라이트 트랙은 `Plugins\Animation\`에 있고 `SpriteTests`가 시험한다(스프라이트 트랙은 `AnimationTests`도). 메시 파일 읽기·쓰기와 뼈대는 `Meshes\`, glTF 변환 도구는 `MeshConverter\`에 있고 둘 다 `MeshTests`가 시험한다. 조명 컴포넌트와 `CollectLights`는 `Scene\LightComponents`에 있고 `SceneTests`가 시험한다. 캐스케이드와 스포트·점 그림자 행렬 계산은 `Scene\ShadowCascades.h`·`Scene\SpotPointShadows.h`에 있고 `MathTests`가 시험한다. 빌보드 행렬과 그림자 빌보드 회전은 `Sprites\Billboard.h`에 있고 `SpriteTests`가 시험한다. 환경 컴포넌트와 `FindEnvironment`는 `Scene\EnvironmentComponent`에 있고 `SceneTests`가 시험한다. `.hdr` 읽기·큐브 필터링·BRDF 표·환경 파일은 `Environments\`, 변환 도구는 `EnvironmentConverter\`에 있고 `EnvironmentTests`가 시험한다. 에셋 경로 검사는 `Scene\AssetPath`에 있다. 로그·콘솔은 기능 문서([usage/logging.md](usage/logging.md), [internals/logging.md](internals/logging.md))에 있다. 데모 게임의 장면은 `TechDemo\TechDemo.cpp`의 `CreateScene`이 만든다.

| 지금 코드 | 이 구조에서 |
|---|---|
| `Scene::Camera`, `Scene::CameraController` | `CameraComponent`(시야각·가까운·먼 거리)와 그것을 입력으로 움직이는 `FreeCameraController`가 데이터·계산으로 쓴다 |
| `Scene::DirectionalLight` 등 조명 구조체 | `CollectLights`가 조명 컴포넌트를 이 배치로 모아 셰이더에 넘긴다(`Renderer\Lighting.hlsli`가 같은 배치) |
| `WorldRenderer` | `MeshRenderer`가 있는 활성 게임오브젝트마다 그 월드 행렬로 큐브(`mesh`가 빈 것)나 메시(`MeshPass`)를, `SkinnedMeshRenderer`가 있으면 스키닝 메시(`MeshPass`)를 그리고, 이어서 월드 스프라이트를 그린다(`SpritePass`). 그다음 깊이 버퍼를 읽기 전용으로 바꿔 플러그인 패스(`WorldPass`, 파티클 플러그인의 `ParticlePass`), 화면 스프라이트, UI를 그린다. 매 프레임 조명을 모아 프레임 상수와 조명 버퍼에 쓴다. 그림자 맵 전에 파티클을 컴퓨트로 움직인다. 그림자를 드리우는 조명이 있으면 먼저 그 그림자 맵(방향광은 캐스케이드마다, 스포트는 한 장, 점은 여섯 면)에 큐브·메시·컷아웃 스프라이트·그림자를 켠 파티클의 깊이를 그린다. 활성인 첫 환경이 있으면 배경을 먼저 그린다(`EnvironmentPass`). 카메라는 활성인 첫 `CameraComponent`다. 데모의 큐브 회전은 `Rotator` 컴포넌트(`TechDemo\Rotator.h`)가 한다 |
| `Input`, `RHI` | 입력 모듈(`Modules\Win32Input.cpp`)과 RHI 그래픽스 모듈(`Modules\RhiGraphics.cpp`)이 쓴다. 컴포넌트는 입력을 `Input::InputModule`로 본다 |
| `Math` | 바뀌지 않는다 |
