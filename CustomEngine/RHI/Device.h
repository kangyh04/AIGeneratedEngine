#pragma once

#include "CommandList.h"
#include "SwapChain.h"

#include <memory>
#if defined(_DEBUG)
#include <string>
#include <vector>
#endif

// HWND of windows.h.
struct HWND__;

namespace RHI
{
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
		virtual std::unique_ptr<SwapChain> CreateSwapChain(HWND__* window, uint32_t width, uint32_t height, Format format) = 0;
		virtual std::unique_ptr<Texture> CreateDepthBuffer(uint32_t width, uint32_t height, Format format, const char* name) = 0;
		virtual std::unique_ptr<GraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc, const char* name) = 0;

		// The data is copied before the call returns. Frames submitted after the call can read the buffer without a barrier.
		// The stride is sizeof(T) of the StructuredBuffer<T> in shaders, a multiple of 4 and at most c_maxBufferStride.
		virtual std::unique_ptr<Buffer> CreateBuffer(std::span<const std::byte> data, uint32_t stride, const char* name) = 0;

		// Shaders read it as StructuredBuffer<T> with `count` elements, at least 1. The stride is sizeof(T) with the limits of
		// CreateBuffer, and stride * count is at most c_maxPerFrameBufferSize.
		virtual std::unique_ptr<PerFrameBuffer> CreatePerFrameBuffer(uint32_t stride, uint32_t count, const char* name) = 0;

		// The pixels are R8G8B8A8Unorm, rows from the top without padding, so 4 * width * height bytes; width and height are at
		// most c_maxTextureSize. They are copied before the call returns, and frames submitted after it read the texture without
		// a barrier.
		virtual std::unique_ptr<SampledTexture> CreateTexture(uint32_t width, uint32_t height, std::span<const std::byte> pixels,
			const char* name) = 0;

		// Waits until fewer than c_frameCount frames are in progress and starts recording the next one.
		virtual CommandList& BeginFrame() = 0;
		virtual void SubmitFrame() = 0;

		// Waits until the GPU finished every submitted frame and releases the objects kept for them.
		virtual void WaitForGpu() = 0;

		// True once the GPU was removed or reset. The app then destroys every object and the device and creates new ones.
		virtual bool IsLost() const = 0;

		// True if the system's default GPU is no longer the one it was when the device was created.
		virtual bool HasDefaultGpuChanged() const = 0;

#if defined(_DEBUG)
		// Every message of the validation layer so far, formatted as "SEVERITY #ID: description".
		virtual std::vector<std::string> GetValidationMessages() const = 0;
#endif
	};
}
