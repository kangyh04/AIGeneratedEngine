#pragma once

#include "MeshPass.h"
#include "SpritePass.h"

namespace CustomEngine
{
	// Draws the active game objects of a world as the camera of the first active game object with a CameraComponent sees them:
	// first what is opaque, the cube, which consists of one meshlet, for every MeshRenderer without a mesh file, the meshes of the
	// others (MeshPass) and the opaque world sprites, then the translucent world sprites, then the screen sprites over everything.
	// Without such a camera it draws only the screen sprites.
	class WorldRenderer
	{
	public:
		// The device must outlive the renderer. Meshes and sprites name their files by asset paths below the root.
		WorldRenderer(RHI::Device& device, RHI::Format renderTargetFormat, const std::filesystem::path& assetRoot);

		// Creates the depth buffer for a render target size in pixels, which the window of this client size in pixels shows
		// stretched. Must be called before Render.
		void SetOutputSize(uint32_t width, uint32_t height, uint32_t windowWidth, uint32_t windowHeight);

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
		MeshPass m_meshes;
		SpritePass m_sprites;

		uint32_t m_width = 0;
		uint32_t m_height = 0;
		uint32_t m_windowWidth = 0;
		uint32_t m_windowHeight = 0;
	};
}
