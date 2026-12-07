#pragma once

#include <cstdint>

namespace RHI
{
	// Frames the CPU can record before the GPU finished the oldest one.
	constexpr uint32_t c_frameCount = 3;

	// Limits that hold on both APIs, in bytes: the first is what Vulkan 1.3 guarantees for push constants, the second is the
	// largest structure Direct3D 12 can view.
	constexpr uint32_t c_maxDrawConstantsSize = 128;
	constexpr uint32_t c_maxBufferStride = 2048;

	// Largest group count per dimension that both APIs accept.
	constexpr uint32_t c_maxMeshGroupCount = 65535;

	// Not a parameter of BeginRendering: Direct3D 12 wants the clear value when the depth buffer is created.
	constexpr float c_clearDepth = 1.0f;

	enum class Format
	{
		B8G8R8A8Unorm,
		D32Float,
	};

	// What the GPU uses a texture for. The caller names the state before and after in every barrier.
	enum class TextureState
	{
		// Only as the state before: the contents are lost, but earlier GPU work on the texture still finishes first.
		// New depth buffers and acquired swap chain images are in this state.
		Undefined,
		RenderTarget,
		DepthWrite,
		Present,
	};

	struct Color
	{
		float Red;
		float Green;
		float Blue;
		float Alpha;
	};

	// In pixels from the top left corner of the render target. Clip space Y points up and depth covers 0 to 1 on every backend.
	struct Viewport
	{
		float X;
		float Y;
		float Width;
		float Height;
	};

	// In pixels from the top left corner of the render target.
	struct ScissorRect
	{
		uint32_t X;
		uint32_t Y;
		uint32_t Width;
		uint32_t Height;
	};

	class NonCopyable
	{
	public:
		NonCopyable(const NonCopyable&) = delete;
		NonCopyable& operator=(const NonCopyable&) = delete;

	protected:
		NonCopyable() = default;
		~NonCopyable() = default;
	};
}
