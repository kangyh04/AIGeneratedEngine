# 네트워크 (사용법)

네트워크 플러그인(`Plugins\Network`)이다. 아무것에도 연결하지 않고 아무것도 하지 않는 Null 모듈만 있다. 연결하는 모듈은 없다.

## 쓰는 법

게임의 플러그인 목록에 넣는다.

```cpp
#include "..\Plugins\Network\NetworkPlugin.h"

constexpr Plugin c_plugins[] = { /* ... */ Network::c_plugin };
```

컴포넌트는 `World::GetModule<Network::NetworkModule>()`로 모듈을 얻는다. 모듈에는 연산이 없다.

## 한도와 함정

- **동작:** 연결·송수신·복제 기능이 없다. Null 모듈은 프레임의 어느 시점에도 아무것도 하지 않는다.
- **모듈 구성:** 네트워크 모듈이 없는 World에서 `GetModule<Network::NetworkModule>()`을 부르면 `std::logic_error`다. 네트워크를 쓰는 컴포넌트가 있는 게임은 플러그인을 넣어야 한다.

## 엔진 내부

- 구성은 세 파일이다. `NetworkModule.h`(인터페이스와 `CreateNullNetworkModule`), `NullNetwork.cpp`(빈 구현), `NetworkPlugin.h`(`c_plugin`: 전역 등록과 패스 없이 모듈만 만든다).
- 다른 플러그인처럼 정적 lib이고 `/WHOLEARCHIVE`로 링크한다([internals/game-project.md](../internals/game-project.md)).
- 내부 구조가 없어 내부 문서를 따로 두지 않는다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Plugins\Network\` | 모듈 인터페이스, Null 모듈, 플러그인 | `NetworkTests` |
