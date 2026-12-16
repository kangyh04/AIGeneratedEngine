# 개발 시작하기

엔진을 빌드하고 데모 게임을 띄운 뒤, 기능을 더하는 순서를 적었다. 구조는 [engine-architecture.md](engine-architecture.md)에, 기능마다의 사용법은 [README.md](README.md)의 기능 문서 표에 있다.

## 준비물

- **OS:** Windows x64.
- **Visual Studio:** C++ 데스크톱 개발 워크로드가 필요하다. 도구 집합과 Windows SDK 버전은 `CustomEngine\CustomEngine.vcxproj`의 `PlatformToolset`·`WindowsTargetPlatformVersion`이 정본이다.
- **CPU:** AVX2와 FMA가 필요하다. 없으면 실행 파일이 오류 메시지 박스를 보이고 끝난다([usage/game-project.md](usage/game-project.md)의 "한도와 함정").
- **GPU:** [rhi-design.md](rhi-design.md) §2의 요구 사항 표를 따른다(메시 셰이더, 바인드리스, Enhanced Barriers 등).
- **외부 라이브러리:** 패키지 관리자를 쓰지 않는다. 쓰는 라이브러리는 저장소 루트 `ThirdParty\`에 소스로 들어 있고, 폴더마다 출처·라이선스를 적은 `README.md`가 있다.

## 빌드

솔루션은 `CustomEngine\CustomEngine.slnx`이고, 플랫폼은 x64 하나, 구성은 Debug·Release다.

- **VS에서:** 솔루션을 열고 시작 프로젝트를 `TechDemo`로 정한다. 시작 프로젝트는 솔루션 파일에 저장되지 않는 사용자 설정이다.
- **명령줄에서:** VS 개발자 명령 프롬프트에서 저장소 루트를 기준으로 실행한다.

```bat
msbuild CustomEngine\CustomEngine.slnx -p:Configuration=Debug -p:Platform=x64 -m
msbuild CustomEngine\CustomEngine.slnx -p:Configuration=Release -p:Platform=x64 -m
```

빌드가 하는 일:
- **리플렉션:** 리플렉션을 쓰는 프로젝트를 컴파일하기 전에 생성기(`ReflectionGenerator`)를 빌드해 실행한다. 생성기는 헤더의 `CLASS()`·`PROPERTY()`·`STATE()` 선언을 읽어 등록 코드를 만든다([engine-architecture.md](engine-architecture.md) §4).
- **에셋 변환:** 변환 도구(`MeshConverter`·`TextureConverter`·`EnvironmentConverter`·`FontConverter`·`JsonConverter`)가 게임의 에셋을 엔진 형식으로 바꾼다. Release는 JSON 에셋을 바이너리로 바꾼다([art/resources.md](../art/resources.md)).
- **실행 파일:** 엔진(정적 라이브러리), 플러그인, 데모 게임, 시험 실행 파일을 빌드한다.

빌드 결과는 `CustomEngine\x64\<구성>\`에 생긴다.

| 결과 | 내용 |
|---|---|
| `TechDemo.exe` | 데모 게임 |
| `<이름>Tests.exe` | 시험 실행 파일(아래 "시험") |
| `*.cso` | 컴파일한 셰이더. 실행 파일 폴더에서 읽는다 |
| `Assets\` | 게임의 `Assets\`를 복사·변환한 것. 앱은 실행 파일 옆 `Assets\`를 에셋 루트로 쓴다 |

## 실행

- `TechDemo.exe`를 띄운다. 조작은 화면 왼쪽 아래에 나오고, 데모 장면과 조작 목록은 [design/production-master.md](../design/production-master.md)의 "테크데모"에도 있다.
- **콘솔 로그:** Debug는 콘솔 창을 늘 열고, Release는 `-console`을 줄 때 연다([usage/logging.md](usage/logging.md)).
- **디버그 레이어:** Debug는 D3D12 디버그 레이어를 켜고, 종료할 때 실행 파일 옆 `debug-layer.log`에 메시지를 쓴다. 메시지가 없으면 `0 messages` 한 줄이다. 변경 뒤에도 이 상태를 유지한다.
- **명령줄 옵션:** 모듈 구현(`-graphics`·`-physics`·`-broadphase`·`-audio`), MSAA 표본 수(`-msaa`), 콘솔(`-console`), 저장·불러오기 검사(`-savecheck`)가 있다. 뜻과 값은 [usage/game-project.md](usage/game-project.md)의 "명령줄" 절이다.
- **게임 저장:** 데모의 저장 키는 `Saved Games\TechDemo\`에 슬롯 파일을 만든다([usage/save-load.md](usage/save-load.md)).

## 시험

- 시험 프로젝트는 `CustomEngine\<이름>Tests\`이고 외부 시험 라이브러리를 쓰지 않는다. 실행 파일마다 `<검사 수> checks, <실패 수> failed`를 출력하고, 실패가 있으면 0이 아닌 종료 코드로 끝난다.
- 시험은 필요한 엔진·플러그인 소스를 직접 컴파일하고 엔진 라이브러리를 링크하지 않는다. 에셋을 읽는 시험은 `CustomEngine\TechDemo\Assets\`를 읽는다.
- Debug·Release 둘 다 돌린다. Git Bash 예:

```bash
for t in CustomEngine/x64/Debug/*Tests.exe; do "$t" > /dev/null || echo "FAILED: $t"; done
```

## 소스 구조

엔진 소스는 `CustomEngine\` 아래 폴더로 나뉜다. 폴더마다 해당 기능 문서의 "관련 소스와 시험" 절이 파일을 가리킨다.

| 폴더 | 내용 | 문서 |
|---|---|---|
| `Scene\` | 게임오브젝트·컴포넌트·Transform·Level·World, Level 파일, 카메라·조명·메시·후처리 컴포넌트, 프리팹·저장 모듈 | [engine-architecture.md](engine-architecture.md) |
| `Reflection\`, `ReflectionGenerator\` | 리플렉션 런타임과 헤더를 읽는 생성기 | [engine-architecture.md](engine-architecture.md) §4 |
| `Math\` | SIMD 수학 라이브러리 | [math-design.md](math-design.md) |
| `RHI\`, `RHID3D12\` | 그래픽 API 추상화와 D3D12 백엔드 | [rhi-design.md](rhi-design.md), [rhi-mapping.md](rhi-mapping.md) |
| `Renderer\` | 렌더 패스와 셰이더 | 기능 문서마다(조명·그림자·후처리 등) |
| `Modules\` | 플랫폼에 기대는 모듈 구현(Win32 입력, RHI 그래픽스, Null 구현) | [engine-architecture.md](engine-architecture.md) §3 |
| `Physics\`, `Spatial\`, `Audio\`, `Input\`, `UI\`, `Sprites\` | 엔진 모듈과 그 컴포넌트 | 기능 문서 |
| `Meshes\`, `Textures\`, `Environments\`, `Fonts\`, `Json\`, `Animation\` | 에셋 파일 형식과 읽기(곡선·뼈대 클립 포함) | 기능 문서 |
| `Common\` | 로그, 프레임 타이머, Win32 도우미 | [usage/logging.md](usage/logging.md) |
| `Plugins\<이름>\` | 게임이 골라 켜는 기능(AI, 애니메이션, 네트워크, 파티클) | [usage/game-project.md](usage/game-project.md) |
| `<종류>Converter\` | 빌드 때 에셋을 엔진 형식으로 바꾸는 도구 | [art/resources.md](../art/resources.md) |
| `TechDemo\` | 데모 게임(장면 함수, 데모 컴포넌트, `Assets\`) | [design/production-master.md](../design/production-master.md) |
| `<이름>Tests\` | 시험 실행 파일 | 위 "시험" |

앱 셸(`App.h`·`App.cpp`: 창, 메시지 루프, 모듈 생성, 명령줄, 최상위 오류 처리)과 플러그인 서술자(`Plugin.h`)는 `CustomEngine\` 바로 아래에 있다.

## 기능을 더할 때

| 더하는 것 | 방법 | 문서 |
|---|---|---|
| 게임 로직 | 컴포넌트를 만든다. 게임오브젝트는 상속으로 늘리지 않는다 | [engine-architecture.md](engine-architecture.md) §2 |
| Level·프리팹에 저장할 값 | `PROPERTY()`. 실행 중 상태는 `STATE()`(세이브에만 담긴다) | [engine-architecture.md](engine-architecture.md) §4, [usage/save-load.md](usage/save-load.md) |
| World마다 하나인 엔진 기능 | 모듈을 만든다. 쓰는 프레임 지점만 구현한다 | [engine-architecture.md](engine-architecture.md) §3 |
| 게임이 골라 켜는 기능 | 플러그인(`CustomEngine::Plugin`)을 만든다. 엔진은 플러그인을 include하지 않는다 | [usage/game-project.md](usage/game-project.md) |
| 새 게임 실행 파일 | 게임 프로젝트를 만들고 `RunGame`을 부른다 | [usage/game-project.md](usage/game-project.md) |
| 새 에셋 | `Assets\`에 두고 vcxproj에 파일마다 항목을 더한다 | [art/resources.md](../art/resources.md) |
| 기능 문서 | 기능마다 사용법(`usage/`)과 엔진 내부(`internals/`)를 쓰고 [README.md](README.md) 표에 행을 더한다 | — |

## 코드 규칙

- **언어:** C++20, x64, `/arch:AVX2`. 빌드 경고는 0으로 유지한다.
- **오류:** 실패는 예외로 알린다. `HRESULT`는 모두 검사하고, 실패하면 값과 호출 위치를 담은 표준 예외를 던진다. 예외는 앱 최상위(`RunGame`)에서만 잡아 메시지를 보이고 끝낸다. 중간에서 삼키거나 다른 구현으로 바꿔 계속하지 않는다.
- **자원:** COM 객체는 `Microsoft::WRL::ComPtr`, 그 밖은 RAII. 수동 `Release`를 쓰지 않는다. GPU 자원은 펜스로 GPU 완료를 확인한 뒤에만 재사용·해제한다.
- **레이어:** `d3d12.h`·`dxgi*.h`는 D3D12 백엔드(`RHID3D12\`)에서만 포함한다. RHI 인터페이스에 네이티브 타입을 내놓지 않는다([rhi-design.md](rhi-design.md) §1). 엔진 코드는 플러그인 헤더를, 플러그인은 다른 플러그인 헤더를 포함하지 않는다.
- **수학:** 엔진의 `Math\`를 쓴다. DirectXMath는 `MathTests`가 결과를 대조하는 데만 쓴다.
- **이름:** 상수는 `c_`, 멤버는 `m_`, 전역은 `g_`로 시작한다. 매직 넘버 대신 이름 있는 상수를 쓴다.
- **주석:** 코드가 보여 주지 못하는 이유만 짧게 쓰고, 지금 코드의 사실만 적는다. 알고 남긴 한도는 `shortcut: <한도>, <고칠 때>` 형식으로 적는다.
- **시험:** 새 로직(파서, 수학, 할당기, 자원 수명 관리 등)에는 시험을 붙이고 성공·실패 경로를 모두 덮는다.
- **파일:** UTF-8 + LF. `.bat`·`.cmd`·`.ps1`은 ASCII + CRLF다. 정본은 저장소 루트 `.gitattributes`다.

## 브랜치와 커밋

- Git Flow다. `main`·`develop`과, `develop`에서 딴 `feature/<기능>` 브랜치를 쓴다.
- 기능이 끝나면 `develop`에 squash merge해 기능 하나를 커밋 하나로 남기고, feature 브랜치를 지운다. `main`에는 정한 시점에 `develop`을 합친다.
- 커밋 메시지는 한국어로 쓴다. 첫 줄은 기능 이름과 요약, 본문은 바뀐 것이다.
