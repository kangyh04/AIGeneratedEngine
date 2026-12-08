#pragma once

#include "EnvironmentPass.h"
#include "MeshPass.h"
#include "SpritePass.h"

#include "Scene\LightComponents.h"

namespace CustomEngine
{
	// Draws the active game objects of a world as the camera of the first active game object with a CameraComponent sees them:
	// first the background of the environment of the world (EnvironmentPass), then what is opaque, the cube, which consists of one
	// meshlet, for every MeshRenderer without a mesh file, the meshes of the others (MeshPass) and the opaque world sprites, then the
	// translucent world sprites, then the screen sprites over everything. The cube and the meshes are lit by the light components
	// of the world (Scene::CollectLights, which throws for lights that it rejects) and by its environment; sprites are not. Without
	// such a camera it draws only the screen sprites.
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
		// Matches FrameConstants in Frame.hlsli.
		struct FrameConstants
		{
			Math::Matrix4x4 view;		// Transposed, because shaders read matrices column by column.
			Math::Matrix4x4 projection;	// Transposed.
			Math::Vector3 cameraPosition;
			uint32_t directionalLights;
			uint32_t pointLights;
			uint32_t spotLights;
			uint32_t directionalLightCount;
			uint32_t pointLightCount;
			uint32_t spotLightCount;
			uint32_t specularEnvironment;
			uint32_t irradianceEnvironment;
			uint32_t environmentBrdf;
			uint32_t environmentSampler;
			float environmentIntensity;
			uint32_t specularMipCount;
			uint32_t padding;
		};
		static_assert(sizeof(FrameConstants) == 192);

		RHI::Device& m_device;
		std::unique_ptr<RHI::Buffer> m_vertices;
		std::unique_ptr<RHI::Buffer> m_meshlets;
		std::unique_ptr<RHI::Buffer> m_triangles;
		std::unique_ptr<RHI::PerFrameBuffer> m_frameConstantsBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_directionalLightBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_pointLightBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_spotLightBuffer;
		Scene::Lights m_lights = {};
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::Texture> m_depthBuffer;
		MeshPass m_meshes;
		SpritePass m_sprites;
		EnvironmentPass m_environment;

		uint32_t m_width = 0;
		uint32_t m_height = 0;
		uint32_t m_windowWidth = 0;
		uint32_t m_windowHeight = 0;
	};
}
