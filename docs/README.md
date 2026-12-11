# 문서 목록

## 설계

| 문서 | 내용 |
|---|---|
| [engine-architecture.md](engine-architecture.md) | 게임오브젝트·컴포넌트·World·Level·모듈·리플렉션(코어) |
| [rhi-design.md](rhi-design.md) | 그래픽 API 추상화 레이어의 구조·규칙, 프로젝트 목록 |
| [rhi-mapping.md](rhi-mapping.md) | RHI 기능별 DirectX 12·Vulkan 대응과 공식 문서 근거 |
| [math-design.md](math-design.md) | SIMD 수학 라이브러리의 타입·규약 |
| [ibl-design.md](ibl-design.md) | 환경 조명(IBL)·스카이박스 |

## 기능 문서

기능마다 사용법(`usage/`)과 엔진 내부(`internals/`)를 따로 둔다. 기능 문서가 없는 기능은 [engine-architecture.md](engine-architecture.md) §3의 기능 문단을 본다.

| 기능 | 사용법 | 엔진 내부 |
|---|---|---|
| 게임 프로젝트와 플러그인 | [usage/game-project.md](usage/game-project.md) | [internals/game-project.md](internals/game-project.md) |
| 로그와 콘솔 | [usage/logging.md](usage/logging.md) | [internals/logging.md](internals/logging.md) |
| 파티클 | [usage/particles.md](usage/particles.md) | [internals/particles.md](internals/particles.md) |
| 프리팹 | [usage/prefabs.md](usage/prefabs.md) | [internals/prefabs.md](internals/prefabs.md) |
