#include "pch.h"
#include "WorldRenderer.h"

#include "..\Common\Win32Helper.h"
#include "..\Scene\CameraComponent.h"
#include "..\Scene\MeshRenderer.h"

namespace CustomEngine
{
	namespace
	{
		constexpr RHI::Format c_depthFormat = RHI::Format::D32Float;
		// Cornflower blue, sRGB (100, 149, 237) decoded to linear.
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

		// The world matrix of each cube goes with its draw, so any number of cubes takes one write of the frame constants.
		struct DrawConstants
		{
			Math::Matrix4x4 model;	// Transposed, because shaders read matrices column by column.
			uint32_t frameConstants;
			uint32_t vertices;
			uint32_t meshlets;
			uint32_t triangles;
		};
		static_assert(sizeof(DrawConstants) <= RHI::c_maxDrawConstantsSize);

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

		const Scene::CameraComponent* FindCamera(const Scene::World& world)
		{
			for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
			{
				for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
				{
					const Scene::CameraComponent* const camera = gameObject->GetComponent<Scene::CameraComponent>();
					if (camera != nullptr && gameObject->IsActiveInHierarchy())
					{
						return camera;
					}
				}
			}
			return nullptr;
		}
	}

	WorldRenderer::WorldRenderer(RHI::Device& device, RHI::Format renderTargetFormat, const std::filesystem::path& assetRoot) :
		m_device(device),
		m_vertices(device.CreateBuffer(std::as_bytes(std::span(c_vertices)), sizeof(Vertex), "Cube vertices")),
		m_meshlets(device.CreateBuffer(std::as_bytes(std::span(c_meshlets)), sizeof(Meshlet), "Cube meshlets")),
		m_triangles(device.CreateBuffer(std::as_bytes(std::span(c_triangles)), sizeof(uint32_t), "Cube triangles")),
		m_frameConstantsBuffer(device.CreatePerFrameBuffer(sizeof(FrameConstants), 1, "Frame constants")),
		m_directionalLightBuffer(device.CreatePerFrameBuffer(sizeof(Scene::DirectionalLight), Scene::c_maxDirectionalLights, "Directional lights")),
		m_pointLightBuffer(device.CreatePerFrameBuffer(sizeof(Scene::PointLight), Scene::c_maxPointLights, "Point lights")),
		m_spotLightBuffer(device.CreatePerFrameBuffer(sizeof(Scene::SpotLight), Scene::c_maxSpotLights, "Spot lights")),
		m_meshes(device, renderTargetFormat, c_depthFormat, assetRoot),
		m_sprites(device, renderTargetFormat, c_depthFormat, assetRoot),
		m_environment(device, renderTargetFormat, c_depthFormat, assetRoot)
	{
		const std::vector<std::byte> meshShader = ReadData(L"CubeMeshShader.cso");
		const std::vector<std::byte> pixelShader = ReadData(L"CubePixelShader.cso");
		m_pipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.PixelShader = pixelShader,
			.RenderTargetFormat = renderTargetFormat,
			.DepthFormat = c_depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back }, "Cube pipeline");
	}

	void WorldRenderer::SetOutputSize(uint32_t width, uint32_t height, uint32_t windowWidth, uint32_t windowHeight)
	{
		m_width = width;
		m_height = height;
		m_windowWidth = windowWidth;
		m_windowHeight = windowHeight;
		m_depthBuffer = m_device.CreateDepthBuffer(width, height, c_depthFormat, "Depth buffer");
	}

	void WorldRenderer::Render(RHI::CommandList& commandList, RHI::Texture& renderTarget, const Scene::World& world)
	{
		commandList.BeginEvent("Draw the world");

		commandList.TextureBarrier(renderTarget, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
		commandList.TextureBarrier(*m_depthBuffer, RHI::TextureState::Undefined, RHI::TextureState::DepthWrite);

		commandList.BeginRendering(renderTarget, c_backgroundColor, *m_depthBuffer);
		commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height) });
		commandList.SetScissorRect({ 0, 0, m_width, m_height });

		// shortcut: every frame walks all game objects and casts their components to find the camera and the meshes; keep lists
		// that the components register in when scenes grow to many game objects.
		if (const Scene::CameraComponent* const cameraComponent = FindCamera(world))
		{
			const Scene::Camera camera = cameraComponent->GetCamera();

			// A window that is taller than wide gets a wider angle, so the cube still fits.
			const float aspectRatio = static_cast<float>(m_width) / static_cast<float>(m_height);
			Scene::Camera lens = camera;
			if (aspectRatio < 1.0f)
			{
				lens.fovAngleY *= 2.0f;
			}
			const Math::Matrix4x4 view = Scene::ViewMatrix(camera);
			const Math::Matrix4x4 projection = Scene::ProjectionMatrix(lens, aspectRatio);
			Scene::CollectLights(world, m_lights);
			const EnvironmentPass::Lighting environment = m_environment.GetLighting(world);
			const FrameConstants frameConstants =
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
			};

			DrawConstants drawConstants =
			{
				.frameConstants = m_frameConstantsBuffer->Write(std::as_bytes(std::span(&frameConstants, 1))),
				.vertices = m_vertices->GetBindlessIndex(),
				.meshlets = m_meshlets->GetBindlessIndex(),
				.triangles = m_triangles->GetBindlessIndex(),
			};
			m_environment.DrawBackground(commandList, environment, drawConstants.frameConstants);
			commandList.SetPipeline(*m_pipeline);
			for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
			{
				for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
				{
					const Scene::MeshRenderer* const renderer = gameObject->GetComponent<Scene::MeshRenderer>();
					if (renderer == nullptr || !renderer->mesh.empty() || !gameObject->IsActiveInHierarchy())
					{
						continue;
					}
					drawConstants.model = Math::Transpose(gameObject->transform.GetWorldMatrix());
					commandList.SetDrawConstants(std::as_bytes(std::span(&drawConstants, 1)));
					commandList.DispatchMesh(static_cast<uint32_t>(std::size(c_meshlets)));
				}
			}
			m_meshes.Draw(commandList, world, drawConstants.frameConstants);
			m_sprites.DrawWorld(commandList, world, view, view * projection, camera.rotation);
		}
		m_sprites.DrawScreen(commandList, world, m_windowWidth, m_windowHeight);
		commandList.EndRendering();

		commandList.TextureBarrier(renderTarget, RHI::TextureState::RenderTarget, RHI::TextureState::Present);

		commandList.EndEvent();
	}
}
