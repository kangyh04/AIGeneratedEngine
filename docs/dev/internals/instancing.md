# GPU 인스턴싱과 대량 배치 (엔진 내부)

쓰는 법은 [usage/instancing.md](../usage/instancing.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| RHI | `RHI\CommandList.h`(`DispatchMeshIndirect`), `RHI\Types.h`(`DispatchMeshArguments`, `BufferState::IndirectArgument`, `c_maxMeshGroupProduct`) | 버퍼에 든 그룹 수로 메시 그리기 |
| 컬링과 그리기 | `Renderer\InstanceCulling.*`, `InstanceCulling.hlsli`, `CullInstancesComputeShader.hlsl`, `PlaceInstancesComputeShader.hlsl`, `Instancing.hlsli` | 인스턴스 버퍼, 시점마다 보이는 인스턴스 목록과 그리기 인자 |
| 묶음 | `Renderer\WorldRenderer.cpp`(큐브), `MeshPass.*`(메시·스킨 메시), `SpritePass.*`·`WorldSprite*.hlsl*`(월드 스프라이트) | 프레임의 인스턴스를 모아 `Add`, 시점마다 그리기 |
| 대량 배치 | `Scene\MeshInstances.*` | 물체 배열, 물체의 로컬 행렬 |
| 물체를 읽는 모듈 | `Spatial\SpatialModule.cpp`, `Physics\Collider.h`·`ImpulsePhysics.cpp`, `Plugins\AI\AIModule.cpp`, `Plugins\Particles\ParticleColliders.cpp` | 물체 경계, 물체마다 정적 바디, 내비 메시와 파티클 충돌체 |
| 배열 속성 | `Reflection\Reflection.h`, `ReflectionGenerator\Parser.cpp`, `Scene\SceneJson.h` | `std::vector` 속성의 리플렉션과 JSON |

## 프레임 흐름 (`WorldRenderer::Render`)

1. 공간 모듈이 `EndUpdate`에서 게임오브젝트와 물체의 경계를 계산해 둔다.
2. 그림자 시점(방향광 캐스케이드, 스포트, 점광원 6면)을 정한다.
3. `InstanceCulling::Clear` 뒤 `Add`: 큐브, 그림자 없는 큐브, 메시(`MeshPass::AddInstances`), 월드 스프라이트(`SpritePass::AddInstances`) 순이다.
4. `Cull`에 시점의 view-projection을 넘긴다. 시점 0이 카메라, 1부터 그림자 시점이다.
5. 그림자 맵 슬라이스와 카메라 패스가 자기 시점 번호로 묶음을 그린다.

카메라 통계(`DrawStats`)의 게임오브젝트 수만 CPU에서 `SpatialModule::FindInFrustum`으로 센다. 메시렛 수는 GPU가 센다([internals/meshlet-culling.md](meshlet-culling.md)). 그리기는 CPU 컬링을 쓰지 않는다.

## 인스턴스와 묶음

- `Instance`는 96바이트다: 전치한 모델 행렬, 월드 축 경계 상자(`boundsMin`·`boundsMax`), `data`, `emissive`. `data`는 스킨 메시면 프레임 관절 행렬에서 첫 행렬의 자리, 월드 스프라이트면 프레임 `WorldSprite` 값의 번호다. `emissive`는 정적 메시와 큐브의 방출 색을 R9G9B9E5(채널마다 9비트, 함께 쓰는 지수 5비트)로 묶은 4바이트다(`PackEmissive`, `UnpackEmissive`). 실수 셋으로 두면 인스턴스가 커져 한 프레임에 들어가는 물체 수가 줄어든다.
- 프레임의 인스턴스는 모두 한 프레임 버퍼(`GrowingFrameBuffer<Instance>`)에 들어간다. 그리기 그룹 수, 시점 절두체도 프레임 버퍼다.
- `Add`는 인스턴스와 "인스턴스 하나를 그리는 그룹 수" 목록(서브메시 그리기마다, 정적 메시는 증폭 셰이더 그룹 수, 스킨 메시는 메시렛 수)을 받아 `Batch`로 나눈다. 묶음 하나의 인스턴스 수는 `min(c_maxMeshGroupCount, c_maxMeshGroupProduct / 가장 큰 그룹 수)`까지다.
- 그리기 하나는 `DispatchMeshIndirect`다. 인자는 (그룹 수, 보이는 인스턴스 수, 1)이다. 메시 셰이더(정적 메시는 증폭 셰이더)는 `SV_GroupID.x`를 인스턴스 안의 그룹, `y`를 보이는 목록의 자리로 읽어 `LoadInstance`로 인스턴스를 찾는다.

## 컬링 (`InstanceCulling::Cull`)

묶음마다 컴퓨트 디스패치 두 번, 시점은 y 차원이다.

1. **표시(`CullInstancesComputeShader`):** 스레드 하나가 인스턴스 하나를 시험한다. 그룹(32 스레드)이 `groupshared` 값에 `InterlockedOr`로 비트를 모아, 인스턴스 32개마다 `uint` 하나를 쓴다.
2. **자리 잡기(`PlaceInstancesComputeShader`):** 스레드 하나가 32개 한 부분을 맡는다. 앞 부분들의 `countbits` 합이 자기 자리이고, 보이는 인스턴스 번호를 오름차순으로 쓴다. 마지막 부분이 묶음의 모든 그리기 인자를 쓴다.

- 배리어: 두 디스패치 사이에 표시 버퍼 `ComputeReadWrite → ComputeReadWrite`, 끝에 인자 버퍼 `→ IndirectArgument`, 보이는 목록 `→ ShaderRead`.
- 판정은 `Spatial::OverlapFrustum`과 같다. 평면 하나의 바깥에 상자가 통째로 있을 때만 거른다. 반올림 여유는 더한 항 크기 합의 2^-20이다. 유한하지 않은 상자는 그린다.
- 보이는 목록이 `Add` 순서를 지킨다. 그래서 증폭 셰이더 없는 디스패치(큐브, 스킨 메시, 스프라이트)는 그룹 순서대로 래스터화되어(아래 근거) 깊이가 같은 물체도 프레임마다 같게 그려진다. 증폭 셰이더가 있는 정적 메시는 증폭 그룹끼리만 순서가 지켜진다([internals/meshlet-culling.md](meshlet-culling.md)). 반투명 스프라이트는 이 순서로 먼 것부터 그린다.

## 묶음마다

- **큐브:** 그림자를 드리우는 큐브와 그렇지 않은 대량 배치의 큐브를 따로 `Add`한다. 그림자 시점은 앞 묶음만 그린다.
- **메시:** (메시, `castShadows`)를 키로 메시가 처음 나온 순서대로 모은다. 값은 `MeshInstances`와 `SkinnedMeshRenderer`의 속성에서 오고, 그 밖의 메시는 true다. 그림자 시점은 `castShadows`가 false인 묶음을 건너뛴다. 스킨 메시는 인스턴스마다 관절 행렬 자리를 `data`에 둔다.
- **월드 스프라이트:** 스프라이트마다 인스턴스 하나, 그룹 하나다. 불투명 묶음은 World 순서로 카메라와 모든 그림자 시점에서, 반투명 묶음은 `SortFarToNear`로 정렬해 카메라 시점에서만 그린다. 빌보드 회전은 메시 셰이더가 한다. 카메라는 `transpose((float3x3)view)`, 그림자는 `ShadowBillboardRotation`이다. 한 그리기 안에서 스프라이트마다 시트가 다르므로 `SampleSprite`가 힙 번호를 `NonUniformResourceIndex`로 감싼다.

## 대량 배치를 읽는 곳

- **그래픽스:** 물체의 월드 행렬은 `GetLocalMatrix(i) × 게임오브젝트 월드 행렬`이다. 경계는 공간 모듈의 `GetInstanceBounds`에서 받는다.
- **공간 모듈:** 게임오브젝트마다 자리 목록(물체가 있으면 물체마다, 없으면 게임오브젝트 하나)을 만들어 그 자리에서 메시·충돌체 경계를 구한다. 물체 경계는 첫 `MeshRenderer`의 것이다. 게임오브젝트 경계는 모든 자리의 합이다.
- **물리:** 충돌체가 시작할 때 물체마다 정적 바디 하나를 만든다(`Body::place`, `placeCount`). 스텝과 질의는 `PlacementOf`로 그때의 물체 자리(`Physics::Placement`: 위치·회전·배율)를 읽고, 수가 `placeCount`와 다르면 던진다. 물체 자리는 게임오브젝트 배율(세 축이 같아야 한다)로 물체 위치를 늘리고 회전한 것이다. 저장 상태는 물체 바디에만 `"place"`를 쓰고, 불러올 때 물체 0개인 충돌체를 거부한다.
- **AI·파티클:** `Physics::GetPlacements`로 자리를 받아 `GetWorldShape(collider, placement)`로 모양을 만든다.

## 배열 속성

- `PropertyType::Array`이고 원소 타입은 `PropertyInfo::element`다. 원소는 포인터 앞의 타입만 된다. 중첩 배열, 포인터 배열, 구조체 배열은 없다.
- 생성기는 `PROPERTY()`에만 배열을 받고 `STATE()` 배열은 오류로 멈춘다. 애니메이션 트랙(`Pose`, `Curve`, `Tracks`)은 배열 속성을 대상으로 받지 않는다.
- JSON: 원소마다 기존 변환을 써서 배열로 쓴다. 읽을 때 배열이 아니거나 원소 하나라도 모양이 맞지 않으면 속성 전체를 건너뛴다(다른 속성과 같은 호환 규칙).

## 백엔드

- D3D12: `DISPATCH_MESH` 인자 하나인 명령 서명을 명령 리스트마다 하나 만들고, `ExecuteIndirect`를 명령 수 1로 부른다.
- Vulkan: [rhi-mapping.md](../rhi-mapping.md)의 `DispatchMeshIndirect` 행.

## 한계

`shortcut:` 주석이 있는 곳:

- `RHI\CommandList.h`의 `DispatchMeshIndirect`: 호출 하나가 그리기 하나다. 프레임 기록 시간이 문제가 되면 여러 원소를 한 호출로 읽는다.
- `MeshPass.cpp`: 그림자를 드리우지 않는 묶음도 그림자 시점에서 컬링 시험을 한다.

정적 메시의 메시렛 컬링은 [internals/meshlet-culling.md](meshlet-culling.md)에 있다. 가림 컬링, LOD는 없다.

## 근거

- 그룹 수 한도: DirectX-Specs `d3d/MeshShader.md`("DispatchMesh API"), Vulkan-Docs `chapters/limits.adoc`(`maxMeshWorkGroupCount`, `maxMeshWorkGroupTotalCount`).
- 그룹 순서의 래스터화: DirectX-Specs `d3d/MeshShader.md`("Rasterization order"), Vulkan-Docs "Mesh Shader Primitive Ordering".
- 간접 인자 배리어: DirectX-Specs `d3d/D3D12EnhancedBarriers.md`(`SYNC_EXECUTE_INDIRECT`, `ACCESS_INDIRECT_ARGUMENT`), Vulkan-Docs `chapters/synchronization.adoc`.
- 균일하지 않은 힙 번호: DirectX-Specs `d3d/HLSL_SM_6_6_DynamicResources.md`, Vulkan-Docs `chapters/features.adoc`(`shaderSampledImageArrayNonUniformIndexing`).
