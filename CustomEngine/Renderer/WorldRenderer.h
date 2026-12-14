#pragma once

#include "EnvironmentPass.h"
#include "GraphicsModule.h"
#include "MeshPass.h"
#include "SpritePass.h"
#include "UIPass.h"
#include "WorldPass.h"

#include "Scene\LightComponents.h"
#include "Scene\ShadowCascades.h"
#include "Scene\SpotPointShadows.h"

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace Spatial
{
	class SpatialModule;
}

namespace CustomEngine
{
	// Draws the active game objects of a world as the camera of the first active game object with a CameraComponent sees them:
	// first the background of the environment of the world (EnvironmentPass), then what is opaque, the cube, which consists of one
	// meshlet, for every MeshRenderer without a mesh file, the meshes of the others (MeshPass) and the opaque world sprites, then the
	// translucent world sprites, then the world passes (WorldPass.h), then the screen sprites, then the UI over everything (UIPass).
	// With more than one sample in each pixel, everything before the screen sprites draws into a multisampled texture, whose samples
	// are averaged into the render target; the screen sprites and the UI draw over the average with one sample, so they look the same.
	// The cube and the meshes are lit by the light components of the world (Scene::CollectLights, which throws for lights that it
	// rejects) and by its environment; sprites are not. Before all that the world passes update, and then, if a directional light
	// casts shadows, the cubes, the meshes, the opaque world sprites and what the world passes draw into shadow maps are drawn
	// into the cascades of its shadow map (Scene::ComputeShadowCascades), which then darkens the direct light of that light on the
	// cubes and the meshes, and so for a spot light and a point light that cast shadows into the slice and the six faces of theirs
	// (Scene\SpotPointShadows.h). The world passes test the depth of the scene without writing it, so they can read it. Without such a
	// camera it draws only the screen sprites and the UI, and the world passes do not run.
	// The camera pass and each shadow pass draw only the game objects whose bounds may meet their view, as the spatial module of the
	// world finds them (Spatial::SpatialModule), which Render requires: without it Render throws std::logic_error.
	class WorldRenderer
	{
	public:
		// The device must outlive the renderer. The sample count is 1 or RHI::c_multisampleCount. Meshes and sprites name their files by
		// asset paths below the root. Each function creates a world pass of this renderer, in their order.
		WorldRenderer(RHI::Device& device, RHI::Format renderTargetFormat, uint32_t sampleCount, const std::filesystem::path& assetRoot,
			std::span<const CreateWorldPassFunction> passes);

		// Creates the depth buffer and the multisampled texture for a render target size in pixels, which the window of this client
		// size in pixels shows stretched. Must be called before Render.
		void SetOutputSize(uint32_t width, uint32_t height, uint32_t windowWidth, uint32_t windowHeight);

		// Takes the render target in TextureState::Undefined and leaves it in TextureState::Present.
		void Render(RHI::CommandList& commandList, RHI::Texture& renderTarget, const Scene::World& world);

		// Of the last Render (GraphicsModule.h); all 0 if it had no camera.
		DrawStats GetDrawStats() const { return m_drawStats; }

		std::span<const std::unique_ptr<WorldPass>> GetPasses() const { return m_passes; }

		// Textures that sprites draw as sheets of the name (SpritePass::AddTexture).
		void AddTexture(const std::string& name, const Sprites::Image& image) { m_sprites.AddTexture(name, image); }
		void RemoveTexture(const std::string& name) { m_sprites.RemoveTexture(name); }

	private:
		// Match the constants of Frame.hlsli. The map of the spot light and the point light has the slice of the spot light first, then
		// the faces of the point light.
		static constexpr uint32_t c_shadowCascades = 4;
		static constexpr uint32_t c_spotShadowSlice = 0;
		static constexpr uint32_t c_pointShadowFirstSlice = 1;
		static constexpr uint32_t c_spotPointShadowSlices = c_pointShadowFirstSlice + Scene::c_pointShadowFaces;
		// The cascades, then a pass for each slice of the map of the spot light and the point light.
		static constexpr uint32_t c_shadowPasses = c_shadowCascades + c_spotPointShadowSlices;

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
			uint32_t shadowLight;
			std::array<Math::Matrix4x4, c_shadowCascades> shadowMatrices;	// Transposed.
			std::array<float, c_shadowCascades> shadowCascadeEnds;
			std::array<float, c_shadowCascades> shadowBlendStarts;
			std::array<float, c_shadowCascades> shadowTexelSizes;
			uint32_t shadowMap;
			uint32_t shadowSampler;
			uint32_t spotShadowLight;
			uint32_t pointShadowLight;
			Math::Matrix4x4 spotShadowMatrix;	// Transposed.
			std::array<Math::Matrix4x4, Scene::c_pointShadowFaces> pointShadowMatrices;	// Transposed.
			uint32_t spotPointShadowMap;
			float spotShadowTexelScale;
			float pointShadowTexelScale;
			uint32_t padding;
		};
		static_assert(sizeof(FrameConstants) == 976);

		// A cube of the frame: the index of its game object in the spatial module and its world matrix transposed for shaders.
		struct CubeDraw
		{
			uint32_t index;
			Math::Matrix4x4 model;
		};

		// Finds the cubes, one for every game object whose first MeshRenderer has no mesh file, and the game objects that draw.
		void Prepare(std::span<Scene::GameObject* const> gameObjects);

		// Draws the cubes of the visible game objects with the pipeline.
		void DrawCubes(RHI::CommandList& commandList, std::span<const uint32_t> visible, const RHI::GraphicsPipeline& pipeline,
			uint32_t frameConstants);

		// Draws the cascades of the shadow map of the light that travels in the direction for the view of the camera, before the
		// main pass, and sets the cascade members of the frame constants.
		void DrawShadows(RHI::CommandList& commandList, Spatial::SpatialModule& spatial, const Scene::Camera& camera, float aspectRatio,
			const Math::Vector3& lightDirection, FrameConstants& frameConstants);

		// Draws the slices of the spot light and the point light of m_lights that cast shadows, before the main pass, and sets their
		// members of the frame constants.
		void DrawSpotPointShadows(RHI::CommandList& commandList, Spatial::SpatialModule& spatial, FrameConstants& frameConstants);

		// Draws the depth of the cubes, the meshes, the opaque world sprites and the world passes that cast shadows into the slice of
		// the map through the view-projection matrix, with the frame constants of the pass: of the game objects only those whose
		// bounds may meet its view, as no depth clamp keeps what lies outside it. The light is a direction toward it with w 0 or its
		// position with w 1, toward which billboards turn.
		void DrawShadowPass(RHI::CommandList& commandList, Spatial::SpatialModule& spatial, RHI::DepthTexture& map, uint32_t slice,
			uint32_t mapSize, const Math::Matrix4x4& viewProjection, const Math::Vector4& light, uint32_t pass);

		RHI::Device& m_device;
		const RHI::Format m_renderTargetFormat;
		const uint32_t m_sampleCount;
		std::unique_ptr<RHI::Buffer> m_vertices;
		std::unique_ptr<RHI::Buffer> m_meshlets;
		std::unique_ptr<RHI::Buffer> m_triangles;
		std::unique_ptr<RHI::PerFrameBuffer> m_frameConstantsBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_directionalLightBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_pointLightBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_spotLightBuffer;
		Scene::Lights m_lights = {};
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_shadowPipeline;	// The cube into the shadow map.
		std::unique_ptr<RHI::DepthTexture> m_shadowMap;			// A slice for each cascade.
		std::unique_ptr<RHI::DepthTexture> m_spotPointShadowMap;	// The slice of the spot light, then the faces of the point light.
		// The frame constants that each shadow pass draws with: its view and projection, and nothing else.
		std::array<std::unique_ptr<RHI::PerFrameBuffer>, c_shadowPasses> m_shadowPassConstantsBuffers;
		std::unique_ptr<RHI::DepthBuffer> m_depthBuffer;
		// With more than one sample: what the scene draws into, and the pipeline that averages its samples into the render target.
		std::unique_ptr<RHI::Texture> m_multisampledColor;
		std::unique_ptr<RHI::GraphicsPipeline> m_resolvePipeline;
		MeshPass m_meshes;
		SpritePass m_sprites;
		std::vector<std::unique_ptr<WorldPass>> m_passes;
		UIPass m_ui;
		EnvironmentPass m_environment;

		// Of the frame being drawn, kept so that their memory is reused: the cubes, the game objects that draw, those that the
		// camera pass sees and those that the shadow pass being drawn sees, all ascending by index.
		std::vector<CubeDraw> m_cubes;
		std::vector<uint32_t> m_drawing;
		std::vector<uint32_t> m_cameraVisible;
		std::vector<uint32_t> m_shadowVisible;
		DrawStats m_drawStats = {};

		uint32_t m_width = 0;
		uint32_t m_height = 0;
		uint32_t m_windowWidth = 0;
		uint32_t m_windowHeight = 0;
	};
}
