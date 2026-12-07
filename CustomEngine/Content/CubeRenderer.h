#pragma once

#include "Math\Matrix4x4.h"
#include "RHI\Device.h"
#include "Scene\World.h"

namespace CustomEngine
{
	// Draws the cube, which consists of one meshlet, for every MeshRenderer of the active game objects of a world, as the camera
	// of the first active game object with a CameraComponent sees them. Without such a camera it only clears the render target.
	class CubeRenderer
	{
	public:
		// The device must outlive the renderer.
		CubeRenderer(RHI::Device& device, RHI::Format renderTargetFormat);

		// Creates the depth buffer for a render target size in pixels. Must be called before Render.
		void SetOutputSize(uint32_t width, uint32_t height);

		// Takes the render target in TextureState::Undefined and leaves it in TextureState::Present.
		void Render(RHI::CommandList& commandList, RHI::Texture& renderTarget, const Scene::World& world);

	private:
		// Transposed, because shaders read matrices column by column.
		struct FrameConstants
		{
			Math::Matrix4x4 view;
			Math::Matrix4x4 projection;
		};

		RHI::Device& m_device;
		std::unique_ptr<RHI::Buffer> m_vertices;
		std::unique_ptr<RHI::Buffer> m_meshlets;
		std::unique_ptr<RHI::Buffer> m_triangles;
		std::unique_ptr<RHI::PerFrameBuffer> m_frameConstantsBuffer;
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::Texture> m_depthBuffer;

		uint32_t m_width = 0;
		uint32_t m_height = 0;
	};
}
