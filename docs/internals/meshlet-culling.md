# 메시렛 컬링 (엔진 내부)

쓰는 법은 [usage/meshlet-culling.md](../usage/meshlet-culling.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 메시 파일 | `Meshes\MeshFile.*`(`MeshletBounds`, `MeshData::meshletBounds`, `EncloseMeshlet`) | 메시렛마다 경계 하나(32바이트: 구 중심·반지름, 원뿔 축·cutoff), 읽을 때 검사 |
| 변환 | `MeshConverter\GltfConverter.cpp`, `ThirdParty\meshoptimizer\src\meshletutils.cpp` | `meshopt_computeMeshletBounds`로 경계 계산 |
| RHI | `RHI\Resources.h`(`ReadbackBuffer`, `GraphicsPipelineDesc::TaskShader`), `RHI\CommandList.h`(`CopyToReadback`), `RHI\Types.h`(`BufferState::DrawReadWrite`, `CopySource`) | 증폭 셰이더 파이프라인, 증폭 셰이더의 버퍼 쓰기, GPU를 기다리지 않는 CPU 읽기 |
| 렌더러 | `Renderer\MeshPass.*`(`BeginViews`, `EndCount`, `GetMeshletStats`), `StaticMeshTaskShader.hlsl`, `MeshletCulling.hlsli`, `ClearCountComputeShader.hlsl`, `MeshShader.hlsli`(`TASK_PAYLOAD`), `WorldRenderer.cpp` | 시점과 눈, 메시렛 시험, 그린 메시렛 수 |

## 메시렛 경계

- 축과 cutoff의 뜻은 meshoptimizer 1.3을 따른다.
  - 축은 앞면 법선들이 이루는 원뿔의 축이다.
  - cutoff는 축과 법선 사이 가장 큰 각의 사인이다. 1이면 아무것도 거르지 않는다.
- meshoptimizer는 반시계 방향을 앞면으로 보고, 엔진은 시계 방향을 앞면으로 본다. 그래서 변환기가 삼각형 모서리 순서를 뒤집어 넘긴다.
- meshoptimizer가 반지름 0을 돌려주는 메시렛(넓이 없는 삼각형뿐)은 `EncloseMeshlet`로 채운다. 정점 상자의 가운데를 중심으로 정점을 품는 구이고, cutoff는 1이다.
- `LoadMesh`가 검사하는 것:
  - 경계 수가 메시렛 수와 같은지
  - 값이 유한한지
  - 반지름이 0 이상인지
  - cutoff가 0~1인지
  - cutoff가 1보다 작으면 축 길이가 1인지
- 형식의 정본은 `Meshes\MeshFile.cpp` 머리 주석이다.

## 프레임 흐름

1. **인스턴스 추가:** `MeshPass::AddInstances`가 정적 메시 그리기마다 증폭 그룹 수(`ceil(메시렛 수 / c_meshletsPerTask)`)를 `InstanceCulling::Add`에 넘긴다. 스킨 메시는 지금처럼 메시렛 수를 넘긴다. 정적 메시 인스턴스들의 메시렛 합(통계의 전체)도 여기서 센다.
2. **시점 준비:** `WorldRenderer::Render`는 `InstanceCulling::Cull` 뒤에 `MeshPass::BeginViews`를 부른다.
   - 시점마다 `MeshletView`(절두체 평면 6개와 눈)를 프레임 버퍼에 쓴다.
   - 그린 메시렛 카운터를 컴퓨트 디스패치 하나로 0으로 만들고, `ComputeReadWrite → DrawReadWrite` 배리어를 건다.
   - 눈은 시점마다 다르다:
     - 카메라: (위치, 1)
     - 그림자 시점: `ShadowView::light`. 방향광은 (빛 쪽 방향, 0), 스포트·점광원은 (빛 위치, 1)이다.
3. **그리기:** 정적 메시 그리기의 상수에 다음을 넣는다.
   - 메시렛 수, 경계 버퍼, 시점 버퍼와 시점 번호, 켬·끔
   - 카운터의 쓰기 번호. 카메라 색 패스에서만 넣고, 그림자와 주변 차폐 깊이 패스는 `c_noCounter`다.
4. **증폭 셰이더**(`StaticMeshTaskShader.hlsl`):
   - 그룹 하나는 스레드 `c_meshletsPerTask`개로, 한 인스턴스의 메시렛을 그만큼 시험한다. 인스턴스는 `SV_GroupID.y`(보이는 목록의 자리)로 찾는다.
   - 남길 메시렛의 비트를 `groupshared` 값에 `InterlockedOr`로 모은다. 그 아래 비트의 `countbits`를 자리로 삼아 페이로드(`MeshletPayload`: 자리 + 메시렛 번호들)에 압축해 넣는다.
   - 스레드 0이 카운터에 `InterlockedAdd`로 남긴 수를 더한다.
   - 균일한 흐름에서 `DispatchMesh(남긴 수, 1, 1)`를 한 번 부른다. 남긴 수는 0이어도 된다.
5. **메시 셰이더:** `TASK_PAYLOAD`를 정의한 정적 메시 셰이더는 `payload.meshlets[SV_GroupID.x]`와 `payload.place`를 읽는다. 스킨 메시 셰이더는 그대로다.
6. **카운터 복사:** 카메라 패스의 `EndRendering` 뒤에 `MeshPass::EndCount`가 `DrawReadWrite → CopySource` 배리어를 걸고 `CopyToReadback`를 기록한다. `GetMeshletStats`는 `ReadbackBuffer::Read`가 값을 주면 그것을, 아니면 마지막 값을 돌려준다.

## 판정 (`MayShow`)

- **구 옮기기:**
  - 중심은 모델 행렬로 옮긴다.
  - 반지름에는 행렬이 벡터를 늘리는 최대 배율의 상한을 곱한다. 세 축이 균일에 가까우면 √(기준 길이² × (1 + 3·허용치)), 아니면 축 길이 제곱합의 제곱근이다.
  - 여기에 반올림 여유를 더한다.
- **절두체:** 구가 한 평면의 바깥에 통째로 있을 때만 거른다. 판정과 반올림 여유(더한 항 크기 합의 2^-20)는 `CullInstancesComputeShader.hlsl`의 상자 시험과 같은 원칙이다. 중심이나 반지름이 유한하지 않으면 그린다.
- **뒷면(원뿔):**
  - 행렬이 회전 × 균일 배율에 가깝고(축 길이와 축끼리 내적이 `c_uniformTolerance` 안) 행렬식이 양수일 때만 시험한다. 축마다 다른 배율은 법선 원뿔의 각을 바꾸고, 뒤집힌 행렬은 앞뒷면을 바꾸기 때문이다.
  - 원뿔 축은 행렬로 돌려 정규화한다. `toward = eye.w × center − eye.xyz`로 두고, 다음이면 거른다:
    `dot(toward, axis) ≥ (cutoff + c_coneMargin) × |toward| + radius × eye.w`
  - 이 식은 meshoptimizer 헤더의 두 식과 같다. w = 1이면 구를 쓰는 원근식이고, w = 0이면 `dot(view, axis) ≥ cutoff`인 정사영식이다.
- **끔:** 시험하지 않고 범위 안의 메시렛을 모두 낸다. 걸러진 메시렛은 그림에 아무것도 남기지 않으므로, 켬과 끔의 그림이 같다. 시험은 이것을 비트 단위로 비교한다.

## 그리기 순서

- 증폭 셰이더가 있으면 D3D12는 한 증폭 그룹이 낸 메시 그룹끼리의 래스터화 순서를 정하지 않는다. 증폭 그룹끼리의 순서는 지킨다.
- 정적 메시는 깊이 시험을 하는 불투명 메시라서, 영향은 깊이가 같은 곳에서 겹칠 때뿐이다.
- 기존 그림 비교 시험(묶어 그리기, 대량 배치)은 프레임과 실행이 달라도 비트까지 같다.

## 기다리지 않는 읽기 (`ReadbackBuffer`)

- **D3D12 자원:** `READBACK` 힙 버퍼 하나에 진행 중인 프레임 수(`c_frameCount`)만큼 사본을 이어 둔다. 크기 한도는 `c_maxPerFrameBufferSize`다.
- **`CopyToReadback`:** 이번 프레임 사본에 `CopyBufferRegion`을 기록한다. 렌더링 구간 안이거나, 같은 버퍼에 한 프레임에 두 번째로 부르면 `std::invalid_argument`를 던진다.
- **`Read`:**
  - 디바이스의 끝난 프레임 번호(`GetFinishedFrameNumber`: 끝나지 않은 가장 이른 슬롯 − 1)를 구한다.
  - 그 번호 이하인 사본 중 가장 늦은 것을 `Map`(그 사본 범위만 읽기 범위로)으로 읽는다.
- **사본을 CPU에 남기기:** 기록 중인 프레임이 사본 자리를 다시 쓰기 전에, 그 자리의 앞 사본을 CPU에 남긴다(`m_kept`).
  - 그 사본은 끝난 것이 보장된다. `BeginFrame`이 그 자리를 마지막으로 쓴 프레임을 기다렸기 때문이다.
  - 그래서 뒤 프레임들이 아직 끝나지 않았어도 `Read`가 값을 돌려준다. 큐 대기로 이 경우를 결정적으로 만드는 시험이 `TestReadbackBuffer`에 있다.
- **디바이스를 잃었을 때:** `nullopt`다. 제거된 디바이스의 펜스는 `UINT64_MAX`를 돌려주므로, 끝난 프레임을 판단할 수 없다.
- **Vulkan:** [rhi-mapping.md](../rhi-mapping.md)의 `CreateReadbackBuffer`·`CopyToReadback`·`Read` 행.

## 한계

- `shortcut:` 주석이 있는 곳: `StaticMeshTaskShader.hlsl`의 `c_coneMargin`.
  - 래스터라이저는 모서리를 픽셀의 1/256 칸에 맞춘 뒤에 앞뒷면을 거른다. 그래서 거의 옆에서 보이는 삼각형은 방향이 바뀔 수 있다.
  - 고정 여유는 큰 삼각형만 덮는다. 엄밀하게 하려면 메시렛의 화면 크기에 비례하는 여유가 필요하다.
- **스킨 메시:** 경계가 바인드 자세 기준이라, 메시렛 컬링에서 뺐다.
- **작은 메시:** 메시렛이 적은 메시도 증폭 셰이더를 거친다. 메시렛이 하나뿐이면 그룹의 스레드 하나만 일한다.
- **없는 것:** 가림 컬링, LOD, 삼각형 단위 컬링.

## 근거

- **증폭 셰이더:** DirectX-Specs `d3d/MeshShader.md`. "DispatchMesh intrinsic"(한 번만, 균일 흐름, 페이로드 16k), "Rasterization order".
- **Vulkan 순서와 한도:** Vulkan-Docs "Mesh Shader Primitive Ordering", `chapters/limits.adoc`(`maxTaskWorkGroupTotalCount`, `maxTaskPayloadSize`).
- **원뿔식:** `ThirdParty\meshoptimizer\src\meshoptimizer.h`의 `meshopt_computeClusterBounds` 설명, `meshletutils.cpp`(축은 법선 원뿔의 축, cutoff는 사인).
- **스냅 뒤 면 거르기:** D3D11.3 기능 명세 §3.4.1 Coordinate Snapping. https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm
- **읽기:**
  - https://learn.microsoft.com/en-us/windows/win32/direct3d12/readback-data-using-heaps
  - https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12resource-map
  - https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12fence-getcompletedvalue
