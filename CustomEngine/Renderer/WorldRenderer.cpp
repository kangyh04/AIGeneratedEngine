#include "pch.h"
#include "WorldRenderer.h"

#include "..\Common\PhaseTimes.h"
#include "..\Common\Win32Helper.h"
#include "..\Scene\CameraComponent.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\PostProcessComponent.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Spatial\SpatialModule.h"
#include "..\Sprites\Sprite.h"

#include <optional>

namespace CustomEngine
{
	namespace
	{
		constexpr RHI::Format c_depthFormat = RHI::Format::D32Float;
		// What the world draws into: light far above 1 for the tone mapping (SceneColor.hlsli).
		constexpr RHI::Format c_sceneFormat = RHI::Format::R16G16B16A16Float;

		// The shadow map of the directional light. The cascades reach 20 m, beyond which the demo has nothing to shadow; three
		// quarters of the logarithmic split give the near cascades most of the texels without leaving the nearest one only the
		// bottom edge of the view, as the near plane of 0.01 m would: with the 70 degrees of the default camera the first two
		// cascades, which hold the demo scene, end 1.3 m and 2.8 m away, with 2048 texels of about 2 mm and 4 mm. Casters up to
		// 20 m toward the light from a cascade still shadow it. The border keeps what the filter of Lighting.hlsli reads inside the
		// map: up to 1.5 texels of normal offset, a texel to its outer places and a texel to the far side of their 2 x 2 texels.
		constexpr RHI::Format c_shadowFormat = RHI::Format::D32Float;
		constexpr Scene::ShadowCascadeSettings c_shadowSettings =
		{
			.distance = 20.0f,
			.splitWeight = 0.75f,
			.blendFraction = 0.1f,
			.casterDistance = 20.0f,
			.mapSize = 2048,
			.borderTexels = 4,
		};
		// The slope part and the normal offset of Lighting.hlsli keep a plane from shadowing itself: in texels of its depth slope
		// they add up to at least 2 / sqrt(2) + 1.5 = 2.9, as the slope of a primitive may be the larger of its horizontal and
		// vertical ones, which is 1 / sqrt(2) of it on a diagonal, and that is more than the 2 sqrt(2) texels by which the 3 x 3
		// filter of 2 x 2 texels reaches toward the light on a diagonal. The constant part covers the rounding of depth on surfaces
		// that face the light; the clamp keeps surfaces almost along the light from moving far from their casters.
		constexpr RHI::DepthBias c_shadowBias = { .Constant = 100, .SlopeScaled = 2.0f, .Clamp = 0.002f };
		// The maps of the spot lights and the point light draw with the same bias: z / w is linear across a primitive also in a
		// perspective view, so the slope part counts texels there too, and the normal offset of Lighting.hlsli grows with the texels
		// away from the light. Their depth z / w is about 1 - nearZ / distance, so the clamp lets a surface move up to about
		// clamp * distance^2 / nearZ: 4 cm 1 m from the light, like the 5 cm of the first cascades with their depth of about 25 m.
		// shortcut: 3 m from the light, the range of the spot light of the demo, the clamp allows 36 cm, which only surfaces almost along
		// the light need; give these maps a bias of their own when lights cast shadows much farther.
		// 1024 texels are 2 mm wide on a face 1 m from the point light, like those of the first cascade. The border of the cascades
		// keeps the filter inside a face also for a point that the normal offset moves past its edge.
		constexpr Scene::SpotPointShadowSettings c_spotPointShadowSettings = { .nearZ = Scene::c_shadowNearZ, .mapSize = 1024, .borderTexels = 4 };

		// The shadow passes draw with the matrix of their map as their projection, after this view.
		constexpr Math::Matrix4x4 c_identity = { {
			{ 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };
		// Cornflower blue, sRGB (100, 149, 237) decoded to linear. Its alpha of 1 shows it as it is (SceneColor.hlsli).
		constexpr RHI::Color c_backgroundColor = { 0.127437681f, 0.300543785f, 0.846873224f, 1.0f };

		// These structures match the ones in CubeMeshShader.hlsl.
		struct Vertex
		{
			Math::Vector3 position;
			Math::Vector3 normal;
			Math::Vector3 color;	// Linear.
		};

		struct Meshlet
		{
			uint32_t firstVertex;
			uint32_t vertexCount;
			uint32_t firstTriangle;
			uint32_t triangleCount;
		};

		// Matches DrawConstants in Cube.hlsli.
		struct DrawConstants
		{
			InstanceDraw instances;
			uint32_t frameConstants;
			uint32_t vertices;
			uint32_t meshlets;
			uint32_t triangles;
		};
		static_assert(sizeof(DrawConstants) <= RHI::c_maxDrawConstantsSize);

		// Matches ToneMapDrawConstants in ToneMap.hlsli.
		struct ToneMapDrawConstants
		{
			Math::Vector3 redRow;
			uint32_t scene;
			Math::Vector3 greenRow;
			float contrast;
			Math::Vector3 blueRow;
			float vignette;
			uint32_t bloom;
			uint32_t linearSampler;
			uint32_t bloomWidth;
			uint32_t bloomHeight;
			float bloomIntensity;
			DepthOfFieldPass::Result depthOfField;
		};
		static_assert(sizeof(ToneMapDrawConstants) == 104);

		// The linear luminance of Rec. 709 red, green and blue, the primaries of sRGB (ITU-R BT.709).
		constexpr Math::Vector3 c_luminance = { 0.2126f, 0.7152f, 0.0722f };

		// The temperature, then the saturation, then the filter of the component as one matrix for linear colors, and its contrast and
		// vignette, without bloom and depth of field. Neutral settings give exactly the identity matrix.
		ToneMapDrawConstants ComputeGrading(const Scene::PostProcessComponent& settings, uint32_t scene)
		{
			// Half the stops for red and half for blue, divided by the largest factor, so that no temperature is too much for a float,
			// and then by the luminance that they give gray.
			const float half = 0.5f * settings.temperature;
			const float largest = std::abs(half);
			Math::Vector3 gains = { std::exp2(half - largest), std::exp2(-largest), std::exp2(-half - largest) };
			const float gray = gains.y + c_luminance.x * (gains.x - gains.y) + c_luminance.z * (gains.z - gains.y);
			gains = { gains.x / gray, gains.y / gray, gains.z / gray };

			// A saturated channel is saturation * channel + (1 - saturation) * luminance.
			const float saturation = settings.saturation;
			const Math::Vector3 luminance = { (1.0f - saturation) * c_luminance.x * gains.x, (1.0f - saturation) * c_luminance.y * gains.y,
				(1.0f - saturation) * c_luminance.z * gains.z };
			const Math::Vector3& filter = settings.colorFilter;
			return {
				.redRow = { filter.x * (saturation * gains.x + luminance.x), filter.x * luminance.y, filter.x * luminance.z },
				.scene = scene,
				.greenRow = { filter.y * luminance.x, filter.y * (saturation * gains.y + luminance.y), filter.y * luminance.z },
				.contrast = settings.contrast,
				.blueRow = { filter.z * luminance.x, filter.z * luminance.y, filter.z * (saturation * gains.z + luminance.z) },
				.vignette = settings.vignette,
				.linearSampler = RHI::c_linearClampSampler };
		}

		// Three 8-bit vertex indices, counted from the first vertex of the meshlet.
		constexpr uint32_t PackTriangle(uint32_t a, uint32_t b, uint32_t c)
		{
			return a | (b << 8) | (c << 16);
		}

		// A face of the cube: its normal and two axes along it, with cross(u, v) = normal.
		struct Face
		{
			Math::Vector3 normal;
			Math::Vector3 u;
			Math::Vector3 v;
		};
		constexpr Face c_faces[] =
		{
			{ { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
			{ { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f } },
			{ { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } },
			{ { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
			{ { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } },
			{ { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
		};
		constexpr size_t c_cornersPerFace = 4;
		// The corners of a face along u and v, counterclockwise seen from outside, as cross(u, v) points outward.
		constexpr float c_corners[c_cornersPerFace][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f } };

		// Four corners for each face, so that each corner has the normal of its face; the color of a corner is its position plus
		// 0.5, so each of red, green and blue grows along one axis.
		constexpr auto c_vertices = []
		{
			std::array<Vertex, std::size(c_faces) * c_cornersPerFace> vertices = {};
			for (size_t f = 0; f < std::size(c_faces); f++)
			{
				const Face& face = c_faces[f];
				for (size_t k = 0; k < c_cornersPerFace; k++)
				{
					const float s = c_corners[k][0];
					const float t = c_corners[k][1];
					const Math::Vector3 position = {
						0.5f * (face.normal.x + s * face.u.x + t * face.v.x),
						0.5f * (face.normal.y + s * face.u.y + t * face.v.y),
						0.5f * (face.normal.z + s * face.u.z + t * face.v.z) };
					vertices[f * c_cornersPerFace + k] = { position, face.normal, { position.x + 0.5f, position.y + 0.5f, position.z + 0.5f } };
				}
			}
			return vertices;
		}();

		// Two triangles for each face, clockwise seen from outside, as front faces are.
		constexpr auto c_triangles = []
		{
			std::array<uint32_t, std::size(c_faces) * 2> triangles = {};
			for (uint32_t f = 0; f < std::size(c_faces); f++)
			{
				const uint32_t first = f * static_cast<uint32_t>(c_cornersPerFace);
				triangles[2 * f] = PackTriangle(first, first + 2, first + 1);
				triangles[2 * f + 1] = PackTriangle(first, first + 3, first + 2);
			}
			return triangles;
		}();

		constexpr Meshlet c_meshlets[] =
		{
			{ 0, static_cast<uint32_t>(std::size(c_vertices)), 0, static_cast<uint32_t>(std::size(c_triangles)) },
		};

		const Scene::CameraComponent* FindCamera(std::span<Scene::GameObject* const> gameObjects)
		{
			for (Scene::GameObject* const gameObject : gameObjects)
			{
				if (const Scene::CameraComponent* const camera = gameObject->GetComponent<Scene::CameraComponent>(); camera != nullptr && camera->enabled)
				{
					return camera;
				}
			}
			return nullptr;
		}

		// Whether the game object has a component that the camera pass draws.
		bool Draws(const Scene::GameObject& gameObject)
		{
			for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
			{
				const Scene::Component* const base = component.get();
				if (!base->enabled)
				{
					continue;
				}
				if (dynamic_cast<const Scene::MeshRenderer*>(base) != nullptr)
				{
					return true;
				}
				if (const auto* const skinned = dynamic_cast<const Scene::SkinnedMeshRenderer*>(base); skinned != nullptr && !skinned->mesh.empty())
				{
					return true;
				}
				if (const auto* const sprite = dynamic_cast<const Sprites::SpriteRenderer*>(base); sprite != nullptr && !sprite->sheet.empty())
				{
					return true;
				}
			}
			return false;
		}

		void CheckEmissive(const Scene::GameObject& gameObject, const Math::Vector3& emissive)
		{
			for (const float channel : { emissive.x, emissive.y, emissive.z })
			{
				if (!(channel >= 0.0f) || !std::isfinite(channel))
				{
					throw std::runtime_error(std::format("The MeshRenderer of the game object \"{}\": the emissive color ({}, {}, {}) is not finite "
						"and at least 0.", gameObject.name, emissive.x, emissive.y, emissive.z));
				}
			}
		}

		std::vector<std::unique_ptr<WorldPass>> CreatePasses(std::span<const CreateWorldPassFunction> passes, RHI::Device& device,
			uint32_t sampleCount, const std::filesystem::path& assetRoot)
		{
			std::vector<std::unique_ptr<WorldPass>> created;
			for (const CreateWorldPassFunction create : passes)
			{
				created.push_back(create(device, c_sceneFormat, c_depthFormat, sampleCount, c_shadowFormat, c_shadowBias, assetRoot));
			}
			return created;
		}
	}

	WorldRenderer::WorldRenderer(RHI::Device& device, RHI::Format renderTargetFormat, uint32_t sampleCount,
		const std::filesystem::path& assetRoot, std::span<const CreateWorldPassFunction> passes) :
		m_device(device),
		m_sampleCount(sampleCount),
		m_vertices(device.CreateBuffer(std::as_bytes(std::span(c_vertices)), sizeof(Vertex), "Cube vertices")),
		m_meshlets(device.CreateBuffer(std::as_bytes(std::span(c_meshlets)), sizeof(Meshlet), "Cube meshlets")),
		m_triangles(device.CreateBuffer(std::as_bytes(std::span(c_triangles)), sizeof(uint32_t), "Cube triangles")),
		m_frameConstantsBuffer(device.CreatePerFrameBuffer(sizeof(FrameConstants), 1, "Frame constants")),
		m_meshes(device, c_sceneFormat, c_depthFormat, sampleCount, c_shadowFormat, c_shadowBias, assetRoot),
		m_sprites(device, c_sceneFormat, renderTargetFormat, c_depthFormat, sampleCount, c_shadowFormat, c_shadowBias, assetRoot),
		m_passes(CreatePasses(passes, device, sampleCount, assetRoot)),
		m_ui(device, renderTargetFormat, assetRoot, m_sprites),
		m_environment(device, c_sceneFormat, c_depthFormat, sampleCount, assetRoot),
		m_ambientOcclusion(device),
		m_bloom(device, sampleCount),
		m_depthOfField(device, sampleCount),
		m_autoExposure(device, sampleCount),
		m_instances(device)
	{
		const std::vector<std::byte> meshShader = ReadData(L"CubeMeshShader.cso");
		const std::vector<std::byte> pixelShader = ReadData(L"CubePixelShader.cso");
		m_pipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.PixelShader = pixelShader,
			.RenderTargetFormat = c_sceneFormat,
			.DepthFormat = c_depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back,
			.SampleCount = sampleCount }, "Cube pipeline");
		m_shadowPipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.DepthFormat = c_shadowFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back,
			.Bias = c_shadowBias }, "Cube shadow pipeline");
		m_depthPipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.DepthFormat = c_depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back }, "Cube depth pipeline");

		const std::vector<std::byte> fullScreenMeshShader = ReadData(L"BackgroundMeshShader.cso");
		const std::vector<std::byte> toneMapPixelShader =
			ReadData(sampleCount > 1 ? L"ToneMapMultisampledPixelShader.cso" : L"ToneMapPixelShader.cso");
		m_toneMapPipeline = device.CreateGraphicsPipeline({
			.MeshShader = fullScreenMeshShader,
			.PixelShader = toneMapPixelShader,
			.RenderTargetFormat = renderTargetFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::Off,
			.Cull = RHI::CullMode::None }, "Tone map pipeline");

		// shortcut: the shadow maps take their 64 MiB, and 4 MiB for each slice of the spot and point lights, also in worlds without lights
		// that cast shadows; create them when the first such light appears if memory gets tight.
		m_shadowMap = device.CreateDepthTexture(c_shadowSettings.mapSize, c_shadowSettings.mapSize, c_shadowCascades, c_shadowFormat, "Shadow map");
		CreateLightResources(m_lightLimits);
	}

	void WorldRenderer::SetLightLimits(const Scene::LightLimits& limits)
	{
		if (limits != m_lightLimits)
		{
			CreateLightResources(limits);
		}
	}

	void WorldRenderer::CreateLightResources(const Scene::LightLimits& limits)
	{
		m_directionalLightBuffer = m_device.CreatePerFrameBuffer(sizeof(Scene::DirectionalLight), std::max(limits.directional, 1u), "Directional lights");
		m_pointLightBuffer = m_device.CreatePerFrameBuffer(sizeof(Scene::PointLight), std::max(limits.point, 1u), "Point lights");
		m_spotLightBuffer = m_device.CreatePerFrameBuffer(sizeof(Scene::SpotLight), std::max(limits.spot, 1u), "Spot lights");
		m_spotShadows.resize(std::max(limits.shadowSpot, 1u));
		m_spotShadowBuffer = m_device.CreatePerFrameBuffer(sizeof(SpotShadowConstants), static_cast<uint32_t>(m_spotShadows.size()), "Spot shadows");

		const uint32_t slices = limits.shadowSpot + Scene::c_pointShadowFaces;
		m_spotPointShadowMap = m_device.CreateDepthTexture(c_spotPointShadowSettings.mapSize, c_spotPointShadowSettings.mapSize, slices,
			c_shadowFormat, "Spot and point shadow map");
		m_shadowPassConstantsBuffers.clear();
		for (uint32_t pass = 0; pass < c_shadowCascades + slices; pass++)
		{
			m_shadowPassConstantsBuffers.push_back(m_device.CreatePerFrameBuffer(sizeof(FrameConstants), 1,
				std::format("Shadow pass {} constants", pass).c_str()));
		}
		m_lightLimits = limits;
	}

	void WorldRenderer::SetOutputSize(uint32_t width, uint32_t height, uint32_t windowWidth, uint32_t windowHeight)
	{
		m_width = width;
		m_height = height;
		m_windowWidth = windowWidth;
		m_windowHeight = windowHeight;
		m_depthBuffer = m_device.CreateDepthBuffer(width, height, c_depthFormat, m_sampleCount, "Depth buffer");
		m_sceneColor = m_device.CreateRenderTexture(width, height, c_sceneFormat, m_sampleCount, c_backgroundColor, "Scene color");
		// shortcut: the 12 bytes for each pixel of the ambient occlusion and the 4 of the depth of field are taken also without them; create
		// their textures when a camera first has them if memory gets tight.
		m_opaqueDepth = m_device.CreateDepthTexture(width, height, 1, c_depthFormat, "Opaque depth");
		m_ambientOcclusion.SetSceneSize(width, height);
		m_bloom.SetSceneSize(width, height);
		m_depthOfField.SetSceneSize(width, height);
	}

	void WorldRenderer::Render(RHI::CommandList& commandList, RHI::Texture& renderTarget, const Scene::World& world)
	{
		// Each call ends the phase before it and begins the next, which can be one that ran before in the frame.
		std::optional<Common::PhaseTimer> timer;
		const auto beginPhase = [&](const char* phase) { timer.emplace(world.GetPhaseTimes(), phase, ""); };
		beginPhase("Render/Renderer/Preload");
		PreloadLevels(world);
		beginPhase("Render/Renderer/Cull");

		commandList.BeginEvent("Draw the world");

		// shortcut: every frame walks all active game objects and casts their components to find the camera, the cubes, the meshes
		// and the sprites; keep lists that the components register in when that shows in frame time.
		Spatial::SpatialModule& spatial = world.GetModule<Spatial::SpatialModule>();
		const std::span<Scene::GameObject* const> gameObjects = spatial.GetGameObjects();
		const Scene::CameraComponent* const cameraComponent = FindCamera(gameObjects);
		m_drawStats = {};
		Scene::Camera camera = {};
		Math::Matrix4x4 view = {};
		Math::Matrix4x4 viewProjection = {};
		const Scene::PostProcessComponent defaultPostProcess;
		const Scene::PostProcessComponent* postProcess = &defaultPostProcess;
		EnvironmentPass::Lighting environment = {};
		uint32_t frameConstantsIndex = 0;
		if (cameraComponent != nullptr)
		{
			if (const Scene::PostProcessComponent* const found = Scene::FindPostProcess(cameraComponent->GetGameObject()))
			{
				postProcess = found;
			}
		}
		const uint32_t autoExposure = m_autoExposure.BeginFrame(postProcess->autoExposure);
		if (cameraComponent != nullptr)
		{
			camera = cameraComponent->GetCamera();

			// A window that is taller than wide gets a wider angle, so the cube still fits.
			const float aspectRatio = static_cast<float>(m_width) / static_cast<float>(m_height);
			Scene::Camera lens = camera;
			if (aspectRatio < 1.0f)
			{
				lens.fovAngleY *= 2.0f;
			}
			view = Scene::ViewMatrix(camera);
			const Math::Matrix4x4 projection = Scene::ProjectionMatrix(lens, aspectRatio);
			viewProjection = view * projection;
			Scene::CollectLights(world, m_lightLimits, m_lights);
			environment = m_environment.GetLighting(world);
			const std::span<const Spatial::Bounds> bounds = spatial.GetBounds();
			Prepare(gameObjects, spatial);
			m_meshes.Prepare(gameObjects);
			const bool ambientOcclusion = postProcess->ambientOcclusionIntensity > 0.0f && postProcess->ambientOcclusionRadius > 0.0f;
			FrameConstants frameConstants =
			{
				.view = Math::Transpose(view),
				.projection = Math::Transpose(projection),
				.cameraPosition = camera.position,
				.directionalLights = m_directionalLightBuffer->Write(std::as_bytes(std::span(m_lights.directional))),
				.pointLights = m_pointLightBuffer->Write(std::as_bytes(std::span(m_lights.point))),
				.spotLights = m_spotLightBuffer->Write(std::as_bytes(std::span(m_lights.spot))),
				.directionalLightCount = m_lights.directionalCount,
				.pointLightCount = m_lights.pointCount,
				.spotLightCount = m_lights.spotCount,
				.specularEnvironment = environment.specular,
				.irradianceEnvironment = environment.irradiance,
				.environmentBrdf = environment.brdf,
				.environmentSampler = environment.sampler,
				.environmentIntensity = environment.intensity,
				.specularMipCount = environment.specularMipCount,
				.shadowLight = m_lights.shadowLight,
				.shadowSampler = RHI::c_depthCompareSampler,
				.pointShadowLight = m_lights.pointShadowLight,
				.exposure = postProcess->exposure,
				.autoExposure = autoExposure,
				.ambientOcclusion = ambientOcclusion ? m_ambientOcclusion.GetBindlessIndex() : c_noAmbientOcclusion,
				.pointShadowFirstSlice = m_lightLimits.shadowSpot,
			};
			// Before the shadow maps, which draw the world passes of this frame too.
			beginPhase("Render/Renderer/WorldPassUpdate");
			for (const std::unique_ptr<WorldPass>& pass : m_passes)
			{
				pass->Update(commandList, world, camera);
			}
			beginPhase("Render/Renderer/Cull");
			m_shadowViews.clear();
			const bool cascades = m_lights.shadowLight != Scene::c_noShadowLight;
			if (cascades)
			{
				AddCascadeViews(lens, aspectRatio, m_lights.directional[m_lights.shadowLight].direction, frameConstants);
			}
			const bool spotPointShadows = m_lights.spotShadowLight != Scene::c_noShadowLight || m_lights.pointShadowLight != Scene::c_noShadowLight;
			if (spotPointShadows)
			{
				AddSpotPointViews(frameConstants);
			}

			m_instances.Clear();
			const uint32_t cubeGroupCount = static_cast<uint32_t>(std::size(c_meshlets));
			m_cubeBatches = m_instances.Add(m_cubes, std::span(&cubeGroupCount, 1));
			m_shadowlessCubeBatches = m_instances.Add(m_shadowlessCubes, std::span(&cubeGroupCount, 1));
			m_meshes.AddInstances(m_instances, spatial);
			m_sprites.AddInstances(m_instances, gameObjects, bounds, view);
			m_viewProjections.assign(1, viewProjection);
			std::ranges::transform(m_shadowViews, std::back_inserter(m_viewProjections), &ShadowView::viewProjection);
			m_eyes.assign(1, { camera.position.x, camera.position.y, camera.position.z, 1.0f });
			std::ranges::transform(m_shadowViews, std::back_inserter(m_eyes), &ShadowView::light);
			m_instances.Cull(commandList, m_viewProjections);
			m_meshes.BeginViews(commandList, m_viewProjections, m_eyes, m_meshletCulling);

			beginPhase("Render/Renderer/ShadowMaps");
			if (cascades)
			{
				DrawShadowMap(commandList, *m_shadowMap, "Draw the shadow map");
			}
			if (spotPointShadows)
			{
				DrawShadowMap(commandList, *m_spotPointShadowMap, "Draw the spot and point shadow map");
			}
			beginPhase("Render/Renderer/Cull");
			frameConstantsIndex = m_frameConstantsBuffer->Write(std::as_bytes(std::span(&frameConstants, 1)));
			spatial.FindInFrustum(Spatial::ToFrustum(viewProjection), m_cameraVisible);
			m_drawStats = {
				.drawnGameObjects = static_cast<uint32_t>(std::ranges::count_if(m_drawing,
					[&](uint32_t index) { return std::ranges::binary_search(m_cameraVisible, index); })),
				.gameObjects = static_cast<uint32_t>(m_drawing.size()) };
			if (ambientOcclusion)
			{
				beginPhase("Render/Renderer/Main");
				DrawAmbientOcclusion(commandList, lens, *postProcess, frameConstantsIndex);
			}
		}

		beginPhase("Render/Renderer/Main");
		// Undefined also takes the depth buffer and the scene texture from where the frame before left them.
		commandList.TextureBarrier(*m_sceneColor, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*m_depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);

		// The scene and the world sprites write and test depth; the world passes after them only test it, so they can read it.
		const RHI::Viewport viewport = { 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height) };
		const RHI::ScissorRect scissorRect = { 0, 0, m_width, m_height };
		commandList.BeginRendering(*m_sceneColor, c_backgroundColor, *m_depthBuffer);
		commandList.SetViewport(viewport);
		commandList.SetScissorRect(scissorRect);
		if (cameraComponent != nullptr)
		{
			m_environment.DrawBackground(commandList, environment, frameConstantsIndex);
			DrawCubes(commandList, c_cameraView, *m_pipeline, frameConstantsIndex, false);
			m_meshes.Draw(commandList, frameConstantsIndex, m_instances, c_cameraView);
			m_sprites.DrawWorld(commandList, frameConstantsIndex, m_instances, c_cameraView);
		}
		commandList.EndRendering();
		if (cameraComponent != nullptr)
		{
			m_meshes.EndCount(commandList);
			const MeshPass::MeshletStats meshlets = m_meshes.GetMeshletStats();
			m_drawStats.drawnMeshlets = meshlets.drawn;
			m_drawStats.meshlets = meshlets.total;
		}

		commandList.TextureBarrier(*m_depthBuffer, RHI::TextureState::DepthWrite, RHI::TextureState::DepthRead);
		commandList.BeginRendering(*m_sceneColor, *m_depthBuffer);
		commandList.SetViewport(viewport);
		commandList.SetScissorRect(scissorRect);
		if (cameraComponent != nullptr)
		{
			for (const std::unique_ptr<WorldPass>& pass : m_passes)
			{
				pass->Draw(commandList, viewProjection, camera, *m_depthBuffer);
			}
		}
		commandList.EndRendering();

		beginPhase("Render/Renderer/PostProcess");
		// Compute shaders read the scene only for the auto exposure, and making them wait for nothing would delay some frames.
		commandList.TextureBarrier(*m_sceneColor, RHI::TextureState::RenderTarget,
			postProcess->autoExposure ? RHI::TextureState::ShaderRead : RHI::TextureState::PixelShaderRead);
		if (postProcess->autoExposure)
		{
			m_autoExposure.Adapt(commandList, *m_sceneColor, m_width, m_height, *postProcess, m_frameSeconds);
		}
		ToneMapDrawConstants toneMapConstants = ComputeGrading(*postProcess, m_sceneColor->GetBindlessIndex());
		if (postProcess->bloomIntensity > 0.0f)
		{
			if (const BloomPass::Level* const bloom = m_bloom.Draw(commandList, *m_sceneColor, postProcess->bloomThreshold))
			{
				toneMapConstants.bloom = bloom->texture->GetBindlessIndex();
				toneMapConstants.bloomWidth = bloom->width;
				toneMapConstants.bloomHeight = bloom->height;
				toneMapConstants.bloomIntensity = postProcess->bloomIntensity;
			}
		}
		if (postProcess->depthOfFieldBlur > 0.0f)
		{
			toneMapConstants.depthOfField = m_depthOfField.Draw(commandList, *m_sceneColor, *m_depthBuffer, camera, *postProcess,
				toneMapConstants.bloom, toneMapConstants.bloomIntensity);
		}

		commandList.TextureBarrier(renderTarget, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.BeginRendering(renderTarget);
		commandList.SetViewport(viewport);
		commandList.SetScissorRect(scissorRect);
		commandList.BeginEvent("Tone map");
		commandList.SetPipeline(*m_toneMapPipeline);
		commandList.SetDrawConstants(std::as_bytes(std::span(&toneMapConstants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndEvent();
		beginPhase("Render/Renderer/ScreenAndUI");
		m_sprites.DrawScreen(commandList, world, m_windowWidth, m_windowHeight);
		m_ui.Draw(commandList, world, m_windowWidth, m_windowHeight);
		commandList.EndRendering();

		commandList.TextureBarrier(renderTarget, RHI::TextureState::RenderTarget, RHI::TextureState::Present);

		commandList.EndEvent();
	}

	void WorldRenderer::PreloadLevels(const Scene::World& world)
	{
		uint64_t newest = m_preloadedLevel;
		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			if (level->GetNumber() <= m_preloadedLevel)
			{
				continue;
			}
			newest = std::max(newest, level->GetNumber());
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
				{
					const Scene::Component* const base = component.get();
					if (const auto* const renderer = dynamic_cast<const Scene::MeshRenderer*>(base); renderer != nullptr && !renderer->mesh.empty())
					{
						m_meshes.Preload(renderer->mesh);
					}
					else if (const auto* const skinned = dynamic_cast<const Scene::SkinnedMeshRenderer*>(base); skinned != nullptr && !skinned->mesh.empty())
					{
						m_meshes.Preload(skinned->mesh);
					}
					// The game may add the texture of a name with the prefix only later (GraphicsModule::AddTexture).
					else if (const auto* const sprite = dynamic_cast<const Sprites::Sprite*>(base);
						sprite != nullptr && !sprite->sheet.empty() && !sprite->sheet.starts_with(c_texturePrefix))
					{
						m_sprites.GetSheet(sprite->sheet);
					}
				}
			}
			for (const std::unique_ptr<WorldPass>& pass : m_passes)
			{
				pass->Preload(*level);
			}
		}
		m_preloadedLevel = newest;
	}

	void WorldRenderer::Prepare(std::span<Scene::GameObject* const> gameObjects, Spatial::SpatialModule& spatial)
	{
		const std::span<const Spatial::Bounds> bounds = spatial.GetBounds();
		m_cubes.clear();
		m_shadowlessCubes.clear();
		m_drawing.clear();
		for (uint32_t index = 0; index < gameObjects.size(); index++)
		{
			Scene::GameObject& gameObject = *gameObjects[index];
			const Scene::MeshRenderer* const renderer = gameObject.GetComponent<Scene::MeshRenderer>();
			const bool draws = renderer != nullptr && renderer->enabled;
			if (draws)
			{
				CheckEmissive(gameObject, renderer->emissive);
			}
			if (draws && renderer->mesh.empty())
			{
				const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
				const uint32_t emissive = PackEmissive(renderer->emissive);
				if (const Scene::MeshInstances* const objects = gameObject.GetComponent<Scene::MeshInstances>())
				{
					const uint32_t count = objects->GetCount();
					const std::span<const Spatial::Bounds> objectBounds = spatial.GetInstanceBounds(index);
					std::vector<Instance>& cubes = objects->castShadows ? m_cubes : m_shadowlessCubes;
					for (uint32_t object = 0; object < count; object++)
					{
						cubes.push_back({ .model = Math::Transpose(objects->GetLocalMatrix(object) * world), .boundsMin = objectBounds[object].min,
							.boundsMax = objectBounds[object].max, .emissive = emissive });
					}
				}
				else
				{
					m_cubes.push_back({ .model = Math::Transpose(world), .boundsMin = bounds[index].min, .boundsMax = bounds[index].max,
						.emissive = emissive });
				}
			}
			if (Draws(gameObject))
			{
				m_drawing.push_back(index);
			}
		}
	}

	void WorldRenderer::DrawCubes(RHI::CommandList& commandList, uint32_t view, const RHI::GraphicsPipeline& pipeline, uint32_t frameConstants,
		bool shadows)
	{
		DrawConstants drawConstants =
		{
			.frameConstants = frameConstants,
			.vertices = m_vertices->GetBindlessIndex(),
			.meshlets = m_meshlets->GetBindlessIndex(),
			.triangles = m_triangles->GetBindlessIndex(),
		};
		commandList.SetPipeline(pipeline);
		const auto draw = [&](std::span<const InstanceCulling::Batch> batches)
		{
			for (const InstanceCulling::Batch& batch : batches)
			{
				drawConstants.instances = m_instances.GetInstanceDraw(batch, view);
				commandList.SetDrawConstants(std::as_bytes(std::span(&drawConstants, 1)));
				m_instances.Draw(commandList, batch, view, 0);
			}
		};
		draw(m_cubeBatches);
		if (!shadows)
		{
			draw(m_shadowlessCubeBatches);
		}
	}

	void WorldRenderer::AddCascadeViews(const Scene::Camera& camera, float aspectRatio, const Math::Vector3& lightDirection,
		FrameConstants& frameConstants)
	{
		std::array<Scene::ShadowCascade, c_shadowCascades> cascades;
		Scene::ComputeShadowCascades(camera, aspectRatio, lightDirection, c_shadowSettings, cascades);

		const Math::Vector4 light = { -lightDirection.x, -lightDirection.y, -lightDirection.z, 0.0f };
		for (uint32_t cascade = 0; cascade < c_shadowCascades; cascade++)
		{
			m_shadowViews.push_back({ m_shadowMap.get(), cascade, c_shadowSettings.mapSize, cascades[cascade].viewProjection, light });
			frameConstants.shadowMatrices[cascade] = Math::Transpose(cascades[cascade].viewProjection);
			frameConstants.shadowCascadeEnds[cascade] = cascades[cascade].end;
			frameConstants.shadowBlendStarts[cascade] = cascades[cascade].blendStart;
			frameConstants.shadowTexelSizes[cascade] = cascades[cascade].texelSize;
		}
		frameConstants.shadowMap = m_shadowMap->GetBindlessIndex();
	}

	void WorldRenderer::AddSpotPointViews(FrameConstants& frameConstants)
	{
		constexpr uint32_t c_mapSize = c_spotPointShadowSettings.mapSize;
		// A closed mesh around a light, like the bulb of the lamp of the demo, shows the light only its back faces, which the shadow
		// pipelines cull, so it casts no shadow of its own light.
		if (m_lights.spotShadowLight != Scene::c_noShadowLight)
		{
			// shortcut: the maps of all spot lights draw, also of those whose light the camera does not see; skip those if many spot
			// shadows cost too much.
			for (const Scene::SpotLight& light : std::span(m_lights.spot).first(m_lights.spotCount))
			{
				if (light.shadowMap == Scene::c_noShadowLight)
				{
					continue;
				}
				const Scene::SpotShadow shadow = Scene::ComputeSpotShadow(light, c_spotPointShadowSettings);
				m_spotShadows[light.shadowMap] = { Math::Transpose(shadow.viewProjection), shadow.texelScale, {} };
				m_shadowViews.push_back({ m_spotPointShadowMap.get(), light.shadowMap, c_mapSize, shadow.viewProjection,
					{ light.position.x, light.position.y, light.position.z, 1.0f } });
			}
			frameConstants.spotShadows = m_spotShadowBuffer->Write(std::as_bytes(std::span(m_spotShadows)));
		}
		if (m_lights.pointShadowLight != Scene::c_noShadowLight)
		{
			const Scene::PointLight& light = m_lights.point[m_lights.pointShadowLight];
			const Scene::PointShadow shadow = Scene::ComputePointShadow(light, c_spotPointShadowSettings);
			frameConstants.pointShadowTexelScale = shadow.texelScale;
			// shortcut: all six faces draw, also those whose view the camera does not see, each with the casters in its own view; skip
			// those faces if point shadows cost too much.
			for (uint32_t face = 0; face < Scene::c_pointShadowFaces; face++)
			{
				frameConstants.pointShadowMatrices[face] = Math::Transpose(shadow.viewProjections[face]);
				m_shadowViews.push_back({ m_spotPointShadowMap.get(), m_lightLimits.shadowSpot + face, c_mapSize, shadow.viewProjections[face],
					{ light.position.x, light.position.y, light.position.z, 1.0f } });
			}
		}
		frameConstants.spotPointShadowMap = m_spotPointShadowMap->GetBindlessIndex();
	}

	void WorldRenderer::DrawAmbientOcclusion(RHI::CommandList& commandList, const Scene::Camera& camera,
		const Scene::PostProcessComponent& settings, uint32_t frameConstants)
	{
		commandList.BeginEvent("Ambient occlusion");
		commandList.TextureBarrier(*m_opaqueDepth, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		commandList.BeginRendering(*m_opaqueDepth, 0);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height) });
		commandList.SetScissorRect({ 0, 0, m_width, m_height });
		DrawCubes(commandList, c_cameraView, *m_depthPipeline, frameConstants, false);
		m_meshes.DrawDepth(commandList, frameConstants, m_instances, c_cameraView);
		commandList.EndRendering();
		commandList.TextureBarrier(*m_opaqueDepth, RHI::TextureState::DepthWrite, RHI::TextureState::PixelShaderRead);
		m_ambientOcclusion.Draw(commandList, *m_opaqueDepth, camera, settings);
		commandList.EndEvent();
	}

	void WorldRenderer::DrawShadowMap(RHI::CommandList& commandList, RHI::DepthTexture& map, const char* event)
	{
		commandList.BeginEvent(event);
		commandList.TextureBarrier(map, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);
		for (uint32_t index = 0; index < m_shadowViews.size(); index++)
		{
			const ShadowView& shadowView = m_shadowViews[index];
			if (shadowView.map != &map)
			{
				continue;
			}
			const FrameConstants passConstants = { .view = c_identity, .projection = Math::Transpose(shadowView.viewProjection),
				.shadowLight = Scene::c_noShadowLight, .pointShadowLight = Scene::c_noShadowLight };
			const uint32_t passConstantsIndex = m_shadowPassConstantsBuffers[index]->Write(std::as_bytes(std::span(&passConstants, 1)));

			commandList.BeginRendering(map, shadowView.slice);
			commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(shadowView.mapSize), static_cast<float>(shadowView.mapSize) });
			commandList.SetScissorRect({ 0, 0, shadowView.mapSize, shadowView.mapSize });
			DrawCubes(commandList, c_firstShadowView + index, *m_shadowPipeline, passConstantsIndex, true);
			m_meshes.DrawShadows(commandList, passConstantsIndex, m_instances, c_firstShadowView + index);
			m_sprites.DrawShadows(commandList, passConstantsIndex, m_instances, c_firstShadowView + index, shadowView.light);
			for (const std::unique_ptr<WorldPass>& pass : m_passes)
			{
				pass->DrawShadows(commandList, shadowView.viewProjection);
			}
			commandList.EndRendering();
		}
		commandList.TextureBarrier(map, RHI::TextureState::DepthWrite, RHI::TextureState::PixelShaderRead);
		commandList.EndEvent();
	}
}
