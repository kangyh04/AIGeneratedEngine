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

	// Largest size of the elements of a PerFrameBuffer, in bytes: the largest power of two whose c_frameCount copies fit in one
	// resource of the 128 MiB that Direct3D 12 guarantees (D3D12_REQ_RESOURCE_SIZE_IN_MEGABYTES_EXPRESSION_A_TERM), below the
	// 2^27 bytes of one storage buffer view that Vulkan 1.3 guarantees (maxStorageBufferRange).
	constexpr uint32_t c_maxPerFrameBufferSize = 1u << 25;

	// Largest group count per dimension that both APIs accept.
	constexpr uint32_t c_maxMeshGroupCount = 65535;
	// Of a dispatch: D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION, and maxComputeWorkGroupCount that Vulkan 1.3 guarantees.
	constexpr uint32_t c_maxComputeGroupCount = 65535;

	// Largest size of a WritableBuffer in bytes: one storage buffer view that Vulkan 1.3 guarantees (maxStorageBufferRange), which is
	// also the 128 MiB of one resource that Direct3D 12 guarantees.
	constexpr uint32_t c_maxWritableBufferSize = 1u << 27;

	// Not a parameter of BeginRendering: Direct3D 12 wants the clear value when the depth buffer is created.
	constexpr float c_clearDepth = 1.0f;

	// Largest width and height of a texture that both APIs accept: Vulkan 1.3 guarantees maxImageDimension2D 4096, Direct3D 12 16384.
	constexpr uint32_t c_maxTextureSize = 4096;

	// Most array slices of a texture that both APIs accept: Vulkan 1.3 guarantees maxImageArrayLayers 256, Direct3D 12 2048.
	constexpr uint32_t c_maxTextureSlices = 256;

	// Indices for SamplerDescriptorHeap in shaders. Every sampler clamps texture coordinates to the edge. The point sampler reads the
	// nearest texel of the nearest mip, the linear sampler blends the texels around the point within each of the two nearest mips
	// and then the two mips. The depth compare sampler is a SamplerComparisonState for a DepthTexture: for each of the 2 x 2 texels
	// around the point in mip 0, 1 where the reference value is less than or equal to the texel and 0 elsewhere, blended like the
	// linear sampler blends texels.
	constexpr uint32_t c_pointClampSampler = 0;
	constexpr uint32_t c_linearClampSampler = 1;
	constexpr uint32_t c_depthCompareSampler = 2;

	// Shaders read and write linear values in every format. The Srgb formats store red, green and blue with the sRGB transfer
	// function (IEC 61966-2-1) and alpha as it is. The Float formats store 16-bit floats (IEEE 754 binary16); sampling one without
	// blue and alpha reads them as 0 and 1. Sampling R8Unorm, which has only red, reads green and blue as 0 and alpha as 1.
	enum class Format
	{
		B8G8R8A8Unorm,
		B8G8R8A8Srgb,
		R8G8B8A8Unorm,
		R8G8B8A8Srgb,
		R8Unorm,
		R16G16B16A16Float,
		R16G16Float,
		D32Float,
	};

	// A cube texture has these faces in this order: +x, -x, +y, -y, +z, -z.
	constexpr uint32_t c_cubeFaces = 6;

	// What the GPU uses a texture for. The caller names the state before and after in every barrier.
	enum class TextureState
	{
		// Only as the state before: the contents are lost, but earlier GPU work on the texture still finishes first.
		// New depth buffers, depth textures and acquired swap chain images are in this state.
		Undefined,
		RenderTarget,
		DepthWrite,
		Present,
		// Read by pixel shaders. Only for a DepthTexture.
		PixelShaderRead,
		// Tested by draws that do not write it while pixel shaders read it. Only for a DepthBuffer.
		DepthRead,
	};

	// What the GPU uses a WritableBuffer for. The caller names the state before and after in every barrier. Every frame starts with
	// what earlier frames wrote visible, so the first use of a buffer in a frame needs no barrier.
	enum class BufferState
	{
		// Read and written by compute shaders through the writable index. A barrier from this state to itself makes the writes of
		// earlier dispatches visible to later ones.
		ComputeReadWrite,
		// Read by compute, task, mesh and pixel shaders through the bindless index.
		ShaderRead,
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
