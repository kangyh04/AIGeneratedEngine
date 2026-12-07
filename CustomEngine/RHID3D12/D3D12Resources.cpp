#include "D3D12Resources.h"

#include "D3D12Device.h"

#include <cstring>

namespace RHI
{
	namespace
	{
		void RequireStride(uint32_t stride)
		{
			Require(stride > 0 && stride % sizeof(uint32_t) == 0 && stride <= c_maxBufferStride,
				"The stride of a buffer must be a multiple of 4 and at most c_maxBufferStride.");
		}

		ComPtr<ID3D12Resource> CreateDepthResource(ID3D12Device10& device, uint32_t width, uint32_t height, Format format)
		{
			D3D12_HEAP_PROPERTIES heap = {};
			heap.Type = D3D12_HEAP_TYPE_DEFAULT;

			D3D12_RESOURCE_DESC1 desc = {};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
			desc.Width = width;
			desc.Height = height;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.Format = ToNative(format);
			desc.SampleDesc.Count = 1;
			desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

			D3D12_CLEAR_VALUE clearValue = {};
			clearValue.Format = desc.Format;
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
	}

	DXGI_FORMAT ToNative(Format format)
	{
		switch (format)
		{
		case Format::B8G8R8A8Unorm:	return DXGI_FORMAT_B8G8R8A8_UNORM;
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

		m_resource = device.CreateBufferResource(D3D12_HEAP_TYPE_DEFAULT, data.size(), name);
		m_bindlessIndex = device.CreateStructuredView(*m_resource.Get(), 0, static_cast<uint32_t>(data.size() / stride), stride);

		// Last, because an exception after it would release the resource while the GPU writes to it.
		device.Upload(*m_resource.Get(), data);
	}

	D3D12Buffer::~D3D12Buffer()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
		m_device.ReleaseAfterGpu(m_bindlessIndex);
	}

	D3D12PerFrameBuffer::D3D12PerFrameBuffer(D3D12Device& device, uint32_t size, const char* name) :
		m_device(device),
		m_size(size)
	{
		RequireStride(size);

		m_resource = device.CreateBufferResource(D3D12_HEAP_TYPE_UPLOAD, uint64_t{ size } * c_frameCount, name);
		const D3D12_RANGE noRead = {};
		ThrowIfFailed(m_resource->Map(0, &noRead, reinterpret_cast<void**>(&m_mapped)));
		for (uint32_t frame = 0; frame < c_frameCount; frame++)
		{
			m_bindlessIndices[frame] = device.CreateStructuredView(*m_resource.Get(), frame, 1, size);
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
		Require(data.size() == m_size, "The data must have the size passed when the buffer was created.");
		const uint32_t frame = m_device.GetFrameIndex();
		std::memcpy(m_mapped + size_t{ frame } * m_size, data.data(), data.size());
		return m_bindlessIndices[frame];
	}

	D3D12Texture::D3D12Texture(ComPtr<ID3D12Resource> resource, D3D12_CPU_DESCRIPTOR_HANDLE view) :
		m_resource(std::move(resource)),
		m_view(view)
	{
	}

	D3D12DepthBuffer::D3D12DepthBuffer(D3D12Device& device, uint32_t width, uint32_t height, Format format, const char* name) :
		D3D12Texture(CreateDepthResource(device.GetNative(), width, height, format), {}),
		m_device(device),
		m_viewHeap(CreateViewHeap(device.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1))
	{
		SetName(*m_resource.Get(), name);
		m_view = m_viewHeap->GetCPUDescriptorHandleForHeapStart();
		device.GetNative().CreateDepthStencilView(m_resource.Get(), nullptr, m_view);
	}

	D3D12DepthBuffer::~D3D12DepthBuffer()
	{
		m_device.ReleaseAfterGpu(std::move(m_resource));
	}

	D3D12GraphicsPipeline::D3D12GraphicsPipeline(D3D12Device& device, const GraphicsPipelineDesc& desc, const char* name) :
		m_device(device)
	{
		MeshPipelineStream stream;
		stream.RootSignature.Value = &device.GetRootSignature();
		stream.TaskShader.Value = ToNative(desc.TaskShader);
		stream.MeshShader.Value = ToNative(desc.MeshShader);
		stream.PixelShader.Value = ToNative(desc.PixelShader);
		stream.Rasterizer.Value.FillMode = D3D12_FILL_MODE_SOLID;
		stream.Rasterizer.Value.CullMode = D3D12_CULL_MODE_BACK;
		stream.Rasterizer.Value.FrontCounterClockwise = FALSE;
		stream.Rasterizer.Value.DepthClipEnable = TRUE;
		stream.Blend.Value.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		stream.DepthStencil.Value.DepthEnable = TRUE;
		stream.DepthStencil.Value.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
		stream.DepthStencil.Value.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
		stream.RenderTargetFormats.Value.NumRenderTargets = 1;
		stream.RenderTargetFormats.Value.RTFormats[0] = ToNative(desc.RenderTargetFormat);
		stream.DepthFormat.Value = ToNative(desc.DepthFormat);

		const D3D12_PIPELINE_STATE_STREAM_DESC streamDesc = { sizeof(stream), &stream };
		ThrowIfFailed(device.GetNative().CreatePipelineState(&streamDesc, IID_PPV_ARGS(&m_pipeline)));
		SetName(*m_pipeline.Get(), name);
	}

	D3D12GraphicsPipeline::~D3D12GraphicsPipeline()
	{
		m_device.ReleaseAfterGpu(std::move(m_pipeline));
	}
}
