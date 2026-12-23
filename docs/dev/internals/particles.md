# 파티클 (엔진 내부)

쓰는 법은 [usage/particles.md](../usage/particles.md)에 있다. 이 문서는 데이터가 CPU에서 GPU로 가는 길, 프레임 안의 패스와 배리어, 백엔드에 기대는 점을 적는다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 에셋 | `ParticleEffect` | JSON을 신뢰하지 않는 입력으로 읽어 `ParticleEffect`로 만든다. 색·크기 곡선은 `Animation::ReadCurve`로 읽고 수명의 `c_lifetimeSamples` 지점 표로 굽는다 |
| CPU 이미터 | `Emitter` | 주기 시간, 초당 개수의 소수 누적, 다음 버스트, 고리의 머리, 낳은 순번을 들고 한 프레임 동안 낳을 범위(`first`·`count`·`sequence`)를 정한다. 규칙의 정본은 `Emitter.h` |
| 모듈 | `ParticleModule` | 효과를 경로마다 한 번 읽어 공유한다. `Animate`에서 시작 순서대로 `World::CanTick`인 시스템의 이미터를 진행하고, 결과를 컴포넌트에 남긴다 |
| 컴포넌트 | `ParticleSystem` | 효과·시스템 번호(난수 씨앗)·이번 프레임에 낳을 범위·진행 시간을 들고 있다. 이 값들은 Level 파일에는 없고 세이브에는 담긴다 |
| 충돌 대상 | `ParticleColliders` | 월드의 활성·비트리거 콜라이더를 `Physics::GetWorldShape`로 모으고, 이미터에서 가까운 `c_maxColliders`개를 고른다 |
| GPU 인스턴스 | `ParticleSimulation` | 시스템 하나의 입자 버퍼·정렬 목록·콜라이더 버퍼와 낳기·움직이기·정렬·그리기 명령 |
| 패스 | `ParticlePass` | 렌더러의 `WorldPass`([internals/game-project.md](game-project.md)). 시스템마다 인스턴스를 만들고 없애며, 프레임의 갱신·그림자·그리기 순서를 맡는다 |
| 셰이더 | `Particle*.hlsl`, `Particle.hlsli`, `ParticleDraw.hlsli` | 낳기·움직이기(충돌)·정렬 키·바이토닉 단계(컴퓨트), 사각형(메시), 색·깊이 페이드·그림자 컷아웃(픽셀) |

모두 파티클 플러그인(`Plugins\Particles\`)에 있다. 에셋·이미터·모듈·컴포넌트·충돌 대상은 RHI를 모르고, GPU 쪽은 인스턴스·패스·셰이더뿐이다. 이 둘을 잇는 것은 컴포넌트가 내놓는 낳을 범위와 효과 포인터다. 셰이더는 플러그인 프로젝트가 컴파일해 실행 파일 폴더에 `.cso`로 둔다.

## 데이터

- **입자**: 32바이트(`GpuParticle`: 위치·나이·속도·수명). 시스템마다 `maxParticles`칸의 `WritableBuffer`가 고리 버퍼다. 처음에는 0으로 채워져 나이 0, 수명 0이고, 나이가 수명보다 작을 때만 살아 있다.
- **고리**: CPU가 머리와 개수를 정하고 GPU는 그 칸에 쓰기만 한다. 차면 가장 오래된 칸을 덮어쓴다. 원자 연산, 죽은 칸 목록, 간접 디스패치는 없다.
- **난수**: 칸·낳은 순번·시스템 번호·용도(위치·방향·속력·수명)의 PCG 해시. 같은 월드에 같은 프레임 시간이면 같은 결과가 나온다.
- **수명 표**: 효과마다 `c_lifetimeSamples`개의 (색, 크기) 버퍼 하나를 인스턴스가 공유한다. 원소는 32바이트다(아래 Vulkan 절).
- **정렬 목록**: 반투명 효과만 가진다. `maxParticles` 이상의 2의 거듭제곱 개의 (깊이, 칸) 항목이다.
- **콜라이더**: 충돌을 켠 효과만 `PerFrameBuffer`로 `c_maxColliders`개(`GpuCollider`)를 가진다. 상자는 중심·축 셋·반 크기, 구는 중심·반지름, 메시는 메시 맵(중심·축 셋)과 노드·삼각형 버퍼의 바인드리스 번호다. 메시 버퍼는 메시마다 한 번 올려 패스가 가진다([internals/mesh-collider.md](mesh-collider.md) "다른 모듈에 주는 표면").

## 프레임 흐름

그래픽스 모듈의 `WorldRenderer::Draw` 안, 카메라가 있을 때:

1. `ParticlePass::Update`: 콜라이더를 한 번 모은다. 이어서 Level·게임오브젝트 순서로 `ParticleSystem`을 돌며 인스턴스가 없으면 만든다. `CanTick`이면 인스턴스마다 아래 컴퓨트를 기록하고, 그리기 목록에 넣는다. 월드에서 사라진 시스템의 인스턴스는 지운다.
   1. 낳기(낳을 것이 있을 때): `ParticleSpawnComputeShader`. 배리어 입자 `ComputeReadWrite → ComputeReadWrite`. 인스턴스가 지난 `Update`의 이미터 위치를 들고 있고, `Particles::EmitterMove`가 이동 벡터를 정한다. 셰이더는 i번째 입자를 이동의 (i + 1) / `count` 지점에 놓는다. `CanTick`이 아닌 프레임은 지난 위치를 지운다. 지난 위치는 세이브에 담지 않는다.
   2. 움직이기: `ParticleSimulateComputeShader`. 중력, 이동, 나이, 충돌을 처리한다. 배리어 입자 `ComputeReadWrite → ShaderRead`.
   3. 반투명만: `ParticleSortKeysComputeShader`가 카메라 앞 방향 깊이를 쓰고(죽은 입자는 맨 뒤 값), 바이토닉 단계(`ParticleSortStepComputeShader`)를 블록 크기·거리마다 디스패치한다. 단계 앞마다 정렬 목록 `ComputeReadWrite → ComputeReadWrite`, 끝에 `ComputeReadWrite → ShaderRead`.
2. 그림자 맵(방향광 캐스케이드, 스포트, 점 여섯 면): 각 패스 끝에서 `ParticlePass::DrawShadows`가 `castShadows` 효과를 조명의 뷰·투영으로 그린다. 사각형 축은 그 조명 행렬에서 뽑는다(`ProjectionAxis`). 컷아웃 픽셀 셰이더가 알파 × 색 알파 < `c_shadowAlphaCutoff`인 픽셀을 버리고, 깊이만 쓴다.
3. 주 렌더링 앞 구간(`BeginRendering(rt, clear, depth)`, 깊이 `DepthWrite`): 배경, 큐브·메시, 월드 스프라이트.
4. 깊이 버퍼 `DepthWrite → DepthRead`.
5. 뒤 구간(`BeginRendering(rt, depth)`, 지우지 않음, 읽기 전용 깊이): `ParticlePass::Draw`가 시스템을 게임오브젝트 위치 기준 먼 것부터(같으면 순회 순서) 그린다.
6. 표본이 여럿이면 장면을 평균 낸다([internals/antialiasing.md](antialiasing.md)). 이어서 깊이 버퍼 없이 화면 스프라이트, UI.
7. 다음 프레임 시작은 깊이 버퍼를 `Undefined → DepthWrite`로 바꾼다. 앞 구간이 지우므로 내용을 버려도 되고, 앞 프레임의 `DepthRead`가 무엇이든 받는다.

`ParticlePass`는 `Update` 없이 `DrawShadows`·`Draw`를 부르면 `std::logic_error`를 던진다.

입자 버퍼는 프레임마다 처음 쓰일 때 배리어가 없다. 프레임마다 `ExecuteCommandLists`가 따로이고, 앞 프레임 쓰기는 다음 호출에서 보인다(RHI 규칙, [rhi-mapping.md](../rhi-mapping.md) §3).

## 그리기

- 메시 셰이더 그룹 하나가 입자 `c_particlesPerMeshGroup`개를 맡아, 카메라의 오른쪽·위 축으로 사각형을 만든다. 정렬 목록이 있으면 i번째 항목의 칸을 읽는다.
- 시트 칸은 메시 셰이더가 고른다: `overLifetime`은 수명 비율 × 칸 수, `framesPerSecond`는 나이 × 초당 칸 수를 칸 수로 나눈 나머지다. 텍스처의 슬라이스가 둘 이상이면 칸 번호가 슬라이스 번호이고, 아니면 그림 안의 사각형이다([internals/textures.md](textures.md)).
- 픽셀 셰이더는 텍셀 색에 텍셀 알파를 곱한 뒤 수명 색을 곱한다(미리 곱한 알파 섞기). 가산 효과는 알파 0을 내보내 뒤 알파를 바꾸지 않는다. 파이프라인은 둘 다 `PremultipliedAlpha`, 깊이 `TestOnly`다.
- 깊이 페이드: 깊이 버퍼 값을 `Math::PerspectiveFovRH`의 식 z = f(d − n) / (d(f − n))을 거꾸로 풀어 선형 깊이로 바꾸고, (장면 깊이 − 입자 깊이) / `distance`를 0~1로 잘라 알파에 곱한다. 표본이 여럿이면 `ParticleMultisampledPixelShader`가 픽셀의 가장 먼 표본으로 계산한다.

## 충돌

- 움직인 뒤의 위치에서, 반지름 = 수명 표 크기 × 0.5인 구로 콜라이더마다 겹침을 잰다. 구는 중심 거리, 상자는 축 셋으로 바꾼 지역 좌표에서 판정한다. 중심이 상자 안이면 가장 얕은 면으로 밀어낸다.
- 겹치면 법선 쪽으로 밀어낸다. 다가오던 법선 속도는 반발 계수만큼 뒤집고, 접선 속도는 마찰 × (1 + 반발) × 법선 속력만큼 줄인다(쿨롱 마찰 꼴, 접선 속력 아래로 자름).
- 메시 콜라이더는 입자의 프레임 경로 경계로 트리를 순회해 삼각형 앞면에 닿거나 앞면을 넘어온 입자를 민다([internals/mesh-collider.md](mesh-collider.md)).
- 알려진 한계 둘(`ParticleSimulateComputeShader.hlsl`의 `shortcut:`): 상자·구는 프레임 끝 위치만 보므로 빠른 입자가 얇은 콜라이더를 지나칠 수 있고, 비탈에 멈춘 입자는 프레임마다 미끄러진다.
- 콜라이더 모양은 물리와 같은 함수(`Physics::GetWorldShape`)로 만들어, 스케일·검사·예외가 물리와 같다.

## 수명과 오류

- 인스턴스는 `ParticlePass` 안에 있고 시스템 번호로 찾는다. 디바이스를 다시 만들면 렌더러와 함께 사라지고, 다음 `Update`에서 빈 고리로 다시 만든다. 이미터 상태는 컴포넌트에 있어 이어진다.
- 세이브는 시스템마다 고리 버퍼를 GPU에서 읽어 담고, 불러오면 인스턴스를 모두 새로 만들어 그 내용으로 시작한다([internals/save-load.md](save-load.md)).
- 그래픽스가 그리지 않는 프레임에는 `Update`가 불리지 않는다. 모듈은 이미터를 진행했으므로 그 프레임에 낳을 입자는 잃는다.
- 오류: JSON은 `std::runtime_error`(출처 "Particle effect file <경로>"와 위치), 콜라이더 한도·메시 삼각형 한도 초과는 `std::invalid_argument`, 순서 위반은 `std::logic_error`. 중간에서 잡지 않는다.

## 백엔드

- 쓰는 RHI 기능: `WritableBuffer`, `BufferBarrier`(`BufferState`), `ComputePipeline`, `SetComputeConstants`, `Dispatch`, `DepthBuffer`의 `DepthRead`, 지우지 않는 `BeginRendering(rt, depth)`. 양쪽 API 대응과 근거는 [rhi-mapping.md](../rhi-mapping.md).
- 상수는 셰이더마다 `RHI::c_maxDrawConstantsSize` 이하다(`static_assert`). 낳기 셰이더는 그 안에 들도록 월드 행렬의 마지막 열을 빼고 `float4x3`로 받는다.
- Vulkan: 셰이더는 `dxc -spirv -fspv-target-env=vulkan1.3 -fvk-use-dx-layout -fvk-bind-resource-heap 0 0 -fvk-bind-sampler-heap 1 0`로 컴파일되고 `spirv-val --target-env vulkan1.3`을 통과한다. 구조 버퍼 원소의 stride는 16의 배수여야 해서 수명 표 원소를 32바이트로 채웠다(D3D12도 같은 배치).
- 깊이 페이드의 "같은 렌더링에서 깊이 시험과 샘플링"은 D3D12 `DIRECT_QUEUE_GENERIC_READ` 레이아웃, Vulkan `DEPTH_READ_ONLY_OPTIMAL` + `LOAD_OP_LOAD` + `STORE_OP_NONE` + 깊이 쓰기 끔으로 된다. Vulkan 쪽은 1.3 코어 기능만 쓴다.

## 시험

- `ParticleTests`(GPU 없음): 효과 JSON의 모든 멤버와 거부되는 파일, 수명 표, 이미터(초당 개수·버스트·주기·반복 없는 끝·고리), 이미터의 이동과 순간이동 판정, 충돌 대상 모으기와 가까운 순 고르기, 메시 패킹, 모듈, `ParticleSystem`, Level 저장, 데모 에셋.
- `RHID3D12Tests`(GPU): 컴퓨트 파이프라인·쓰기 버퍼·버퍼 배리어·읽기 전용 깊이, 낳기(이동 경로에 나누기 포함)·움직이기·충돌(메시 포함)·정렬 결과, 깊이 페이드 값, 그림자 맵의 입자 깊이.
- 그림자 패스에서 입자가 빠지는 결함은 디버그 레이어로 드러나지 않아 실행 화면으로 확인한다.
