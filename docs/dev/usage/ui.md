# 게임 UI (사용법)

화면 픽셀 위치의 텍스트와 버튼이다. 텍스트는 빌드 때 만든 SDF 글꼴로 그리고, 버튼은 포인터(마우스)로 누른다. 기준점(anchor)을 두어 창 크기가 바뀌어도 모서리나 가운데에 붙어 있다.

엔진 내부 구조는 [internals/ui.md](../internals/ui.md)에 있다. 화면 스프라이트는 [usage/sprites.md](sprites.md)에 있다.

## 쓰는 법

### 빌드 변환

게임 프로젝트에 글꼴마다 `FontSource` 항목을 적는다. 프로젝트는 `..\Fonts\FontConversion.props`를 가져와야 한다.

```xml
<FontSource Include="Assets\Fonts\NotoSansKR-Regular.otf" />
```

- **입력:** TrueType이나 OpenType 글꼴(glyf·CFF 윤곽).
- **출력:** `$(OutDir)Assets\`의 같은 상대 경로에 `.font`가 생긴다(결과는 git에 올리지 않는다). 빌드 출력에 글리프 수·커닝 쌍 수·아틀라스 크기가 나온다.
- **글자:** ASCII(U+0020~U+007E)와 KS X 1001 한글 2,350자다. 이 밖의 글자는 글꼴의 .notdef 글리프로 그린다. 글꼴에 이 글자 중 하나라도 없으면 변환이 실패한다.
- **커닝:** ASCII 쌍만 담는다.

### ScreenRect

UI 컴포넌트의 화면 사각형이다. Text와 Button은 같은 게임오브젝트에 `UI::ScreenRect`가 있어야 한다. 트랜스폼은 쓰지 않는다.

| 속성 | 뜻 |
|---|---|
| `anchor` | 창 안의 기준점. (0,0) 왼쪽 위 ~ (1,1) 오른쪽 아래 |
| `pivot` | 사각형 안의 기준점. 같은 범위 |
| `position` | pivot이 anchor에서 떨어진 픽셀(x 오른쪽, y 아래), 유한한 값 |
| `size` | 사각형 크기(픽셀), 유한한 0 이상 |
| `order` | 큰 값이 위에 그려진다. 같으면 나중 게임오브젝트가 위이고, 한 게임오브젝트에서는 버튼 위에 텍스트가 그려진다 |

```cpp
// 오른쪽 아래 모서리에서 16픽셀 안쪽에 200 × 48 버튼
UI::ScreenRect* rect = gameObject.AddComponent<UI::ScreenRect>();
rect->anchor = { 1.0f, 1.0f };
rect->pivot = { 1.0f, 1.0f };
rect->position = { -16.0f, -16.0f };
rect->size = { 200.0f, 48.0f };
```

### Text

| 속성 | 뜻 |
|---|---|
| `font` | 글꼴 파일 에셋 경로(예: `Fonts/NotoSansKR-Regular.font`). 비면 그리지 않는다 |
| `text` | UTF-8. `\n`은 줄바꿈 |
| `size` | em 픽셀(CSS 글꼴 크기처럼), 유한한 양수 |
| `color` | 선형 색, 알파는 미리 곱하지 않음, 성분마다 0~1 |
| `alignment` | 사각형 안에서 줄을 놓는 곳. (0,0) 왼쪽 위 ~ (1,1) 오른쪽 아래 |
| `wrap` | 사각형 너비에 맞춰 공백에서 줄을 나눈다 |

### Button과 ButtonListener

| 속성 | 뜻 |
|---|---|
| `normalColor`, `hoverColor`, `pressedColor` | 상태별 색. 선형, 성분마다 0~1 |
| `sheet`, `frame` | 스프라이트 시트와 프레임. 비면 단색 사각형이고, 있으면 프레임을 사각형에 늘려 상태 색을 곱한다(9-slice 없음) |

클릭은 같은 게임오브젝트의 `UI::ButtonListener` 컴포넌트가 받는다. 버튼 위에 글자를 쓰려면 같은 게임오브젝트에 Text를 붙인다.

```cpp
CLASS()
class StartButton : public Scene::Component, public UI::ButtonListener
{
	GENERATED_BODY()
public:
	void OnButtonClicked(UI::Button& button) override { /* ... */ }
};
```

- **누르는 규칙:** 왼쪽 버튼을 누른 곳의 버튼이 누름을 잡는다. 뗄 때 포인터가 그 버튼 위에 있으면 클릭이다(그 사이 포인터가 어디로 갔든 상관없다).
- **누름이 끝나는 경우:** 포인터가 사라질 때(카메라를 둘러보는 동안 등), 버튼이 비활성이 되거나 삭제될 때 클릭 없이 끝난다.
- **포인터 아래 버튼:** 화면에 맨 위로 그려진 버튼이다(`order`, 같으면 게임오브젝트 순서).
- **상태:** `GetState()`는 `Normal`·`Hover`·`Pressed`다.

## 한도와 함정

- **오류:** 범위 밖 값, ScreenRect가 없는 게임오브젝트, UTF-8이 아닌 텍스트, 시트 없는 `frame`은 게임오브젝트 이름을 담은 `std::runtime_error`다. 읽을 수 없는 글꼴·시트, 시트에 없는 프레임도 `std::runtime_error`다.
- **한 프레임 한도:** 버튼과 글리프를 합쳐 `CustomEngine::UIPass::c_maxQuadsPerFrame`개까지 그린다.
- **글꼴 파일 한도:** `Fonts\FontFile.h`의 `c_max*`가 정본이다.
- **잘라내기 없음:** 사각형 밖으로 나간 글자도 그대로 그린다. 스크롤 텍스트를 쓸 때 잘라내기를 넣는다(`UI\TextLayout.h`의 `shortcut:`).
- **글꼴 입력:** 글꼴 원본은 신뢰하는 파일이어야 한다. stb_truetype이 오프셋을 검사하지 않기 때문이다. 런타임의 `.font` 읽기는 신뢰하지 않는 입력으로 다룬다.
- **겹친 윤곽:** 윤곽이 겹치는 글꼴은 겹친 곳이 옅어진다(`FontConverter\FontConversion.h`의 `shortcut:`). Noto Sans KR Regular에는 겹침이 없다.
- **입력·조작:** 키보드·게임패드 포커스 이동, 텍스트 입력 칸, 레이아웃 컨테이너는 없다.
- **고DPI:** 픽셀은 클라이언트 영역의 물리 픽셀이다. 창은 DPI가 바뀌면 크기를 따라가지만, UI 크기에 DPI 배율을 곱하지는 않는다.

## 프레임 시점

- 클릭: UI 모듈의 `Simulate`(PrePhysics 갱신 뒤, DuringPhysics 갱신 전)에서 그 프레임의 입력으로 누른다. 물리 `Simulate`보다 먼저다.
- 그리기: 그래픽스 모듈의 `Render`가 모든 것 위에 그린다(화면 스프라이트보다 위).
- 글꼴은 처음 그릴 때 경로마다 한 번 읽는다.

## 데모

`TechDemo\UIDemo.cpp`가 만든다.

- 왼쪽 위 프레임 통계(`FrameStats`), 왼쪽 아래 조작 안내(한글)
- 오른쪽 위 배경음 음소거 버튼(`MusicMuteButton`, 단색, 음소거 키와 같은 상태를 쓴다)
- 그 아래 상자 다시 떨어뜨리기 버튼(`BoxDropButton`, 스프라이트 시트 프레임)

글꼴의 출처와 라이선스(SIL OFL 1.1)는 `Assets\Fonts\README.md`와 `OFL.txt`에 있다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `UI\ScreenRect.*`, `Text.*`, `Button.*`, `ButtonListener.h`, `UIModule.*` | 컴포넌트, 클릭 처리 | `UITests` |
| `UI\TextLayout.*` | UTF-8 디코드, 줄 배치 | `UITests` |
| `FontConverter\`, `Fonts\` | 글꼴 변환 도구, 글꼴 파일, 빌드 규칙 | `UITests` |
| `Renderer\UIPass.*`, `UI.hlsli`, `UIMeshShader.hlsl`, `UIPixelShader.hlsl` | 그리기 | `RHID3D12Tests` |
