# 개발 문서

엔진을 빌드하고 고치거나 게임 코드를 쓰는 개발자를 위한 문서다. 처음이면 [getting-started.md](getting-started.md)부터 읽는다. 리소스를 만드는 사람은 [art/README.md](../art/README.md), 게임 데이터를 짜는 사람은 [design/production-master.md](../design/production-master.md)를 본다.

## 시작

| 문서 | 내용 |
|---|---|
| [getting-started.md](getting-started.md) | 준비물, 빌드, 실행, 시험, 소스 구조, 기능을 더하는 곳, 코드 규칙, 브랜치와 커밋 |

## 설계

| 문서 | 내용 |
|---|---|
| [engine-architecture.md](engine-architecture.md) | 게임오브젝트·컴포넌트·World·Level·모듈·리플렉션(코어) |
| [rhi-design.md](rhi-design.md) | 그래픽 API 추상화 레이어의 구조·규칙, 프로젝트 목록 |
| [rhi-mapping.md](rhi-mapping.md) | RHI 기능별 DirectX 12·Vulkan 대응과 공식 문서 근거 |
| [math-design.md](math-design.md) | SIMD 수학 라이브러리의 타입·규약 |
| [ibl-design.md](ibl-design.md) | 환경 조명(IBL)·스카이박스 |

## 기능 문서

기능마다 사용법(`usage/`)과 엔진 내부(`internals/`)를 따로 둔다.

| 기능 | 사용법 | 엔진 내부 |
|---|---|---|
| 게임 프로젝트와 플러그인 | [usage/game-project.md](usage/game-project.md) | [internals/game-project.md](internals/game-project.md) |
| 로그와 콘솔 | [usage/logging.md](usage/logging.md) | [internals/logging.md](internals/logging.md) |
| 성능 재기(프레임 시간·GPU 시간·CPU 단계별 시간·수직 동기) | [usage/frame-timing.md](usage/frame-timing.md) | [internals/frame-timing.md](internals/frame-timing.md) |
| 입력 | [usage/input.md](usage/input.md) | [internals/input.md](internals/input.md) |
| 물리 | [usage/physics.md](usage/physics.md) | [internals/physics.md](internals/physics.md) |
| 캐릭터 컨트롤러 | [usage/character-controller.md](usage/character-controller.md) | [internals/character-controller.md](internals/character-controller.md) |
| 메시 콜라이더 | [usage/mesh-collider.md](usage/mesh-collider.md) | [internals/mesh-collider.md](internals/mesh-collider.md) |
| 공간 분할(게임오브젝트 질의·렌더 컬링·옥트리) | [usage/spatial.md](usage/spatial.md) | [internals/spatial.md](internals/spatial.md) |
| GPU 인스턴싱과 대량 배치 | [usage/instancing.md](usage/instancing.md) | [internals/instancing.md](internals/instancing.md) |
| 메시렛 컬링 | [usage/meshlet-culling.md](usage/meshlet-culling.md) | [internals/meshlet-culling.md](internals/meshlet-culling.md) |
| 애니메이션 | [usage/animation.md](usage/animation.md) | [internals/animation.md](internals/animation.md) |
| IK(두 뼈·사슬·바라보기·발 맞추기) | [usage/ik.md](usage/ik.md) | [internals/ik.md](internals/ik.md) |
| 스프라이트 | [usage/sprites.md](usage/sprites.md) | [internals/sprites.md](internals/sprites.md) |
| 메시와 스켈레탈 | [usage/meshes.md](usage/meshes.md) | [internals/meshes.md](internals/meshes.md) |
| 텍스처와 밉맵 | [usage/textures.md](usage/textures.md) | [internals/textures.md](internals/textures.md) |
| 안티앨리어싱 | [usage/antialiasing.md](usage/antialiasing.md) | [internals/antialiasing.md](internals/antialiasing.md) |
| 후처리(노출·블룸·주변 차폐·피사계 심도·색 보정) | [usage/post-processing.md](usage/post-processing.md) | [internals/post-processing.md](internals/post-processing.md) |
| 조명과 그림자 | [usage/lighting.md](usage/lighting.md) | [internals/lighting.md](internals/lighting.md) |
| 환경 조명과 배경 | [usage/environment.md](usage/environment.md) | [internals/environment.md](internals/environment.md) |
| 오디오 | [usage/audio.md](usage/audio.md) | [internals/audio.md](internals/audio.md) |
| 게임 UI | [usage/ui.md](usage/ui.md) | [internals/ui.md](internals/ui.md) |
| AI | [usage/ai.md](usage/ai.md) | [internals/ai.md](internals/ai.md) |
| 네트워크 | [usage/network.md](usage/network.md) | 사용법 문서의 "엔진 내부" 절 |
| 파티클 | [usage/particles.md](usage/particles.md) | [internals/particles.md](internals/particles.md) |
| 프리팹 | [usage/prefabs.md](usage/prefabs.md) | [internals/prefabs.md](internals/prefabs.md) |
| JSON 에셋(텍스트·바이너리) | [art/resources.md](../art/resources.md) | [internals/json.md](internals/json.md) |
| 저장과 불러오기 | [usage/save-load.md](usage/save-load.md) | [internals/save-load.md](internals/save-load.md) |

## 리소스 제작

리소스 문서는 아트 폴더에 있다. 목차는 [art/README.md](../art/README.md)다.

| 문서 | 내용 |
|---|---|
| [art/resources.md](../art/resources.md) | 리소스 종류마다 형식·제약·빌드 변환·출처와 라이선스 |
| [art/blender-assets.md](../art/blender-assets.md) | Blender로 3D 모델을 만들어 엔진에 넣는 절차(Claude + Blender MCP) |
