#pragma once

#include "Types.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace RHI
{
	// Base of the GPU objects that Device creates and the caller owns through unique_ptr.
	// An object can be destroyed at any time, even while the GPU or the frame being recorded uses it: the backend keeps the
	// native object and its bindless index until the GPU finished that frame.
	// The device must outlive every object it created.
	class Resource : NonCopyable
	{
	public:
		virtual ~Resource() = default;
	};

	// Data that shaders read as StructuredBuffer<T>, set once at creation.
	class Buffer : public Resource
	{
	public:
		// Index for ResourceDescriptorHeap in shaders, fixed for the lifetime of the buffer.
		virtual uint32_t GetBindlessIndex() const = 0;
	};

	// The elements of a StructuredBuffer<T> that the CPU sets every frame, as many as Device::CreatePerFrameBuffer was given.
	// Holds a copy for each frame in progress, so writing never touches data the GPU still reads.
	class PerFrameBuffer : public Resource
	{
	public:
		// Sets the contents for the frame being recorded and returns their index for ResourceDescriptorHeap, valid in that frame.
		// The data is all the elements, stride * count bytes as passed at creation. Call at most once per frame: a second call would
		// also change earlier draws.
		virtual uint32_t Write(std::span<const std::byte> data) = 0;
	};

	// Elements that compute shaders write and any shader reads, set at creation (Device::CreateWritableBuffer). Compute shaders, and
	// task shaders in BufferState::DrawReadWrite, write it as RWStructuredBuffer<T> through the writable index, and compute, task, mesh
	// and pixel shaders read it as StructuredBuffer<T> through the bindless index. Draws also read their group counts from it
	// (CommandList::DispatchMeshIndirect). Shaders do not use the hidden counter (IncrementCounter, DecrementCounter, Append,
	// Consume). Uses within a frame are separated by barriers (CommandList::BufferBarrier).
	class WritableBuffer : public Resource
	{
	public:
		// Indices for ResourceDescriptorHeap in shaders, fixed for the lifetime of the buffer.
		virtual uint32_t GetBindlessIndex() const = 0;
		virtual uint32_t GetWritableIndex() const = 0;
	};

	// Bytes that the CPU reads some frames after the GPU copied them (CommandList::CopyToReadback), without waiting for the GPU. Holds a
	// copy for each frame in progress, so the GPU never writes the copy that the CPU reads.
	class ReadbackBuffer : public Resource
	{
	public:
		// The bytes of the copy of the latest frame that the GPU finished and that copied into the buffer, as many as passed at
		// creation, or nothing before the GPU finished such a frame or once the device is lost.
		virtual std::optional<std::vector<std::byte>> Read() const = 0;
	};

	// What draws render color into: an image of a swap chain, in the states Undefined, RenderTarget and Present, or a render texture
	// (Device::CreateRenderTexture), which shaders then read, in Undefined, RenderTarget, PixelShaderRead and ShaderRead.
	class Texture : public Resource
	{
	public:
		// Index for ResourceDescriptorHeap in shaders, read only in TextureState::PixelShaderRead and ShaderRead, fixed for the
		// lifetime of the texture. Throws std::invalid_argument for an image of a swap chain, which shaders do not read.
		virtual uint32_t GetBindlessIndex() const = 0;
	};

	// The depth of what draws render into a Texture, D32Float, with as many samples. Draws test and write it in
	// TextureState::DepthWrite, or test it while pixel shaders read it in TextureState::DepthRead: as Texture2D<float>, or as
	// Texture2DMS<float> with c_multisampleCount samples. Its states are Undefined, DepthWrite and DepthRead.
	class DepthBuffer : public Resource
	{
	public:
		// Index for ResourceDescriptorHeap in shaders, read only in TextureState::DepthRead, fixed for the lifetime of the buffer.
		virtual uint32_t GetBindlessIndex() const = 0;
	};

	// A 2D image without mipmaps that shaders read as Texture2D<float4>, 2D images of the same size with mipmaps that they read as
	// Texture2DArray<float4>, or a cube with mipmaps that they read as TextureCube<float4>, set once at creation
	// (Device::CreateTexture, Device::CreateTextureArray, Device::CreateCubeTexture). Sampling a texture of an Srgb format decodes
	// red, green and blue to linear before filtering.
	class SampledTexture : public Resource
	{
	public:
		// Index for ResourceDescriptorHeap in shaders, fixed for the lifetime of the texture.
		virtual uint32_t GetBindlessIndex() const = 0;
	};

	// Depth in array slices of the same size, D32Float, that draws write one slice at a time (CommandList::BeginRendering) and pixel
	// shaders read as Texture2DArray<float>, usually with c_depthCompareSampler. Its states are Undefined, DepthWrite and
	// PixelShaderRead.
	class DepthTexture : public Resource
	{
	public:
		// Index for ResourceDescriptorHeap in shaders, of all the slices, fixed for the lifetime of the texture.
		virtual uint32_t GetBindlessIndex() const = 0;
	};

	enum class BlendMode
	{
		None,
		// The pixel shader outputs color already multiplied by alpha: result = source + destination * (1 - source alpha).
		PremultipliedAlpha,
	};

	enum class DepthMode
	{
		TestAndWrite,
		TestOnly,
		Off,
	};

	enum class CullMode
	{
		Back,
		None,
	};

	// Added to the depth of every pixel of a triangle before the depth test and write, all 0 for none. The bias is Constant times
	// the smallest step of depth near the triangle (for D32Float, 2 to the power of the exponent of the largest depth of the
	// triangle minus 23) plus SlopeScaled times the larger of the changes of depth from one pixel to the next in x and in y, then
	// limited to at most Clamp if Clamp is positive or at least Clamp if it is negative.
	struct DepthBias
	{
		int32_t Constant;
		float SlopeScaled;
		float Clamp;
	};

	struct GraphicsPipelineDesc
	{
		// DXIL for the Direct3D 12 backend, SPIR-V with entry points named "main" for the Vulkan backend.
		std::span<const std::byte> TaskShader;	// Amplification shader in HLSL. Empty if the mesh shader runs on its own.
		std::span<const std::byte> MeshShader;
		std::span<const std::byte> PixelShader;	// Empty for drawing only depth; without a render target it outputs no color.
		std::optional<Format> RenderTargetFormat;	// None for drawing without a render target, as into a DepthTexture.
		std::optional<Format> DepthFormat;	// None for drawing without a depth buffer, only with DepthMode::Off.
		BlendMode Blend;
		DepthMode Depth;	// The depth test is "less".
		CullMode Cull;
		DepthBias Bias;
		// Of the render target and the depth buffer, 1 or c_multisampleCount. The pixel shader runs once for each pixel that a triangle
		// covers a sample of, or for each covered sample if it reads an input declared `sample` (the device feature sampleRateShading of
		// Vulkan).
		uint32_t SampleCount = 1;
	};

	// Shaders with the state of the description and what every draw uses: the mesh shader outputs triangles, solid fill,
	// clockwise triangles are front faces.
	class GraphicsPipeline : public Resource
	{
	};

	// A compute shader (Device::CreateComputePipeline).
	class ComputePipeline : public Resource
	{
	};
}
