#pragma once

#include "CommandList.h"
#include "SwapChain.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// HWND of windows.h.
struct HWND__;

namespace RHI
{
	// Receives each message of the validation layer of debug builds when it is produced, formatted as GetValidationMessages
	// formats it. It can be called on any thread, also on threads of the validation layer, and from several at the same time.
	// It must not call the device.
	using ValidationMessageFunction = void (*)(std::string_view message) noexcept;

	// What Device::ReadTexture reads: rows from the top without padding, each width texels of the texture's bytes per texel.
	struct TexturePixels
	{
		uint32_t width;
		uint32_t height;
		std::vector<std::byte> rows;
	};

	// A GPU and its graphics queue, used from one thread. Each backend project has its own function that creates a device.
	// A failed call throws std::runtime_error with the error code and the call site. Losing the device is not an error: IsLost
	// turns true, frames stop having an effect and waits return. The Create functions have no object to return then and throw.
	// Arguments outside the limits in these headers throw std::invalid_argument.
	class Device : NonCopyable
	{
	public:
		// Waits for the GPU and releases every object still kept for it, without throwing.
		virtual ~Device() = default;

		// Sizes are in pixels and at least 1. Names are UTF-8 and appear in validation messages and GPU captures.
		// The format of a swap chain is that of its images as render targets. The display takes their values as sRGB, so with
		// B8G8R8A8Srgb shaders write linear color.
		virtual std::unique_ptr<SwapChain> CreateSwapChain(HWND__* window, uint32_t width, uint32_t height, Format format) = 0;
		// The format is D32Float, the sample count 1 or c_multisampleCount.
		virtual std::unique_ptr<DepthBuffer> CreateDepthBuffer(uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
			const char* name) = 0;
		// A Texture that draws render into and pixel and compute shaders then read, linear also from an Srgb format: as
		// Texture2D<float4> with a sample count of 1, as Texture2DMS<float4> with c_multisampleCount. The format is B8G8R8A8Srgb,
		// B8G8R8A8Unorm, R8G8B8A8Srgb or R8G8B8A8Unorm, or R16G16B16A16Float for values beyond 0 to 1. BeginRendering clears it to
		// the clear color: Direct3D 12 clears to another one more slowly, and its debug layer warns about it.
		virtual std::unique_ptr<Texture> CreateRenderTexture(uint32_t width, uint32_t height, Format format, uint32_t sampleCount,
			const Color& clearColor, const char* name) = 0;
		// A DepthTexture of `slices` slices, from 1 to c_maxTextureSlices, each width x height texels with the limits of CreateTexture.
		// The format is D32Float.
		virtual std::unique_ptr<DepthTexture> CreateDepthTexture(uint32_t width, uint32_t height, uint32_t slices, Format format,
			const char* name) = 0;
		// A pipeline with a render target needs a pixel shader, one that tests depth a depth format.
		virtual std::unique_ptr<GraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc, const char* name) = 0;
		// DXIL for the Direct3D 12 backend, SPIR-V with the entry point named "main" for the Vulkan backend. Groups have at most 128
		// threads and 16 KiB of groupshared memory, what Vulkan 1.3 guarantees.
		virtual std::unique_ptr<ComputePipeline> CreateComputePipeline(std::span<const std::byte> computeShader, const char* name) = 0;

		// The data is copied before the call returns. Frames submitted after the call can read the buffer without a barrier.
		// The stride is sizeof(T) of the StructuredBuffer<T> in shaders, a multiple of 4 and at most c_maxBufferStride.
		virtual std::unique_ptr<Buffer> CreateBuffer(std::span<const std::byte> data, uint32_t stride, const char* name) = 0;

		// Shaders read it as StructuredBuffer<T> with `count` elements, at least 1. The stride is sizeof(T) with the limits of
		// CreateBuffer, and stride * count is at most c_maxPerFrameBufferSize.
		virtual std::unique_ptr<PerFrameBuffer> CreatePerFrameBuffer(uint32_t stride, uint32_t count, const char* name) = 0;

		// `count` elements, at least 1, of `stride` bytes with the limits of CreateBuffer, stride * count at most
		// c_maxWritableBufferSize. They start as the data, stride * count bytes, or as zeros if the data is empty, copied like the
		// data of CreateBuffer.
		virtual std::unique_ptr<WritableBuffer> CreateWritableBuffer(uint32_t stride, uint32_t count, std::span<const std::byte> data,
			const char* name) = 0;

		// `size` bytes, from 1 to c_maxPerFrameBufferSize, which CommandList::CopyToReadback fills.
		virtual std::unique_ptr<ReadbackBuffer> CreateReadbackBuffer(uint32_t size, const char* name) = 0;

		// The format is R8G8B8A8Srgb for colors or R8G8B8A8Unorm for other data, 4 bytes per texel, R8Unorm (1 byte) for one channel
		// of data, or R16G16B16A16Float (8 bytes) or R16G16Float (4 bytes) for values beyond 0 to 1, or compressed: BC7Srgb for
		// colors, BC7Unorm for other data or BC5Unorm for two channels of data, with width and height a multiple of 4. The pixels are
		// in that format, rows from the top without padding (TextureLayout.h); width and height are at most c_maxTextureSize. They
		// are copied before the call returns, and frames submitted after it read the texture without a barrier.
		virtual std::unique_ptr<SampledTexture> CreateTexture(uint32_t width, uint32_t height, Format format,
			std::span<const std::byte> pixels, const char* name) = 0;

		// A texture that shaders read as Texture2DArray, also with one slice: sliceCount slices from 1 to c_maxTextureSlices, each
		// width x height texels in mip 0 with the limits and formats of CreateTexture and mipCount mips from 1 to the full chain,
		// floor(log2(max(width, height))) + 1, each half the size of the one before, rounded down, and at least 1. The texels go slice
		// after slice, in each slice mip after mip from mip 0 (TextureLayout.h). They are copied like those of CreateTexture.
		virtual std::unique_ptr<SampledTexture> CreateTextureArray(uint32_t width, uint32_t height, uint32_t sliceCount, uint32_t mipCount,
			Format format, std::span<const std::byte> texels, const char* name) = 0;

		// A texture that shaders read as TextureCube, with square faces of `size` texels in mip 0, at most c_maxTextureSize, and
		// mipCount mips from 1 to the full chain, floor(log2(size)) + 1, each half the size of the one before. A direction picks its
		// face and texel as Vulkan's cube map face selection does (rhi-mapping.md). The formats are those of CreateTexture. The
		// texels go face after face in the order of c_cubeFaces, in each face mip after mip from mip 0, each mip rows from the top
		// without padding. They are copied like those of CreateTexture.
		virtual std::unique_ptr<SampledTexture> CreateCubeTexture(uint32_t size, uint32_t mipCount, Format format,
			std::span<const std::byte> texels, const char* name) = 0;

		// Waits until fewer than c_frameCount frames are in progress and starts recording the next one.
		virtual CommandList& BeginFrame() = 0;
		// Throws between BeginRendering and EndRendering without submitting, so that EndRendering and SubmitFrame can follow.
		virtual void SubmitFrame() = 0;

		// The seconds that the GPU took for the commands of a frame, from its first to its last: of the latest frame that BeginFrame
		// found finished, which is c_frameCount frames before the one it began. 0 until there is one. Without the uploads and reads
		// outside of the frame's own commands (the Create functions with data, ReadBuffer, ReadTexture).
		virtual float GetGpuFrameSeconds() const = 0;

		// Waits until the GPU finished every submitted frame and releases the objects kept for them.
		virtual void WaitForGpu() = 0;

		// Copies to the CPU what the work submitted so far leaves in the buffer, stride * count bytes, or in the texture, which that
		// work leaves in TextureState::Present and gets back in it: a swap chain image after SubmitFrame and before Present.
		// Each waits for the GPU, so it costs a stall: outside BeginFrame and SubmitFrame, for the frames that need it. Throws
		// std::invalid_argument while a frame is recorded or for a texture of CreateRenderTexture, and std::runtime_error once the
		// device is lost.
		virtual std::vector<std::byte> ReadBuffer(const WritableBuffer& buffer) = 0;
		virtual TexturePixels ReadTexture(const Texture& texture) = 0;

		// True once the GPU was removed or reset. The app then destroys every object and the device and creates new ones.
		virtual bool IsLost() const = 0;

		// True if the system's default GPU is no longer the one it was when the device was created.
		virtual bool HasDefaultGpuChanged() const = 0;

		// The name of the GPU, UTF-8.
		virtual std::string GetAdapterName() const = 0;

#if defined(_DEBUG)
		// Every message of the validation layer so far, formatted as "SEVERITY #ID: description".
		virtual std::vector<std::string> GetValidationMessages() const = 0;
#endif
	};
}
