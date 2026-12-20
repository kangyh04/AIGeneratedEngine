# CustomEngine

Windows용 C++20 3D 게임 엔진이다. 렌더링은 Direct3D 12로 하고, 그래픽 API를 감싸는 층(RHI)은 Vulkan도 같은 모양으로 붙일 수 있게 설계했다. 엔진과 함께 기능을 보여 주는 데모 게임(TechDemo)이 들어 있다.

## AI로 만든 엔진

이 저장소의 코드, 셰이더, 시험, 문서는 AI(Anthropic의 Claude, Claude Code)가 썼다. 사람은 무엇을 만들지와 큰 설계 방향을 정했다. 예를 들어 두 그래픽 API를 지원하는 RHI, Unity식 게임오브젝트·컴포넌트와 Unreal식 World·Level, 물리와 수학 라이브러리를 직접 구현하는 것이 사람이 정한 방향이다. AI는 그 안에서 세부 설계를 하고 코드를 짜고 검증했다.

- **근거:** 그래픽 API 동작은 공식 문서(Microsoft Learn, DirectX-Specs, Vulkan 명세)로 확인하고 문서에 근거를 남겼다.
- **검증:** 기능을 더할 때마다 Debug·Release 빌드(경고 없음), 단위 시험, 데모 실행과 D3D12 디버그 레이어 메시지로 확인했다.
- **데모 에셋:** 아래 "서드파티와 에셋"의 외부 에셋을 뺀 데모 리소스(모델, 텍스처, 스프라이트, Level·효과 데이터)도 AI가 만들었다. 일부 모델은 다시 만드는 Blender·Python 스크립트가 그 폴더의 `README.md`에 있다.

## 기능

| 영역 | 내용 |
|---|---|
| 렌더링 | 정점 셰이더 없이 증폭·메시 셰이더로 그리기, 바인드리스 자원, Enhanced Barriers, glTF PBR 재질(노멀·오클루전·방출), 환경 조명(IBL)과 하늘 배경, 그림자(방향광 캐스케이드, 스포트, 점광), MSAA |
| GPU 구동 | 같은 메시 묶어 그리기, GPU 절두체 컬링과 간접 그리기, 메시렛 컬링(절두체·뒷면 원뿔), GPU 컴퓨트 파티클(충돌, 깊이 페이드, 그림자, 정렬) |
| 후처리 | HDR 장면, 노출·자동 노출, 블룸, 화면 공간 주변 차폐, 피사계 심도, 색 보정, 비네트 |
| 2D·UI | 월드·화면 스프라이트, SDF 글꼴(한글 포함) 텍스트, 버튼 |
| 게임 구조 | 게임오브젝트·컴포넌트, World·Level, 모듈, 플러그인, 헤더를 읽는 자체 리플렉션 생성기, JSON Level·프리팹, World 전체 저장과 이어서 불러오기 |
| 물리 | 직접 구현한 강체 물리: 상자·구·메시(볼록·삼각형) 충돌체, 트리거, 충돌 레이어, 연속 충돌 감지, 레이캐스트·쓸기 질의, 캐릭터 컨트롤러, 넓은 단계(AABB 트리·정렬 훑기·옥트리) |
| 애니메이션 | 키프레임 클립(위치·속성·스프라이트 프레임·뼈), 상태 머신·블렌드 트리·레이어, glTF 스켈레탈, IK(두 뼈, FABRIK 사슬, 바라보기, 발 맞추기) |
| AI | 복셀화로 만드는 내비 메시와 A* 길찾기, JSON 행동 트리, 시야(시야각과 가림) |
| 오디오 | WAV·Ogg Vorbis, 스트리밍, 3D 소리(거리 감쇠, 패닝, 도플러), 효과음·배경음 그룹 |
| 입력 | 키보드, 마우스(Raw Input), 게임패드(XInput), JSON 액션 매핑(트리거, 상황별 컨텍스트) |
| 에셋 빌드 | 빌드 때 glTF → 메시, PNG → 밉맵과 BC 블록 압축 텍스처, HDRI → 환경 파일, 글꼴 → SDF 아틀라스로 바꾼다. Release는 JSON 에셋을 바이너리로 바꾼다 |
| 기반 | 자체 SIMD 수학 라이브러리(AVX2), 자체 JSON 읽기·쓰기, 외부 라이브러리 없는 단위 시험 |

Vulkan 백엔드는 들어 있지 않다. 네트워크는 아무것에도 연결하지 않는 모듈만 있다. 레벨 에디터는 없고 Level·프리팹은 JSON 파일로 쓴다.

## 구조

### 프로젝트와 의존 방향

```mermaid
flowchart TD
    Game["게임 실행 파일 (TechDemo): 장면, 게임 컴포넌트, 에셋"]
    Plugins["플러그인 (정적 lib): AI, 애니메이션, 파티클, 네트워크"]
    Engine["엔진 (정적 lib): 앱 셸, World·Level·게임오브젝트, 엔진 모듈, 렌더러, 리플렉션"]
    RHI["RHI: 그래픽 API 인터페이스 (헤더만)"]
    D3D12["D3D12 백엔드 (정적 lib)"]
    Game --> Plugins
    Game --> Engine
    Plugins --> Engine
    Engine --> RHI
    D3D12 -- 구현 --> RHI
```

- **게임과 엔진:** 엔진이 창, 메시지 루프, 모듈 생성, 명령줄을 가진 앱 셸을 포함한다. 게임 실행 파일은 장면을 만드는 함수, 게임 컴포넌트, 쓸 플러그인만 넘긴다.
- **플러그인:** 게임이 골라 켜는 기능이다. 엔진은 플러그인을 모르고, 플러그인끼리도 서로 포함하지 않는다. 엔진과 플러그인은 플러그인 서술자와 렌더 패스 확장점으로만 이어진다.
- **RHI:** D3D12 헤더는 D3D12 백엔드 안에서만 포함한다. 엔진과 렌더러는 RHI 인터페이스만 쓴다. 바인드리스, 메시 셰이더, 배리어 모델을 D3D12와 Vulkan 양쪽에 대응하는 모양으로 정했다.

### 게임오브젝트와 프레임

- **객체:** Level이 게임오브젝트를 소유하고, 게임오브젝트가 컴포넌트를 소유한다. 게임 로직은 컴포넌트에 두고 게임오브젝트는 상속으로 늘리지 않는다.
- **리플렉션:** 컴포넌트의 값은 `PROPERTY()`로 선언한다. 빌드 전에 생성기가 헤더를 읽어 등록 코드를 만들고, Level 저장·불러오기는 이 정보만 쓴다.
- **모듈:** 엔진 기능은 World마다 하나씩 있는 모듈이다. 그래픽스·물리·오디오는 명령줄로 구현을 바꿔 끼울 수 있다(예: Null 구현).
- **한 프레임:** World는 다음 순서로 돈다.
  1. 모듈의 `BeginFrame`, `BeginUpdate`(입력)
  2. 기다리던 컴포넌트의 `Start`
  3. 틱 그룹 `PrePhysics`
  4. 모듈의 `Simulate`(UI, AI, 물리 고정 스텝)
  5. 틱 그룹 `DuringPhysics`
  6. 모듈의 `Animate`(애니메이션과 IK)
  7. 틱 그룹 `PostPhysics`·`PostUpdateWork`
  8. 표시된 객체 삭제
  9. 모듈의 `EndUpdate`, `Render`, `EndFrame`(저장·불러오기)

### 폴더

| 폴더 | 내용 |
|---|---|
| `CustomEngine\` | 솔루션(`CustomEngine.slnx`), 엔진 소스, 플러그인(`Plugins\`), 에셋 변환 도구(`*Converter\`), 리플렉션 생성기, 시험(`*Tests\`), 데모 게임(`TechDemo\`) |
| `ThirdParty\` | 소스로 넣은 외부 라이브러리 |
| `docs\` | 문서. 개발자(`dev\`), 아티스트(`art\`), 게임 디자이너(`design\`)용으로 나뉜다 |

## 빌드와 실행

1. Visual Studio(C++ 데스크톱 개발 워크로드)로 `CustomEngine\CustomEngine.slnx`를 연다. 도구 집합과 Windows SDK 버전은 `CustomEngine\CustomEngine.vcxproj`에 있다.
2. 플랫폼 x64, 구성 Debug 또는 Release로 빌드한다.
3. `TechDemo`를 시작 프로젝트로 정하고 실행한다. 조작 안내는 화면 왼쪽 아래에 나온다.

- **CPU:** AVX2와 FMA가 필요하다.
- **GPU:** Direct3D 12 Feature Level 12_0, 셰이더 모델 6.6, Mesh Shader Tier 1, Resource Binding Tier 3, Enhanced Barriers가 필요하다. 표는 [docs/dev/rhi-design.md](docs/dev/rhi-design.md) §2에 있다.
- **자세히:** 명령줄 빌드, 실행 옵션, 시험, 코드 규칙은 [docs/dev/getting-started.md](docs/dev/getting-started.md)에 있다.

## 문서

[docs/README.md](docs/README.md)가 입구다.

| 읽는 사람 | 시작 문서 |
|---|---|
| 엔진·게임 코드를 쓰는 개발자 | [docs/dev/README.md](docs/dev/README.md) |
| 모델·텍스처·스프라이트·소리 등을 만드는 아티스트 | [docs/art/README.md](docs/art/README.md) |
| Level·프리팹·AI·애니메이션 데이터를 짜는 게임 디자이너 | [docs/design/production-master.md](docs/design/production-master.md) |

## 서드파티와 에셋

외부 라이브러리는 소스로 넣었다. 출처, 라이선스, 원본에서 바꾼 점은 폴더마다의 `README.md`에 있다.

| 라이브러리 | 쓰는 곳 |
|---|---|
| `ThirdParty\miniaudio` | 오디오 장치, WAV·Ogg Vorbis 디코드 |
| `ThirdParty\meshoptimizer` | 메시렛과 메시렛 경계 만들기, 중복 정점 합치기 |
| `ThirdParty\mikktspace` | 탄젠트 만들기 |
| `ThirdParty\bc7enc` | 텍스처 BC 압축 |
| `ThirdParty\stb_truetype` | 글꼴 윤곽 읽기(SDF 아틀라스 변환) |
| `ThirdParty\PBR_Neutral` | 톤 매핑(Khronos PBR Neutral) |

데모 게임의 외부 에셋은 다음 폴더의 `README.md`에 출처와 라이선스가 있다.

| 폴더 | 에셋 |
|---|---|
| `CustomEngine\TechDemo\Assets\Meshes\Fox\` | Khronos glTF Sample Assets의 Fox(CC BY 4.0) |
| `CustomEngine\TechDemo\Assets\Environments\` | Poly Haven HDRI(CC0) |
| `CustomEngine\TechDemo\Assets\Fonts\` | Noto Sans KR(SIL Open Font License 1.1) |
| `CustomEngine\TechDemo\Assets\Sounds\` | 음악과 효과음(CC0) |
