#pragma once

#include "Resources.h"

namespace RHI
{
	// Records the GPU work of one frame, between Device::BeginFrame and Device::SubmitFrame. Owned by the device.
	// No state is inherited from the previous frame.
	class CommandList : NonCopyable
	{
	public:
		// Throws between BeginRendering and EndRendering. Changes every slice of a depth texture.
		virtual void TextureBarrier(Texture& texture, TextureState before, TextureState after) = 0;
		virtual void TextureBarrier(DepthBuffer& depthBuffer, TextureState before, TextureState after) = 0;
		virtual void TextureBarrier(DepthTexture& texture, TextureState before, TextureState after) = 0;
		// Throws between BeginRendering and EndRendering.
		virtual void BufferBarrier(WritableBuffer& buffer, BufferState before, BufferState after) = 0;

		// Each BeginRendering throws between BeginRendering and EndRendering. The draws until EndRendering use pipelines with the formats
		// and the sample count of the targets.
		// Clears both, the depth buffer in TextureState::DepthWrite to c_clearDepth, and makes them the targets of the draws until
		// EndRendering.
		virtual void BeginRendering(Texture& renderTarget, const Color& clearColor, DepthBuffer& depthBuffer) = 0;
		// Keeps what both hold and makes them the targets of the draws until EndRendering. The depth buffer is in
		// TextureState::DepthRead: the draws use pipelines with DepthMode::TestOnly or Off, and pixel shaders can read it.
		virtual void BeginRendering(Texture& renderTarget, DepthBuffer& depthBuffer) = 0;
		// Keeps what the render target holds and makes it the only target of the draws until EndRendering, which use pipelines without
		// a depth format.
		virtual void BeginRendering(Texture& renderTarget) = 0;
		// Clears one slice of a depth texture in TextureState::DepthWrite to c_clearDepth and makes it the only target of the draws
		// until EndRendering, which use pipelines without a render target.
		virtual void BeginRendering(DepthTexture& depthTexture, uint32_t slice) = 0;
		// Throws without a BeginRendering before it.
		virtual void EndRendering() = 0;

		virtual void SetViewport(const Viewport& viewport) = 0;
		virtual void SetScissorRect(const ScissorRect& rect) = 0;
		virtual void SetPipeline(const GraphicsPipeline& pipeline) = 0;

		// Values that the task, mesh and pixel shaders of the following draws read.
		// The size is a multiple of 4 and at most c_maxDrawConstantsSize.
		virtual void SetDrawConstants(std::span<const std::byte> data) = 0;

		// Draws by launching task shader groups, or mesh shader groups if the pipeline has no task shader.
		// The count is at most c_maxMeshGroupCount.
		virtual void DispatchMesh(uint32_t groupCount) = 0;
		// DispatchMesh with the group counts of one element of a buffer of DispatchMeshArguments, which is in
		// BufferState::IndirectArgument. Shaders read the place of their group along the three dimensions from SV_GroupID.
		// shortcut: one draw for each call; read several elements with one call, each with a number that the shaders see, when the calls
		// take too much of the time to record a frame.
		virtual void DispatchMeshIndirect(WritableBuffer& arguments, uint32_t index) = 0;

		// Switching between draws and dispatches loses the pipeline and the constants of the other kind: set them again before the
		// first draw after a dispatch and the first dispatch after a draw.
		virtual void SetPipeline(const ComputePipeline& pipeline) = 0;
		// Values that the compute shader of the following dispatches reads, with the size limits of SetDrawConstants.
		virtual void SetComputeConstants(std::span<const std::byte> data) = 0;
		// Launches groups of the compute shader, at most c_maxComputeGroupCount in each dimension. Throws between BeginRendering and
		// EndRendering.
		virtual void Dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) = 0;

		// Copies the first bytes of the buffer, which is in BufferState::CopySource, into the copy of this frame in the readback buffer,
		// as many as the readback buffer has and at most stride * count. Call at most once per readback buffer and frame. Throws between
		// BeginRendering and EndRendering and for a second copy into the readback buffer in the frame.
		virtual void CopyToReadback(const WritableBuffer& source, ReadbackBuffer& destination) = 0;

		// Named, nestable section shown by PIX and RenderDoc. Names are UTF-8.
		virtual void BeginEvent(const char* name) = 0;
		virtual void EndEvent() = 0;

	protected:
		~CommandList() = default;
	};
}
