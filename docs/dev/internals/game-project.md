# 게임 프로젝트와 플러그인 (엔진 내부)

사용법은 [usage/game-project.md](../usage/game-project.md).

## 프로젝트와 의존 방향

| 프로젝트 | 종류 | 내용 |
|---|---|---|
| `CustomEngine.vcxproj` | 정적 lib | 앱 셸(`App`), 엔진 모듈, 렌더러(`Renderer\`), 엔진 셰이더, 리플렉션, 로그. `RHID3D12`·miniaudio를 참조 |
| `RHI\RHI.vcxproj` | 헤더만(컴파일할 소스가 없어 `.lib`가 생기지 않는다) | RHI 인터페이스 |
| `RHID3D12\RHID3D12.vcxproj` | 정적 lib | D3D12 백엔드 |
| `Plugins\<이름>\<이름>Plugin.vcxproj` | 정적 lib | AI·애니메이션·파티클·네트워크. PCH를 쓰지 않고 include 루트는 `$(ProjectDir)..\..\` |
| `TechDemo\TechDemo.vcxproj` | 실행 파일 | 데모 장면·데모 컴포넌트·데모 에셋 |

- **엔진 → 플러그인 금지:** 엔진은 `Plugins\`를 include하지 않고 플러그인 타입 이름을 쓰지 않는다.
- **플러그인끼리 금지:** 플러그인은 서로 include하지 않는다.
- **플러그인 → 엔진:** 플러그인은 엔진 헤더를 include한다.
- **이어 주는 곳:** 엔진과 플러그인을 잇는 것은 `Plugin`과 `WorldPass` 두 확장점뿐이다.
- **엔진에 남은 `Animation\`:** 키·곡선(`Keys.h`, `Curve.h`), 뼈대 클립 파일(`SkeletonClipFile`), JSON 읽기 보조(`JsonNode`)만 있다. 엔진의 스프라이트 시트·메시 변환·입력 액션과 플러그인의 클립·파티클 효과가 같이 쓰기 때문이다.
- **정적 lib 참조의 전이:** 정적 lib가 `ProjectReference`로 가리키는 lib는, 그 lib를 참조한 실행 파일의 링크 줄로 함께 넘어간다(`Microsoft.CppBuild.targets`의 `ResolvedLinkLib`·`GetResolvedLinkLibs`). 그래서 게임은 엔진만 참조해도 RHID3D12·miniaudio가 링크된다. 헤더만 있는 프로젝트를 lib처럼 참조하면 없는 `.lib`를 찾아 `LNK1104`로 실패한다.
- **`/WHOLEARCHIVE`:** 링커는 정적 lib에서 참조되는 오브젝트만 가져온다. `CLASS()`의 리플렉션 등록은 정적 초기화이므로, 코드에서 타입을 직접 쓰지 않고 JSON의 타입 이름으로만 만드는 컴포넌트는 빠진다. 게임이 엔진·플러그인 lib마다 `/WHOLEARCHIVE:<이름>.lib`를 주어 모든 오브젝트를 넣는다. 경로 없는 이름으로도 MSBuild가 전체 경로로 넘긴 lib에 걸린다.

## 진입과 AVX

모든 엔진·게임 코드는 `/arch:AVX2`로 컴파일되므로 AVX 명령이 CPU 검사보다 먼저 실행되면 안 된다.

- 게임의 `wWinMain`은 받은 인자와 `Game` 참조만 넘겨 `RunGame`을 부른다(레지스터 인자 셋). `Game`이 `constexpr`이면 초기화 코드가 없다.
- `RunGame`은 `SupportsAvx2AndFma`(CPUID·XGETBV)로 검사한다. 실패하면 `OutputDebugStringW`와 `MessageBoxW`만 쓰고 끝난다. 표준 라이브러리 문자열과 예외는 쓰지 않는다.
- 통과하면 `RunApp`으로 간다. `RunApp`은 `__declspec(noinline)`이라 그 안의 AVX 코드가 `RunGame`에 인라인되지 않는다. Release는 LTCG가 `RunGame`을 `wWinMain`에 인라인하고 `RunApp`으로 점프한다.
- 확인 방법: `dumpbin /disasm`으로 `wWinMain`·`RunGame`·`SupportsAvx2AndFma`에 VEX 명령이 없는지 본다. Debug의 `RunGame` 장식 이름은 `?RunGame@CustomEngine@@YAHPEAUHINSTANCE__@@HAEBUGame@1@@Z`다.

## 앱 시작 순서

1. **`RunApp`:**
   1. 콘솔을 연다([logging.md](logging.md)).
   2. COM을 초기화한다(창 스레드가 모든 에셋을 읽는다).
   3. `registerGlobals`를 부른다.
   4. `App`을 만들고 `Run`을 부른다.
   - 예외는 여기서만 잡는다. `Error:` 로그 줄과 메시지 박스를 보이고 `EXIT_FAILURE`를 돌려준다.
2. **`App` 생성자:**
   1. 명령줄로 모듈을 고른다(창보다 먼저라 잘못된 명령줄은 아무것도 띄우지 않고 끝난다).
   2. 액션 파일(`Game::inputActions`)을 읽는다(창보다 먼저라 틀린 파일은 아무것도 띄우지 않고 끝난다).
   3. 조명 상한(`Game::lightLimits`)을 검사한다(창보다 먼저라 쓸 수 없는 값은 아무것도 띄우지 않고 끝난다).
   4. 프리팹 모듈을 넣는다.
   5. `createScene`을 부른다.
   6. 창을 만든다.
   7. 모듈을 다음 순서로 넣는다. 입력 → UI → 그래픽스 → 플러그인(`Game::plugins` 순서) → 물리 → 오디오.
   - 입력 모듈에는 읽은 액션을, 그래픽스 모듈에는 플러그인의 `createWorldPass` 목록을 넘긴다.
3. **모듈 콜백:** 같은 프레임 지점에서는 넣은 순서로 불린다. 예를 들어 TechDemo에서는 다음 순서다.
   - `Simulate`: UI → AI → 물리
   - `Animate`: 애니메이션 → 파티클 → 오디오
   - `EndUpdate`: 입력 → AI → 오디오
4. **소멸:** Level이 먼저 없어지고 모듈은 넣은 반대 순서로 없어진다.

## WorldPass

- `RhiGraphics`가 패스 생성 함수 목록을 가진다. 디바이스를 만들 때마다 `WorldRenderer`가 그 목록으로 패스를 새로 만든다. 디바이스를 다시 만들면 이전 패스는 이전 렌더러와 함께 없어진다.
- 활성 카메라가 있는 프레임마다 `WorldRenderer`가 패스를 플러그인 순서로 다음 세 지점에서 부른다.
  - `Update`: 그림자·메인 패스 전, 렌더 패스 밖.
  - `DrawShadows`: 그리는 그림자 맵 슬라이스마다.
  - `Draw`: 반투명 월드 스프라이트 뒤, 화면 스프라이트·UI 앞. 깊이 버퍼는 `DepthRead`이고, 표본 수는 패스를 만들 때 받은 값이다([internals/antialiasing.md](antialiasing.md)).
- 계약(렌더 패스 안팎, 깊이 상태)의 정본은 `Renderer\WorldPass.h` 주석이다. 파티클 패스가 유일한 구현이다([internals/particles.md](particles.md)).
- Null 그래픽스 모듈은 목록을 받아도 패스를 만들지 않는다.
