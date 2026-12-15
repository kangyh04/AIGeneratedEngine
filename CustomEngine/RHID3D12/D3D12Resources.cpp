#include "D3D12Resources.h"

#include "D3D12Device.h"

#include "..\RHI\TextureLayout.h"

#include <algorithm>
#include <cstring>

namespace RHI
{
	namespace
	{
		constexpr uint64_t c_bytesPerMegabyte = uint64_t{ 1 } << 20;
		static_assert(uint64_t{ c_maxPerFrameBufferSize } * c_frameCount <=
			D3D12_REQ_RESOURCE_SIZE_IN_MEGABYTES_EXPRESSION_A_TERM * c_bytesPerMegabyte,
			"The copies of a per-frame buffer or a readback buffer fit in one resource.");

		void RequireStride(uint32_t stride)
		{
			Require(stride > 0 && stride % sizeof(uint32_t) == 0 && stride <= c_maxBufferStride,
				"The stride of a buffer must be a multiple of 4 and at most c_maxBufferStride.");
		}

		void RequireSampleCount(uint32_t sampleCount)
		{
			Require(sampleCount == 1 || sampleCount == c_multisampleCount, "The sample count must be 1 or c_multisampleCount.");
		}

		// The clear value has the format of the depth views, which can differ from a typeless resource format.
		ComPtr<ID3D12Resource> CreateDepthResource(ID3D12Device10& device, uint32_t width, uint32_t height, uint32_t slices, uint32_t sampleCount,
			DXGI_FORMAT resourceFormat, DXGI_FORMAT viewFormat)
		{
			D3D12_HEAP_PROPERTIES heap = {};
			heap.Type = D3D12_HEAP_TYPE_DEFAULT;

			D3D12_RESOURCE_DESC1 desc = {};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
			desc.Width = width;
			desc.Height = height;
			desc.DepthOrArraySize = static_cast<UINT16>(slices);
			desc.MipLevels = 1;
			desc.Format = resourceFormat;
			desc.SampleDesc.Count = sampleCount;
			desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

			D3D12_CLEAR_VALUE clearValue = {};
			clearValue.Format = viewFormat;
			clearValue.DepthStencil.Depth = c_clearDepth;

			ComPtr<ID3D12Resource> resource;
			ThrowIfFailed(device.CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED,
				&clearValue, nullptr, 0, nullptr, IID_PPV_ARGS(&resource)));
			return resource;
		}

		// One entry of the stream that describes a pipeline. The runtime uses its default for every entry left out.
		template <D3D12_PIPELINE_STATE_SUBOBJECT_TYPE c_type, typename T>
		struct alignas(void*) PipelineSubobject
		{
			D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Type = c_type;
			T Value = {};
		};

		struct MeshPipelineStream
		{
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, ID3D12RootSignature*> RootSignature;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS, D3D12_SHADER_BYTECODE> TaskShader;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, D3D12_SHADER_BYTECODE> MeshShader;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE> PixelShader;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER, D3D12_RASTERIZER_DESC> Rasterizer;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND, D3D12_BLEND_DESC> Blend;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL, D3D12_DEPTH_STENCIL_DESC> DepthStencil;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, D3D12_RT_FORMAT_ARRAY> RenderTargetFormats;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, DXGI_FORMAT> DepthFormat;
			PipelineSubobject<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC, DXGI_SAMPLE_DESC> Samples;
		};

		D3D12_SHADER_BYTECODE ToNative(std::span<const std::byte> shader)
		{
			return { shader.data(), shader.size() };
		}

		D3D12_RENDER_TARGET_BLEND_DESC ToNative(BlendMode mode)
		{
			D3D12_RENDER_TARGET_BLEND_DESC desc = {};
			desc.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
			switch (mode)
			{
			case BlendMode::None:
				return desc;
			case BlendMode::PremultipliedAlpha:
				desc.BlendEnable = TRUE;
				desc.SrcBlend = D3D12_BLEND_ONE;
				desc.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
				desc.BlendOp = D3D12_BLEND_OP_ADD;
				desc.SrcBlendAlpha = D3D12_BLEND_ONE;
				desc.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
				desc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
				return desc;
			}
			throw std::invalid_argument("Unknown blend mode.");
		}

		D3D12_DEPTH_STENCIL_DESC ToNative(DepthMode mode)
		{
			D3D12_DEPTH_STENCIL_DESC desc = {};
			desc.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
			switch (mode)
			{
			case DepthMode::TestAndWrite:
				desc.DepthEnable = TRUE;
				desc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
				return desc;
			case DepthMode::TestOnly:
				desc.DepthEnable = TRUE;
				desc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
				return desc;
			case DepthMode::Off:
				desc.DepthEnable = FALSE;
				desc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
				return desc;
			}
			throw std::invalid_argument("Unknown depth mode.");
		}

		D3D12_CULL_MODE ToNative(CullMode mode)
		{
			switch (mode)
			{
			case CullMode::Back:	return D3D12_CULL_MODE_BACK;
			case CullMode::None:	return D3D12_CULL_MODE_NONE;
			}
			throw std::invalid_argument("Unknown cull mode.");
		}
	}

	DXGI_FORMAT ToNative(Format format)
	{
		switch (format)
		{
		case Format::B8G8R8A8Unorm:	return DXGI_FORMAT_B8G8R8A8_UNORM;
		case Format::B8G8R8A8Srgb:	return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
		case Format::R8G8B8A8Unorm:	return DXGI_FORMAT_R8G8B8A8_UNORM;
		case Format::R8G8B8A8Srgb:	return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
		case Format::R8Unorm:		return DXGI_FORMAT_R8_UNORM;
		case Format::R16G16B16A16Float:	return DXGI_FORMAT_R16G16B16A16_FLOAT;
		case Format::R16G16Float:	return DXGI_FORMAT_R16G16_FLOAT;
		case Format::D32Float:		return DXGI_FORMAT_D32_FLOAT;
		case Format::BC7Unorm:		return DXGI_FORMAT_BC7_UNORM;
		case Format::BC7Srgb:		return DXGI_FORMAT_BC7_UNORM_SRGB;
		case Format::BC5Unorm:		return DXGI_FORMAT_BC5_UNORM;
		}
		throw std::invalid_argument("Unknown format.");
	}

	ComPtr<ID3D12DescriptorHeap> CreateViewHeap(ID3D12Device10& device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t count)
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc = {};
		desc.Type = type;
		desc.NumDescriptors = count;
		ComPtr<ID3D12DescriptorHeap> heap;
		ThrowIfFailed(device.CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)));
		return heap;
	}

	D3D12Buffer::D3D12Buffer(D3D12Device& device, std::span<const std::byte> data, uint32_t stride, const char* name) :
		m_device(device)
	{
		RequireStride(stride);
		Require(!data.empty() && data.size() % stride == 0, "The data of a buffer must be one or more elements of the stride.");

		m_resource = device.CreateBufferResource(D3D12_HEAP_TYPE_DEFAULT, data.size(), D3D12_RESOURCE_FLAG_NONE, name);
		m_bindlessIndex = device.CreateStructuredView(*m_resource.Get(), 0, static_cast<uint32_t>(data.size() / stride), stride);

		// Last, because an exception after it would release the resource while the GPU writes to it.
		device.Upload(*m_resource.Get(), data);
	}

	D3D12Buffer::~D3D12Buffer()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
		m_device.ReleaseAfterGpu(m_bindlessIndex);
	}

	D3D12PerFrameBuffer::D3D12PerFrameBuffer(D3D12Device& device, uint32_t stride, uint32_t count, const char* name) :
		m_device(device)
	{
		RequireStride(stride);
		Require(count >= 1 && uint64_t{ stride } * count <= c_maxPerFrameBufferSize,
			"A per-frame buffer must have at least one element and at most c_maxPerFrameBufferSize bytes.");
		m_size = stride * count;

		m_resource = device.CreateBufferResource(D3D12_HEAP_TYPE_UPLOAD, uint64_t{ m_size } * c_frameCount, D3D12_RESOURCE_FLAG_NONE, name);
		const D3D12_RANGE noRead = {};
		ThrowIfFailed(m_resource->Map(0, &noRead, reinterpret_cast<void**>(&m_mapped)));
		for (uint32_t frame = 0; frame < c_frameCount; frame++)
		{
			m_bindlessIndices[frame] = device.CreateStructuredView(*m_resource.Get(), uint64_t{ frame } * count, count, stride);
		}
	}

	D3D12PerFrameBuffer::~D3D12PerFrameBuffer()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
		for (const uint32_t index : m_bindlessIndices)
		{
			m_device.ReleaseAfterGpu(index);
		}
	}

	uint32_t D3D12PerFrameBuffer::Write(std::span<const std::byte> data)
	{
		Require(data.size() == m_size, "The data must have the stride times the count passed when the buffer was created.");
		const uint32_t frame = m_device.GetFrameIndex();
		std::memcpy(m_mapped + size_t{ frame } * m_size, data.data(), data.size());
		return m_bindlessIndices[frame];
	}

	D3D12WritableBuffer::D3D12WritableBuffer(D3D12Device& device, uint32_t stride, uint32_t count, std::span<const std::byte> data,
		const char* name) :
		m_device(device),
		m_stride(stride),
		m_count(count)
	{
		RequireStride(stride);
		const uint64_t size = uint64_t{ stride } * count;
		Require(count >= 1 && size <= c_maxWritableBufferSize,
			"A writable buffer must have at least one element and at most c_maxWritableBufferSize bytes.");
		Require(data.empty() || data.size() == size, "The data of a writable buffer must be empty or the stride times the count.");

		m_resource = device.CreateBufferResource(D3D12_HEAP_TYPE_DEFAULT, size, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, name);
		m_bindlessIndex = device.CreateStructuredView(*m_resource.Get(), 0, count, stride);
		m_writableIndex = device.CreateWritableStructuredView(*m_resource.Get(), count, stride);

		// Last, because an exception after it would release the resource while the GPU writes to it. Zeros are copied too, because
		// a new resource is not guaranteed to hold zeros.
		if (data.empty())
		{
			device.Upload(*m_resource.Get(), std::vector<std::byte>(static_cast<size_t>(size)));
		}
		else
		{
			device.Upload(*m_resource.Get(), data);
		}
	}

	D3D12WritableBuffer::~D3D12WritableBuffer()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
		m_device.ReleaseAfterGpu(m_bindlessIndex);
		m_device.ReleaseAfterGpu(m_writableIndex);
	}

	D3D12ReadbackBuffer::D3D12ReadbackBuffer(D3D12Device& device, uint32_t size, const char* name) :
		m_device(device),
		m_size(size)
	{
		Require(size >= 1 && size <= c_maxPerFrameBufferSize, "A readback buffer must have from 1 to c_maxPerFrameBufferSize bytes.");
		// Buffers start in the layout UNDEFINED; a readback heap holds only buffers.
		m_resource = device.CreateBufferResource(D3D12_HEAP_TYPE_READBACK, uint64_t{ size } * c_frameCount, D3D12_RESOURCE_FLAG_NONE, name);
	}

	D3D12ReadbackBuffer::~D3D12ReadbackBuffer()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
	}

	std::optional<std::vector<std::byte>> D3D12ReadbackBuffer::Read() const
	{
		const uint64_t finished = m_device.GetFinishedFrameNumber();
		// A lost device signals every fence, so the number says nothing about the copies.
		if (m_device.IsLost())
		{
			return std::nullopt;
		}
		const auto latest = std::ranges::max_element(m_copyFrames, {}, [finished](uint64_t frame) { return frame <= finished ? frame : 0; });
		if (*latest <= finished && *latest > m_keptFrame)
		{
			return ReadCopy(static_cast<uint32_t>(latest - m_copyFrames.begin()));
		}
		if (m_keptFrame == 0)
		{
			return std::nullopt;
		}
		return m_kept;
	}

	std::optional<std::vector<std::byte>> D3D12ReadbackBuffer::ReadCopy(uint32_t copy) const
	{
		const uint64_t offset = uint64_t{ m_size } * copy;
		void* mapped = nullptr;
		// Map makes what the GPU wrote visible to the CPU; the frame number says the GPU finished writing it.
		const D3D12_RANGE readRange = { static_cast<SIZE_T>(offset), static_cast<SIZE_T>(offset + m_size) };
		if (!m_device.Succeeded(m_resource->Map(0, &readRange, &mapped)))
		{
			return std::nullopt;
		}
		std::vector<std::byte> bytes(m_size);
		std::memcpy(bytes.data(), static_cast<const std::byte*>(mapped) + offset, m_size);
		const D3D12_RANGE noWrite = {};
		m_resource->Unmap(0, &noWrite);
		return bytes;
	}

	uint64_t D3D12ReadbackBuffer::TakeFrameCopy()
	{
		const uint32_t frame = m_device.GetFrameIndex();
		// A second copy would keep the first, which the GPU has not written yet, as the copy of a finished frame.
		Require(m_copyFrames[frame] != m_device.GetFrameNumber(), "CopyToReadback copies into a readback buffer at most once per frame.");
		// BeginFrame waited for the frame that copied here before, so Read can still return its copy while no later one is finished.
		if (m_copyFrames[frame] > m_keptFrame)
		{
			if (std::optional<std::vector<std::byte>> bytes = ReadCopy(frame))
			{
				m_kept = std::move(*bytes);
				m_keptFrame = m_copyFrames[frame];
			}
		}
		m_copyFrames[frame] = m_device.GetFrameNumber();
		return uint64_t{ m_size } * frame;
	}

	D3D12SampledTexture::D3D12SampledTexture(D3D12Device& device, uint32_t width, uint32_t height, uint32_t arraySize, uint32_t mipCount,
		Format format, D3D12_SRV_DIMENSION dimension, std::span<const std::byte> texels, const char* name) :
		m_device(device)
	{
		// Direct3D 12 requires it only of mip 0, unless UnalignedBlockTexturesSupported (D3D12_FEATURE_DATA_D3D12_OPTIONS8).
		const uint32_t blockSize = GetTexelBlock(format).size;
		Require(width % blockSize == 0 && height % blockSize == 0, "The width and the height of a BC texture must be a multiple of 4.");
		Require(texels.size() == TextureBytes(format, width, height, arraySize, mipCount),
			"The texels must be the bytes of every mip of every slice or face.");

		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC1 desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = width;
		desc.Height = height;
		desc.DepthOrArraySize = static_cast<UINT16>(arraySize);
		desc.MipLevels = static_cast<UINT16>(mipCount);
		desc.Format = ToNative(format);
		desc.SampleDesc.Count = 1;
		ThrowIfFailed(device.GetNative().CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_COMMON,
			nullptr, nullptr, 0, nullptr, IID_PPV_ARGS(&m_resource)));
		SetName(*m_resource.Get(), name);
		m_bindlessIndex = device.CreateTextureView(*m_resource.Get(), desc, dimension);

		// Last, because an exception after it would release the resource while the GPU writes to it.
		device.UploadTexture(*m_resource.Get(), desc, texels);
	}

	D3D12SampledTexture::~D3D12SampledTexture()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
		m_device.ReleaseAfterGpu(m_bindlessIndex);
	}

	D3D12Texture::D3D12Texture(ComPtr<ID3D12Resource> resource, D3D12_CPU_DESCRIPTOR_HANDLE view) :
		m_resource(std::move(resource)),
		m_view(view)
	{
	}

	D3D12Texture::D3D12Texture(D3D12Device& device, uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
		const Color& clearColor, const char* name) :
		m_device(&device)
	{
		Require(width >= 1 && height >= 1, "The width and the height of a render texture must be at least 1.");
		Require(format == Format::B8G8R8A8Srgb || format == Format::B8G8R8A8Unorm || format == Format::R8G8B8A8Srgb ||
			format == Format::R8G8B8A8Unorm || format == Format::R16G16B16A16Float, "A render texture must be B8G8R8A8Srgb, B8G8R8A8Unorm, "
			"R8G8B8A8Srgb, R8G8B8A8Unorm or R16G16B16A16Float.");
		RequireSampleCount(sampleCount);

		D3D12_HEAP_PROPERTIES heap = {};
		heap.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC1 desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = width;
		desc.Height = height;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = ToNative(format);
		desc.SampleDesc.Count = sampleCount;
		desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		const D3D12_CLEAR_VALUE clearValue = { desc.Format, { clearColor.Red, clearColor.Green, clearColor.Blue, clearColor.Alpha } };
		ThrowIfFailed(device.GetNative().CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED,
			&clearValue, nullptr, 0, nullptr, IID_PPV_ARGS(&m_resource)));
		SetName(*m_resource.Get(), name);

		m_viewHeap = CreateViewHeap(device.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1);
		m_view = m_viewHeap->GetCPUDescriptorHandleForHeapStart();
		device.GetNative().CreateRenderTargetView(m_resource.Get(), nullptr, m_view);

		D3D12_SHADER_RESOURCE_VIEW_DESC shaderView = {};
		shaderView.Format = desc.Format;
		shaderView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		if (sampleCount > 1)
		{
			shaderView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
		}
		else
		{
			shaderView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			shaderView.Texture2D.MipLevels = 1;
		}
		m_bindlessIndex = device.CreateView(*m_resource.Get(), shaderView);
	}

	D3D12Texture::~D3D12Texture()
	{
		if (IsRenderTexture())
		{
			m_device->ReleaseAfterGpu(std::move(m_resource));
			m_device->ReleaseAfterGpu(m_bindlessIndex);
		}
	}

	uint32_t D3D12Texture::GetBindlessIndex() const
	{
		Require(IsRenderTexture(), "Shaders do not read the images of a swap chain.");
		return m_bindlessIndex;
	}

	D3D12DepthBuffer::D3D12DepthBuffer(D3D12Device& device, uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
		const char* name) :
		m_device(device)
	{
		Require(format == Format::D32Float, "A depth buffer must be D32Float.");
		RequireSampleCount(sampleCount);
		const bool multisampled = sampleCount > 1;
		m_resource = CreateDepthResource(device.GetNative(), width, height, 1, sampleCount, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT);
		SetName(*m_resource.Get(), name);

		constexpr uint32_t c_viewCount = 2;
		m_viewHeap = CreateViewHeap(device.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, c_viewCount);
		m_viewIncrement = device.GetNative().GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
		D3D12_DEPTH_STENCIL_VIEW_DESC view = {};
		view.Format = DXGI_FORMAT_D32_FLOAT;
		view.ViewDimension = multisampled ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
		device.GetNative().CreateDepthStencilView(m_resource.Get(), &view, GetView());
		view.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
		device.GetNative().CreateDepthStencilView(m_resource.Get(), &view, GetReadOnlyView());

		D3D12_SHADER_RESOURCE_VIEW_DESC shaderView = {};
		shaderView.Format = DXGI_FORMAT_R32_FLOAT;
		shaderView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		if (multisampled)
		{
			shaderView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
		}
		else
		{
			shaderView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			shaderView.Texture2D.MipLevels = 1;
		}
		m_bindlessIndex = device.CreateView(*m_resource.Get(), shaderView);
	}

	D3D12DepthBuffer::~D3D12DepthBuffer()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
		m_device.ReleaseAfterGpu(m_bindlessIndex);
	}

	D3D12_CPU_DESCRIPTOR_HANDLE D3D12DepthBuffer::GetView() const
	{
		return m_viewHeap->GetCPUDescriptorHandleForHeapStart();
	}

	D3D12_CPU_DESCRIPTOR_HANDLE D3D12DepthBuffer::GetReadOnlyView() const
	{
		D3D12_CPU_DESCRIPTOR_HANDLE view = GetView();
		view.ptr += m_viewIncrement;
		return view;
	}

	D3D12DepthTexture::D3D12DepthTexture(D3D12Device& device, uint32_t width, uint32_t height, uint32_t slices, Format format,
		const char* name) :
		m_device(device),
		m_slices(slices)
	{
		Require(format == Format::D32Float, "A depth texture must be D32Float.");
		m_resource = CreateDepthResource(device.GetNative(), width, height, slices, 1, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT);
		SetName(*m_resource.Get(), name);

		m_viewHeap = CreateViewHeap(device.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, slices);
		m_viewIncrement = device.GetNative().GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
		for (uint32_t slice = 0; slice < slices; slice++)
		{
			D3D12_DEPTH_STENCIL_VIEW_DESC view = {};
			view.Format = DXGI_FORMAT_D32_FLOAT;
			view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
			view.Texture2DArray.FirstArraySlice = slice;
			view.Texture2DArray.ArraySize = 1;
			device.GetNative().CreateDepthStencilView(m_resource.Get(), &view, GetView(slice));
		}

		D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
		view.Format = DXGI_FORMAT_R32_FLOAT;
		view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
		view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		view.Texture2DArray.MipLevels = 1;
		view.Texture2DArray.ArraySize = slices;
		m_bindlessIndex = device.CreateView(*m_resource.Get(), view);
	}

	D3D12DepthTexture::~D3D12DepthTexture()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
		m_device.ReleaseAfterGpu(m_bindlessIndex);
	}

	D3D12_CPU_DESCRIPTOR_HANDLE D3D12DepthTexture::GetView(uint32_t slice) const
	{
		D3D12_CPU_DESCRIPTOR_HANDLE view = m_viewHeap->GetCPUDescriptorHandleForHeapStart();
		view.ptr += SIZE_T{ slice } * m_viewIncrement;
		return view;
	}

	D3D12GraphicsPipeline::D3D12GraphicsPipeline(D3D12Device& device, const GraphicsPipelineDesc& desc, const char* name) :
		m_device(device)
	{
		Require(!desc.PixelShader.empty() || !desc.RenderTargetFormat, "A pipeline with a render target needs a pixel shader.");
		Require(desc.DepthFormat || desc.Depth == DepthMode::Off, "A pipeline that tests depth needs a depth format.");
		RequireSampleCount(desc.SampleCount);

		MeshPipelineStream stream;
		stream.RootSignature.Value = &device.GetRootSignature();
		stream.TaskShader.Value = ToNative(desc.TaskShader);
		stream.MeshShader.Value = ToNative(desc.MeshShader);
		stream.PixelShader.Value = ToNative(desc.PixelShader);
		stream.Rasterizer.Value.FillMode = D3D12_FILL_MODE_SOLID;
		stream.Rasterizer.Value.CullMode = ToNative(desc.Cull);
		stream.Rasterizer.Value.FrontCounterClockwise = FALSE;
		stream.Rasterizer.Value.DepthClipEnable = TRUE;
		stream.Rasterizer.Value.DepthBias = desc.Bias.Constant;
		stream.Rasterizer.Value.SlopeScaledDepthBias = desc.Bias.SlopeScaled;
		stream.Rasterizer.Value.DepthBiasClamp = desc.Bias.Clamp;
		stream.Blend.Value.RenderTarget[0] = ToNative(desc.Blend);
		stream.DepthStencil.Value = ToNative(desc.Depth);
		if (desc.RenderTargetFormat)
		{
			stream.RenderTargetFormats.Value.NumRenderTargets = 1;
			stream.RenderTargetFormats.Value.RTFormats[0] = ToNative(*desc.RenderTargetFormat);
		}
		stream.DepthFormat.Value = desc.DepthFormat ? ToNative(*desc.DepthFormat) : DXGI_FORMAT_UNKNOWN;
		stream.Samples.Value.Count = desc.SampleCount;

		const D3D12_PIPELINE_STATE_STREAM_DESC streamDesc = { sizeof(stream), &stream };
		ThrowIfFailed(device.GetNative().CreatePipelineState(&streamDesc, IID_PPV_ARGS(&m_pipeline)));
		SetName(*m_pipeline.Get(), name);
	}

	D3D12GraphicsPipeline::~D3D12GraphicsPipeline()
	{
		m_device.ReleaseAfterGpu(std::move(m_pipeline));
	}

	D3D12ComputePipeline::D3D12ComputePipeline(D3D12Device& device, std::span<const std::byte> computeShader, const char* name) :
		m_device(device)
	{
		Require(!computeShader.empty(), "A compute pipeline needs a compute shader.");
		D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
		desc.pRootSignature = &device.GetRootSignature();
		desc.CS = ToNative(computeShader);
		ThrowIfFailed(device.GetNative().CreateComputePipelineState(&desc, IID_PPV_ARGS(&m_pipeline)));
		SetName(*m_pipeline.Get(), name);
	}

	D3D12ComputePipeline::~D3D12ComputePipeline()
	{
		m_device.ReleaseAfterGpu(std::move(m_pipeline));
	}
}
