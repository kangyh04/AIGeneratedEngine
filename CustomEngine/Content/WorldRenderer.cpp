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
		constexpr RHI::Color c_backgroundColor = { 0.392156899f, 0.584313750f, 0.929411829f, 1.0f };	// Cornflower blue.

		// These structures match the ones in CubeMeshShader.hlsl.
		struct Vertex
		{
			Math::Vector3 pos;
			Math::Vector3 color;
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

		constexpr Vertex c_vertices[] =
		{
			{ { -0.5f, -0.5f, -0.5f }, { 0.0f, 0.0f, 0.0f } },
			{ { -0.5f, -0.5f,  0.5f }, { 0.0f, 0.0f, 1.0f } },
			{ { -0.5f,  0.5f, -0.5f }, { 0.0f, 1.0f, 0.0f } },
			{ { -0.5f,  0.5f,  0.5f }, { 0.0f, 1.0f, 1.0f } },
			{ { 0.5f, -0.5f, -0.5f }, { 1.0f, 0.0f, 0.0f } },
			{ { 0.5f, -0.5f,  0.5f }, { 1.0f, 0.0f, 1.0f } },
			{ { 0.5f,  0.5f, -0.5f }, { 1.0f, 1.0f, 0.0f } },
			{ { 0.5f,  0.5f,  0.5f }, { 1.0f, 1.0f, 1.0f } },
		};

		// Three 8-bit vertex indices, counted from the first vertex of the meshlet.
		constexpr uint32_t PackTriangle(uint32_t a, uint32_t b, uint32_t c)
		{
			return a | (b << 8) | (c << 16);
		}

		constexpr uint32_t c_triangles[] =
		{
			PackTriangle(0, 2, 1), // -x
			PackTriangle(1, 2, 3),

			PackTriangle(4, 5, 6), // +x
			PackTriangle(5, 7, 6),

			PackTriangle(0, 1, 5), // -y
			PackTriangle(0, 5, 4),

			PackTriangle(2, 6, 7), // +y
			PackTriangle(2, 7, 3),

			PackTriangle(0, 4, 6), // -z
			PackTriangle(0, 6, 2),

			PackTriangle(1, 3, 7), // +z
			PackTriangle(1, 7, 5),
		};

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
		m_meshes(device, renderTargetFormat, c_depthFormat, assetRoot),
		m_sprites(device, renderTargetFormat, c_depthFormat, assetRoot)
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
			const FrameConstants frameConstants =
			{
				.view = Math::Transpose(view),
				.projection = Math::Transpose(projection),
			};

			commandList.SetPipeline(*m_pipeline);
			DrawConstants drawConstants =
			{
				.frameConstants = m_frameConstantsBuffer->Write(std::as_bytes(std::span(&frameConstants, 1))),
				.vertices = m_vertices->GetBindlessIndex(),
				.meshlets = m_meshlets->GetBindlessIndex(),
				.triangles = m_triangles->GetBindlessIndex(),
			};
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
