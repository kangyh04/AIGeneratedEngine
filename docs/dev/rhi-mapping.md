# RHI 대응표

`RHI` 인터페이스의 함수와 열거형이 DirectX 12와 Vulkan에서 각각 무엇에 해당하는지 적는다. 구조와 규칙은 [rhi-design.md](rhi-design.md)에 있다.

인터페이스에 기능을 넣을 때는 이 표에 양쪽 대응과 근거를 먼저 적는다. 문서에 그대로 나오지 않고 해석한 내용에는 **[추론]**을 붙인다. Vulkan 쪽 추론은 백엔드를 만들 때 검증 레이어와 화면으로 확인한다.

근거 약어:

| 약어 | 문서 |
|---|---|
| `EB` | https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html |
| `MS` | https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html |
| `SM66` | https://microsoft.github.io/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.html |
| `L/` | https://learn.microsoft.com/en-us/windows/win32/ |
| `V/` | https://docs.vulkan.org/spec/latest/chapters/ |
| `R/` | https://docs.vulkan.org/refpages/latest/refpages/source/ |

## 1. Device

| RHI | DirectX 12 | Vulkan | 근거 |
|---|---|---|---|
| `WaitForGpu` | `ID3D12CommandQueue::Signal` 뒤 `ID3D12Fence::SetEventOnCompletion`(이벤트 없이 부르면 도달할 때까지 기다린다) | `vkWaitSemaphores`(timeline semaphore). 디바이스를 잃어도 유한한 시간 안에 돌아온다 | L/api/d3d12/nf-d3d12-id3d12fence-seteventoncompletion, R/vkWaitSemaphores.html, V/devsandqueues.html(Lost Device) |
| `ReadBuffer` | `READBACK` 힙 버퍼에 `CopyBufferRegion`, 펜스를 기다린 뒤 `Map`. 자기 커맨드 리스트로 실행하므로 앞선 쓰기와의 배리어가 없다 | `vkCmdCopyBuffer`(렌더 패스 밖). 원본 `TRANSFER_SRC`, 대상 `TRANSFER_DST` 용도. 앞선 컴퓨트 쓰기에서 복사 읽기로 가는 배리어가 필요하다 **[추론]** | L/direct3d12/readback-data-using-heaps, EB(Barrier-Free Access), R/vkCmdCopyBuffer.html |
| `ReadTexture` | `SYNC_NONE`·`NO_ACCESS`·`PRESENT` → `SYNC_COPY`·`COPY_SOURCE`·`COPY_SOURCE`, `CopyTextureRegion`(서브리소스 → 배치된 footprint), 다시 반대로. 행 간격은 `GetCopyableFootprints1`의 `RowPitch`라서 CPU에서 행마다 옮긴다 | `PRESENT_SRC_KHR` → `TRANSFER_SRC_OPTIMAL` → `PRESENT_SRC_KHR` 배리어와 `vkCmdCopyImageToBuffer`. `bufferRowLength` 0이면 빈틈없는 행이다. 이미지에 `TRANSFER_SRC` 용도가 있어야 한다 | L/direct3d12/readback-data-using-heaps, R/vkCmdCopyImageToBuffer.html(VUID 00186, 00191, 01397), R/VkBufferImageCopy2.html, R/VkImageLayout.html |
| ↳ 스왑체인 이미지 | `Present` 전에 읽는다. `FLIP_DISCARD`는 `Present` 뒤에 백 버퍼 내용을 버린다 | 스왑체인 `imageUsage`에 `TRANSFER_SRC`를 넣는다. 필수 지원은 `COLOR_ATTACHMENT`뿐이라 `supportedUsageFlags`를 확인한다. 없으면 따로 만든 이미지에 그려 복사한다 **[추론]** | L/api/dxgi/ne-dxgi-dxgi_swap_effect, R/VkSurfaceCapabilitiesKHR.html |
| ↳ CPU가 읽기 전 | 펜스 대기로 충분하다 | 세마포어 대기만으로는 호스트에 보이지 않는다. 복사 뒤 `TRANSFER_WRITE` → `HOST_READ`(`HOST` 단계) 배리어를 넣고, 메모리가 `HOST_COHERENT`가 아니면 `vkInvalidateMappedMemoryRanges`를 부른다 | V/synchronization.html, R/VkMemoryPropertyFlagBits.html, R/vkInvalidateMappedMemoryRanges.html |
| `CreateReadbackBuffer`, `ReadbackBuffer::Read` | `READBACK` 힙 버퍼 하나에 진행 중인 프레임 수만큼 사본. 끝난 프레임은 프레임 펜스(`GetCompletedValue`)로 알고, 그 사본 범위만 읽기 범위로 `Map`한다. `Map`은 GPU와 동기화하지 않지만 필요하면 CPU 캐시를 무효화한다. 디바이스가 제거되면 펜스가 `UINT64_MAX`라 값을 돌려주지 않는다 | host visible 메모리의 `VkBuffer`(transfer dst 용도)에 같은 구조. 끝난 프레임은 timeline semaphore 값(`vkGetSemaphoreCounterValue`, 디바이스를 잃으면 `VK_ERROR_DEVICE_LOST`). 복사 뒤 `COPY`·`TRANSFER_WRITE` → `HOST`·`HOST_READ` 배리어, `HOST_COHERENT`가 아니면 `vkInvalidateMappedMemoryRanges` **[추론]**(코드 없음) | L/direct3d12/readback-data-using-heaps, L/api/d3d12/nf-d3d12-id3d12resource-map, L/api/d3d12/nf-d3d12-id3d12fence-getcompletedvalue, R/vkGetSemaphoreCounterValue.html, V/synchronization.html, R/vkInvalidateMappedMemoryRanges.html |
| `~Device` | 위와 같되 예외를 던지지 않는다. `GetCompletedValue`는 디바이스가 제거되면 `UINT64_MAX`를 돌려준다 | 위와 같다. 자식 객체를 모두 없앤 뒤에만 `VkDevice`를 없앨 수 있다 | L/api/d3d12/nf-d3d12-id3d12fence-getcompletedvalue, V/devsandqueues.html |
| `CreateSwapChain` | `CreateSwapChainForHwnd`, `FLIP_DISCARD`, `SCALING_STRETCH`. 형식이 `B8G8R8A8Srgb`면 버퍼는 `B8G8R8A8_UNORM`, RTV는 `B8G8R8A8_UNORM_SRGB`(플립 모델은 UNORM만 받고, UNORM 백 버퍼의 SRGB RTV는 허용된 예외다) | `vkCreateWin32SurfaceKHR`, `vkCreateSwapchainKHR`(FIFO). `imageFormat` `VK_FORMAT_B8G8R8A8_SRGB`, `colorSpace` `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`. 그 쌍이 `vkGetPhysicalDeviceSurfaceFormatsKHR`에 있는지 확인한다 | L/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforhwnd, L/direct3ddxgi/converting-data-color-space, L/direct3ddxgi/dxgi-flip-model, V/VK_KHR_surface/wsi.html, R/VkColorSpaceKHR.html |
| `CreateDepthBuffer` | `CreateCommittedResource3`, 첫 레이아웃 `UNDEFINED`, 최적 지우기 값은 `c_clearDepth` | `vkCreateImage`. `initialLayout`은 `UNDEFINED`나 `PREINITIALIZED`만 된다 | L/api/d3d12/nf-d3d12-id3d12device10-createcommittedresource3, R/VkImageCreateInfo.html |
| ↳ 뷰 | `R32_TYPELESS`, 쓰기 DSV `D32_FLOAT`, 읽기 전용 DSV(`D3D12_DSV_FLAG_READ_ONLY_DEPTH`), SRV `R32_FLOAT` | `VK_FORMAT_D32_SFLOAT`, 깊이 첨부·샘플링 용도. 샘플링 디스크립터의 `imageLayout`은 `DEPTH_READ_ONLY_OPTIMAL`(셰이더가 읽을 때의 레이아웃과 같아야 한다) | L/api/d3d12/ne-d3d12-d3d12_dsv_flags, R/vkCmdDraw.html(VUID-None-09600) |
| ↳ 표본이 여럿일 때 | `SampleDesc.Count` = 표본 수, DSV `TEXTURE2DMS`, SRV `R32_FLOAT` `TEXTURE2DMS`. D32_FLOAT는 4x 렌더 타깃이 필수 지원이지만 멀티샘플 Load는 안 되고, R32_FLOAT는 Load가 필수 지원이다 | `VkImageCreateInfo::samples`. 2D, 밉 하나, 큐브 아님이어야 한다. `framebufferDepthSampleCounts`·`sampledImageDepthSampleCounts`가 1과 4를 보장한다 | L/direct3ddxgi/hardware-support-for-direct3d-12-0-formats, R/VkImageCreateInfo.html(VUID 02257, 02258), V/limits.html(Required Limits) |
| `CreateRenderTexture` | `CreateCommittedResource3`(`ALLOW_RENDER_TARGET`, `SampleDesc.Count` = 표본 수), 첫 레이아웃 `UNDEFINED`, 최적 지우기 값은 받은 색(다른 색으로 지우면 디버그 레이어 경고 820, 실행으로 확인). RTV와 SRV가 같은 형식이고, 표본이 여럿이면 `TEXTURE2DMS`다. `R16G16B16A16_FLOAT`는 기능 수준 12_0에서 섞기, 4x 렌더 타깃, 멀티샘플 Load가 필수 지원이다 | `vkCreateImage`(색 첨부·샘플링 용도, `samples`). `framebufferColorSampleCounts`·`sampledImageColorSampleCounts`가 1과 4를 보장한다. `VK_FORMAT_R16G16B16A16_SFLOAT`는 샘플링·선형 필터·색 첨부·섞기가 필수 지원이다. sRGB 이미지는 텍셀마다 선형으로 풀어 읽는다 | 위와 같음, L/api/d3d12/ns-d3d12-d3d12_clear_value |
| `CreateDepthTexture` | `R32_TYPELESS` 텍스처 배열(`ALLOW_DEPTH_STENCIL`), 지우기 값은 뷰 형식 `D32_FLOAT`. 쓰기는 슬라이스마다 DSV(`TEXTURE2DARRAY`, `ArraySize` 1, CPU 전용 힙), 읽기는 SRV `R32_FLOAT` `TEXTURE2DARRAY`(모든 슬라이스) | `VK_FORMAT_D32_SFLOAT` 이미지(`arrayLayers` = 슬라이스 수, 깊이 첨부·샘플링 용도). 쓰기는 슬라이스마다 뷰, 읽기는 `VK_IMAGE_VIEW_TYPE_2D_ARRAY`. 이 형식의 깊이 첨부·샘플링은 필수 지원이다(formats 표) | L/api/d3d12/ns-d3d12-d3d12_tex2d_array_dsv, L/api/d3d12/ns-d3d12-d3d12_tex2d_array_srv, L/api/d3d12/ns-d3d12-d3d12_clear_value, V/formats.html, R/VkImageViewCreateInfo.html |
| `CreateBuffer` | 기본 힙의 버퍼, 업로드 힙에서 복사, 구조체 SRV | 디바이스 로컬 `VkBuffer`, 스테이징 버퍼에서 복사, storage buffer 디스크립터 | L/api/d3d12/ns-d3d12-d3d12_buffer_srv, R/VkDescriptorBufferInfo.html |
| ↳ 뒤의 프레임이 배리어 없이 읽는 것 | `ExecuteCommandLists`가 끝나면 전체 동기화와 캐시 비우기가 일어나고, 다음 호출에서 버퍼는 배리어 없이 쓸 수 있다 | 업로드 커맨드 끝에 복사에서 태스크·메시·프래그먼트 셰이더 읽기로 가는 배리어를 넣는다 **[추론]** | EB(Barrier-Free Access) |
| ↳ `stride` | 필요하다. `StructureByteStride`가 셰이더 구조체의 크기와 같아야 한다 | 쓰지 않는다. 원소 간격은 SPIR-V의 `ArrayStride`에 들어 있다 | 위와 같음 |
| `CreatePerFrameBuffer` | 업로드 힙 하나에 진행 중인 프레임 수만큼 사본(원소 `count`개씩)을 이어 두고 계속 매핑해 둔다. 사본마다 `FirstElement` = 프레임 × `count`, `NumElements` = `count`인 SRV가 있다 | host visible·coherent 메모리에 같은 구조로 둔다. 사본의 시작은 `minStorageBufferOffsetAlignment`(최대 256)에 맞추고, 사본마다 범위가 원소 크기 × `count`인 storage buffer 디스크립터를 둔다 | V/limits.html |
| `CreateWritableBuffer` | 기본 힙 버퍼(`ALLOW_UNORDERED_ACCESS`), 구조체 SRV, 카운터 없는 구조체 UAV(`pCounterResource` null, `CounterOffsetInBytes` 0). 데이터가 없으면 0을 업로드한다(커밋된 자원의 0 초기화는 보장되지 않는다) | 디바이스 로컬 `VkBuffer`(storage buffer·transfer src·transfer dst·indirect buffer 용도. transfer src는 `ReadBuffer`·`CopyToReadback`이, indirect는 `DispatchMeshIndirect`가 읽기 위해). 두 번호 모두 storage buffer 디스크립터. 스테이징 버퍼에서 복사(`CreateBuffer`와 같다) | L/api/d3d12/nf-d3d12-id3d12device-createunorderedaccessview, L/api/d3d12/ne-d3d12-d3d12_heap_flags(`CREATE_NOT_ZEROED`), R/vkCmdDrawMeshTasksIndirectEXT.html(VUID 02709) |
| ↳ 크기 | `c_maxWritableBufferSize` 2^27(리소스 하나 128MB 보장 안) | `maxStorageBufferRange` 최소 2^27 | V/limits.html |
| `CreateComputePipeline` | `CreateComputePipelineState`(`NodeMask` 0, `CachedPSO` 없음). 루트 시그니처는 그래픽과 같은 것 | `vkCreateComputePipelines`. 파이프라인 레이아웃은 그래픽과 같은 것(푸시 상수 범위의 단계에 컴퓨트 추가) | L/api/d3d12/ns-d3d12-d3d12_compute_pipeline_state_desc, R/vkCmdPushConstants.html(VUID 01795, 01796) |
| ↳ 그룹 한도 | RHI는 Vulkan 최소 보장을 따른다 | `maxComputeWorkGroupInvocations` 128, `maxComputeSharedMemorySize` 16384 | V/limits.html(Required Limits) |
| `CreateGraphicsPipeline` | `ID3D12Device2::CreatePipelineState`. 스트림에 증폭·메시·픽셀 셰이더를 넣는다. 입력 조립과 스트림 출력은 쓸 수 없고 정점·지오메트리·헐·도메인 셰이더를 함께 넣을 수 없다 | `vkCreateGraphicsPipelines`(태스크·메시·프래그먼트 단계). 메시 단계가 있으면 `pVertexInputState`와 `pInputAssemblyState`는 무시된다 | MS(CreatePipelineState), L/api/d3d12/ns-d3d12-d3d12_pipeline_state_stream_desc, R/VkGraphicsPipelineCreateInfo.html |
| ↳ 고정 상태 | 채우기 `SOLID`, `FrontCounterClockwise = FALSE`, 깊이 비교 `LESS` | `VK_POLYGON_MODE_FILL`, `VK_FRONT_FACE_CLOCKWISE`, `VK_COMPARE_OP_LESS`. 음수 높이 뷰포트를 쓰면 앞면 방향이 DirectX 12와 같다 **[추론]** | V/vertexpostproc.html |
| ↳ `Blend` | `None`: `BlendEnable = FALSE`. `PremultipliedAlpha`: 색·알파 모두 `ONE`, `INV_SRC_ALPHA`, `ADD`. sRGB 렌더 타깃은 대상 값을 선형으로 풀어 섞고 다시 인코딩한다 | `blendEnable = VK_FALSE` / `VK_BLEND_FACTOR_ONE`, `VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA`, `VK_BLEND_OP_ADD`. sRGB 첨부도 같다 | L/api/d3d12/ns-d3d12-d3d12_render_target_blend_desc, R/VkPipelineColorBlendAttachmentState.html, V/framebuffer.html(Blending), D3D11.3 기능 명세 §17.4·§5.6.6 |
| ↳ `Depth` | `TestAndWrite`: `DepthEnable = TRUE`, `DEPTH_WRITE_MASK_ALL`. `TestOnly`: 쓰기 마스크 `ZERO`. `Off`: `DepthEnable = FALSE`, 쓰기 마스크 `ZERO` | `depthTestEnable`·`depthWriteEnable` 둘 다 / 테스트만 / 둘 다 끔 | L/api/d3d12/ns-d3d12-d3d12_depth_stencil_desc, R/VkPipelineDepthStencilStateCreateInfo.html |
| ↳ `Cull` | `D3D12_CULL_MODE_BACK`, `D3D12_CULL_MODE_NONE` | `VK_CULL_MODE_BACK_BIT`, `VK_CULL_MODE_NONE` | L/api/d3d12/ne-d3d12-d3d12_cull_mode, R/VkCullModeFlagBits.html |
| ↳ 렌더 타깃 없음 | `NumRenderTargets` 0. 픽셀 셰이더는 비우거나(깊이만), 픽셀을 버리기만 하고 출력이 없는 셰이더를 넣는다(컷아웃 그림자). `SV_Target`을 내는 셰이더를 넣으면 PSO를 만들 때 디버그 레이어가 `CREATEGRAPHICSPIPELINESTATE_RENDERTARGETVIEW_NOT_SET`(679) 경고를 낸다(실행으로 확인). 렌더 타깃이 있으면 픽셀 셰이더가 있어야 한다(RHI 규칙) | `VkPipelineRenderingCreateInfo.colorAttachmentCount` 0. 프래그먼트 단계를 생략하거나 출력이 없는 프래그먼트 셰이더를 넣는다 **[추론]**(첨부가 없는 Location에 쓴 출력은 버린다는 문장은 있지만, 출력 없는 셰이더를 직접 다룬 문장은 없다). 프래그먼트 셰이더가 없으면 색 첨부에 정해지지 않은 값이 쓰일 수 있다 | L/api/d3d12/ns-d3d12-d3d12_rt_format_array, L/api/d3d12sdklayers/ne-d3d12sdklayers-d3d12_message_id, R/VkPipelineRenderingCreateInfo.html, V/fragops.html, V/interfaces.html |
| ↳ 깊이 형식 없음 | `DSVFormat` = `DXGI_FORMAT_UNKNOWN` | `VkPipelineRenderingCreateInfo::depthAttachmentFormat` = `VK_FORMAT_UNDEFINED`(첨부를 쓰지 않는다는 뜻) | L/api/d3d12/ns-d3d12-d3d12_graphics_pipeline_state_desc, R/VkPipelineRenderingCreateInfo.html |
| ↳ `SampleCount` | 스트림의 `SAMPLE_DESC`. 렌더 타깃·깊이의 표본 수와 같아야 한다 | `VkPipelineMultisampleStateCreateInfo::rasterizationSamples`. 색·깊이 첨부의 표본 수와 같아야 한다 | L/api/d3d12/ns-d3d12-d3d12_graphics_pipeline_state_desc, R/VkPipelineMultisampleStateCreateInfo.html, R/vkCmdDrawMeshTasksEXT.html(VUID 07285, 07286) |
| ↳ `sample` 입력, `EvaluateAttributeCentroid` | 픽셀 셰이더에 `sample` 입력이 있으면 표본마다 실행된다. centroid는 표본이 모두 덮이면 픽셀 가운데, 아니면 덮인 첫 표본이다 | SPIR-V `SampleRateShading`·`InterpolationFunction`. 둘 다 디바이스 기능 `sampleRateShading`이 필요하다 | L/direct3dhlsl/dx-graphics-hlsl-struct, L/direct3dhlsl/evaluateattributecentroid, D3D11.3 기능 명세 §3.5.5, https://docs.vulkan.org/spec/latest/appendices/spirvenv.html |
| ↳ `Bias` | `D3D12_RASTERIZER_DESC`의 `DepthBias`(정수), `SlopeScaledDepthBias`, `DepthBiasClamp`. float 깊이 버퍼에서는 `DepthBias` × 2^(삼각형 최대 깊이의 지수 − 23) + `SlopeScaledDepthBias` × 최대 기울기(가로·세로 중 큰 값) 뒤 clamp | `depthBiasEnable`, `depthBiasConstantFactor`, `depthBiasSlopeFactor`, `depthBiasClamp`. 기울기는 √(∂z/∂x² + ∂z/∂y²)이고 max 근사를 허용한다. clamp가 0이 아니면 `depthBiasClamp` 기능이 필요하다(1.4에서 필수) | L/api/d3d12/ns-d3d12-d3d12_rasterizer_desc, L/direct3d11/d3d10-graphics-programming-guide-output-merger-stage-depth-bias, V/primsrast.html(Depth Bias Computation), V/features.html |
| `CreateTexture` | 기본 힙 `TEXTURE2D`(형식은 §5의 `R8G8B8A8Unorm`·`R8G8B8A8Srgb`·`R8Unorm`·`R16G16B16A16Float`·`R16G16Float`, 밉 1), `CreateCommittedResource3` 첫 레이아웃 `COMMON`, `TEXTURE2D` SRV | `vkCreateImage`(형식은 §5의 같은 다섯, `SAMPLED`·`TRANSFER_DST`, 밉 1), `VkImageView`, sampled image 디스크립터 | L/api/d3d12/nf-d3d12-id3d12device10-createcommittedresource3, R/VkImageCreateInfo.html |
| ↳ 업로드 | 업로드 버퍼의 행 간격은 `GetCopyableFootprints1`의 `RowPitch`(256의 배수), `CopyTextureRegion`(배치된 footprint → 서브리소스 번호). 자기 커맨드 리스트로 실행한다 | 스테이징 버퍼에서 `vkCmdCopyBufferToImage`. `bufferRowLength` 0은 빈틈없는 행이다. 복사 전 `UNDEFINED`→`TRANSFER_DST_OPTIMAL`, 뒤 `SHADER_READ_ONLY_OPTIMAL` 배리어 **[추론]** | L/api/d3d12/nf-d3d12-id3d12device8-getcopyablefootprints1, R/VkBufferImageCopy.html |
| ↳ 뒤의 프레임이 배리어 없이 읽는 것 | `COMMON` 레이아웃 텍스처는 `ExecuteCommandLists`마다 배리어 없이 복사 대상·셰이더 리소스가 되고, 호출이 끝나면 캐시가 비워진다 | 업로드 끝의 레이아웃 전환 배리어가 프래그먼트 셰이더 읽기를 막는다 **[추론]** | EB(COMMON Layout, Barrier-Free Access, Synchronization) |
| `CreateTextureArray` | 기본 힙 `TEXTURE2D`, `DepthOrArraySize` = `sliceCount`, `MipLevels` = `mipCount`, SRV `D3D12_SRV_DIMENSION_TEXTURE2DARRAY`(모든 밉·슬라이스, 슬라이스가 하나여도) | `vkCreateImage`(`VK_IMAGE_TYPE_2D`, `arrayLayers` = `sliceCount`, `mipLevels` = `mipCount`), `VkImageView`(`VK_IMAGE_VIEW_TYPE_2D_ARRAY`) | L/api/d3d12/ns-d3d12-d3d12_tex2d_array_srv, R/VkImageCreateInfo.html, R/VkImageViewCreateInfo.html |
| ↳ 업로드 | 서브리소스 번호 = 밉 + 슬라이스 × 밉 수. `CreateCubeTexture`와 같은 경로다 | (슬라이스, 밉)마다 `VkBufferImageCopy` 하나 **[추론]** | L/direct3d12/subresources, R/VkBufferImageCopy.html |
| ↳ BC 형식 | 너비·높이는 밉 0만 4의 배수면 된다. 4보다 작은 밉도 블록 하나(16바이트)를 차지한다. `GetCopyableFootprints1`의 행은 블록 행이다(문서에 없어 `RHID3D12Tests`로 확인했다) | 복사 영역은 블록 크기에 맞추고, 이미지 가장자리에서는 가장자리와 맞아야 한다. 밉의 `imageExtent`는 텍셀 크기 그대로 적는다 **[추론]** | L/api/d3d12/ns-d3d12-d3d12_feature_data_d3d12_options8, L/direct3d10/d3d10-graphics-programming-guide-resources-block-compression, V/copies.html |
| ↳ 범위 밖 슬라이스 | 셰이더가 준 번호는 가장 가까운 정수로 바꾼 뒤 배열 범위로 자른다 | 같은 규칙인지 확인하지 않았다. 호출하는 쪽이 범위 안의 번호만 준다 | L/direct3dhlsl/dx-graphics-hlsl-to-sample |
| `CreateCubeTexture` | 기본 힙 `TEXTURE2D`, `DepthOrArraySize` 6, `MipLevels` = `mipCount`, SRV `D3D12_SRV_DIMENSION_TEXTURECUBE`(`TextureCube.MipLevels` = `mipCount`, `MostDetailedMip` 0). 배열 조각 0~5가 +x, −x, +y, −y, +z, −z다 | `vkCreateImage`(`VK_IMAGE_TYPE_2D`, `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT`, 너비 = 높이, `arrayLayers` 6, `mipLevels` = `mipCount`), `VkImageView`(`VK_IMAGE_VIEW_TYPE_CUBE`, `layerCount` 6) | L/api/d3d12/ns-d3d12-d3d12_texcube_srv, R/VkImageCreateInfo.html(VUID-VkImageCreateInfo-flags-00949·08865·08866), R/VkImageViewCreateInfo.html(VUID-VkImageViewCreateInfo-image-01003·viewType-02960) |
| ↳ 업로드 | 서브리소스 번호 = 밉 + 면 × 밉 수. `GetCopyableFootprints1`로 모든 서브리소스의 footprint를 받아 서브리소스마다 `CopyTextureRegion` | (면, 밉)마다 `VkBufferImageCopy` 하나(`baseArrayLayer` = 면, `mipLevel` = 밉). 레이아웃 전환은 `CreateTexture`와 같다 **[추론]** | L/direct3d12/subresources, R/VkBufferImageCopy.html |
| ↳ 면 선택 | Vulkan 표와 같은 면·좌표를 고른다. `RHID3D12Tests`의 GPU 시험으로 확인했다 **[추론]** | Cube Map Face Selection 표(textures 장) | V/textures.html, L/direct3d9/cubic-environment-mapping |
| 고정 샘플러 | 셰이더에서 보이는 샘플러 힙(`MIN_MAG_MIP_POINT`, `MIN_MAG_MIP_LINEAR`, 둘 다 `CLAMP`), 루트 플래그 `SAMPLER_HEAP_DIRECTLY_INDEXED` | 바인딩 1의 `VkSampler`(`VK_FILTER_NEAREST`+`MIPMAP_MODE_NEAREST`, `LINEAR`+`LINEAR`, `CLAMP_TO_EDGE`) **[추론]** | SM66, R/VkSamplerCreateInfo.html |
| ↳ 비등방 샘플러 | `D3D12_FILTER_ANISOTROPIC`, `MaxAnisotropy` = `c_maxAnisotropy`, u·v마다 `WRAP`·`CLAMP`·`MIRROR`(`TextureWrap` 순서). 번호는 `AnisotropicSampler(u, v)` | `LINEAR`+`MIPMAP_MODE_LINEAR`, `anisotropyEnable`, `maxAnisotropy`. `REPEAT`·`CLAMP_TO_EDGE`·`MIRRORED_REPEAT`. 디바이스 기능 `samplerAnisotropy`가 필요하다 | L/api/d3d12/ns-d3d12-d3d12_sampler_desc, L/direct3d12/hardware-feature-levels, R/VkSamplerCreateInfo.html, V/features.html |
| ↳ 비교 샘플러 | `COMPARISON_MIN_MAG_LINEAR_MIP_POINT`, `COMPARISON_FUNC_LESS_EQUAL`, `CLAMP`. 셰이더는 `SamplerComparisonState`로 받는다 | `LINEAR`+`MIPMAP_MODE_NEAREST`, `compareEnable`, `VK_COMPARE_OP_LESS_OR_EQUAL`, `CLAMP_TO_EDGE`. 형식에 `SAMPLED_IMAGE_DEPTH_COMPARISON` 기능이 있어야 한다 | L/api/d3d12/ne-d3d12-d3d12_filter, L/api/d3d12/ne-d3d12-d3d12_comparison_func, R/VkSamplerCreateInfo.html, R/vkCmdDrawMeshTasksEXT.html |
| `name` 인자 | `ID3D12Object::SetName`(UTF-16) | `vkSetDebugUtilsObjectNameEXT`(UTF-8) | L/api/d3d12/nf-d3d12-id3d12object-setname, R/vkSetDebugUtilsObjectNameEXT.html |
| `BeginFrame` | 펜스 대기, 할당자와 리스트 `Reset`, `SetDescriptorHeaps`(리소스 힙과 샘플러 힙), `SetGraphicsRootSignature`. 힙을 루트 시그니처보다 먼저 설정해야 한다 | timeline semaphore 대기, 커맨드 풀 리셋, `vkBeginCommandBuffer`, 디스크립터 셋 바인드 | SM66(SetDescriptorHeaps and Set*RootSignature), R/vkWaitSemaphores.html |
| `SubmitFrame` | `Close`, `ExecuteCommandLists`, `Signal` | `vkQueueSubmit2`. 획득 세마포어를 기다리고, 표시 세마포어와 timeline semaphore에 신호를 보낸다 | L/api/d3d12/nf-d3d12-id3d12commandqueue-signal, R/vkQueueSubmit2.html |
| `GetGpuFrameSeconds` | 프레임 명령 목록의 처음과 끝에 타임스탬프 질의(`EndQuery`), 끝에서 읽기 힙으로 `ResolveQueryData`. 차이를 `GetTimestampFrequency`(초당 틱)로 나눈다 | 처음과 끝에 `vkCmdWriteTimestamp2`. 쓰기 전에 질의를 리셋한다. 차이에 `VkPhysicalDeviceLimits::timestampPeriod`(틱당 나노초)를 곱한다. 큐 패밀리의 `timestampValidBits`가 0이면 지원하지 않으므로 0을 돌려준다 | L/direct3d12/timing, L/api/d3d12/nf-d3d12-id3d12graphicscommandlist-resolvequerydata, R/vkCmdWriteTimestamp2.html, R/VkQueueFamilyProperties.html |
| `IsLost` | `GetDeviceRemovedReason`, 또는 호출이 `DXGI_ERROR_DEVICE_REMOVED`·`DXGI_ERROR_DEVICE_RESET`을 돌려준 적이 있음 | 호출이 `VK_ERROR_DEVICE_LOST`를 돌려준 적이 있음 | L/api/d3d12/nf-d3d12-id3d12device-getdeviceremovedreason, V/devsandqueues.html(Lost Device) |
| `HasDefaultGpuChanged` | 새로 만든 팩토리의 `EnumAdapters1(0)`과 디바이스를 만들 때의 LUID 비교 | 새로 만든 `VkInstance`의 첫 물리 디바이스와 `VkPhysicalDeviceIDProperties::deviceLUID` 비교 **[추론]** | L/api/dxgi/nf-dxgi-idxgifactory1-enumadapters1, R/VkPhysicalDeviceIDProperties.html |
| `GetValidationMessages` | `ID3D12InfoQueue` | debug utils 콜백의 심각도, `messageIdNumber`, `pMessage` | L/api/d3d12sdklayers/nn-d3d12sdklayers-id3d12infoqueue, V/debugging.html |
| 생성 함수의 `ValidationMessageFunction`(검증 메시지를 나는 즉시) | `ID3D12InfoQueue1::RegisterMessageCallback(..., D3D12_MESSAGE_CALLBACK_FLAG_NONE, context, &cookie)`. 해제 `UnregisterMessageCallback(cookie)`는 진행 중인 콜백이 끝난 뒤 돌아온다. 콜백은 디버그 레이어 내부 스레드에서도 불리고 D3D를 부르면 안 된다. `FLAG_NONE`은 디버그 텍스트와 같은 필터를 거치고, 메시지는 정보 큐에도 계속 저장된다(실측) | `vkCreateDebugUtilsMessengerEXT`(`VK_EXT_debug_utils`). 인스턴스 생성·소멸 중 메시지는 `VkDebugUtilsMessengerCreateInfoEXT`를 `VkInstanceCreateInfo::pNext`에 둔다. 콜백은 `VK_FALSE`를 돌려주고 Vulkan 명령을 부르면 안 되며, 메시지를 낸 호출의 스레드에서 여러 스레드가 동시에 부를 수 있다. 형식 재료는 심각도 비트, `messageIdNumber`·`pMessageIdName`, `pMessage`(UTF-8). 해제 `vkDestroyDebugUtilsMessengerEXT`는 콜백 진행 중에 부르면 안 된다 | https://microsoft.github.io/DirectX-Specs/d3d/MessageCallback.html, R/vkCreateDebugUtilsMessengerEXT.html, R/PFN_vkDebugUtilsMessengerCallbackEXT.html, R/VkDebugUtilsMessengerCallbackDataEXT.html |
| `GetAdapterName` | `IDXGIFactory4::EnumAdapterByLuid(ID3D12Device::GetAdapterLuid())` → `IDXGIAdapter1::GetDesc1` → `Description`(UTF-16) → UTF-8 | `VkPhysicalDeviceProperties::deviceName`(UTF-8, `VK_MAX_PHYSICAL_DEVICE_NAME_SIZE`) | L/api/dxgi/nf-dxgi-idxgifactory4-enumadapterbyluid, L/api/dxgi/nf-dxgi-idxgiadapter1-getdesc1, R/VkPhysicalDeviceProperties.html |

Vulkan 명세는 물리 디바이스의 순서를 정하지 않는다. Windows에서는 로더가 시스템이 선호하는 GPU를 앞에 두려고 하지만 보장은 아니다(https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderDriverInterface.md, Physical Device Sorting).

## 2. SwapChain

| RHI | DirectX 12 | Vulkan | 근거 |
|---|---|---|---|
| `AcquireNextImage` | `GetCurrentBackBufferIndex`. 디바이스를 잃었을 때만 null | `vkAcquireNextImageKHR`. `VK_ERROR_OUT_OF_DATE_KHR`는 이미지를 얻지 못한 것이므로 null, `VK_SUBOPTIMAL_KHR`는 얻은 것이므로 그대로 그린다 | L/api/dxgi1_4/nf-dxgi1_4-idxgiswapchain3-getcurrentbackbufferindex, V/VK_KHR_surface/wsi.html |
| `Present(vsync)`의 `false` | sync interval 0과 `DXGI_PRESENT_ALLOW_TEARING`. 스왑체인 생성과 `ResizeBuffers`에 같은 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`이 있어야 한다. `IDXGIFactory5::CheckFeatureSupport`가 지원하지 않는다고 하면 플래그 없이 간격만 0 | 표시 방식이 스왑체인에 묶이므로 `VK_PRESENT_MODE_IMMEDIATE_KHR`로 다시 만든다 **[추론]**. FIFO만 필수라 지원 여부를 묻고, 없으면 FIFO로 둔다 | L/direct3ddxgi/variable-refresh-rate-displays, L/direct3ddxgi/dxgi-present, R/VkPresentModeKHR.html |
| `Present(vsync)`의 `true` | `Present(1, 0)` | `vkQueuePresentKHR`. FIFO는 모든 구현이 지원한다. 스왑체인이 낡은 것을 여기서 알게 되면 다음 `AcquireNextImage`가 null을 돌려준다 | L/api/dxgi/nf-dxgi-idxgiswapchain-present, V/VK_KHR_surface/wsi.html |
| `Resize` | GPU 대기, 이미지 참조 해제, `ResizeBuffers` | GPU 대기, `oldSwapchain`을 넘겨 다시 만들기 | L/api/dxgi/nf-dxgi-idxgiswapchain-resizebuffers, V/VK_KHR_surface/wsi.html |
| `~SwapChain` | GPU 대기 뒤 바로 해제. 창 하나에 플립 모델 스왑체인은 하나만 된다 | GPU 대기 뒤 바로 해제. 이미 쓰는 창이면 `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`가 나온다 | L/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforhwnd, V/VK_KHR_surface/wsi.html |

Vulkan의 획득 세마포어는 다시 쓰기 전에 신호와 대기가 모두 끝나 있어야 한다(VUID-vkAcquireNextImageKHR-semaphore-01779). `AcquireNextImage`가 `BeginFrame`보다 먼저 불리므로, 스왑체인이 세마포어를 여러 개 돌려 쓰고 그 세마포어를 기다린 제출이 끝났는지 확인한다.

### 이미지를 늘려서 보여 주기

이미지가 창보다 작으면 표시할 때 창 크기로 늘린다.

- DirectX 12는 `DXGI_SCALING_STRETCH`가 처리한다(L/api/dxgi1_2/ne-dxgi1_2-dxgi_scaling).
- Vulkan의 Win32 표면은 `minImageExtent`, `maxImageExtent`, `currentExtent`가 모두 창 크기와 같아서, 다른 크기의 이미지를 만들려면 `VkSwapchainPresentScalingCreateInfoKHR`와 `VK_PRESENT_SCALING_STRETCH_BIT_KHR`가 필요하다(R/VkSwapchainPresentScalingCreateInfoKHR.html, V/VK_KHR_surface/wsi.html).
- 확장 `VK_KHR_swapchain_maintenance1`이 있어도 `supportedPresentScaling`에 늘리기가 없는 GPU가 있다. 이때는 따로 만든 이미지에 그리고 표시 직전에 `vkCmdBlitImage`로 스왑체인 이미지에 늘려 복사한다.

인터페이스는 "요청한 크기의 이미지를 받고, 표시할 때 늘어난다"만 약속하므로 두 방법 모두 백엔드 안에 숨는다.

## 3. CommandList

| RHI | DirectX 12 | Vulkan | 근거 |
|---|---|---|---|
| `TextureBarrier` | `ID3D12GraphicsCommandList7::Barrier` | `vkCmdPipelineBarrier2`. 렌더링 구간 안에서는 `dynamicRenderingLocalRead` 없이 부를 수 없으므로 공통 규칙으로 한다: 렌더링 구간 안의 배리어·`Dispatch`·`BeginRendering`, 짝 없는 `EndRendering`, 구간을 연 채의 `SubmitFrame`은 예외를 던진다 | EB, R/vkCmdPipelineBarrier2.html(VUID 09553, 09554), R/vkCmdBeginRendering.html, R/vkEndCommandBuffer.html(VUID-vkEndCommandBuffer-commandBuffer-00060) |
| ↳ `DepthTexture` | 모든 서브리소스(`IndexOrFirstMipLevel` = `D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES`). 상태는 `Undefined`·`DepthWrite`·`PixelShaderRead`만 된다 | `subresourceRange.layerCount` = `VK_REMAINING_ARRAY_LAYERS` | EB |
| ↳ `DepthBuffer` | 상태는 `Undefined`·`DepthWrite`·`DepthRead`만 된다 | 같다 | EB |
| ↳ `Texture` | 스왑체인 이미지는 `Undefined`·`RenderTarget`·`Present`, 렌더 텍스처는 `Undefined`·`RenderTarget`·`PixelShaderRead`·`ShaderRead`만 된다 | 같다 | EB |
| `BufferBarrier` | `Barrier`에 `D3D12_BUFFER_BARRIER`(`Offset` 0, `Size` `UINT64_MAX`). 버퍼에는 레이아웃이 없다 | `vkCmdPipelineBarrier2`에 `VkBufferMemoryBarrier2`(`offset` 0, `size` `VK_WHOLE_SIZE`) | EB(D3D12_BUFFER_BARRIER), R/VkBufferMemoryBarrier2.html |
| ↳ 프레임 첫 사용에 배리어 없음 | 프레임마다 다른 `ExecuteCommandLists`. 끝나면 캐시가 비워지고, 다음 호출에서 버퍼는 배리어 없이 쓸 수 있다 | `BeginFrame`에서 전역 `VkMemoryBarrier2`(전: `COMPUTE_SHADER`·`TASK_SHADER_EXT`·`SHADER_STORAGE_WRITE`와 앞 프레임의 복사 읽기를 위한 `COPY`, 후: 컴퓨트·태스크·메시·프래그먼트, `SHADER_STORAGE_READ`·`WRITE`). 첫 범위는 같은 큐에 앞서 제출된 명령을 포함한다 **[추론]**(배리어 하나로 충분하다는 판단) | EB(Barrier-Free Access), V/synchronization.html(Implicit Synchronization Guarantees, Pipeline Barriers) |
| `BeginRendering` | `ClearRenderTargetView`, `ClearDepthStencilView`, `OMSetRenderTargets`. 지우기 색은 선형 값이고 sRGB 뷰면 인코딩한다 | `vkCmdBeginRendering`(`VK_ATTACHMENT_LOAD_OP_CLEAR`). `VkClearColorValue.float32`는 sRGB 이미지면 선형으로 본다 | R/vkCmdBeginRendering.html, V/clears.html(Clear Values), D3D11.3 기능 명세 §5.2.3.1 |
| ↳ `DepthTexture`, 슬라이스 | 그 슬라이스의 DSV에 `ClearDepthStencilView`(`c_clearDepth`) 뒤 `OMSetRenderTargets(0, nullptr, FALSE, &dsv)` | `vkCmdBeginRendering`. 색 첨부 0개, 깊이 첨부는 그 슬라이스의 뷰(`LOAD_OP_CLEAR`, `STORE_OP_STORE`, `DEPTH_ATTACHMENT_OPTIMAL`) | L/api/d3d12/nf-d3d12-id3d12graphicscommandlist-omsetrendertargets, R/VkRenderingInfo.html |
| `BeginRendering(rt, depth)` | 지우지 않고 `OMSetRenderTargets(1, &rtv, FALSE, &읽기 전용 DSV)` | `vkCmdBeginRendering`. 색 `LOAD_OP_LOAD`·`STORE_OP_STORE`. 깊이 `imageLayout` `DEPTH_READ_ONLY_OPTIMAL`(1.2 코어), `LOAD_OP_LOAD`, `STORE_OP_NONE`(1.3 코어) | L/api/d3d12/ne-d3d12-d3d12_dsv_flags, V/renderpass.html(Load/Store Operations), R/VkRenderingAttachmentInfo.html(VUID 06135), R/VkAttachmentStoreOp.html, R/VkImageLayout.html |
| ↳ 같은 렌더링에서 셰이더가 깊이를 읽기 | `DIRECT_QUEUE_GENERIC_READ` 레이아웃이 `DEPTH_STENCIL_READ`와 `SHADER_RESOURCE` 접근을 함께 허용한다(`DEPTH_STENCIL_READ` 레이아웃은 셰이더 접근을 허용하지 않는다) | 피드백 루프 없이 된다. load·store와 앞선 명령이 깊이 첨부를 쓰지 않고(`LOAD`는 읽기, `STORE_OP_NONE`은 쓰지 않으면 접근 없음) 깊이 쓰기가 꺼져 있으면 된다. 비규범 절이 이 조합을 권한다. "유효하다"를 한 문장으로 말한 곳은 없고, VUID를 맞춰 본 해석이다 | EB(Layout Access Compatibility), V/renderpass.html(Sampling From a Read-Only Attachment), R/vkCmdDraw.html(VUID-None-10796, 12339, 06886) |
| `BeginRendering(rt)` | 지우지 않고 `OMSetRenderTargets(1, &rtv, FALSE, nullptr)` | `vkCmdBeginRendering`. 색 `LOAD_OP_LOAD`·`STORE_OP_STORE`, `pDepthAttachment` null | L/api/d3d12/nf-d3d12-id3d12graphicscommandlist-omsetrendertargets, R/VkRenderingInfo.html |
| `EndRendering` | 할 일이 없다 | `vkCmdEndRendering` | R/vkCmdBeginRendering.html |
| `SetViewport` | `RSSetViewports` | `vkCmdSetViewport`. `y`에 아래쪽 끝, `height`에 음수를 넣어 Y를 뒤집는다 | R/VkViewport.html, V/vertexpostproc.html |
| `SetScissorRect` | `RSSetScissorRects` | `vkCmdSetScissor` | — |
| `SetPipeline` | `SetPipelineState` | `vkCmdBindPipeline` | — |
| `SetDrawConstants` | `SetGraphicsRoot32BitConstants`. 루트 파라미터의 가시성은 `D3D12_SHADER_VISIBILITY_ALL` | `vkCmdPushConstants`. 범위와 호출의 단계를 모두 태스크·메시·프래그먼트로 한다. 호출은 겹치는 범위의 단계를 빠짐없이 적어야 한다 | L/api/d3d12/ne-d3d12-d3d12_shader_visibility, R/vkCmdPushConstants.html(VUID 01795, 01796) |
| `DispatchMesh(n)` | `DispatchMesh(n, 1, 1)` | `vkCmdDrawMeshTasksEXT(n, 1, 1)` | MS(DispatchMesh API), R/vkCmdDrawMeshTasksEXT.html |
| `DispatchMeshIndirect(buffer, i)` | `ExecuteIndirect`, 명령 수 1, 오프셋 i × 12. 명령 서명은 `D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH` 하나, 간격 12바이트이고 루트 인자를 바꾸지 않으므로 루트 시그니처 없이 만든다 | `vkCmdDrawMeshTasksIndirectEXT(buffer, i × 12, 1, 12)`. 버퍼를 `VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT` 용도로 만든다. 그리기 수 1이라 `multiDrawIndirect`가 필요 없다 | MS(ExecuteIndirect), https://microsoft.github.io/DirectX-Specs/d3d/IndirectDrawing.html, R/vkCmdDrawMeshTasksIndirectEXT.html(VUID 02709, 02710, 02718) |
| `SetPipeline(ComputePipeline)` | `SetPipelineState`(컴퓨트 PSO). 그래픽 PSO를 바꾸는지는 문서에 없어, 그리기와 디스패치를 오갈 때 다시 설정하는 규칙을 둔다 **[추론]** | `vkCmdBindPipeline`(`VK_PIPELINE_BIND_POINT_COMPUTE`) | L/api/d3d12/nf-d3d12-id3d12graphicscommandlist-setpipelinestate |
| `SetComputeConstants` | `SetComputeRoot32BitConstants(0, …)`. 컴퓨트 루트 시그니처는 `BeginFrame`에서 `SetDescriptorHeaps` 뒤에 설정한다(그래픽·컴퓨트 루트 시그니처는 따로 설정된다) | `vkCmdPushConstants`. 범위 하나에 태스크·메시·프래그먼트·컴퓨트를 넣고, 그리기·컴퓨트 상수 모두 네 단계를 적는다. 값은 바인드 포인트별로 맞춰야 한다 | SM66(SetDescriptorHeaps and Set*RootSignature), L/direct3d12/using-a-root-signature, R/vkCmdPushConstants.html(VUID 01795, 01796), R/vkCmdDispatch.html(VUID-None-08601) |
| `Dispatch(x, y, z)` | `Dispatch`. 차원마다 65535 이하 | `vkCmdDispatch`. `maxComputeWorkGroupCount`(최소 65535) 이하, 렌더 패스 밖 | L/api/d3d12/nf-d3d12-id3d12graphicscommandlist-dispatch, R/vkCmdDispatch.html(VUID 00386–00388, 10672), V/limits.html |
| `CopyToReadback(buffer, readback)` | `CopyBufferRegion`으로 이번 프레임 사본에 복사. 원본은 `CopySource` 상태 | `vkCmdCopyBuffer`(렌더 패스 밖). 원본 `TRANSFER_SRC`, 대상 `TRANSFER_DST` 용도 | L/api/d3d12/nf-d3d12-id3d12graphicscommandlist-copybufferregion, R/vkCmdCopyBuffer.html |
| `BeginEvent`, `EndEvent` | `PIXBeginEvent`, `PIXEndEvent` | `vkCmdBeginDebugUtilsLabelEXT`, `vkCmdEndDebugUtilsLabelEXT` | L/api/d3d12/nf-d3d12-id3d12graphicscommandlist-beginevent, R/vkCmdBeginDebugUtilsLabelEXT.html |

## 4. TextureState

| RHI | DirectX 12(동기화, 접근, 레이아웃) | Vulkan(단계, 접근, 레이아웃) |
|---|---|---|
| `Undefined`(전 상태만) | `SYNC_ALL`, `NO_ACCESS`, `UNDEFINED`. `D3D12_TEXTURE_BARRIER_FLAG_DISCARD`를 늘 붙인다. `UNDEFINED`만으로는 압축 정보가 초기화되지 않아, 지우지 않고 덮어 그리는 렌더 타깃에 필요하다 | 텍스처를 쓴 단계를 포함하는 전 단계, 쓰기 접근, `UNDEFINED` |
| `RenderTarget` | `SYNC_RENDER_TARGET`, `RENDER_TARGET`, `RENDER_TARGET` | `COLOR_ATTACHMENT_OUTPUT`, `COLOR_ATTACHMENT_READ`·`WRITE`, `COLOR_ATTACHMENT_OPTIMAL` |
| `DepthWrite` | `SYNC_DEPTH_STENCIL`, `DEPTH_STENCIL_WRITE`, `DEPTH_STENCIL_WRITE` | `EARLY_FRAGMENT_TESTS`·`LATE_FRAGMENT_TESTS`, `DEPTH_STENCIL_ATTACHMENT_READ`·`WRITE`, `DEPTH_ATTACHMENT_OPTIMAL` |
| `PixelShaderRead`(`DepthTexture`, 렌더 텍스처) | `SYNC_PIXEL_SHADING`, `SHADER_RESOURCE`, `DIRECT_QUEUE_SHADER_RESOURCE` | `FRAGMENT_SHADER`, `SHADER_SAMPLED_READ`, 깊이는 `DEPTH_READ_ONLY_OPTIMAL`(aspect 깊이), 색은 `SHADER_READ_ONLY_OPTIMAL` |
| `ShaderRead`(렌더 텍스처) | `SYNC_PIXEL_SHADING`·`SYNC_COMPUTE_SHADING`, `SHADER_RESOURCE`, `DIRECT_QUEUE_SHADER_RESOURCE` | `FRAGMENT_SHADER`·`COMPUTE_SHADER`, `SHADER_SAMPLED_READ`, `SHADER_READ_ONLY_OPTIMAL` **[추론]** |
| `DepthRead`(`DepthBuffer`만) | `SYNC_DEPTH_STENCIL`·`SYNC_PIXEL_SHADING`, `DEPTH_STENCIL_READ`·`SHADER_RESOURCE`, `DIRECT_QUEUE_GENERIC_READ` | `EARLY_FRAGMENT_TESTS`·`LATE_FRAGMENT_TESTS`·`FRAGMENT_SHADER`, `DEPTH_STENCIL_ATTACHMENT_READ`·`SHADER_SAMPLED_READ`, `DEPTH_READ_ONLY_OPTIMAL` |
| `Present`(스왑체인 이미지만) | `SYNC_NONE`, `NO_ACCESS`, `PRESENT` | `NONE`, `NONE`, `PRESENT_SRC_KHR` |

근거: EB(DISCARD는 Placed Resource Metadata Initialization 절), V/synchronization.html, R/VkImageLayout.html(`DEPTH_READ_ONLY_OPTIMAL`은 깊이 첨부 읽기와 셰이더 샘플링을 함께 허용한다)

`BufferState`(쓰기 버퍼):

| RHI | DirectX 12(동기화, 접근) | Vulkan(단계, 접근) |
|---|---|---|
| `ComputeReadWrite` | `SYNC_COMPUTE_SHADING`, `UNORDERED_ACCESS` | `COMPUTE_SHADER`, `SHADER_STORAGE_READ`·`SHADER_STORAGE_WRITE` |
| `ShaderRead` | `SYNC_ALL_SHADING`, `SHADER_RESOURCE` | `COMPUTE_SHADER`·`TASK_SHADER_EXT`·`MESH_SHADER_EXT`·`FRAGMENT_SHADER`, `SHADER_STORAGE_READ` |
| `IndirectArgument` | `SYNC_EXECUTE_INDIRECT`, `INDIRECT_ARGUMENT` | `DRAW_INDIRECT`, `INDIRECT_COMMAND_READ` |
| `DrawReadWrite` | `SYNC_VERTEX_SHADING`(증폭·메시 셰이더를 덮는다), `UNORDERED_ACCESS` | `TASK_SHADER_EXT`, `SHADER_STORAGE_READ`·`SHADER_STORAGE_WRITE` |
| `CopySource` | `SYNC_COPY`, `COPY_SOURCE` | `COPY`, `TRANSFER_READ` |

근거: EB(`D3D12_BARRIER_SYNC_ALL_SHADING`은 모든 셰이더 실행을 덮는다, 접근·동기화 호환 표), V/synchronization.html(Access Types 표 2)

`Undefined`는 내용만 버리고 앞선 GPU 작업은 끝나기를 기다린다.

- DirectX 12에서 `SYNC_NONE`은 같은 `ExecuteCommandLists` 안에서 그 텍스처를 먼저 쓴 적이 없을 때만 된다. 그래서 `SYNC_ALL`을 쓴다.
- 깊이 버퍼 하나를 여러 프레임이 함께 쓴다. Vulkan은 제출 사이에 저절로 동기화되지 않으므로, 전 단계를 비워 두면 앞 프레임의 깊이 쓰기와 경합한다.

## 5. Format

| RHI | DirectX 12 | Vulkan |
|---|---|---|
| `B8G8R8A8Unorm` | `DXGI_FORMAT_B8G8R8A8_UNORM` | `VK_FORMAT_B8G8R8A8_UNORM`. 표면이 지원하는지 `vkGetPhysicalDeviceSurfaceFormatsKHR`로 확인한다 |
| `R8G8B8A8Unorm` | `DXGI_FORMAT_R8G8B8A8_UNORM` | `VK_FORMAT_R8G8B8A8_UNORM`. 샘플링과 선형 필터를 지원하는지 조회한다 |
| `B8G8R8A8Srgb` | `DXGI_FORMAT_B8G8R8A8_UNORM_SRGB`(스왑체인 버퍼는 `B8G8R8A8_UNORM`) | `VK_FORMAT_B8G8R8A8_SRGB`. 샘플링·선형 필터·색 첨부·섞기가 필수 지원이다(formats 표). 스왑체인 이미지로 쓸 때는 표면에 조회한다 |
| `R16G16B16A16Float` | `DXGI_FORMAT_R16G16B16A16_FLOAT`. Texture2D·TextureCube 샘플링과 선형 필터가 필수 지원이다 | `VK_FORMAT_R16G16B16A16_SFLOAT`. 샘플링·선형 필터가 필수 지원이다(formats 표) |
| `R16G16Float` | `DXGI_FORMAT_R16G16_FLOAT`. 위와 같다. 없는 파랑·알파는 0과 1로 읽는다 | `VK_FORMAT_R16G16_SFLOAT`. 위와 같다. 없는 성분은 파랑 0, 알파 1(component substitution) |
| `R8G8B8A8Srgb` | `DXGI_FORMAT_R8G8B8A8_UNORM_SRGB`. `_SRGB` SRV는 필터 전에 빨강·초록·파랑을 선형으로 풀고 알파는 그대로 둔다(D3D11.3 기능 명세 §19.1.3.2) | `VK_FORMAT_R8G8B8A8_SRGB`. 샘플링·선형 필터가 필수 지원이다. texel decode에서 빨강·초록·파랑에 sRGB EOTF를 적용하고 알파는 그대로 둔다(vkspec images-texel-decode) |
| `R8Unorm` | `DXGI_FORMAT_R8_UNORM`. Texture2D 샘플링과 선형 필터가 필수 지원이다. 없는 초록·파랑·알파는 0, 0, 1로 읽는다 | `VK_FORMAT_R8_UNORM`. 샘플링·선형 필터가 필수 지원이다(formats 표). 없는 성분은 초록·파랑 0, 알파 1(component substitution) |
| `BC7Srgb`, `BC7Unorm` | `DXGI_FORMAT_BC7_UNORM_SRGB`, `DXGI_FORMAT_BC7_UNORM`. 4×4 블록마다 16바이트, 네 채널. Feature Level 12_0에서 Texture2D와 모든 필터의 샘플링이 필수 지원이다(L/direct3ddxgi/hardware-support-for-direct3d-12-0-formats). 푸는 값은 비트까지 같아야 한다(D3D11.3 기능 명세 §19.5.2) | `VK_FORMAT_BC7_SRGB_BLOCK`, `VK_FORMAT_BC7_UNORM_BLOCK`. 디바이스 기능 `textureCompressionBC`가 있으면 샘플링·선형 필터가 필수 지원이다(V/features.html) |
| `BC5Unorm` | `DXGI_FORMAT_BC5_UNORM`. 4×4 블록마다 16바이트, 빨강·초록. 필수 지원은 위와 같다. 푸는 값에 오차를 허용한다(D3D11.3 기능 명세 §19.5.2). 파랑·알파로 무엇이 읽히는지는 문서에 없어 셰이더가 쓰지 않는다 | `VK_FORMAT_BC5_UNORM_BLOCK`. 위와 같다 |
| `D32Float` | `DXGI_FORMAT_D32_FLOAT` | `VK_FORMAT_D32_SFLOAT`. 깊이 첨부로 쓸 수 있는지 조회한다 |

## 6. 바인드리스 번호

`Buffer::GetBindlessIndex`, `SampledTexture::GetBindlessIndex`, `DepthTexture::GetBindlessIndex`, `DepthBuffer::GetBindlessIndex`, `Texture::GetBindlessIndex`(멀티샘플 텍스처만), `WritableBuffer::GetBindlessIndex`·`GetWritableIndex`, `PerFrameBuffer::Write`가 돌려주는 번호가 셰이더의 `ResourceDescriptorHeap[번호]`다. 고정 샘플러는 `SamplerDescriptorHeap[번호]`로 읽고, 번호는 `RHI\Types.h`의 상수다. DirectX 12는 샘플러 힙의 번호, Vulkan은 셋 0 바인딩 1 배열의 번호다.

| DirectX 12 | Vulkan | 근거 |
|---|---|---|
| 셰이더에서 보이는 CBV/SRV/UAV 힙의 번호. 루트 시그니처에 `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED`를 켠다 | 디스크립터 셋 0의 바인딩 하나에 있는 배열의 번호 | SM66, https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/SPIR-V.rst |

## 7. 지원 조회와 한도

메시 셰이더 지원 조회:

- DirectX 12: `D3D12_FEATURE_D3D12_OPTIONS7`의 `MeshShaderTier`가 `D3D12_MESH_SHADER_TIER_1` 이상(L/api/d3d12/ns-d3d12-d3d12_feature_data_d3d12_options7)
- Vulkan: `VK_EXT_mesh_shader`의 `taskShader`와 `meshShader`(R/VkPhysicalDeviceMeshShaderFeaturesEXT.html)

| 한도 | DirectX 12 | Vulkan이 보장하는 값 | RHI |
|---|---|---|---|
| 드로우별 상수 | 루트 시그니처 전체 64 DWORD(256바이트) | 1.3은 128바이트, 1.4는 256바이트 | `c_maxDrawConstantsSize` |
| 버퍼 원소 크기 | 2048바이트(`D3D12_REQ_MULTI_ELEMENT_STRUCTURE_SIZE_IN_BYTES`) | 따로 없음 | `c_maxBufferStride`, 4의 배수 |
| 버퍼 전체 크기(뷰) | 원소 수로 정해짐 | `maxStorageBufferRange` 2^27바이트 | — |
| 쓰기 버퍼 크기 | 리소스 하나 128MB 보장 | `maxStorageBufferRange` 2^27바이트 | `c_maxWritableBufferSize` |
| 차원당 컴퓨트 그룹 수 | 65535(`D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION`) | `maxComputeWorkGroupCount` 65535 | `c_maxComputeGroupCount` |
| 컴퓨트 groupshared | — | `maxComputeSharedMemorySize` 16384바이트 | 셰이더가 지킨다 |
| 프레임별 버퍼 크기(사본 하나) | 리소스 하나 128MB 보장(`D3D12_REQ_RESOURCE_SIZE_IN_MEGABYTES_EXPRESSION_A_TERM`)에 사본 `c_frameCount`개 | `maxStorageBufferRange` 2^27바이트 | `c_maxPerFrameBufferSize` |
| 텍스처 너비·높이 | 16384(`D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION`) | `maxImageDimension2D` 4096 | `c_maxTextureSize` |
| 큐브 텍스처 면 크기 | 16384(`D3D12_REQ_TEXTURECUBE_DIMENSION`) | `maxImageDimensionCube` 4096 | `c_maxTextureSize` |
| 비등방 배수 | 16(Feature Level 12_0) | 기능이 있으면 `maxSamplerAnisotropy` 16 | `c_maxAnisotropy` |
| 텍스처 배열 슬라이스 수 | 2048(`D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION`) | `maxImageArrayLayers` 256 | `c_maxTextureSlices` |
| 렌더 타깃·깊이의 표본 수(1 말고) | Feature Level 12_0의 쓰는 형식에서 4, 8 | 4 | `c_multisampleCount` |
| 차원당 메시 그룹 수(증폭 셰이더가 있으면 증폭 그룹 수, 증폭 셰이더가 내는 메시 그룹 수도) | 64K 미만 | 65535(`maxTaskWorkGroupCount`도 65535) | `c_maxMeshGroupCount` |
| 전체 메시 그룹 수(세 차원의 곱) | 2^22 | `maxMeshWorkGroupTotalCount` 2^22 | `c_maxMeshGroupProduct` |
| 메시 그룹당 출력 정점, 도형 | 256, 256 | 256, 256 | 셰이더가 지킨다 |
| 그룹당 스레드 | 128 | 128 | 셰이더가 지킨다 |
| 태스크에서 메시로 넘기는 페이로드 | 16KB | 16384바이트 | 셰이더가 지킨다 |
| 메시 셰이더 groupshared(페이로드 포함) | 28KB | 28672바이트 | 셰이더가 지킨다 |
| 메시 그룹 출력 크기 | 32KB | 32768바이트 | 셰이더가 지킨다 |

상수의 값은 `CustomEngine\RHI\Types.h`에 있고, 양쪽이 모두 보장하는 값 중 작은 쪽이다.

근거: MS, L/direct3d12/root-signature-limits, L/direct3d12/constants, V/limits.html
