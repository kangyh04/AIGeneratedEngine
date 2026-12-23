#pragma once

#include "Resources.h"

namespace RHI
{
	// The images shown in a window. Every frame runs in this order:
	// AcquireNextImage, Device::BeginFrame, recording, Device::SubmitFrame, Present.
	// Unlike a Resource, destruction waits for the GPU, because a window accepts a new swap chain only after the old one is gone.
	// The device must outlive it.
	class SwapChain : NonCopyable
	{
	public:
		virtual ~SwapChain() = default;

		// Returns the image to render the next frame to. It has the size passed at creation or to Resize, starts in
		// TextureState::Undefined and is owned by the swap chain; use it only until Present.
		// Returns null if there is no image: the device is lost, or the window changed and Resize must be called.
		virtual Texture* AcquireNextImage() = 0;

		// Shows the acquired image, which the submitted frame left in TextureState::Present, stretched to the client area.
		// With vsync it waits for the display refresh. Without, it is shown at once, which can tear if the display system allows that.
		virtual void Present(bool vsync) = 0;

		// Waits for the GPU and recreates the images, even if the size is the same. Not allowed while an image is acquired.
		virtual void Resize(uint32_t width, uint32_t height) = 0;
	};
}
