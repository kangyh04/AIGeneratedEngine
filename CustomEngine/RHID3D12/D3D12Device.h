#pragma once

#include "BindlessIndexAllocator.h"
#include "D3D12CommandList.h"
#include "..\RHI\Device.h"

#include <array>
#include <optional>
#include <vector>

namespace RHI
{
	class D3D12Device final : public Device
	{
	public:
		explicit D3D12Device(ValidationMessageFunction onValidationMessage);
		~D3D12Device() override;

		std::unique_ptr<SwapChain> CreateSwapChain(HWND window, uint32_t width, uint32_t height, Format format) override;
		std::unique_ptr<DepthBuffer> CreateDepthBuffer(uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
			const char* name) override;
		std::unique_ptr<Texture> CreateRenderTexture(uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
			const Color& clearColor, const char* name) override;
		std::unique_ptr<DepthTexture> CreateDepthTexture(uint32_t width, uint32_t height, uint32_t slices, Format format,
			const char* name) override;
		std::unique_ptr<GraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc, const char* name) override;
		std::unique_ptr<ComputePipeline> CreateComputePipeline(std::span<const std::byte> computeShader, const char* name) override;
		std::unique_ptr<Buffer> CreateBuffer(std::span<const std::byte> data, uint32_t stride, const char* name) override;
		std::unique_ptr<PerFrameBuffer> CreatePerFrameBuffer(uint32_t stride, uint32_t count, const char* name) override;
		std::unique_ptr<WritableBuffer> CreateWritableBuffer(uint32_t stride, uint32_t count, std::span<const std::byte> data,
			const char* name) override;
		std::unique_ptr<ReadbackBuffer> CreateReadbackBuffer(uint32_t size, const char* name) override;
		std::unique_ptr<SampledTexture> CreateTexture(uint32_t width, uint32_t height, Format format, std::span<const std::byte> pixels,
			const char* name) override;
		std::unique_ptr<SampledTexture> CreateTextureArray(uint32_t width, uint32_t height, uint32_t sliceCount, uint32_t mipCount, Format format,
			std::span<const std::byte> texels, const char* name) override;
		std::unique_ptr<SampledTexture> CreateCubeTexture(uint32_t size, uint32_t mipCount, Format format, std::span<const std::byte> texels,
			const char* name) override;

		CommandList& BeginFrame() override;
		void SubmitFrame() override;
		float GetGpuFrameSeconds() const override { return m_gpuFrameSeconds; }
		void WaitForGpu() override;
		std::vector<std::byte> ReadBuffer(const WritableBuffer& buffer) override;
		TexturePixels ReadTexture(const Texture& texture) override;
		bool IsLost() const override;
		bool HasDefaultGpuChanged() const override;
		std::string GetAdapterName() const override;
#if defined(_DEBUG)
		std::vector<std::string> GetValidationMessages() const override;
#endif

		// The rest is for the objects that this device creates.

		ID3D12Device10& GetNative() const { return *m_device.Get(); }
		IDXGIFactory4& GetFactory() const { return *m_factory.Get(); }
		ID3D12CommandQueue& GetQueue() const { return *m_queue.Get(); }
		ID3D12RootSignature& GetRootSignature() const { return *m_rootSignature.Get(); }

		// Index of the frame being recorded, from 0 to c_frameCount - 1. Throws if no frame is being recorded.
		uint32_t GetFrameIndex() const;
		// Number of the frame being recorded, counting from 1. Throws if no frame is being recorded.
		uint64_t GetFrameNumber() const;
		// The number of the latest frame that the GPU finished, 0 for none: the GPU finishes frames in order. Once the device is lost,
		// every frame submitted counts as finished.
		uint64_t GetFinishedFrameNumber() const;

		// Returns false if the call failed because the device is lost. Throws for every other failure.
		bool Succeeded(HRESULT hr, const std::source_location& location = std::source_location::current());

		ComPtr<ID3D12Resource> CreateBufferResource(D3D12_HEAP_TYPE heapType, uint64_t size, D3D12_RESOURCE_FLAGS flags, const char* name);

		// Copies the data on the GPU. The copy is finished before any frame submitted later starts.
		void Upload(ID3D12Resource& destination, std::span<const std::byte> data);
		// To every subresource of a texture in the layout COMMON, in the order of their indices, from rows without padding.
		void UploadTexture(ID3D12Resource& destination, const D3D12_RESOURCE_DESC1& desc, std::span<const std::byte> texels);

		// Creates a view for StructuredBuffer<T>, or for Texture2D<T>, Texture2DArray<T> or TextureCube<T> with all the mips and slices
		// of the texture, in shaders and returns its bindless index.
		uint32_t CreateStructuredView(ID3D12Resource& resource, uint64_t firstElement, uint32_t elementCount, uint32_t stride);
		uint32_t CreateTextureView(ID3D12Resource& resource, const D3D12_RESOURCE_DESC1& desc, D3D12_SRV_DIMENSION dimension);
		// Any other shader view, with its bindless index.
		uint32_t CreateView(ID3D12Resource& resource, const D3D12_SHADER_RESOURCE_VIEW_DESC& desc);
		// Creates a view for RWStructuredBuffer<T> without a counter over the whole buffer and returns its bindless index.
		uint32_t CreateWritableStructuredView(ID3D12Resource& resource, uint32_t elementCount, uint32_t stride);

		// Keeps the object or the index until the GPU finished every frame that can use it.
		void ReleaseAfterGpu(ComPtr<ID3D12Object> object);
		void ReleaseAfterGpu(uint32_t bindlessIndex);

		// For destructors: returns only when the GPU is done or the device is lost, and never throws.
		void FinishGpuWork() noexcept;

	private:
		struct Frame
		{
			ComPtr<ID3D12CommandAllocator> Allocator;
			uint64_t Submission = 0;
			uint64_t Number = 0;	// Of the frame last submitted with it, 0 for none.
			bool HasTimestamps = false;	// Whether that frame's timestamps are still to be read.
		};

		// What a destroyed object leaves behind: a native object or a bindless index.
		struct Released
		{
			uint64_t Submission;
			ComPtr<ID3D12Object> Object;
			uint32_t BindlessIndex;
		};

		void CreateRootSignature();
		void CreateSamplers();
		void CreateTimestamps();
		// Of the last frame submitted with the current slot, which the GPU must have finished.
		void ReadTimestamps();

		// Fills an upload buffer of the size, records the copy from it to the destination in a list of its own and executes
		// the list.
		template <typename TFill, typename TRecord>
		void CopyFromUploadBuffer(ID3D12Resource& destination, uint64_t size, TFill fill, TRecord record);

		// Records the copy into a readback buffer of the size in a list of its own, executes the list, waits for the GPU and passes
		// the mapped buffer to `read`.
		template <typename TRecord, typename TRead>
		void CopyToReadbackBuffer(uint64_t size, TRecord record, TRead read);

		HRESULT SignalQueue() noexcept;
		HRESULT WaitForSubmission(uint64_t submission) noexcept;
		bool Execute(ID3D12CommandList& list);
		void ReleaseFinished();

#if defined(_DEBUG)
		// Declared first, so it is destroyed after every other member released its objects.
		struct LiveObjectReport
		{
			~LiveObjectReport();
		};
		LiveObjectReport m_liveObjectReport;

		// Passes each message of the debug layer to a function, from construction to destruction.
		class ValidationCallback
		{
		public:
			ValidationCallback(ID3D12Device& device, ValidationMessageFunction function);
			ValidationCallback(const ValidationCallback&) = delete;
			ValidationCallback& operator=(const ValidationCallback&) = delete;
			~ValidationCallback();

		private:
			ComPtr<ID3D12InfoQueue1> m_infoQueue;
			DWORD m_cookie = 0;
		};
#endif

		ComPtr<IDXGIFactory4> m_factory;
		LUID m_defaultAdapterLuid;
		ComPtr<ID3D12Device10> m_device;
#if defined(_DEBUG)
		// Declared right after the device, so it still passes on the messages of every other member's destruction.
		std::optional<ValidationCallback> m_validationCallback;
#endif
		ComPtr<ID3D12CommandQueue> m_queue;
		ComPtr<ID3D12RootSignature> m_rootSignature;

		ComPtr<ID3D12DescriptorHeap> m_bindlessHeap;
		BindlessIndexAllocator m_bindlessIndices;
		ComPtr<ID3D12DescriptorHeap> m_samplerHeap;

		// The fence counts submissions: it reaches a number when the GPU finished everything submitted up to it.
		ComPtr<ID3D12Fence> m_fence;
		uint64_t m_lastSubmission = 0;

		std::array<Frame, c_frameCount> m_frames;
		uint32_t m_frameIndex = 0;
		uint64_t m_frameNumber = 0;	// Of the frame being recorded or the last one.
		std::unique_ptr<D3D12CommandList> m_commandList;
		bool m_recording = false;

		// The start and the end of the frame of each slot, slot after slot in both.
		ComPtr<ID3D12QueryHeap> m_timestampHeap;
		ComPtr<ID3D12Resource> m_timestampReadback;
		uint64_t m_timestampFrequency = 0;	// Ticks per second.
		float m_gpuFrameSeconds = 0.0f;

		std::vector<Released> m_released;

		bool m_lost = false;
	};
}
