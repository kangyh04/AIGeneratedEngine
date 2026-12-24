# 게임 프로젝트와 플러그인 (사용법)

## 하는 일

엔진(`CustomEngine.lib`, 정적 라이브러리)이 앱 셸을 가진다. 창, 메시지 루프, 모듈 생성, 명령줄 옵션, 최상위 오류 처리, CPU 검사, 콘솔 로그가 여기에 있다. 게임 실행 파일은 장면을 만드는 함수와 게임 컴포넌트, 쓸 플러그인만 준다.

- **엔진 모듈(항상 있음):** 프리팹, 입력, UI, 그래픽스, 물리, 오디오, 공간, 저장.
- **플러그인(게임이 골라 켬):** AI(내비 메시·길찾기·행동 트리·시야), 애니메이션(클립·Animator·스프라이트 트랙), 파티클, 네트워크. 플러그인마다 정적 라이브러리가 하나씩이고(`CustomEngine\Plugins\<이름>\`), 게임은 쓰는 것만 참조·링크한다.
- 데모 게임은 `CustomEngine\TechDemo\`(`TechDemo.exe`)다.

## 쓰는 법

게임의 `wWinMain`은 `RunGame` 한 줄이다. `Game`과 플러그인 배열은 네임스페이스 범위의 `constexpr` 변수로 둔다. 이유는 [internals/game-project.md](../internals/game-project.md)의 "진입과 AVX"에 있다.

```cpp
#include "..\App.h"
#include "..\Plugins\Animation\AnimationPlugin.h"
#include "..\Plugins\Particles\ParticlePlugin.h"

using namespace CustomEngine;

namespace
{
	void CreateScene(Scene::World& world, const std::filesystem::path& assetRoot)
	{
		Scene::Level& level = world.AddLevel();
		// 게임오브젝트와 컴포넌트를 만든다. assetRoot는 실행 파일 옆 Assets\ 폴더다.
	}

	constexpr Plugin c_plugins[] = { Animation::c_plugin, Particles::c_plugin };
	constexpr Game c_game = { .windowTitle = L"MyGame", .createScene = CreateScene, .plugins = c_plugins };
}

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int showCommand)
{
	return RunGame(instance, showCommand, c_game);
}
```

- `Game::windowTitle`은 창 제목이자 오류 메시지 박스의 제목이고, 세이브 폴더 이름이다(`Saved Games\<windowTitle>`). 그래서 ASCII 글자·숫자·`_`·`-`만 쓸 수 있다([save-load.md](save-load.md)).
- `Game::createScene`은 프리팹 모듈을 넣은 뒤, 창과 다른 모듈보다 먼저 한 번 불린다.
- `Game::plugins`의 순서가 플러그인 모듈과 렌더 패스의 순서다.
- `Game::inputActions`는 액션 파일의 에셋 경로다(예: `.inputActions = "Input/Actions.json"`). 적지 않으면 액션이 없는 게임이다([input.md](input.md)).
- `Game::lightLimits`는 시작할 때의 조명 상한이다. 적지 않으면 기본값이다([lighting.md](lighting.md)의 "조명 상한").

### 플러그인 서술자

| 플러그인 | 서술자 | 헤더 |
|---|---|---|
| 애니메이션 | `Animation::c_plugin`(트랙 종류 `sprite` 등록, 애니메이션 모듈) | `Plugins\Animation\AnimationPlugin.h` |
| 파티클 | `Particles::c_plugin`(파티클 모듈, 렌더 패스) | `Plugins\Particles\ParticlePlugin.h` |
| 네트워크 | `Network::c_plugin`(Null 네트워크 모듈) | `Plugins\Network\NetworkPlugin.h` |
| AI | 없음. 게임이 내비 메시 설정과 행동 트리 잎 종류를 정해 `AI::CreateAIModule`을 부르는 함수를 쓰고 `{ .createModule = <그 함수> }`로 넣는다 | `Plugins\AI\AIModule.h` |

AI 예: `TechDemo\AIDemo.cpp`의 `CreateFoxAIModule`(설정 `c_foxNavMeshSettings`는 `TechDemo\AIDemo.h`).

`CustomEngine::Plugin`(`Plugin.h`)은 함수 포인터 셋이고, null이면 그것을 더하지 않는다.
- `registerGlobals`: 프로세스 전역 등록.
- `createModule`: World 모듈 하나.
- `createWorldPass`: 렌더러 패스 하나(`Renderer\WorldPass.h`).

새 플러그인도 이 구조체를 채워 넘긴다.

## 프로젝트 설정

`TechDemo\TechDemo.vcxproj`가 정본이다. 새 게임 프로젝트에 필요한 것:

- **기본 설정:** Application, x64, C++20, `/arch:AVX2`, `/bigobj /utf-8`, 서브시스템 Windows.
- **include·PCH:** include 경로는 `$(ProjectDir)..\`(엔진 소스 루트)다. PCH는 엔진 `pch.h`이고, `..\pch.cpp`를 Create로 컴파일한다.
- **참조:** `ProjectReference`는 `..\CustomEngine.vcxproj`와 쓰는 플러그인 프로젝트마다 하나씩이다. RHID3D12·miniaudio는 엔진 참조를 따라 함께 링크된다.
- **링커:** `/WHOLEARCHIVE:CustomEngine.lib`와 쓰는 플러그인 lib마다 `/WHOLEARCHIVE:<이름>.lib`를 준다. 없으면 Level·프리팹 JSON에서 이름으로만 만들어지는 컴포넌트(예: `Particles::ParticleSystem`)의 리플렉션 등록이 빠지고, 불러오기가 `there is no type ...`로 실패한다.
- **확장 설정:** `..\Reflection\Reflection.props`(게임 컴포넌트에 `CLASS()`가 있으면)를 넣는다. 쓰는 변환에 따라 `..\Meshes\MeshConversion.props`, `..\Environments\EnvironmentConversion.props`, `..\Fonts\FontConversion.props`, `..\Json\JsonConversion.props`도 넣는다.
- **매니페스트:** `<Manifest Include="..\CustomEngine.manifest" />`(Per-Monitor V2 DPI).
- **에셋:** `<게임>\Assets\` 아래에 둔다. vcxproj에 파일마다 복사(`CopyFileToFolders`) 또는 변환(`JsonSource`·`MeshSource`·`EnvironmentSource`·`FontSource`) 항목을 적는다([art/resources.md](../../art/resources.md)). 와일드카드는 쓰지 않는다. 출력은 `$(OutDir)Assets\`이고, 엔진은 실행 파일 옆 `Assets\`를 에셋 루트로 쓴다.
- **솔루션:** `CustomEngine.slnx`에 `<Project Path="<게임>/<게임>.vcxproj" />`를 더한다. VS에서 F5로 띄우려면 시작 프로젝트를 그 게임으로 정한다(솔루션 파일에 저장되지 않는 사용자 설정).
- **출력 폴더:** OutDir를 정하지 않으면 `CustomEngine\x64\<구성>\`이다. 엔진·플러그인 셰이더 `.cso`와 `debug-layer.log`(Debug)가 실행 파일 옆에 생긴다.

## 명령줄

| 옵션 | 뜻 |
|---|---|
| `-graphics=<이름>`, `-physics=<이름>`, `-broadphase=<이름>`, `-audio=<이름>` | 모듈 구현을 고른다. 이름과 기본값은 `App.cpp`의 `c_graphicsModules`·`c_physicsModules`·`c_broadPhases`·`c_audioModules` |
| `-msaa=<표본 수>` | 장면을 픽셀마다 표본 몇 개로 그릴지 고른다. 값과 기본값은 `App.cpp`의 `c_sampleCounts`([antialiasing.md](antialiasing.md)) |
| `-vsync=<on\|off>` | `off`면 모니터를 기다리지 않고 바로 표시한다. 화면이 갈라져 보일 수 있으므로 성능을 잴 때 쓴다. 기본값은 `on` |
| `-frametimes` | 프레임 시간과 GPU 시간을 로그와 `frame-times.csv`에, CPU 단계별 시간을 `frame-phases.csv`에 남긴다([frame-timing.md](frame-timing.md)) |
| `-console` | Release에서도 콘솔 로그 창을 연다([logging.md](logging.md)) |
| `-savecheck=<K>,<M>` | 불러온 게임이 저장한 게임과 똑같이 이어지는지 검사하고 끝낸다([save-load.md](save-load.md)) |

아는 옵션에 모르는 값을 주거나 같은 옵션을 두 번 주면 오류로 끝난다. 모르는 옵션은 무시한다.

## 한도와 함정

- `registerGlobals`는 프로세스에서 한 번만 불린다. 같은 서술자를 `plugins`에 두 번 넣으면 애니메이션 플러그인의 `RegisterTrackKind`가 `std::logic_error`("registered already")를 던져 시작하지 못한다.
- 플러그인 모듈은 그래픽스 모듈 다음, 물리 모듈 앞에 `plugins` 순서로 들어간다. 같은 프레임 지점(`Simulate`·`Animate`·`EndUpdate` 등)의 모듈은 넣은 순서로 불리므로, 순서를 바꾸면 같은 지점 안의 실행 순서가 바뀐다.
- 엔진 코드는 플러그인을 모른다. 엔진에서 플러그인 헤더를 include하거나 플러그인끼리 include하지 않는다.
- `wWinMain`에는 `RunGame` 호출 말고 다른 코드를 두지 않는다. AVX2·FMA를 지원하지 않는 CPU에서는 오류 메시지 박스를 보이고 끝나야 하는데, 다른 코드가 있으면 검사 전에 AVX 명령이 실행될 수 있다.

## 프레임 시점

1. `RunGame`이 CPU를 검사한다.
2. 콘솔을 연다(Debug 또는 `-console`).
3. COM을 초기화한다.
4. 플러그인마다 `registerGlobals`를 부른다.
5. `App`을 만든다.
6. `App` 생성자가 다음 순서로 진행한다.
   1. 모듈을 고른다.
   2. 액션 파일을 읽는다.
   3. 프리팹 모듈을 넣는다.
   4. `createScene`을 부른다.
   5. 창을 만든다.
   6. 입력·UI·그래픽스(패스 목록 포함) 모듈을 넣는다.
   7. 플러그인 모듈을 넣는다.
   8. 물리·오디오·공간·저장 모듈을 넣는다.
7. 렌더 패스는 렌더러를 만들 때마다(디바이스를 다시 만들 때도) 플러그인 순서로 새로 만든다.

## 관련 소스와 시험

- `App.h`·`App.cpp`(`Game`, `RunGame`, 모듈 순서), `Plugin.h`, `Renderer\WorldPass.h`, `Plugins\*\*Plugin.h`, `TechDemo\TechDemo.cpp`·`TechDemo.vcxproj`.
- 시험 프로젝트는 필요한 엔진·플러그인 소스를 직접 컴파일하고 엔진 lib를 링크하지 않는다. 에셋을 읽는 시험은 `CustomEngine\TechDemo\Assets\`를 읽는다.
