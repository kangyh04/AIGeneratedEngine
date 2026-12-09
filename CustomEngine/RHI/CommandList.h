#pragma once

#include "Resources.h"

namespace RHI
{
	// Records the GPU work of one frame, between Device::BeginFrame and Device::SubmitFrame. Owned by the device.
	// No state is inherited from the previous frame.
	class CommandList : NonCopyable
	{
	public:
		// Not allowed between BeginRendering and EndRendering. Changes every slice of a depth texture.
		virtual void TextureBarrier(Texture& texture, TextureState before, TextureState after) = 0;
		virtual void TextureBarrier(DepthTexture& texture, TextureState before, TextureState after) = 0;

		// Clears both textures, the depth buffer to c_clearDepth, and makes them the targets of the draws until EndRendering.
		virtual void BeginRendering(Texture& renderTarget, const Color& clearColor, Texture& depthBuffer) = 0;
		// Clears one slice of a depth texture in TextureState::DepthWrite to c_clearDepth and makes it the only target of the draws
		// until EndRendering, which use pipelines without a render target.
		virtual void BeginRendering(DepthTexture& depthTexture, uint32_t slice) = 0;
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

		// Named, nestable section shown by PIX and RenderDoc. Names are UTF-8.
		virtual void BeginEvent(const char* name) = 0;
		virtual void EndEvent() = 0;

	protected:
		~CommandList() = default;
	};
}
