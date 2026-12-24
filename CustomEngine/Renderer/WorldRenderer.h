#pragma once

#include "AmbientOcclusionPass.h"
#include "AutoExposurePass.h"
#include "BloomPass.h"
#include "DepthOfFieldPass.h"
#include "EnvironmentPass.h"
#include "GraphicsModule.h"
#include "InstanceCulling.h"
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
	// Everything before the screen sprites draws into a scene texture of 16-bit floats (SceneColor.hlsli), with one or more samples in
	// each pixel. From it come the bloom (BloomPass), the picture out of focus (DepthOfFieldPass) and the auto exposure of the next
	// frame (AutoExposurePass), if the post-processing of the camera (Scene::PostProcessComponent, which FindPostProcess checks) has
	// them. A last pass over it, the tone map pass, adds the bloom, tone maps the light, blends in the picture out of focus, averages
	// the samples and then applies the rest of the post-processing into the render target; the screen sprites and the UI draw over
	// that with one sample, so neither the samples nor the post-processing change them.
	// The cube and the meshes are lit by the light components of the world (Scene::CollectLights, which throws for lights that it
	// rejects) and by its environment; sprites are not. Before all that the world passes update, and then, if a directional light
	// casts shadows, the cubes, the meshes, the opaque world sprites and what the world passes draw into shadow maps are drawn
	// into the cascades of its shadow map (Scene::ComputeShadowCascades), which then darkens the direct light of that light on the
	// cubes and the meshes, and so for the spot lights and a point light that cast shadows into a slice each and the six faces of theirs
	// (Scene\SpotPointShadows.h). With ambient occlusion in the post-processing the depth of the cubes and the meshes that the camera
	// sees is drawn once more before, into a texture from which AmbientOcclusionPass finds what darkens the light of the environment.
	// The world passes test the depth of the scene without writing it, so they can read it. Without such a camera it draws only the
	// screen sprites and the UI, and the world passes do not run.
	// The camera pass and each shadow pass draw only the game objects whose bounds may meet their view, which a compute shader finds
	// for all of them before the first (InstanceCulling). Render requires the spatial module of the world, which has the bounds
	// (Spatial::SpatialModule): without it Render throws std::logic_error.
	// The first Render with a level, also without a camera, loads the meshes, the sprite sheets and what the world passes preload of all
	// its components, also of those that do not draw yet, and throws for a file that cannot be loaded. What is added to the level or
	// changed later, the UI and the environment load when a frame first needs them.
	class WorldRenderer
	{
	public:
		// The device must outlive the renderer. The sample count is 1 or RHI::c_multisampleCount. Meshes and sprites name their files by
		// asset paths below the root. Each function creates a world pass of this renderer, in their order.
		WorldRenderer(RHI::Device& device, RHI::Format renderTargetFormat, uint32_t sampleCount, const std::filesystem::path& assetRoot,
			std::span<const CreateWorldPassFunction> passes);

		// Creates the depth buffer, the scene texture and the textures of the post-processing for a render target size in pixels, which
		// the window of this client size in pixels shows stretched. Must be called before Render.
		void SetOutputSize(uint32_t width, uint32_t height, uint32_t windowWidth, uint32_t windowHeight);

		// The time of the frames that Render draws from now on, for the auto exposure. 0 at first, which keeps its factor.
		void SetFrameTime(float seconds) { m_frameSeconds = seconds; }

		// Whether the frames that Render draws from now on skip the meshlets that a view does not show (MeshPass::BeginViews). On at
		// first.
		void SetMeshletCulling(bool on) { m_meshletCulling = on; }

		// The most lights of the frames that Render draws from now on, the defaults at first. Other limits than before create the buffers
		// and the shadow maps that they size, also between RHI::Device::BeginFrame and Render: the GPU keeps the old ones until it
		// finished with them. The limits must pass CheckLightLimits (GraphicsModule.h).
		void SetLightLimits(const Scene::LightLimits& limits);

		// Takes the render target in TextureState::Undefined and leaves it in TextureState::Present.
		void Render(RHI::CommandList& commandList, RHI::Texture& renderTarget, const Scene::World& world);

		// Of the last Render (GraphicsModule.h); all 0 if it had no camera.
		DrawStats GetDrawStats() const { return m_drawStats; }

		std::span<const std::unique_ptr<WorldPass>> GetPasses() const { return m_passes; }

		// Textures that sprites draw as sheets of the name (SpritePass::AddTexture).
		void AddTexture(const std::string& name, const Sprites::Image& image) { m_sprites.AddTexture(name, image); }
		void RemoveTexture(const std::string& name) { m_sprites.RemoveTexture(name); }

	private:
		// Matches the constant of Frame.hlsli.
		static constexpr uint32_t c_shadowCascades = 4;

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
			uint32_t spotShadows;
			uint32_t pointShadowLight;
			std::array<Math::Matrix4x4, Scene::c_pointShadowFaces> pointShadowMatrices;	// Transposed.
			uint32_t spotPointShadowMap;
			float pointShadowTexelScale;
			float exposure;
			uint32_t autoExposure;
			uint32_t ambientOcclusion;
			uint32_t pointShadowFirstSlice;
			std::array<uint32_t, 2> padding;
		};
		static_assert(sizeof(FrameConstants) == 928);

		// Matches SpotShadow in Lighting.hlsli.
		struct SpotShadowConstants
		{
			Math::Matrix4x4 worldToMap;	// Transposed.
			float texelScale;
			std::array<float, 3> padding;
		};
		static_assert(sizeof(SpotShadowConstants) == 80);

		// A slice of a shadow map that the frame draws. The light is a direction toward it with w 0 or its position with w 1, toward
		// which billboards turn.
		struct ShadowView
		{
			RHI::DepthTexture* map;
			uint32_t slice;
			uint32_t mapSize;
			Math::Matrix4x4 viewProjection;
			Math::Vector4 light;
		};

		// The views of InstanceCulling: that of the camera, then m_shadowViews.
		static constexpr uint32_t c_cameraView = 0;
		static constexpr uint32_t c_firstShadowView = 1;

		// Creates what the limits size and keeps them.
		void CreateLightResources(const Scene::LightLimits& limits);

		// Loads what the levels that no Render has seen draw with.
		void PreloadLevels(const Scene::World& world);

		// Finds the cubes, one for every game object whose first MeshRenderer has no mesh file or for each object of its
		// Scene::MeshInstances, with the bounds of each from the spatial module, and the game objects that draw.
		void Prepare(std::span<Scene::GameObject* const> gameObjects, Spatial::SpatialModule& spatial);

		// Draws the cubes that the view shows with the pipeline, for a shadow map only those that cast shadows.
		void DrawCubes(RHI::CommandList& commandList, uint32_t view, const RHI::GraphicsPipeline& pipeline, uint32_t frameConstants, bool shadows);

		// Adds the cascades of the shadow map of the light that travels in the direction for the view of the camera to m_shadowViews,
		// and sets the cascade members of the frame constants.
		void AddCascadeViews(const Scene::Camera& camera, float aspectRatio, const Math::Vector3& lightDirection, FrameConstants& frameConstants);

		// Adds the slices of the spot lights and the point light of m_lights that cast shadows to m_shadowViews, and sets their members
		// of the frame constants.
		void AddSpotPointViews(FrameConstants& frameConstants);

		// Draws the views of m_shadowViews in the map, before the main pass: the depth of the cubes, the meshes, the opaque world
		// sprites and the world passes that cast shadows, each with the frame constants of the pass. Of the game objects only those
		// whose bounds may meet the view, as no depth clamp keeps what lies outside it.
		void DrawShadowMap(RHI::CommandList& commandList, RHI::DepthTexture& map, const char* event);

		// Draws the depth of what the light of the environment reaches, the cubes and the meshes that the camera sees, through the view
		// and projection of the frame constants, and from it the ambient occlusion that the main pass darkens that light with.
		void DrawAmbientOcclusion(RHI::CommandList& commandList, const Scene::Camera& camera, const Scene::PostProcessComponent& settings,
			uint32_t frameConstants);

		RHI::Device& m_device;
		const uint32_t m_sampleCount;
		std::unique_ptr<RHI::Buffer> m_vertices;
		std::unique_ptr<RHI::Buffer> m_meshlets;
		std::unique_ptr<RHI::Buffer> m_triangles;
		std::unique_ptr<RHI::PerFrameBuffer> m_frameConstantsBuffer;
		Scene::LightLimits m_lightLimits;
		// These are as long as the limits, but have at least one element.
		std::unique_ptr<RHI::PerFrameBuffer> m_directionalLightBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_pointLightBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_spotLightBuffer;
		std::unique_ptr<RHI::PerFrameBuffer> m_spotShadowBuffer;
		std::vector<SpotShadowConstants> m_spotShadows;	// What a frame writes into the buffer, by SpotLight::shadowMap.
		Scene::Lights m_lights = {};
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_shadowPipeline;	// The cube into the shadow map.
		std::unique_ptr<RHI::GraphicsPipeline> m_depthPipeline;	// The cube into m_opaqueDepth.
		std::unique_ptr<RHI::DepthTexture> m_shadowMap;			// A slice for each cascade.
		// A slice for each spot light that can cast shadows, SpotLight::shadowMap, then the faces of the point light.
		std::unique_ptr<RHI::DepthTexture> m_spotPointShadowMap;
		// The frame constants that each shadow pass draws with, its view and projection and nothing else: a buffer for each cascade and
		// each slice of m_spotPointShadowMap.
		std::vector<std::unique_ptr<RHI::PerFrameBuffer>> m_shadowPassConstantsBuffers;
		std::unique_ptr<RHI::DepthBuffer> m_depthBuffer;
		std::unique_ptr<RHI::DepthTexture> m_opaqueDepth;	// Of DrawAmbientOcclusion, with one sample in each pixel.
		std::unique_ptr<RHI::Texture> m_sceneColor;
		std::unique_ptr<RHI::GraphicsPipeline> m_toneMapPipeline;	// The last pass from the scene texture to the render target.
		MeshPass m_meshes;
		SpritePass m_sprites;
		std::vector<std::unique_ptr<WorldPass>> m_passes;
		UIPass m_ui;
		EnvironmentPass m_environment;
		AmbientOcclusionPass m_ambientOcclusion;
		BloomPass m_bloom;
		DepthOfFieldPass m_depthOfField;
		AutoExposurePass m_autoExposure;

		InstanceCulling m_instances;

		// The largest Scene::Level::GetNumber of the levels that PreloadLevels loaded.
		// shortcut: levels of a second world drawn by the same renderer count as seen up to this number and load when a frame first needs
		// them; keep a number for each world if one renderer draws several.
		uint64_t m_preloadedLevel = 0;

		// Of the frame being drawn, kept so that their memory is reused: the cubes, the shadow views, and as indices into the game
		// objects of the spatial module, ascending, those that draw and those that the camera pass sees.
		std::vector<Instance> m_cubes;
		std::vector<InstanceCulling::Batch> m_cubeBatches;
		std::vector<Instance> m_shadowlessCubes;	// Of a MeshInstances that casts no shadows.
		std::vector<InstanceCulling::Batch> m_shadowlessCubeBatches;
		std::vector<ShadowView> m_shadowViews;
		std::vector<Math::Matrix4x4> m_viewProjections;	// Of the views of m_instances,
		std::vector<Math::Vector4> m_eyes;				// and their eyes, as MeshPass::BeginViews takes them.
		std::vector<uint32_t> m_drawing;
		std::vector<uint32_t> m_cameraVisible;
		DrawStats m_drawStats = {};

		uint32_t m_width = 0;
		uint32_t m_height = 0;
		uint32_t m_windowWidth = 0;
		uint32_t m_windowHeight = 0;
		float m_frameSeconds = 0.0f;
		bool m_meshletCulling = true;
	};
}
