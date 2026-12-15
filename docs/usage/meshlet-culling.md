# 메시렛 컬링 (사용법)

정적 메시를 그릴 때, 화면이나 그림자 맵에 보이지 않는 메시렛을 GPU가 건너뛴다. 게임 코드가 할 일은 없다. 켜든 끄든 같은 그림이 나오고, GPU가 하는 일만 달라진다. 그려지는 방식은 [internals/meshlet-culling.md](../internals/meshlet-culling.md)에 있다.

## 하는 일

- **대상:** `MeshRenderer`의 메시(정적 메시)다. 대량 배치(`MeshInstances`)의 물체도 포함한다. 카메라 패스, 그림자 맵(방향광 캐스케이드, 스포트, 점광원 6면), 주변 차폐용 깊이 패스에서 모두 거른다.
- **거르는 메시렛:**
  - 경계 구가 그 시점의 절두체 밖에 통째로 있는 것.
  - 삼각형이 모두 눈(카메라, 그림자는 빛)에서 뒷면으로 보이는 것(법선 원뿔로 판정).
- **순서:** 물체 단위 GPU 컬링([usage/instancing.md](instancing.md))을 먼저 하고, 거기서 남은 물체 안의 메시렛을 더 거른다.
- **대상이 아닌 것:** 스켈레탈 메시(`SkinnedMeshRenderer`), 큐브, 스프라이트, 파티클은 물체 단위로만 거른다.

## 쓰는 법

| 함수 | 하는 일 |
|---|---|
| `CustomEngine::GraphicsModule::SetMeshletCulling(bool)`, `GetMeshletCulling()` | 다음 프레임부터 켜거나 끈다. 처음에는 켜져 있다 |
| `CustomEngine::GraphicsModule::GetDrawStats()`의 `drawnMeshlets`, `meshlets` | `drawnMeshlets`는 카메라 패스가 그린 정적 메시의 메시렛 수다. GPU가 센 값이고 몇 프레임 늦다. `meshlets`는 마지막 프레임 정적 메시 인스턴스들의 메시렛 전체다. 카메라가 없거나 Null 그래픽스면 둘 다 0이다 |

```cpp
CustomEngine::GraphicsModule& graphics = world.GetModule<CustomEngine::GraphicsModule>();
graphics.SetMeshletCulling(!graphics.GetMeshletCulling());
const CustomEngine::DrawStats stats = graphics.GetDrawStats();	// stats.drawnMeshlets / stats.meshlets
```

- **메시 파일:** 빌드가 변환한 `.mesh`에는 메시렛 경계가 들어 있다([usage/meshes.md](meshes.md)). 경계가 없는 옛 형식 파일은 읽지 못하므로, 빌드로 다시 변환한다.
- **코드로 만든 메시:** `Meshes::MeshData`를 코드로 만든다면 `meshletBounds`를 메시렛마다 하나씩 채워야 한다. `Meshes::EncloseMeshlet`이 주는 경계는 정점을 품는 구이고, 법선으로는 아무것도 거르지 않는다.

## 한도와 함정

- **효과가 나는 장면:** 메시렛이 많은 큰 메시(지형, 건물)가 일부만 보이거나 뒷면을 많이 보일 때다. 메시렛이 몇 개뿐인 작은 메시를 많이 둔 장면은 거를 것이 거의 없고, 증폭 셰이더 비용만 더해진다. 그런 장면은 끄고 켜며 GPU 시간을 비교해 본다.
- **뒷면 시험이 빠지는 물체:** 물체의 월드 행렬이 세 축 같은 배율이고 뒤집히지 않았을 때만 뒷면 시험을 한다. 축마다 배율이 다르거나 거울(음수 배율)이면 절두체 시험만 한다.
- **통계 읽는 법:**
  - 꺼도 그린 수가 전체보다 작을 수 있다. 전체는 모든 정적 메시 인스턴스를 세지만, 그린 수는 물체 단위 컬링을 통과한 인스턴스만 센다.
  - 켜고 끈 직후 몇 프레임은 그린 수가 바뀌기 전 값이다. 디바이스를 잃은 동안에는 마지막 값을 유지한다.
- **아주 작은 삼각형:** 거의 옆에서 보이는 아주 작은 삼각형은, 켤 때와 끌 때 그림이 몇 픽셀 다를 수 있다. 원뿔 여유가 고정값이기 때문이다(`Renderer\StaticMeshTaskShader.hlsl` `c_coneMargin`의 `shortcut:` 주석).

## 프레임 시점

- `SetMeshletCulling`은 다음 `Render`부터 적용된다.
- 그래픽스 모듈의 `Render`는 이 순서로 한다:
  1. 물체 단위 컬링
  2. 각 패스의 그리기. 증폭 셰이더가 메시렛을 거른다.
  3. 카메라 패스가 끝나면 그린 메시렛 수를 CPU로 보낼 복사를 기록한다.
- `GetDrawStats`의 그린 메시렛 수는 GPU가 끝낸 가장 늦은 프레임의 값이다.

## 데모

`TechDemo`의 **L** 키가 메시렛 컬링을 켜고 끈다. FPS 줄 끝에 `메시렛 그린 수/전체  컬링 켬|끔`이 나온다(`TechDemo\UIDemo.cpp`의 `FrameStats`).

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Meshes\MeshFile.*`(`MeshletBounds`, `EncloseMeshlet`), `MeshConverter\GltfConverter.cpp` | 메시렛 경계와 변환 | `MeshTests`(`TestMeshletBoundsFile`, `TestConvertedMeshletBounds`) |
| `Renderer\StaticMeshTaskShader.hlsl`, `MeshletCulling.hlsli`, `MeshShader.hlsli`, `MeshPass.*` | 증폭 셰이더 컬링, 그린 메시렛 수 | `RHID3D12Tests`(`TestMeshletCulling`, `TestMeshletShadowCulling`, `TestManyMeshlets`, `TestInstancedMeshlets`) |
| `RHI\Resources.h`(`ReadbackBuffer`), `RHI\CommandList.h`(`CopyToReadback`), `RHID3D12\D3D12Resources.*` | 기다리지 않는 CPU 읽기, 증폭 셰이더 파이프라인 | `RHID3D12Tests`(`TestReadbackBuffer`, `TestReadbackAfterRemoval`, `TestTaskShader`) |
| `Renderer\GraphicsModule.h`, `TechDemo\UIDemo.*` | 켜고 끄기, 통계, L 키 | 실행 확인 |
