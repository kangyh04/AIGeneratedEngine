# 그래픽 API 추상화(RHI) 설계

엔진은 DirectX 12와 Vulkan을 모두 지원한다. 렌더러는 공통 인터페이스(RHI)만 보고 그리고, 실제 API 호출은 백엔드가 맡는다.

## 1. 레이어

| 프로젝트 | 종류 | 역할 | 포함해도 되는 그래픽 헤더 |
|---|---|---|---|
| `CustomEngine` | 정적 라이브러리 | 앱 셸(창, 메인 루프), 모듈(입력·그래픽스·물리·오디오), 렌더러, 백엔드 선택 | 없음 |
| `AIPlugin`, `AnimationPlugin`, `ParticlePlugin`, `NetworkPlugin` | 정적 라이브러리 | 게임이 골라 링크하는 플러그인([usage/game-project.md](usage/game-project.md)). 파티클은 렌더 패스로 RHI를 쓴다 | 없음 |
| `TechDemo` | 실행 파일 | 데모 게임. 엔진과 플러그인을 링크한다 | 없음 |
| `RHI` | 정적 라이브러리 | 인터페이스와 공통 타입 | 없음 |
| `RHID3D12` | 정적 라이브러리 | RHI의 DirectX 12 구현 | `d3d12.h`, `dxgi*.h` |
| `RHIVulkan` | 정적 라이브러리 | RHI의 Vulkan 구현 | `vulkan/*.h` |
| `RHID3D12Tests` | 콘솔 실행 파일 | 창 없이 도는 DirectX 12 백엔드 시험과, 엔진 라이브러리를 링크한 렌더러 시험(렌더 컬링·그림자 컬링 그림 비교 포함) | 없음 |
| `MathTests` | 콘솔 실행 파일 | 수학 라이브러리([math-design.md](math-design.md))와 카메라 시험 | 없음 |
| `InputTests` | 콘솔 실행 파일 | 입력 상태, 마우스 포인터, 게임패드 데드존, 카메라 조작, 입력 액션·컨텍스트 시험 | 없음 |
| `ReflectionGenerator` | 콘솔 실행 파일 | 리플렉션 코드 생성기([engine-architecture.md](engine-architecture.md) §4) | 없음 |
| `ReflectionTests` | 콘솔 실행 파일 | 생성기 파서와 생성된 리플렉션 코드 시험 | 없음 |
| `AnimationTests` | 콘솔 실행 파일 | 애니메이션 곡선·클립·Animator·이벤트·뼈대 클립 파일·뼈대 트랙 시험([usage/animation.md](usage/animation.md)) | 없음 |
| `JsonConverter` | 콘솔 실행 파일 | Release 빌드 때 JSON 에셋을 같은 값의 바이너리로 바꾸는 변환 도구([internals/json.md](internals/json.md)) | 없음 |
| `JsonTests` | 콘솔 실행 파일 | JSON 텍스트·바이너리 읽기·쓰기 시험 | 없음 |
| `MeshConverter` | 콘솔 실행 파일 | 빌드 때 glTF 2.0을 엔진 메시 파일로 바꾸는 변환 도구([usage/meshes.md](usage/meshes.md)) | 없음 |
| `MeshTests` | 콘솔 실행 파일 | 메시 파일(스키닝·법선·탄젠트·재질) 읽기·쓰기, 관절 행렬, glTF 변환(법선·MikkTSpace·재질·텍스처·스킨·애니메이션, Fox) 시험 | 없음 |
| `TextureConverter` | 콘솔 실행 파일 | 빌드 때 스프라이트·파티클 PNG를 밉맵이 든 텍스처 파일로 바꾸는 변환 도구([usage/textures.md](usage/textures.md)) | 없음 |
| `TextureTests` | 콘솔 실행 파일 | 텍스처 파일 읽기·쓰기·거부, 밉 값, 블록 압축 오차, 격자·시트 변환 시험(GPU 없이) | 없음 |
| `bc7enc` | 정적 라이브러리 | `ThirdParty\bc7enc`의 외부 소스(MIT 또는 public domain). 변환 도구와 시험만 링크한다 | 없음 |
| `meshoptimizer` | 정적 라이브러리 | `ThirdParty\meshoptimizer`의 외부 소스(MIT). 변환 도구와 `MeshTests`만 링크한다 | 없음 |
| `EnvironmentConverter` | 콘솔 실행 파일 | 빌드 때 Radiance `.hdr`를 엔진 환경 파일로 바꾸는 변환 도구([ibl-design.md](ibl-design.md)) | 없음 |
| `EnvironmentTests` | 콘솔 실행 파일 | `.hdr` 읽기·큐브 변환·밉·GGX 필터링·irradiance·BRDF 표·환경 파일 시험(GPU 없이) | 없음 |
| `mikktspace` | 정적 라이브러리 | `ThirdParty\mikktspace`의 외부 C 소스(zlib 형식 고지). 변환 도구와 `MeshTests`만 링크한다 | 없음 |
| `SpriteTests` | 콘솔 실행 파일 | PNG 디코드·스프라이트 시트·화면 변환·그리기 순서·그림자 빌보드 회전·스프라이트 Level 저장 시험(GPU 없이, [usage/sprites.md](usage/sprites.md)) | 없음 |
| `SceneTests` | 콘솔 실행 파일 | 게임오브젝트·컴포넌트·World·Level 저장·불러오기·조명 모으기 시험([engine-architecture.md](engine-architecture.md)) | 없음 |
| `PhysicsTests` | 콘솔 실행 파일 | 물리 모듈·컴포넌트·이벤트·레이캐스트·쓸기·겹침 질의·넓은 단계(네 방식)·충돌 레이어·CCD 시험([usage/physics.md](usage/physics.md)) | 없음 |
| `SpatialTests` | 콘솔 실행 파일 | 옥트리, 상자·이동 상자·절두체 판정, 공간 모듈의 경계(메시·스킨·스프라이트·콜라이더·부모)·질의·갱신 시점·Null 그래픽스, CPU 컬링 보수성 시험(GPU 없이, [usage/spatial.md](usage/spatial.md)) | 없음 |
| `miniaudio` | 정적 라이브러리 | `ThirdParty\miniaudio`의 외부 소스(miniaudio는 public domain 또는 MIT No Attribution, 함께 든 stb_vorbis는 public domain 또는 MIT). 엔진과 `AudioTests`가 링크한다 | 없음 |
| `AudioTests` | 콘솔 실행 파일 | 오디오 모듈·`AudioSource`·`AudioListener`·그룹·스트리밍·3D 감쇠·패닝·도플러·비활성·손상 파일·Level 저장 시험(장치 없이, [usage/audio.md](usage/audio.md)) | 없음 |
| `FontConverter` | 콘솔 실행 파일 | 빌드 때 TrueType·OpenType 글꼴을 SDF 아틀라스 글꼴 파일로 바꾸는 변환 도구. `ThirdParty\stb_truetype`(public domain 또는 MIT)을 소스로 포함한다([usage/ui.md](usage/ui.md)) | 없음 |
| `UITests` | 콘솔 실행 파일 | SDF 계산·글꼴 변환·글꼴 파일·UTF-8·텍스트 배치·`ScreenRect`·`Text`·`Button`·클릭 규칙·리스너·Level 저장 시험(GPU 없이, [usage/ui.md](usage/ui.md)). Windows의 `arial.ttf`를 읽는다 | 없음 |
| `NavigationTests` | 콘솔 실행 파일 | 평면·장애물·경사·계단·낮은 장애물·낮은 천장·층·회전·구·다리·funnel 모서리·무작위 장면의 내비 메시와 길찾기, 메시 밖, 제외 원, 만드는 시간 출력, 잘못된 입력, 한도, 결정성 시험([usage/ai.md](usage/ai.md)) | 없음 |
| `AITests` | 콘솔 실행 파일 | 행동 트리 노드·선점·halt 순서·블랙보드·JSON 오류·한도·등록, AI 모듈·`NavAgent`·`Sight`·잎·내비 메시 입력·다시 만들기·Level 저장, 데모 트리 시나리오 시험([usage/ai.md](usage/ai.md)) | 없음 |
| `NetworkTests` | 콘솔 실행 파일 | Null 네트워크 모듈을 World에 넣고 찾기·프레임 갱신·소멸 시험([usage/network.md](usage/network.md)) | 없음 |
| `ParticleTests` | 콘솔 실행 파일 | 파티클 효과 JSON(모든 멤버, 수명 표, 거부되는 파일)·이미터·충돌 대상 모으기와 가까운 순 고르기·모듈·`ParticleSystem`·Level 저장·데모 에셋 시험(GPU 없이, [internals/particles.md](internals/particles.md)) | 없음 |
| `SaveTests` | 콘솔 실행 파일 | World 스냅샷의 이어하기 비트 비교·왕복·거부되는 데이터, 슬롯 파일, base64, 이어하기 검사 시험(GPU 없이, [internals/save-load.md](internals/save-load.md)) | 없음 |

의존 방향: `CustomEngine`·플러그인 → `RHI` ← `RHID3D12`, `RHIVulkan`.

- 백엔드는 서로를 모른다. 공통 코드가 필요하면 `RHI`로 올린다.
- `RHI` 인터페이스에는 `ID3D12*`, `DXGI_*`, `Vk*` 타입이 나오지 않는다. 창 핸들(`HWND`)은 스왑체인을 만들 때만 받는다.
- `CustomEngine`이 백엔드에서 쓰는 것은 디바이스 생성 함수 하나씩뿐이다(`CreateD3D12Device`, `CreateVulkanDevice`). 나머지는 전부 `RHI` 인터페이스로 부른다.
- 그래픽스 모듈은 명령줄 `-graphics=<이름>`으로 고르고(`App.cpp`의 `c_graphicsModules`), RHI 그래픽스 모듈 안의 백엔드는 실행할 때 고른다. 백엔드는 DirectX 12 하나이고, 백엔드를 고르는 명령줄 옵션은 Vulkan 백엔드(아래 구현 순서 2)를 만들 때 정한다. 고른 백엔드를 만들 수 없으면 오류를 보여 주고 끝낸다. 다른 백엔드로 바꿔서 실행하지 않는다.

## 2. GPU 요구 사항

| 항목 | DirectX 12 | Vulkan |
|---|---|---|
| 버전 | Feature Level 12_0, 셰이더 모델 6.6 | Vulkan 1.3 |
| 지오메트리 | Mesh Shader Tier 1 | `VK_EXT_mesh_shader`(태스크·메시) |
| 바인드리스 | Resource Binding Tier 3 | `VK_EXT_mutable_descriptor_type`, descriptor indexing |
| 배리어 | Enhanced Barriers | synchronization2(1.3 필수 기능) |
| 렌더 패스 | — | dynamic rendering(1.3 필수 기능) |
| 펜스 | `ID3D12Fence` | timeline semaphore |
| 버퍼 구조체 배치 | — | `scalarBlockLayout` |
| 블록 압축 텍스처 | —(Feature Level 12_0의 필수 형식) | `textureCompressionBC` |
| 비등방 필터 | —(Feature Level 12_0에서 16배) | `samplerAnisotropy` |

디바이스를 만들 때 이 항목을 검사하고, 모자라면 무엇이 없는지 적은 예외를 던진다.

## 3. 개념 대응

| RHI | DirectX 12 | Vulkan |
|---|---|---|
| `Device` | `ID3D12Device` + 그래픽 큐 | `VkInstance`, `VkDevice` + 그래픽 큐 |
| `SwapChain` | `IDXGISwapChain3` | `VkSwapchainKHR` + `VkSurfaceKHR` |
| `CommandList` | `ID3D12GraphicsCommandList7` | `VkCommandBuffer` |
| `Buffer`, `Texture` | `ID3D12Resource` | `VkBuffer`, `VkImage` + 메모리 |
| `SampledTexture` | `ID3D12Resource` + SRV | `VkImage` + `VkImageView` + 메모리 |
| `DepthTexture` | 형식 없는(typeless) `ID3D12Resource` + 슬라이스마다 DSV + 배열 SRV | `VkImage` + 슬라이스마다 뷰 + 배열 뷰 + 메모리 |
| `DepthBuffer` | 형식 없는 `ID3D12Resource` + 쓰기 DSV + 읽기 전용 DSV + SRV | `VkImage` + 뷰 + 메모리 |
| `WritableBuffer` | 기본 힙 `ID3D12Resource`(UAV 허용) + 구조체 SRV + 구조체 UAV | storage buffer `VkBuffer` + 메모리 |
| `ReadbackBuffer` | `READBACK` 힙 `ID3D12Resource`(진행 중인 프레임 수만큼 사본) | host visible `VkBuffer` + 메모리 |
| 고정 샘플러 | 셰이더에서 보이는 샘플러 힙의 디스크립터 | 바인딩 1의 `VkSampler` |
| `GraphicsPipeline` | 증폭·메시·픽셀 셰이더 PSO(파이프라인 상태 스트림) | 태스크·메시·프래그먼트 `VkPipeline` |
| `ComputePipeline` | 컴퓨트 PSO | 컴퓨트 `VkPipeline` |
| 메시 그리기 | `DispatchMesh`, 버퍼의 그룹 수로는 `ExecuteIndirect` | `vkCmdDrawMeshTasksEXT`, 버퍼의 그룹 수로는 `vkCmdDrawMeshTasksIndirectEXT` |
| 컴퓨트 디스패치 | `Dispatch` | `vkCmdDispatch` |
| 제출 번호 | 펜스 값 | timeline semaphore 값 |
| 렌더 타깃 시작·끝 | `OMSetRenderTargets` + Clear | `vkCmdBeginRendering`·`vkCmdEndRendering` |
| 배리어 | `Barrier`(Enhanced Barriers) | `vkCmdPipelineBarrier2` |
| 바인드리스 목록 | 셰이더에서 보이는 디스크립터 힙(리소스, 샘플러) | 디스크립터 셋 1개(바인딩 0 리소스, 1 샘플러) |
| 드로우별 상수 | 루트 상수(`b0`) | 푸시 상수 |

## 4. 인터페이스 규칙

**범위.** 인터페이스에는 렌더러가 실제로 부르는 기능만 둔다. 기능을 넣을 때는 [rhi-mapping.md](rhi-mapping.md)에 양쪽 대응과 근거를 먼저 적고, 한쪽에만 있는 개념이면 넣지 않는다.

**바인드리스.** 셰이더가 읽는 자원은 만들어질 때 전역 목록의 번호를 받는다. 프레임마다 바뀌는 버퍼는 진행 중인 프레임 수만큼 사본과 번호를 가지고, 값을 쓸 때 이번 프레임의 번호를 돌려준다. 이 버퍼(`PerFrameBuffer`)는 셰이더에서 `StructuredBuffer<T>`이고 원소 수(1 이상)는 만들 때 정한다. 원소 크기 규칙은 `CreateBuffer`와 같고, 원소 크기 × 개수는 `c_maxPerFrameBufferSize`까지다. 이 상한은 사본 `c_frameCount`개가 Direct3D 12가 보장하는 리소스 크기 128MB 안에, 사본 하나가 Vulkan이 보장하는 storage buffer 범위 2^27바이트 안에 들게 정했다(rhi-mapping.md 한도 표). `Write`는 원소 전부를 한 번에 쓰고 프레임마다 한 번만 부른다. 렌더러는 번호를 드로우별 상수로 넘기고, 셰이더는 `ResourceDescriptorHeap[번호]`로 꺼낸다. 드로우별 상수는 Vulkan 1.3이 보장하는 128바이트까지만 쓴다. 바인딩 레이아웃이나 세트를 만드는 인터페이스는 없다. 버퍼는 상수까지 모두 `StructuredBuffer`로 읽고, 상수 버퍼 뷰는 두지 않는다. `ConstantBuffer`를 전역 목록에서 꺼내 배열 멤버를 반복문으로 읽으면 DXC가 잘못된 SPIR-V를 만들기 때문이다.

**지오메트리.** 정점 셰이더를 쓰지 않는다. 태스크(DirectX 이름은 증폭) 셰이더가 그릴 메시렛을 고르고, 메시 셰이더가 정점과 삼각형을 만들고, 픽셀 셰이더가 색을 쓴다.
- 입력 조립 단계가 없으므로 정점·인덱스 버퍼 바인딩, 입력 레이아웃, 인덱스 드로우도 없다. 정점과 메시렛 데이터는 셰이더가 전역 목록에서 읽는다.
- 태스크 셰이더는 없어도 된다. 메시 셰이더는 항상 있다. 픽셀 셰이더는 렌더 타깃이 없는 파이프라인(깊이만 쓰는 그림자 패스)에서만 빠질 수 있다.
- 두 API에서 모두 되는 한도 안에서 쓴다: 그룹당 스레드 128개, 메시 셰이더 그룹당 출력 정점 256개·삼각형 256개, 태스크에서 메시로 넘기는 페이로드 16KB.

**컴퓨트.** 컴퓨트 셰이더는 `ComputePipeline`(`CreateComputePipeline`)이고, `SetPipeline` → `SetComputeConstants` → `Dispatch`로 돌린다.
- 그룹은 스레드 128개, groupshared 16 KiB까지(Vulkan 1.3 보장). `Dispatch`는 차원마다 `c_maxComputeGroupCount`까지다. 상수 크기 규칙은 드로우별 상수와 같다.
- 컴퓨트가 쓰는 버퍼는 `WritableBuffer`(`CreateWritableBuffer`)다. 번호가 둘이다: 컴퓨트(그리고 `DrawReadWrite` 상태에서 증폭 셰이더)가 `RWStructuredBuffer<T>`로 쓰는 쓰기 번호, 모든 셰이더가 `StructuredBuffer<T>`로 읽는 바인드리스 번호. 크기는 `c_maxWritableBufferSize`까지이고, 데이터를 주지 않으면 0으로 시작한다(커밋된 자원의 0 초기화는 보장되지 않아 0을 업로드한다). 숨은 카운터(`Append`·`Consume` 등)는 쓰지 않는다.
- 그리기와 디스패치를 오가면 다른 쪽의 파이프라인과 상수를 잃는다. 바꾼 뒤 첫 그리기·디스패치 전에 다시 설정한다.

**자원 해제.** GPU가 다 쓴 자원만 해제한다. 이 책임은 RHI 안에 있다.
- 자원 객체가 소멸하면 백엔드는 네이티브 객체를 바로 놓지 않고, 해제 대기 목록에 넣는다. 함께 적는 번호는 기록 중인 프레임이 있으면 그 프레임의 제출 번호, 없으면 마지막 제출 번호다. 그 번호를 GPU가 끝낸 뒤에 해제한다. 목록의 번호도 이때 재사용할 수 있게 된다.
- `Device`가 소멸할 때는 GPU를 기다린 다음 대기 목록을 비운다. 이 대기는 예외를 던지지 않는다.
- 디바이스는 자기가 만든 모든 객체보다 오래 살아야 한다.
- 프레임과 따로 커맨드 리스트를 실행하는 업로드와 CPU 읽기는 **실행하기 전에** 임시 버퍼·커맨드 할당자·업로드의 복사 대상을 그 제출 번호로 목록에 넣는다. 복사 대상은 생성자 안에서 업로드되므로, 실행이 예외로 끝나면 소멸자가 돌지 않아 스스로 목록에 들어가지 못한다.
- 스왑체인은 예외로, 소멸할 때 GPU를 기다리고 바로 해제한다. 창 하나에는 스왑체인이 하나만 있을 수 있기 때문이다.

**텍스처와 샘플러.** 셰이더가 읽는 텍스처는 밉이 없는 2D(`CreateTexture`), 밉이 있는 2D 배열(`CreateTextureArray`, 슬라이스가 하나여도 `Texture2DArray`로 읽는다), 밉이 있는 큐브(`CreateCubeTexture`, 면 순서는 `c_cubeFaces`)이고, 크기는 `c_maxTextureSize`까지다. 넘기는 바이트의 순서는 `RHI\TextureLayout.h`가 정본이다. 형식은 색이면 `R8G8B8A8Srgb`·`BC7Srgb`, 그 밖의 0~1 데이터면 `R8G8B8A8Unorm`·`BC7Unorm`(한 채널이면 `R8Unorm`, 두 채널이면 `BC5Unorm`), 0~1 밖의 값이면 `R16G16B16A16Float`·`R16G16Float`이다. BC 형식은 밉 0의 너비·높이가 4의 배수여야 한다. 큐브에서 방향이 면·텍셀을 고르는 방식은 Vulkan의 큐브 면 선택을 따른다([rhi-mapping.md](rhi-mapping.md)). `Srgb` 텍스처는 샘플링할 때 빨강·초록·파랑을 필터 전에 선형으로 풀고 알파는 그대로 둔다. 만들 때 픽셀을 복사하고, 그 뒤에 제출한 프레임은 배리어 없이 읽는다. 렌더 타깃·배리어에 쓰는 `Texture`와는 다른 클래스다. 샘플러는 디바이스가 만드는 고정 세트(점·선형·깊이 비교, u·v 반복 방식마다 하나인 비등방)이고, 번호는 `RHI\Types.h`의 상수와 `AnisotropicSampler`가 정본이다. 샘플러를 만드는 인터페이스는 없다.

**CPU로 읽기.** `ReadBuffer`(쓰기 버퍼 전체)와 `ReadTexture`(`Present` 상태인 밉·표본이 하나인 2D 텍스처, 패딩 없는 행)는 지금까지 제출한 작업의 결과를 CPU로 복사한다. 부를 때마다 GPU를 기다리므로 매 프레임 부르는 용도가 아니다. `BeginFrame`과 `SubmitFrame` 사이에서는 `std::invalid_argument`, 디바이스를 잃으면 `std::runtime_error`다. 스왑체인 이미지는 `SubmitFrame`과 `Present` 사이에 읽는다. `Present` 뒤에는 내용이 보장되지 않는다. 매 프레임 읽을 값은 `ReadbackBuffer`(`CreateReadbackBuffer`)에 `CommandList::CopyToReadback`(렌더링 구간 밖, 버퍼마다 한 프레임에 한 번)으로 복사하고 `Read`로 읽는다. GPU를 기다리지 않고, GPU가 끝낸 가장 늦은 프레임의 사본을 돌려준다. 그런 프레임이 아직 없거나 디바이스를 잃었으면 값이 없다.

**깊이 텍스처.** 깊이를 쓴 뒤 셰이더가 읽는 텍스처(그림자 맵)는 `DepthTexture`(`CreateDepthTexture`)다. 슬라이스 배열이고(슬라이스 수 상한 `c_maxTextureSlices`), `BeginRendering`이 슬라이스 하나를 지우고 깊이 대상으로 묶는다. 셰이더는 바인드리스 번호로 `Texture2DArray<float>`를 받아 깊이 비교 샘플러로 읽는다. 상태는 `Undefined`·`DepthWrite`·`PixelShaderRead`만 쓰고, 배리어는 모든 슬라이스에 한 번에 건다. 화면용 깊이 버퍼(`CreateDepthBuffer`)와는 다른 클래스다.

**깊이 버퍼.** 화면 그리기의 깊이는 `DepthBuffer`(`CreateDepthBuffer`, `D32Float`)다. 상태는 `Undefined`·`DepthWrite`·`DepthRead`다. `DepthWrite`에서는 `BeginRendering(rt, 지우기 색, depth)`가 지우고 시험·쓰기를 한다. `DepthRead`에서는 `BeginRendering(rt, depth)`가 지우지 않고 묶으며, 그리기는 깊이를 시험만 하고(`TestOnly`·`Off`) 픽셀 셰이더가 같은 깊이를 바인드리스 번호로 `Texture2D<float>`(표본이 여럿이면 `Texture2DMS<float>`)로 읽는다(깊이 페이드).

**렌더 텍스처와 멀티샘플.** 그린 뒤 셰이더가 읽는 렌더 타깃은 `CreateRenderTexture`로 만든다(`Texture`). 표본 수를 받고, 색 형식 말고도 0~1을 넘는 값을 담는 `R16G16B16A16Float`를 받는다. 깊이 버퍼도 표본 수를 받는다(`CreateDepthBuffer`).
- 표본 수는 1과 `c_multisampleCount`만 받는다. 두 API가 모든 GPU에 보장하는 수다. 파이프라인의 `SampleCount`는 그리는 대상의 표본 수와 같아야 한다.
- 렌더 텍스처의 상태는 `Undefined`·`RenderTarget`·`PixelShaderRead`·`ShaderRead`다. `PixelShaderRead`는 픽셀 셰이더만, `ShaderRead`는 픽셀과 컴퓨트 셰이더가 읽는다. 컴퓨트가 읽을 때만 `ShaderRead`를 쓴다(기다리는 단계가 하나 는다). 셰이더는 바인드리스 번호로 표본이 하나면 `Texture2D<float4>`, 여럿이면 `Texture2DMS<float4>`로 읽는다. 고정 resolve 함수는 없다. 스왑체인 이미지는 sRGB가 뷰에만 있어서 고정 resolve가 선형 평균을 내지 못하고, 깊이 형식의 resolve 지원은 Direct3D 12 문서끼리 어긋나기 때문이다.
- 스왑체인 이미지도 같은 `Texture`지만 상태가 `Undefined`·`RenderTarget`·`Present`이고, 셰이더가 읽지 않으며(번호를 물으면 예외) 표본이 늘 하나다.
- 픽셀 셰이더는 픽셀마다 한 번 실행되고, `sample`로 받는 입력이 있으면 덮인 표본마다 실행된다.
- 만들 때 적은 지우기 색으로 지운다. Direct3D 12는 다른 색이면 느리고 디버그 레이어가 경고한다.

**색 공간.** 셰이더는 선형 값으로 계산한다. 스왑체인 형식은 이미지를 렌더 타깃으로 쓸 때의 형식이고, 파이프라인 `RenderTargetFormat`에도 같은 값을 넣는다. 백 버퍼 `B8G8R8A8Srgb`는 셰이더 출력과 지우기 색을 sRGB로 인코딩해 저장하고, 섞기는 선형에서 한다. 엔진의 색 값(컴포넌트 속성, 코드 상수, 메시 파일 기본색)은 선형이고, sRGB로 저장되는 것은 이미지와 백 버퍼뿐이다.

**파이프라인 상태.** 섞기(`None`·`PremultipliedAlpha`), 깊이(`TestAndWrite`·`TestOnly`·`Off`, 비교는 less), 컬링(`Back`·`None`), 깊이 바이어스(상수·기울기 배율·clamp, 쓰지 않으면 0)는 desc에 기본값 없이 적는다. 렌더 타깃 형식은 비울 수 있고(깊이만 쓰는 파이프라인), 렌더 타깃이 있으면 픽셀 셰이더가 있어야 한다. 깊이 형식도 비울 수 있고(`BeginRendering(rt)`로 깊이 버퍼 없이 그리는 파이프라인), 그때 깊이는 `Off`여야 한다. 표본 수는 적지 않으면 1이다. 렌더 타깃이 없는 파이프라인의 픽셀 셰이더는 픽셀을 버리기만 하고 색을 내지 않는다(`SV_Target`을 내면 Direct3D 12 디버그 레이어가 경고한다. [rhi-mapping.md](rhi-mapping.md)). 채우기, 앞면 방향, 깊이 비교는 고정이다.

**상태와 배리어.** 텍스처 상태(`TextureState`: `RenderTarget`, `DepthWrite`, `Present` 등)와 쓰기 버퍼 상태(`BufferState`: `ComputeReadWrite`, `ShaderRead`, `IndirectArgument`, `DrawReadWrite`, `CopySource`)는 RHI의 열거형으로 표현하고 호출하는 쪽이 전·후 상태를 적는다. 백엔드는 열거형 하나를 자기 API의 동기화 단계·접근·레이아웃으로 바꾸는 표를 하나 가진다. 자동 상태 추적은 하지 않는다.
- `Undefined`에서 나오는 배리어는 내용을 버린다. 그 뒤에는 지우지 않고 전체를 덮어 그려도 된다.
- 같은 쓰기 버퍼를 잇는 디스패치 사이에는 `ComputeReadWrite → ComputeReadWrite` 배리어로 앞 쓰기를 보이게 한다. 프레임마다 처음 쓰는 버퍼에는 배리어가 필요 없다.
- 렌더링 구간(`BeginRendering`~`EndRendering`) 안에서는 배리어, `Dispatch`, 또 다른 `BeginRendering`을 부를 수 없다(Vulkan 동적 렌더링의 규칙). 짝 없는 `EndRendering`과 렌더링 구간을 연 채의 `SubmitFrame`도 마찬가지다. 백엔드는 이때 예외를 던진다.

**스왑체인.** "다음 이미지 얻기 → 그리기 → 제출 → 표시" 순서를 공통으로 쓴다. Vulkan에 필요한 이미지 획득·표시 세마포어는 백엔드 안에 숨긴다. 창 크기가 바뀌면 렌더러가 크기 변경을 부르고, Vulkan이 알려 주는 "스왑체인이 낡음"은 다음 이미지를 얻지 못하는 것으로 나타나고, 같은 크기 변경 경로로 처리한다. 이미지가 창보다 작으면 늘려서 보여 준다. Vulkan은 이 기능을 지원하지 않는 GPU가 있으므로, 백엔드가 따로 그린 이미지를 표시 직전에 늘려 복사하는 경로를 가진다.

**오류.** 실패한 `HRESULT`·`VkResult`는 값과 호출 위치를 담은 표준 예외로 던지고 앱의 `RunApp`에서만 잡는다. 디바이스 제거(DirectX 12)와 디바이스 손실(Vulkan)은 예외가 아니라 `Device`의 상태로 알리고, 그래픽스 모듈이 디바이스와 렌더러를 통째로 다시 만든다. 자원을 만드는 함수는 돌려줄 객체가 없으므로 손실 중에도 예외를 던진다.

**Vulkan 로더와 메모리.** `vulkan-1.dll`은 링크하지 않고 Vulkan 백엔드를 고를 때 volk로 불러온다. 그래서 Vulkan이 없는 PC에서도 DirectX 12로 실행된다. 로더는 그래픽 드라이버가 Windows에 설치한 것을 쓰고 실행 파일과 함께 배포하지 않는다. 로더를 불러오지 못하면 이유를 적은 예외를 던진다. 메모리 할당은 VMA를 쓴다. 둘 다 Vulkan SDK(`$(VULKAN_SDK)`)에 들어 있는 것을 쓴다.

**검증 레이어.** Debug 빌드는 백엔드에 맞는 검증 레이어(D3D12 디버그 레이어, `VK_LAYER_KHRONOS_validation`)를 켜고, 백엔드는 메시지 목록을 같은 형식으로 돌려준다. 앱이 정상 종료할 때 그래픽스 모듈이 그 목록을 `debug-layer.log`에 쓴다.

## 5. 셰이더

HLSL 원본 하나를 DXC로 두 번 컴파일한다.

| 결과 | 컴파일러 | 비고 |
|---|---|---|
| DXIL | Windows SDK의 DXC | 셰이더 모델 6.6 |
| SPIR-V | Vulkan SDK의 DXC(`$(VULKAN_SDK)\Bin\dxc.exe`) | Windows SDK의 DXC는 SPIR-V를 만들지 못한다 |

- SPIR-V는 `-fvk-use-dx-layout`으로 만들어 구조체 배치를 DirectX와 같게 한다. C++ 쪽 구조체는 하나만 둔다.
- SPIR-V는 진입점 이름을 `main`으로 통일하고(`-fspv-entrypoint-name=main`), 힙 바인딩을 `-fvk-bind-resource-heap 0 0`, `-fvk-bind-sampler-heap 1 0`으로 고정한다. 지정하지 않으면 DXC가 셰이더가 쓰는 힙부터 번호를 매겨 셰이더마다 달라진다.
- 드로우별 상수 선언만 API마다 다르다(`register(b0)`와 `[[vk::push_constant]]`). 이 차이는 공용 헤더 한 곳의 매크로로 감춘다.

## 6. 좌표와 행렬

렌더러와 셰이더는 DirectX 기준을 쓴다: 클립 공간 Y는 위쪽이 양수, 깊이는 0~1. Vulkan은 Y가 반대라서 백엔드가 뷰포트 높이를 음수로 넣어 뒤집는다. 셰이더에서는 뒤집지 않는다.

## 7. 구현 순서

각 단계는 앞 단계가 끝나야 시작한다. 완료 조건에는 Debug·Release 빌드 경고 0, 종료 코드 0, 검증 레이어 메시지 0이 항상 포함된다.

1. **DirectX 12를 RHI 아래로 옮기기**
   - `RHI`와 `RHID3D12`를 만들고 `DeviceResources`·`Sample3DSceneRenderer`의 D3D12 코드를 옮긴다.
   - 정점 셰이더를 메시 셰이더로 바꾼다. 큐브는 메시렛 하나로 그린다.
   - 완료: 지금과 같은 회전 큐브가 나온다. `CustomEngine`과 `RHI`에 `d3d12`·`dxgi` 참조가 없다. 창 크기 변경·최소화·디바이스 재생성이 그대로 동작한다.

   1단계가 끝나면 2단계 전에 엔진 자체 수학 라이브러리를 만들고 렌더러의 DirectXMath를 교체한다. 수학 타입은 그래픽 API나 그 SDK가 주는 것(DirectXMath, glm)을 쓰지 않고, 계산은 SIMD로 한다. RHI 인터페이스에는 벡터·행렬 타입이 나오지 않는다.

   2단계를 시작하기 전에도 렌더링 기능은 DirectX 12로 계속 늘린다. 그동안 인터페이스에 넣는 기능은 [rhi-mapping.md](rhi-mapping.md)에 Vulkan 대응을 적고, 새 셰이더는 SPIR-V로도 컴파일되는지 확인한다.

2. **Vulkan 백엔드**
   - `RHIVulkan`을 만들고, 명령줄로 Vulkan 백엔드를 골라 같은 큐브를 그린다.
   - 완료: 렌더러 코드를 API별로 나누지 않고 큐브가 나온다. 이 단계에서 인터페이스를 고쳐야 하면 고치고 DirectX 12 쪽도 함께 맞춘다.
3. **양쪽 동등성 확인**
   - 같은 장면·같은 시각의 화면을 두 백엔드로 저장해 비교하는 시험을 만든다.
   - 완료: 두 화면의 차이가 정한 허용치 안이다. 이후 새 렌더링 기능은 두 백엔드에 함께 넣는다.

## 8. 정하지 않은 것

- 3단계 화면 비교의 허용치.
