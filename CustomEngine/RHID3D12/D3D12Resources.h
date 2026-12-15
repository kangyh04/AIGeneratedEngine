#pragma once

#include "D3D12Common.h"
#include "..\RHI\Resources.h"

#include <array>

namespace RHI
{
	class D3D12Device;

	class D3D12Buffer final : public Buffer
	{
	public:
		D3D12Buffer(D3D12Device& device, std::span<const std::byte> data, uint32_t stride, const char* name);
		~D3D12Buffer() override;

		uint32_t GetBindlessIndex() const override { return m_bindlessIndex; }

	private:
		D3D12Device& m_device;
		ComPtr<ID3D12Resource> m_resource;
		uint32_t m_bindlessIndex;
	};

	class D3D12PerFrameBuffer final : public PerFrameBuffer
	{
	public:
		D3D12PerFrameBuffer(D3D12Device& device, uint32_t stride, uint32_t count, const char* name);
		~D3D12PerFrameBuffer() override;

		uint32_t Write(std::span<const std::byte> data) override;
		ID3D12Resource& GetResource() const { return *m_resource.Get(); }

	private:
		D3D12Device& m_device;
		uint32_t m_size;	// Of the elements of one frame.

		// One copy of the elements after the other in memory that stays mapped, each with its own view.
		ComPtr<ID3D12Resource> m_resource;
		std::byte* m_mapped = nullptr;
		std::array<uint32_t, c_frameCount> m_bindlessIndices;
	};

	// A default heap buffer with a structured shader view and a structured unordered access view without a counter.
	class D3D12WritableBuffer final : public WritableBuffer
	{
	public:
		D3D12WritableBuffer(D3D12Device& device, uint32_t stride, uint32_t count, std::span<const std::byte> data, const char* name);
		~D3D12WritableBuffer() override;

		uint32_t GetBindlessIndex() const override { return m_bindlessIndex; }
		uint32_t GetWritableIndex() const override { return m_writableIndex; }
		ID3D12Resource& GetResource() const { return *m_resource.Get(); }
		uint32_t GetStride() const { return m_stride; }
		uint32_t GetCount() const { return m_count; }

	private:
		D3D12Device& m_device;
		uint32_t m_stride;
		uint32_t m_count;
		ComPtr<ID3D12Resource> m_resource;
		uint32_t m_bindlessIndex;
		uint32_t m_writableIndex;
	};

	// A readback heap buffer with a copy for each frame in progress, one after the other.
	class D3D12ReadbackBuffer final : public ReadbackBuffer
	{
	public:
		D3D12ReadbackBuffer(D3D12Device& device, uint32_t size, const char* name);
		~D3D12ReadbackBuffer() override;

		std::optional<std::vector<std::byte>> Read() const override;
		ID3D12Resource& GetResource() const { return *m_resource.Get(); }
		uint32_t GetSize() const { return m_size; }
		// Gives the copy of the frame being recorded to that frame and returns where it starts.
		uint64_t TakeFrameCopy();

	private:
		// The bytes of a copy that the GPU finished, or nothing once the device is lost.
		std::optional<std::vector<std::byte>> ReadCopy(uint32_t copy) const;

		D3D12Device& m_device;
		uint32_t m_size;
		ComPtr<ID3D12Resource> m_resource;
		std::array<uint64_t, c_frameCount> m_copyFrames = {};	// The number of the frame that copied into each copy, 0 for none.
		// The latest copy that a frame being recorded took the place of, and the number of its frame, 0 for none.
		std::vector<std::byte> m_kept;
		uint64_t m_keptFrame = 0;
	};

	class D3D12SampledTexture final : public SampledTexture
	{
	public:
		// Checks the format and the size of the texels; the device checks the rest of the arguments. The dimension is that of the view
		// that shaders read.
		D3D12SampledTexture(D3D12Device& device, uint32_t width, uint32_t height, uint32_t arraySize, uint32_t mipCount, Format format,
			D3D12_SRV_DIMENSION dimension, std::span<const std::byte> texels, const char* name);
		~D3D12SampledTexture() override;

		uint32_t GetBindlessIndex() const override { return m_bindlessIndex; }
		ID3D12Resource& GetResource() const { return *m_resource.Get(); }

	private:
		D3D12Device& m_device;
		ComPtr<ID3D12Resource> m_resource;
		uint32_t m_bindlessIndex;
	};

	// A texture and its render target view.
	class D3D12Texture final : public Texture
	{
	public:
		// An image of a swap chain, which releases it at once, as ResizeBuffers needs. The owner of the view keeps the descriptor heap.
		D3D12Texture(ComPtr<ID3D12Resource> resource, D3D12_CPU_DESCRIPTOR_HANDLE view);
		// A render texture. Checks the arguments.
		D3D12Texture(D3D12Device& device, uint32_t width, uint32_t height, Format format, uint32_t sampleCount, const Color& clearColor,
			const char* name);
		~D3D12Texture() override;

		uint32_t GetBindlessIndex() const override;
		ID3D12Resource& GetResource() const { return *m_resource.Get(); }
		D3D12_CPU_DESCRIPTOR_HANDLE GetView() const { return m_view; }
		bool IsRenderTexture() const { return m_device != nullptr; }

	private:
		D3D12Device* m_device = nullptr;	// Of a render texture, with the two members below it.
		uint32_t m_bindlessIndex = 0;
		// Not kept for the GPU, which never reads it: recording a command copies the view.
		ComPtr<ID3D12DescriptorHeap> m_viewHeap;
		ComPtr<ID3D12Resource> m_resource;
		D3D12_CPU_DESCRIPTOR_HANDLE m_view;
	};

	// A typeless resource, so that depth views write D32_FLOAT and the shader view reads R32_FLOAT, with a depth view that writes and
	// one that only reads.
	class D3D12DepthBuffer final : public DepthBuffer
	{
	public:
		// Checks the format and the sample count.
		D3D12DepthBuffer(D3D12Device& device, uint32_t width, uint32_t height, Format format, uint32_t sampleCount, const char* name);
		~D3D12DepthBuffer() override;

		uint32_t GetBindlessIndex() const override { return m_bindlessIndex; }
		ID3D12Resource& GetResource() const { return *m_resource.Get(); }
		D3D12_CPU_DESCRIPTOR_HANDLE GetView() const;
		D3D12_CPU_DESCRIPTOR_HANDLE GetReadOnlyView() const;

	private:
		D3D12Device& m_device;
		ComPtr<ID3D12Resource> m_resource;
		uint32_t m_bindlessIndex;

		// Not kept for the GPU, which never reads it: recording a command copies the view.
		ComPtr<ID3D12DescriptorHeap> m_viewHeap;
		UINT m_viewIncrement;
	};

	// A typeless resource, so that depth views write D32_FLOAT and the shader view reads R32_FLOAT, with a depth view per slice.
	class D3D12DepthTexture final : public DepthTexture
	{
	public:
		// Checks the format; the device checks the rest of the arguments.
		D3D12DepthTexture(D3D12Device& device, uint32_t width, uint32_t height, uint32_t slices, Format format, const char* name);
		~D3D12DepthTexture() override;

		uint32_t GetBindlessIndex() const override { return m_bindlessIndex; }
		ID3D12Resource& GetResource() const { return *m_resource.Get(); }
		uint32_t GetSliceCount() const { return m_slices; }
		D3D12_CPU_DESCRIPTOR_HANDLE GetView(uint32_t slice) const;

	private:
		D3D12Device& m_device;
		uint32_t m_slices;
		ComPtr<ID3D12Resource> m_resource;
		uint32_t m_bindlessIndex;

		// Not kept for the GPU, which never reads it: recording a command copies the view.
		ComPtr<ID3D12DescriptorHeap> m_viewHeap;
		UINT m_viewIncrement;
	};

	class D3D12GraphicsPipeline final : public GraphicsPipeline
	{
	public:
		D3D12GraphicsPipeline(D3D12Device& device, const GraphicsPipelineDesc& desc, const char* name);
		~D3D12GraphicsPipeline() override;

		ID3D12PipelineState& GetNative() const { return *m_pipeline.Get(); }

	private:
		D3D12Device& m_device;
		ComPtr<ID3D12PipelineState> m_pipeline;
	};

	class D3D12ComputePipeline final : public ComputePipeline
	{
	public:
		D3D12ComputePipeline(D3D12Device& device, std::span<const std::byte> computeShader, const char* name);
		~D3D12ComputePipeline() override;

		ID3D12PipelineState& GetNative() const { return *m_pipeline.Get(); }

	private:
		D3D12Device& m_device;
		ComPtr<ID3D12PipelineState> m_pipeline;
	};

	DXGI_FORMAT ToNative(Format format);

	// Descriptors for render target or depth views, which only the CPU reads.
	ComPtr<ID3D12DescriptorHeap> CreateViewHeap(ID3D12Device10& device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t count);
}
