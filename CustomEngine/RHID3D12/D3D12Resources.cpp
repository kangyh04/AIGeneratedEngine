#include "D3D12Resources.h"

#include "D3D12Device.h"

#include <algorithm>
#include <cstring>

namespace RHI
{
	namespace
	{
		uint64_t BytesPerTexel(Format format)
		{
			switch (format)
			{
			case Format::R8Unorm:
				return 1;
			case Format::R8G8B8A8Unorm:
			case Format::R8G8B8A8Srgb:
			case Format::R16G16Float:
				return 4;
			case Format::R16G16B16A16Float:
				return 8;
			default:
				throw std::invalid_argument("A texture must be R8G8B8A8Srgb, R8G8B8A8Unorm, R8Unorm, R16G16B16A16Float or R16G16Float.");
			}
		}

		constexpr uint64_t c_bytesPerMegabyte = uint64_t{ 1 } << 20;
		static_assert(uint64_t{ c_maxPerFrameBufferSize } * c_frameCount <=
			D3D12_REQ_RESOURCE_SIZE_IN_MEGABYTES_EXPRESSION_A_TERM * c_bytesPerMegabyte, "The copies of a per-frame buffer fit in one resource.");

		void RequireStride(uint32_t stride)
		{
			Require(stride > 0 && stride % sizeof(uint32_t) == 0 && stride <= c_maxBufferStride,
				"The stride of a buffer must be a multiple of 4 and at most c_maxBufferStride.");
		}

		// The clear value has the format of the depth views, which can differ from a typeless resource format.
		ComPtr<ID3D12Resource> CreateDepthResource(ID3D12Device10& device, uint32_t width, uint32_t height, uint32_t slices,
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
			desc.SampleDesc.Count = 1;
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
		m_device(device)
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

	D3D12SampledTexture::D3D12SampledTexture(D3D12Device& device, uint32_t width, uint32_t height, uint32_t arraySize, uint32_t mipCount,
		Format format, std::span<const std::byte> texels, const char* name) :
		m_device(device)
	{
		const uint64_t bytesPerTexel = BytesPerTexel(format);
		uint64_t size = 0;
		for (uint32_t mip = 0; mip < mipCount; mip++)
		{
			size += uint64_t{ std::max(width >> mip, 1u) } * std::max(height >> mip, 1u) * bytesPerTexel;
		}
		Require(texels.size() == size * arraySize, "The texels must be bytes per texel times the texels of every mip of every face.");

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
		m_bindlessIndex = device.CreateTextureView(*m_resource.Get(), desc);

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

	D3D12DepthBuffer::D3D12DepthBuffer(D3D12Device& device, uint32_t width, uint32_t height, Format format, const char* name) :
		m_device(device)
	{
		Require(format == Format::D32Float, "A depth buffer must be D32Float.");
		m_resource = CreateDepthResource(device.GetNative(), width, height, 1, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT);
		SetName(*m_resource.Get(), name);

		constexpr uint32_t c_viewCount = 2;
		m_viewHeap = CreateViewHeap(device.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, c_viewCount);
		m_viewIncrement = device.GetNative().GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
		D3D12_DEPTH_STENCIL_VIEW_DESC view = {};
		view.Format = DXGI_FORMAT_D32_FLOAT;
		view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
		device.GetNative().CreateDepthStencilView(m_resource.Get(), &view, GetView());
		view.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
		device.GetNative().CreateDepthStencilView(m_resource.Get(), &view, GetReadOnlyView());

		D3D12_SHADER_RESOURCE_VIEW_DESC shaderView = {};
		shaderView.Format = DXGI_FORMAT_R32_FLOAT;
		shaderView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		shaderView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		shaderView.Texture2D.MipLevels = 1;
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
		m_resource = CreateDepthResource(device.GetNative(), width, height, slices, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT);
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
		stream.DepthFormat.Value = ToNative(desc.DepthFormat);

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
