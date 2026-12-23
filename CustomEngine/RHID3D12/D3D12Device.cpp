#include "D3D12Device.h"

#include "CreateD3D12Device.h"
#include "D3D12Resources.h"
#include "D3D12SwapChain.h"

#include "..\RHI\TextureLayout.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <stdexcept>
#include <utility>

#if defined(_DEBUG)
#include <dxgidebug.h>
#endif

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")

namespace RHI
{
	namespace
	{
		constexpr D3D_FEATURE_LEVEL c_featureLevel = D3D_FEATURE_LEVEL_12_0;
		constexpr D3D_SHADER_MODEL c_shaderModel = D3D_SHADER_MODEL_6_6;

		// shortcut: fixed number of bindless resources, raise it when scenes need more (binding tier 3 allows the whole heap).
		constexpr uint32_t c_bindlessCapacity = 65536;

		constexpr uint32_t c_noBindlessIndex = UINT32_MAX;

		// The fixed samplers that clamp, in the order of their indices in Types.h. Only a comparison filter uses the comparison function.
		struct SamplerSetting
		{
			D3D12_FILTER Filter;
			D3D12_COMPARISON_FUNC Comparison;
		};
		constexpr SamplerSetting c_clampSamplers[] =
		{
			{ D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_COMPARISON_FUNC_NEVER },
			{ D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_COMPARISON_FUNC_NEVER },
			{ D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT, D3D12_COMPARISON_FUNC_LESS_EQUAL },
		};
		static_assert(c_pointClampSampler == 0 && c_linearClampSampler == 1 && c_depthCompareSampler == 2 &&
			c_anisotropicSamplers == std::size(c_clampSamplers), "c_clampSamplers lists the samplers in index order");

		// In the order of TextureWrap.
		constexpr D3D12_TEXTURE_ADDRESS_MODE c_addressModes[] =
		{
			D3D12_TEXTURE_ADDRESS_MODE_WRAP,
			D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
			D3D12_TEXTURE_ADDRESS_MODE_MIRROR,
		};
		static_assert(std::size(c_addressModes) == c_textureWrapCount);
		constexpr uint32_t c_samplerCount = c_anisotropicSamplers + c_textureWrapCount * c_textureWrapCount;

		// Submission of objects released while a frame is recorded, until SubmitFrame gives the frame its number.
		constexpr uint64_t c_recordingSubmission = UINT64_MAX;

		constexpr uint32_t c_timestampsPerFrame = 2;	// The start and the end.

		std::string ToUtf8(const wchar_t* text)
		{
			const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
			if (length == 0)
			{
				ThrowHResult(HRESULT_FROM_WIN32(GetLastError()), std::source_location::current());
			}
			std::string utf8(static_cast<size_t>(length), '\0');
			if (WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8.data(), length, nullptr, nullptr) == 0)
			{
				ThrowHResult(HRESULT_FROM_WIN32(GetLastError()), std::source_location::current());
			}
			utf8.pop_back();	// The terminating null, which the length counts.
			return utf8;
		}

		LUID GetDefaultAdapterLuid(IDXGIFactory4& factory)
		{
			ComPtr<IDXGIAdapter1> adapter;
			ThrowIfFailed(factory.EnumAdapters1(0, &adapter));
			DXGI_ADAPTER_DESC1 desc = {};
			ThrowIfFailed(adapter->GetDesc1(&desc));
			return desc.AdapterLuid;
		}

		ComPtr<ID3D12Device> CreateHardwareDevice(IDXGIFactory4& factory)
		{
			for (UINT index = 0;; index++)
			{
				ComPtr<IDXGIAdapter1> adapter;
				const HRESULT hr = factory.EnumAdapters1(index, &adapter);
				if (hr == DXGI_ERROR_NOT_FOUND)
				{
					throw std::runtime_error("No hardware GPU supports Direct3D 12 with feature level 12_0.");
				}
				ThrowIfFailed(hr);

				DXGI_ADAPTER_DESC1 desc = {};
				ThrowIfFailed(adapter->GetDesc1(&desc));
				if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 &&
					SUCCEEDED(D3D12CreateDevice(adapter.Get(), c_featureLevel, __uuidof(ID3D12Device), nullptr)))
				{
					ComPtr<ID3D12Device> device;
					ThrowIfFailed(D3D12CreateDevice(adapter.Get(), c_featureLevel, IID_PPV_ARGS(&device)));
					return device;
				}
			}
		}

		// A failed query means that the runtime does not know the feature, so it counts as not supported.
		void CheckRequirements(ID3D12Device& device)
		{
			std::string missing;
			const auto require = [&missing](bool supported, const char* feature)
			{
				if (!supported)
				{
					missing += std::format("\n- {}", feature);
				}
			};

			D3D12_FEATURE_DATA_SHADER_MODEL shaderModel = { c_shaderModel };
			require(SUCCEEDED(device.CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))) &&
				shaderModel.HighestShaderModel >= c_shaderModel, "shader model 6.6");

			D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
			require(SUCCEEDED(device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))) &&
				options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3, "resource binding tier 3");

			D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
			require(SUCCEEDED(device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))) &&
				options7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1, "mesh shader tier 1");

			D3D12_FEATURE_DATA_D3D12_OPTIONS12 options12 = {};
			require(SUCCEEDED(device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options12, sizeof(options12))) &&
				options12.EnhancedBarriersSupported, "enhanced barriers");

			if (!missing.empty())
			{
				throw std::runtime_error("The GPU, its driver or this version of Windows does not support:" + missing);
			}
		}

#if defined(_DEBUG)
		const char* GetSeverityName(D3D12_MESSAGE_SEVERITY severity)
		{
			switch (severity)
			{
			case D3D12_MESSAGE_SEVERITY_CORRUPTION:	return "CORRUPTION";
			case D3D12_MESSAGE_SEVERITY_ERROR:		return "ERROR";
			case D3D12_MESSAGE_SEVERITY_WARNING:	return "WARNING";
			case D3D12_MESSAGE_SEVERITY_INFO:		return "INFO";
			case D3D12_MESSAGE_SEVERITY_MESSAGE:	return "MESSAGE";
			}
			throw std::logic_error("Unknown message severity.");
		}

		std::string FormatValidationMessage(D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, const char* description)
		{
			return std::format("{} #{}: {}", GetSeverityName(severity), static_cast<int>(id), description);
		}

		// The debug layer can call it on any thread, also its own, and exceptions must not unwind into the debug layer.
		void CALLBACK OnValidationMessage(D3D12_MESSAGE_CATEGORY, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id,
			LPCSTR description, void* context) noexcept
		{
			const auto function = reinterpret_cast<ValidationMessageFunction>(context);
			function(FormatValidationMessage(severity, id, description));
		}
#endif
	}

	std::unique_ptr<Device> CreateD3D12Device(ValidationMessageFunction onValidationMessage)
	{
		return std::make_unique<D3D12Device>(onValidationMessage);
	}

	D3D12Device::D3D12Device([[maybe_unused]] ValidationMessageFunction onValidationMessage) :
		m_bindlessIndices(c_bindlessCapacity)
	{
#if defined(_DEBUG)
		ComPtr<ID3D12Debug> debug;
		ThrowIfFailed(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
		debug->EnableDebugLayer();
#endif

		ThrowIfFailed(CreateDXGIFactory1(IID_PPV_ARGS(&m_factory)));
		m_defaultAdapterLuid = GetDefaultAdapterLuid(*m_factory.Get());

		const ComPtr<ID3D12Device> device = CreateHardwareDevice(*m_factory.Get());
		CheckRequirements(*device.Get());
		ThrowIfFailed(device.As(&m_device));
#if defined(_DEBUG)
		if (onValidationMessage != nullptr)
		{
			m_validationCallback.emplace(*m_device.Get(), onValidationMessage);
		}
#endif

		D3D12_COMMAND_QUEUE_DESC queueDesc = {};
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		ThrowIfFailed(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_queue)));
		SetName(*m_queue.Get(), "Graphics queue");

		CreateRootSignature();

		D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
		heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		heapDesc.NumDescriptors = c_bindlessCapacity;
		heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		ThrowIfFailed(m_device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_bindlessHeap)));
		SetName(*m_bindlessHeap.Get(), "Bindless resource heap");
		CreateSamplers();

		ThrowIfFailed(m_device->CreateFence(m_lastSubmission, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
		SetName(*m_fence.Get(), "Submission fence");

		for (Frame& frame : m_frames)
		{
			ThrowIfFailed(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.Allocator)));
			SetName(*frame.Allocator.Get(), "Frame command allocator");
		}
		m_commandList = std::make_unique<D3D12CommandList>(*m_device.Get());
		CreateTimestamps();
	}

	D3D12Device::~D3D12Device()
	{
		FinishGpuWork();
	}

	// The same for every pipeline: the draw constants, and shaders that index the bindless heap directly.
	void D3D12Device::CreateRootSignature()
	{
		D3D12_ROOT_PARAMETER1 drawConstants = {};
		drawConstants.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		drawConstants.Constants.Num32BitValues = c_maxDrawConstantsSize / sizeof(uint32_t);
		drawConstants.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		D3D12_VERSIONED_ROOT_SIGNATURE_DESC desc = {};
		desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
		desc.Desc_1_1.NumParameters = 1;
		desc.Desc_1_1.pParameters = &drawConstants;
		desc.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED | D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

		ComPtr<ID3DBlob> signature;
		ThrowIfFailed(D3D12SerializeVersionedRootSignature(&desc, &signature, nullptr));
		ThrowIfFailed(m_device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)));
		SetName(*m_rootSignature.Get(), "Bindless root signature");
	}

	void D3D12Device::CreateSamplers()
	{
		D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
		heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
		heapDesc.NumDescriptors = c_samplerCount;
		heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		ThrowIfFailed(m_device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_samplerHeap)));
		SetName(*m_samplerHeap.Get(), "Sampler heap");

		const D3D12_CPU_DESCRIPTOR_HANDLE first = m_samplerHeap->GetCPUDescriptorHandleForHeapStart();
		const UINT increment = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
		const auto createSampler = [&](uint32_t index, D3D12_FILTER filter, D3D12_TEXTURE_ADDRESS_MODE u, D3D12_TEXTURE_ADDRESS_MODE v,
			UINT maxAnisotropy, D3D12_COMPARISON_FUNC comparison)
		{
			D3D12_SAMPLER_DESC desc = {};
			desc.Filter = filter;
			desc.AddressU = u;
			desc.AddressV = v;
			desc.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
			desc.MaxAnisotropy = maxAnisotropy;
			desc.ComparisonFunc = comparison;
			desc.MaxLOD = D3D12_FLOAT32_MAX;
			m_device->CreateSampler(&desc, { first.ptr + SIZE_T{ index } * increment });
		};
		for (uint32_t index = 0; index < std::size(c_clampSamplers); index++)
		{
			createSampler(index, c_clampSamplers[index].Filter, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, 1,
				c_clampSamplers[index].Comparison);
		}
		for (uint32_t u = 0; u < c_textureWrapCount; u++)
		{
			for (uint32_t v = 0; v < c_textureWrapCount; v++)
			{
				createSampler(AnisotropicSampler(TextureWrap{ u }, TextureWrap{ v }), D3D12_FILTER_ANISOTROPIC, c_addressModes[u], c_addressModes[v],
					c_maxAnisotropy, D3D12_COMPARISON_FUNC_NEVER);
			}
		}
	}

	void D3D12Device::CreateTimestamps()
	{
		constexpr uint32_t c_count = c_timestampsPerFrame * c_frameCount;
		D3D12_QUERY_HEAP_DESC desc = {};
		desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		desc.Count = c_count;
		ThrowIfFailed(m_device->CreateQueryHeap(&desc, IID_PPV_ARGS(&m_timestampHeap)));
		SetName(*m_timestampHeap.Get(), "Frame timestamp heap");
		m_timestampReadback = CreateBufferResource(D3D12_HEAP_TYPE_READBACK, c_count * sizeof(uint64_t), D3D12_RESOURCE_FLAG_NONE,
			"Frame timestamp readback buffer");
		ThrowIfFailed(m_queue->GetTimestampFrequency(&m_timestampFrequency));
	}

	void D3D12Device::ReadTimestamps()
	{
		// A lost device signals every fence, so the GPU may not have written them.
		if (!std::exchange(m_frames[m_frameIndex].HasTimestamps, false) || IsLost())
		{
			return;
		}
		const SIZE_T first = SIZE_T{ m_frameIndex } * c_timestampsPerFrame;
		const D3D12_RANGE readRange = { first * sizeof(uint64_t), (first + c_timestampsPerFrame) * sizeof(uint64_t) };
		void* mapped = nullptr;
		if (!Succeeded(m_timestampReadback->Map(0, &readRange, &mapped)))
		{
			return;
		}
		const uint64_t* const timestamps = static_cast<const uint64_t*>(mapped) + first;
		const uint64_t start = timestamps[0];
		const uint64_t end = timestamps[1];
		const D3D12_RANGE noWrite = {};
		m_timestampReadback->Unmap(0, &noWrite);
		if (end >= start)
		{
			m_gpuFrameSeconds = static_cast<float>(static_cast<double>(end - start) / static_cast<double>(m_timestampFrequency));
		}
	}

	std::unique_ptr<SwapChain> D3D12Device::CreateSwapChain(HWND window, uint32_t width, uint32_t height, Format format)
	{
		return std::make_unique<D3D12SwapChain>(*this, window, width, height, format);
	}

	std::unique_ptr<DepthBuffer> D3D12Device::CreateDepthBuffer(uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
		const char* name)
	{
		return std::make_unique<D3D12DepthBuffer>(*this, width, height, format, sampleCount, name);
	}

	std::unique_ptr<Texture> D3D12Device::CreateRenderTexture(uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
		const Color& clearColor, const char* name)
	{
		return std::make_unique<D3D12Texture>(*this, width, height, format, sampleCount, clearColor, name);
	}

	std::unique_ptr<DepthTexture> D3D12Device::CreateDepthTexture(uint32_t width, uint32_t height, uint32_t slices, Format format,
		const char* name)
	{
		Require(width >= 1 && width <= c_maxTextureSize && height >= 1 && height <= c_maxTextureSize,
			"The width and the height of a depth texture must be from 1 to c_maxTextureSize.");
		Require(slices >= 1 && slices <= c_maxTextureSlices, "A depth texture must have from 1 to c_maxTextureSlices slices.");
		return std::make_unique<D3D12DepthTexture>(*this, width, height, slices, format, name);
	}

	std::unique_ptr<GraphicsPipeline> D3D12Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc, const char* name)
	{
		return std::make_unique<D3D12GraphicsPipeline>(*this, desc, name);
	}

	std::unique_ptr<ComputePipeline> D3D12Device::CreateComputePipeline(std::span<const std::byte> computeShader, const char* name)
	{
		return std::make_unique<D3D12ComputePipeline>(*this, computeShader, name);
	}

	std::unique_ptr<Buffer> D3D12Device::CreateBuffer(std::span<const std::byte> data, uint32_t stride, const char* name)
	{
		return std::make_unique<D3D12Buffer>(*this, data, stride, name);
	}

	std::unique_ptr<PerFrameBuffer> D3D12Device::CreatePerFrameBuffer(uint32_t stride, uint32_t count, const char* name)
	{
		return std::make_unique<D3D12PerFrameBuffer>(*this, stride, count, name);
	}

	std::unique_ptr<WritableBuffer> D3D12Device::CreateWritableBuffer(uint32_t stride, uint32_t count, std::span<const std::byte> data,
		const char* name)
	{
		return std::make_unique<D3D12WritableBuffer>(*this, stride, count, data, name);
	}

	std::unique_ptr<ReadbackBuffer> D3D12Device::CreateReadbackBuffer(uint32_t size, const char* name)
	{
		return std::make_unique<D3D12ReadbackBuffer>(*this, size, name);
	}

	std::unique_ptr<SampledTexture> D3D12Device::CreateTexture(uint32_t width, uint32_t height, Format format,
		std::span<const std::byte> pixels, const char* name)
	{
		Require(width >= 1 && width <= c_maxTextureSize && height >= 1 && height <= c_maxTextureSize,
			"The width and the height of a texture must be from 1 to c_maxTextureSize.");
		return std::make_unique<D3D12SampledTexture>(*this, width, height, 1, 1, format, D3D12_SRV_DIMENSION_TEXTURE2D, pixels, name);
	}

	std::unique_ptr<SampledTexture> D3D12Device::CreateTextureArray(uint32_t width, uint32_t height, uint32_t sliceCount, uint32_t mipCount,
		Format format, std::span<const std::byte> texels, const char* name)
	{
		Require(width >= 1 && width <= c_maxTextureSize && height >= 1 && height <= c_maxTextureSize,
			"The width and the height of a texture must be from 1 to c_maxTextureSize.");
		Require(sliceCount >= 1 && sliceCount <= c_maxTextureSlices, "A texture must have from 1 slice to c_maxTextureSlices.");
		Require(mipCount >= 1 && mipCount <= FullMipCount(width, height), "A texture must have from 1 mip to the full chain.");
		return std::make_unique<D3D12SampledTexture>(*this, width, height, sliceCount, mipCount, format, D3D12_SRV_DIMENSION_TEXTURE2DARRAY,
			texels, name);
	}

	std::unique_ptr<SampledTexture> D3D12Device::CreateCubeTexture(uint32_t size, uint32_t mipCount, Format format,
		std::span<const std::byte> texels, const char* name)
	{
		Require(size >= 1 && size <= c_maxTextureSize, "The size of a cube texture must be from 1 to c_maxTextureSize.");
		Require(mipCount >= 1 && mipCount <= FullMipCount(size, size), "A cube texture must have from 1 mip to the full chain.");
		return std::make_unique<D3D12SampledTexture>(*this, size, size, c_cubeFaces, mipCount, format, D3D12_SRV_DIMENSION_TEXTURECUBE, texels,
			name);
	}

	CommandList& D3D12Device::BeginFrame()
	{
		m_frameIndex = (m_frameIndex + 1) % c_frameCount;
		m_frameNumber++;
		Frame& frame = m_frames[m_frameIndex];
		Succeeded(WaitForSubmission(frame.Submission));
		ReleaseFinished();
		ReadTimestamps();

		ID3D12GraphicsCommandList7& list = m_commandList->GetNative();
		Succeeded(frame.Allocator->Reset());
		Succeeded(m_commandList->Reset(*frame.Allocator.Get()));
		m_recording = true;
		list.EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frameIndex * c_timestampsPerFrame);

		// Direct heap indexing requires the heaps to be set before the root signatures.
		ID3D12DescriptorHeap* const heaps[] = { m_bindlessHeap.Get(), m_samplerHeap.Get() };
		list.SetDescriptorHeaps(static_cast<UINT>(std::size(heaps)), heaps);
		list.SetGraphicsRootSignature(m_rootSignature.Get());
		list.SetComputeRootSignature(m_rootSignature.Get());
		return *m_commandList;
	}

	void D3D12Device::SubmitFrame()
	{
		// Before Close, so that the frame can still end its rendering and be submitted. Vulkan: VUID-vkEndCommandBuffer-commandBuffer-00060.
		Require(!m_commandList->IsRendering(), "SubmitFrame is not allowed between BeginRendering and EndRendering.");
		ID3D12GraphicsCommandList7& list = m_commandList->GetNative();
		const UINT firstTimestamp = m_frameIndex * c_timestampsPerFrame;
		list.EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, firstTimestamp + 1);
		// No barrier: a buffer can be used without one in every ExecuteCommandLists call that did not use it before.
		list.ResolveQueryData(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, firstTimestamp, c_timestampsPerFrame, m_timestampReadback.Get(),
			firstTimestamp * sizeof(uint64_t));
		if (Succeeded(list.Close()) && Execute(list))
		{
			m_frames[m_frameIndex].Submission = m_lastSubmission;
			m_frames[m_frameIndex].Number = m_frameNumber;
			m_frames[m_frameIndex].HasTimestamps = true;
		}

		for (Released& released : m_released)
		{
			if (released.Submission == c_recordingSubmission)
			{
				released.Submission = m_lastSubmission;
			}
		}
		m_recording = false;
	}

	void D3D12Device::WaitForGpu()
	{
		if (Succeeded(SignalQueue()))
		{
			Succeeded(WaitForSubmission(m_lastSubmission));
		}
		ReleaseFinished();
	}

	std::vector<std::byte> D3D12Device::ReadBuffer(const WritableBuffer& buffer)
	{
		ID3D12Resource& resource = static_cast<const D3D12WritableBuffer&>(buffer).GetResource();
		const uint64_t size = resource.GetDesc().Width;
		std::vector<std::byte> bytes(static_cast<size_t>(size));
		// No barriers: a buffer can be used without one in every ExecuteCommandLists call that did not use it before.
		CopyToReadbackBuffer(size, [&](ID3D12GraphicsCommandList7& list, ID3D12Resource& readback)
		{
			list.CopyBufferRegion(&readback, 0, &resource, 0, size);
		}, [&](const std::byte* mapped) { std::memcpy(bytes.data(), mapped, bytes.size()); });
		return bytes;
	}

	TexturePixels D3D12Device::ReadTexture(const Texture& texture)
	{
		const D3D12Texture& image = static_cast<const D3D12Texture&>(texture);
		Require(!image.IsRenderTexture(), "ReadTexture reads an image of a swap chain.");
		ID3D12Resource& resource = image.GetResource();
		ComPtr<ID3D12Resource2> resource2;
		ThrowIfFailed(resource.QueryInterface(IID_PPV_ARGS(&resource2)));
		const D3D12_RESOURCE_DESC1 desc = resource2->GetDesc1();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
		UINT rowCount = 0;
		UINT64 rowSize = 0;
		UINT64 totalSize = 0;
		m_device->GetCopyableFootprints1(&desc, 0, 1, 0, &footprint, &rowCount, &rowSize, &totalSize);

		TexturePixels pixels = { static_cast<uint32_t>(desc.Width), desc.Height, std::vector<std::byte>(static_cast<size_t>(rowSize * rowCount)) };
		CopyToReadbackBuffer(totalSize, [&](ID3D12GraphicsCommandList7& list, ID3D12Resource& readback)
		{
			// The first access in this ExecuteCommandLists call, so SYNC_NONE before it; PRESENT is the layout COMMON.
			D3D12_TEXTURE_BARRIER barrier = {};
			barrier.SyncBefore = D3D12_BARRIER_SYNC_NONE;
			barrier.SyncAfter = D3D12_BARRIER_SYNC_COPY;
			barrier.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
			barrier.AccessAfter = D3D12_BARRIER_ACCESS_COPY_SOURCE;
			barrier.LayoutBefore = D3D12_BARRIER_LAYOUT_PRESENT;
			barrier.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_SOURCE;
			barrier.pResource = &resource;
			barrier.Subresources.IndexOrFirstMipLevel = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			D3D12_BARRIER_GROUP group = { D3D12_BARRIER_TYPE_TEXTURE, 1 };
			group.pTextureBarriers = &barrier;
			list.Barrier(1, &group);

			D3D12_TEXTURE_COPY_LOCATION destination = {};
			destination.pResource = &readback;
			destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			destination.PlacedFootprint = footprint;
			D3D12_TEXTURE_COPY_LOCATION source = {};
			source.pResource = &resource;
			source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
			source.SubresourceIndex = 0;
			list.CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);

			std::swap(barrier.SyncBefore, barrier.SyncAfter);
			std::swap(barrier.AccessBefore, barrier.AccessAfter);
			std::swap(barrier.LayoutBefore, barrier.LayoutAfter);
			list.Barrier(1, &group);
		}, [&](const std::byte* mapped)
		{
			for (UINT row = 0; row < rowCount; row++)
			{
				std::memcpy(pixels.rows.data() + row * rowSize, mapped + footprint.Offset + uint64_t{ row } * footprint.Footprint.RowPitch,
					static_cast<size_t>(rowSize));
			}
		});
		return pixels;
	}

	bool D3D12Device::IsLost() const
	{
		return m_lost || FAILED(m_device->GetDeviceRemovedReason());
	}

	bool D3D12Device::HasDefaultGpuChanged() const
	{
		// A factory lists the GPUs of the moment it was created.
		ComPtr<IDXGIFactory4> factory;
		ThrowIfFailed(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
		const LUID luid = GetDefaultAdapterLuid(*factory.Get());
		return luid.LowPart != m_defaultAdapterLuid.LowPart || luid.HighPart != m_defaultAdapterLuid.HighPart;
	}

	std::string D3D12Device::GetAdapterName() const
	{
		ComPtr<IDXGIAdapter1> adapter;
		ThrowIfFailed(m_factory->EnumAdapterByLuid(m_device->GetAdapterLuid(), IID_PPV_ARGS(&adapter)));
		DXGI_ADAPTER_DESC1 desc = {};
		ThrowIfFailed(adapter->GetDesc1(&desc));
		return ToUtf8(desc.Description);
	}

#if defined(_DEBUG)
	std::vector<std::string> D3D12Device::GetValidationMessages() const
	{
		ComPtr<ID3D12InfoQueue> infoQueue;
		ThrowIfFailed(m_device.As(&infoQueue));

		std::vector<std::string> messages;
		const UINT64 messageCount = infoQueue->GetNumStoredMessagesAllowedByRetrievalFilter();
		for (UINT64 index = 0; index < messageCount; index++)
		{
			SIZE_T messageLength = 0;
			ThrowIfFailed(infoQueue->GetMessage(index, nullptr, &messageLength));

			std::vector<std::byte> buffer(messageLength);
			const auto message = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
			ThrowIfFailed(infoQueue->GetMessage(index, message, &messageLength));

			messages.push_back(FormatValidationMessage(message->Severity, message->ID, message->pDescription));
		}

		// The queue keeps a limited number of messages and pushes the oldest out.
		const UINT64 discardedCount = infoQueue->GetNumMessagesDiscardedByMessageCountLimit();
		if (discardedCount != 0)
		{
			messages.push_back(std::format("{} messages discarded by the message count limit", discardedCount));
		}
		return messages;
	}

	D3D12Device::ValidationCallback::ValidationCallback(ID3D12Device& device, ValidationMessageFunction function)
	{
		ThrowIfFailed(device.QueryInterface(IID_PPV_ARGS(&m_infoQueue)));
		// The function itself is the context, so a call never reaches an object that is gone.
		ThrowIfFailed(m_infoQueue->RegisterMessageCallback(OnValidationMessage, D3D12_MESSAGE_CALLBACK_FLAG_NONE,
			reinterpret_cast<void*>(function), &m_cookie));
	}

	// Returns after the calls in progress on other threads.
	D3D12Device::ValidationCallback::~ValidationCallback()
	{
		const HRESULT hr = m_infoQueue->UnregisterMessageCallback(m_cookie);
		assert(SUCCEEDED(hr) && "UnregisterMessageCallback fails only for a cookie that RegisterMessageCallback did not return");
	}

	// Lists objects that are still alive in the debugger output. The report is empty if nothing leaked.
	D3D12Device::LiveObjectReport::~LiveObjectReport()
	{
		ComPtr<IDXGIDebug1> debug;
		if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&debug))))
		{
			debug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_FLAGS(DXGI_DEBUG_RLO_SUMMARY | DXGI_DEBUG_RLO_IGNORE_INTERNAL));
		}
	}
#endif

	uint32_t D3D12Device::GetFrameIndex() const
	{
		Require(m_recording, "This is only allowed between BeginFrame and SubmitFrame.");
		return m_frameIndex;
	}

	uint64_t D3D12Device::GetFrameNumber() const
	{
		Require(m_recording, "This is only allowed between BeginFrame and SubmitFrame.");
		return m_frameNumber;
	}

	uint64_t D3D12Device::GetFinishedFrameNumber() const
	{
		// The frames of the slots are the last ones submitted: those before the oldest unfinished one are finished.
		const uint64_t completed = m_fence->GetCompletedValue();
		uint64_t finished = 0;
		uint64_t oldestUnfinished = UINT64_MAX;
		for (const Frame& frame : m_frames)
		{
			if (frame.Submission <= completed)
			{
				finished = std::max(finished, frame.Number);
			}
			else
			{
				oldestUnfinished = std::min(oldestUnfinished, frame.Number);
			}
		}
		return oldestUnfinished == UINT64_MAX ? finished : oldestUnfinished - 1;
	}

	bool D3D12Device::Succeeded(HRESULT hr, const std::source_location& location)
	{
		if (SUCCEEDED(hr))
		{
			return true;
		}
		if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || IsLost())
		{
			m_lost = true;
			return false;
		}
		ThrowHResult(hr, location);
	}

	ComPtr<ID3D12Resource> D3D12Device::CreateBufferResource(D3D12_HEAP_TYPE heapType, uint64_t size, D3D12_RESOURCE_FLAGS flags,
		const char* name)
	{
		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = heapType;

		D3D12_RESOURCE_DESC1 desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = size;
		desc.Height = 1;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.SampleDesc.Count = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		desc.Flags = flags;

		ComPtr<ID3D12Resource> resource;
		ThrowIfFailed(m_device->CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED,
			nullptr, nullptr, 0, nullptr, IID_PPV_ARGS(&resource)));
		SetName(*resource.Get(), name);
		return resource;
	}

	template <typename TFill, typename TRecord>
	void D3D12Device::CopyFromUploadBuffer(ID3D12Resource& destination, uint64_t size, TFill fill, TRecord record)
	{
		// Loading many resources between two frames must not pile up the memory of finished uploads.
		ReleaseFinished();

		const ComPtr<ID3D12Resource> source = CreateBufferResource(D3D12_HEAP_TYPE_UPLOAD, size, D3D12_RESOURCE_FLAG_NONE, "Upload buffer");
		void* mapped = nullptr;
		const D3D12_RANGE noRead = {};
		ThrowIfFailed(source->Map(0, &noRead, &mapped));
		fill(static_cast<std::byte*>(mapped));
		source->Unmap(0, nullptr);

		ComPtr<ID3D12CommandAllocator> allocator;
		ThrowIfFailed(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
		ComPtr<ID3D12GraphicsCommandList> list;
		ThrowIfFailed(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));

		record(*list.Get(), *source.Get());
		ThrowIfFailed(list->Close());
		// Under the number that Execute gives the list: an error in it must not release what the GPU still uses. Not
		// ReleaseAfterGpu, which would wait for the frame being recorded.
		m_released.push_back({ m_lastSubmission + 1, source, c_noBindlessIndex });
		m_released.push_back({ m_lastSubmission + 1, allocator, c_noBindlessIndex });
		// Its owner may still be in its constructor: an exception then skips the destructor that calls ReleaseAfterGpu.
		m_released.push_back({ m_lastSubmission + 1, &destination, c_noBindlessIndex });
		Execute(*list.Get());
	}

	template <typename TRecord, typename TRead>
	void D3D12Device::CopyToReadbackBuffer(uint64_t size, TRecord record, TRead read)
	{
		Require(!m_recording, "Reading back is not allowed between BeginFrame and SubmitFrame.");
		// Reading many resources between two frames must not pile up the memory of finished reads.
		ReleaseFinished();

		// Buffers start in the layout UNDEFINED; a readback heap holds only buffers.
		const ComPtr<ID3D12Resource> readback = CreateBufferResource(D3D12_HEAP_TYPE_READBACK, size, D3D12_RESOURCE_FLAG_NONE, "Readback buffer");
		ComPtr<ID3D12CommandAllocator> allocator;
		ThrowIfFailed(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
		ComPtr<ID3D12GraphicsCommandList7> list;
		ThrowIfFailed(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));

		record(*list.Get(), *readback.Get());
		ThrowIfFailed(list->Close());
		// Under the number that Execute gives the list: an error in it or in the wait must not release what the GPU still uses.
		m_released.push_back({ m_lastSubmission + 1, readback, c_noBindlessIndex });
		m_released.push_back({ m_lastSubmission + 1, allocator, c_noBindlessIndex });
		// Map does not wait for the GPU: the fence does.
		if (!Execute(*list.Get()) || !Succeeded(WaitForSubmission(m_lastSubmission)) || IsLost())
		{
			throw std::runtime_error("Cannot read back from the GPU: the device is lost.");
		}

		void* mapped = nullptr;
		const D3D12_RANGE readRange = { 0, static_cast<SIZE_T>(size) };
		ThrowIfFailed(readback->Map(0, &readRange, &mapped));
		read(static_cast<const std::byte*>(mapped));
		const D3D12_RANGE noWrite = {};
		readback->Unmap(0, &noWrite);
	}

	void D3D12Device::Upload(ID3D12Resource& destination, std::span<const std::byte> data)
	{
		// No barriers: a buffer can be used without one in every ExecuteCommandLists call that did not use it before.
		CopyFromUploadBuffer(destination, data.size(), [&](std::byte* mapped) { std::memcpy(mapped, data.data(), data.size()); },
			[&](ID3D12GraphicsCommandList& list, ID3D12Resource& source) { list.CopyResource(&destination, &source); });
	}

	void D3D12Device::UploadTexture(ID3D12Resource& destination, const D3D12_RESOURCE_DESC1& desc, std::span<const std::byte> texels)
	{
		// Subresource index = mip + array slice * mip count, so the texels go slice after slice, mip after mip within a slice. The
		// rows of a BC format are rows of blocks.
		const UINT subresourceCount = UINT{ desc.MipLevels } * desc.DepthOrArraySize;
		std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(subresourceCount);
		std::vector<UINT> rowCounts(subresourceCount);
		std::vector<UINT64> rowSizes(subresourceCount);
		UINT64 totalSize = 0;
		m_device->GetCopyableFootprints1(&desc, 0, subresourceCount, 0, footprints.data(), rowCounts.data(), rowSizes.data(), &totalSize);

		// No barriers: a texture in the layout COMMON can be a copy destination, and a shader resource in a later
		// ExecuteCommandLists call, without one.
		CopyFromUploadBuffer(destination, totalSize, [&](std::byte* mapped)
		{
			const std::byte* source = texels.data();
			for (UINT subresource = 0; subresource < subresourceCount; subresource++)
			{
				const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint = footprints[subresource];
				for (UINT row = 0; row < rowCounts[subresource]; row++)
				{
					std::memcpy(mapped + footprint.Offset + uint64_t{ row } * footprint.Footprint.RowPitch, source, rowSizes[subresource]);
					source += rowSizes[subresource];
				}
			}
			assert(source == texels.data() + texels.size());
		}, [&](ID3D12GraphicsCommandList& list, ID3D12Resource& source)
		{
			for (UINT subresource = 0; subresource < subresourceCount; subresource++)
			{
				D3D12_TEXTURE_COPY_LOCATION to = {};
				to.pResource = &destination;
				to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
				to.SubresourceIndex = subresource;
				D3D12_TEXTURE_COPY_LOCATION from = {};
				from.pResource = &source;
				from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
				from.PlacedFootprint = footprints[subresource];
				list.CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
			}
		});
	}

	uint32_t D3D12Device::CreateStructuredView(ID3D12Resource& resource, uint64_t firstElement, uint32_t elementCount, uint32_t stride)
	{
		D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
		desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
		desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		desc.Buffer.FirstElement = firstElement;
		desc.Buffer.NumElements = elementCount;
		desc.Buffer.StructureByteStride = stride;
		return CreateView(resource, desc);
	}

	uint32_t D3D12Device::CreateTextureView(ID3D12Resource& resource, const D3D12_RESOURCE_DESC1& desc, D3D12_SRV_DIMENSION dimension)
	{
		D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
		view.Format = desc.Format;
		view.ViewDimension = dimension;
		view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		switch (dimension)
		{
		case D3D12_SRV_DIMENSION_TEXTURECUBE:
			view.TextureCube.MipLevels = desc.MipLevels;
			break;
		case D3D12_SRV_DIMENSION_TEXTURE2DARRAY:
			view.Texture2DArray.MipLevels = desc.MipLevels;
			view.Texture2DArray.ArraySize = desc.DepthOrArraySize;
			break;
		default:	// D3D12_SRV_DIMENSION_TEXTURE2D
			view.Texture2D.MipLevels = desc.MipLevels;
			break;
		}
		return CreateView(resource, view);
	}

	uint32_t D3D12Device::CreateView(ID3D12Resource& resource, const D3D12_SHADER_RESOURCE_VIEW_DESC& desc)
	{
		const uint32_t index = m_bindlessIndices.Allocate();
		D3D12_CPU_DESCRIPTOR_HANDLE descriptor = m_bindlessHeap->GetCPUDescriptorHandleForHeapStart();
		descriptor.ptr += SIZE_T{ index } * m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		m_device->CreateShaderResourceView(&resource, &desc, descriptor);
		return index;
	}

	uint32_t D3D12Device::CreateWritableStructuredView(ID3D12Resource& resource, uint32_t elementCount, uint32_t stride)
	{
		D3D12_UNORDERED_ACCESS_VIEW_DESC desc = {};
		desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
		desc.Buffer.NumElements = elementCount;
		desc.Buffer.StructureByteStride = stride;

		const uint32_t index = m_bindlessIndices.Allocate();
		D3D12_CPU_DESCRIPTOR_HANDLE descriptor = m_bindlessHeap->GetCPUDescriptorHandleForHeapStart();
		descriptor.ptr += SIZE_T{ index } * m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		m_device->CreateUnorderedAccessView(&resource, nullptr, &desc, descriptor);
		return index;
	}

	void D3D12Device::ReleaseAfterGpu(ComPtr<ID3D12Object> object)
	{
		m_released.push_back({ m_recording ? c_recordingSubmission : m_lastSubmission, std::move(object), c_noBindlessIndex });
	}

	void D3D12Device::ReleaseAfterGpu(uint32_t bindlessIndex)
	{
		m_released.push_back({ m_recording ? c_recordingSubmission : m_lastSubmission, nullptr, bindlessIndex });
	}

	void D3D12Device::FinishGpuWork() noexcept
	{
		// If this fails, the last number is all there is to wait for.
		SignalQueue();

		// Polls because setting an event can fail. A lost device reports UINT64_MAX.
		while (m_fence->GetCompletedValue() < m_lastSubmission)
		{
			Sleep(1);
		}
	}

	HRESULT D3D12Device::SignalQueue() noexcept
	{
		const HRESULT hr = m_queue->Signal(m_fence.Get(), m_lastSubmission + 1);
		if (SUCCEEDED(hr))
		{
			m_lastSubmission++;
		}
		return hr;
	}

	HRESULT D3D12Device::WaitForSubmission(uint64_t submission) noexcept
	{
		// Without an event the call returns when the fence reached the number.
		return m_fence->GetCompletedValue() >= submission ? S_OK : m_fence->SetEventOnCompletion(submission, nullptr);
	}

	// Submits the list and gives it the next number.
	bool D3D12Device::Execute(ID3D12CommandList& list)
	{
		ID3D12CommandList* const lists[] = { &list };
		m_queue->ExecuteCommandLists(1, lists);
		const HRESULT hr = SignalQueue();
		if (FAILED(hr))
		{
			// The list has no number to wait for, and the caller releases what it uses if this throws.
			FinishGpuWork();
		}
		return Succeeded(hr);
	}

	void D3D12Device::ReleaseFinished()
	{
		const uint64_t completed = m_fence->GetCompletedValue();
		std::erase_if(m_released, [this, completed](const Released& released)
		{
			if (released.Submission > completed)
			{
				return false;
			}
			if (released.BindlessIndex != c_noBindlessIndex)
			{
				m_bindlessIndices.Free(released.BindlessIndex);
			}
			return true;
		});
	}
}
