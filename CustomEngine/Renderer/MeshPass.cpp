#include "pch.h"
#include "MeshPass.h"

#include "..\Common\Win32Helper.h"
#include "..\Meshes\MeshFile.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Sprites\Png.h"

#include <array>
#include <iterator>

namespace CustomEngine
{
	namespace
	{
		// Matches MeshDrawConstants in Mesh.hlsli.
		struct MeshDrawConstants
		{
			Math::Matrix4x4 model;	// Transposed, because shaders read matrices column by column.
			uint32_t frameConstants;
			uint32_t vertices;
			uint32_t meshletVertices;
			uint32_t meshlets;
			uint32_t triangles;
			uint32_t firstMeshlet;
			uint32_t materials;
			uint32_t material;
			uint32_t textureSampler;
			uint32_t skin;
			uint32_t jointMatrices;
		};
		static_assert(sizeof(MeshDrawConstants) <= RHI::c_maxDrawConstantsSize);

		constexpr uint32_t c_noTexture = UINT32_MAX;	// Matches c_noTexture in Mesh.hlsli.

		// Matches Material in Mesh.hlsli.
		struct MeshMaterial
		{
			Math::Vector4 baseColor;
			Math::Vector3 emissive;
			float metallic;
			float roughness;
			float normalScale;
			uint32_t baseColorTexture;
			uint32_t metallicRoughnessTexture;
			uint32_t normalTexture;
			uint32_t emissiveTexture;
			uint32_t occlusionTexture;
			float occlusionStrength;
		};
		static_assert(sizeof(MeshMaterial) == 64);

		// The joint matrices of a skinned mesh, which SkinnedMeshShader.hlsl reads by joint index.
		using JointMatrices = std::array<Math::Matrix4x4, Meshes::c_maxJoints>;
		static_assert(sizeof(JointMatrices) <= RHI::c_maxPerFrameBufferSize);

		template <typename T>
		std::unique_ptr<RHI::Buffer> CreateBuffer(RHI::Device& device, const std::vector<T>& data, const std::string& mesh, std::string_view what)
		{
			return device.CreateBuffer(std::as_bytes(std::span(data)), sizeof(T), std::format("{} {}", mesh, what).c_str());
		}
	}

	MeshPass::MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, RHI::Format shadowFormat,
		const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot) :
		m_device(device),
		m_assetRoot(std::move(assetRoot))
	{
		const std::vector<std::byte> meshShader = ReadData(L"StaticMeshShader.cso");
		const std::vector<std::byte> pixelShader = ReadData(L"MeshPixelShader.cso");
		m_pipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.PixelShader = pixelShader,
			.RenderTargetFormat = renderTargetFormat,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back }, "Static mesh pipeline");
		const std::vector<std::byte> skinnedMeshShader = ReadData(L"SkinnedMeshShader.cso");
		m_skinnedPipeline = device.CreateGraphicsPipeline({
			.MeshShader = skinnedMeshShader,
			.PixelShader = pixelShader,
			.RenderTargetFormat = renderTargetFormat,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back }, "Skinned mesh pipeline");
		m_shadowPipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.DepthFormat = shadowFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back,
			.Bias = shadowBias }, "Static mesh shadow pipeline");
		m_skinnedShadowPipeline = device.CreateGraphicsPipeline({
			.MeshShader = skinnedMeshShader,
			.DepthFormat = shadowFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back,
			.Bias = shadowBias }, "Skinned mesh shadow pipeline");
	}

	// shortcut: every frame walks all game objects to find the meshes, as WorldRenderer does for the cubes; keep lists that the
	// components register in when scenes grow to many game objects.
	void MeshPass::Prepare(const Scene::World& world)
	{
		m_staticDraws.clear();
		m_skinnedDraws.clear();
		std::vector<Meshes::JointPose> bindPoses;
		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				if (!gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				const Scene::MeshRenderer* const renderer = gameObject->GetComponent<Scene::MeshRenderer>();
				if (renderer != nullptr && !renderer->mesh.empty())
				{
					m_staticDraws.push_back({ &GetMesh(renderer->mesh), Math::Transpose(gameObject->transform.GetWorldMatrix()), 0 });
				}
			}
		}

		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				const Scene::SkinnedMeshRenderer* const renderer = gameObject->GetComponent<Scene::SkinnedMeshRenderer>();
				if (renderer == nullptr || renderer->mesh.empty() || !gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				const LoadedMesh& mesh = GetMesh(renderer->mesh);
				const std::vector<Meshes::Joint>& joints = mesh.skeleton.joints;
				if (joints.empty())
				{
					throw std::runtime_error(std::format("The mesh {} of a SkinnedMeshRenderer has no skeleton.", renderer->mesh));
				}
				std::span<const Meshes::JointPose> poses = renderer->poses;
				if (renderer->poseMesh != renderer->mesh || poses.size() != joints.size())
				{
					bindPoses.clear();
					std::ranges::transform(joints, std::back_inserter(bindPoses), &Meshes::Joint::bind);
					poses = bindPoses;
				}
				// shortcut: writes all c_maxJoints matrices (16 KiB) of every skinned mesh in every frame, whatever its joint count; size
				// the buffers by the skeleton when many skinned meshes draw.
				JointMatrices matrices = {};
				const std::span<Math::Matrix4x4> jointMatrices = std::span(matrices).first(joints.size());
				Meshes::ComputeJointMatrices(mesh.skeleton, poses, jointMatrices);
				for (Math::Matrix4x4& matrix : jointMatrices)
				{
					matrix = Math::Transpose(matrix);
				}

				const size_t skinnedCount = m_skinnedDraws.size();
				if (skinnedCount == m_jointBuffers.size())
				{
					m_jointBuffers.push_back(m_device.CreatePerFrameBuffer(sizeof(Math::Matrix4x4), Meshes::c_maxJoints,
						std::format("Joint matrices {}", skinnedCount).c_str()));
				}
				m_skinnedDraws.push_back({ &mesh, Math::Transpose(gameObject->transform.GetWorldMatrix()),
					m_jointBuffers[skinnedCount]->Write(std::as_bytes(std::span(matrices))) });
			}
		}
	}

	void MeshPass::Draw(RHI::CommandList& commandList, uint32_t frameConstants)
	{
		commandList.BeginEvent("Draw meshes");
		Draw(commandList, frameConstants, *m_pipeline, *m_skinnedPipeline);
		commandList.EndEvent();
	}

	void MeshPass::DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants)
	{
		commandList.BeginEvent("Draw meshes into the shadow map");
		Draw(commandList, frameConstants, *m_shadowPipeline, *m_skinnedShadowPipeline);
		commandList.EndEvent();
	}

	void MeshPass::Draw(RHI::CommandList& commandList, uint32_t frameConstants, const RHI::GraphicsPipeline& pipeline,
		const RHI::GraphicsPipeline& skinnedPipeline)
	{
		const auto drawMeshes = [&](std::span<const MeshDraw> draws, bool skinned)
		{
			for (const MeshDraw& draw : draws)
			{
				const LoadedMesh& mesh = *draw.mesh;
				MeshDrawConstants constants =
				{
					.model = draw.model,
					.frameConstants = frameConstants,
					.vertices = mesh.vertices->GetBindlessIndex(),
					.meshletVertices = mesh.meshletVertices->GetBindlessIndex(),
					.meshlets = mesh.meshlets->GetBindlessIndex(),
					.triangles = mesh.triangles->GetBindlessIndex(),
					.materials = mesh.materials->GetBindlessIndex(),
					.textureSampler = RHI::c_linearClampSampler,
					.skin = skinned ? mesh.skin->GetBindlessIndex() : 0,
					.jointMatrices = draw.jointMatrices,
				};
				for (uint32_t index = 0; index < mesh.submeshes.size(); index++)
				{
					const LoadedSubmesh& submesh = mesh.submeshes[index];
					constants.material = index;
					// A dispatch has at most c_maxMeshGroupCount groups, so a submesh with more meshlets takes several.
					for (uint32_t drawn = 0; drawn < submesh.meshletCount; drawn += RHI::c_maxMeshGroupCount)
					{
						constants.firstMeshlet = submesh.firstMeshlet + drawn;
						commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
						commandList.DispatchMesh(std::min(submesh.meshletCount - drawn, RHI::c_maxMeshGroupCount));
					}
				}
			}
		};

		commandList.SetPipeline(pipeline);
		drawMeshes(m_staticDraws, false);
		commandList.SetPipeline(skinnedPipeline);
		drawMeshes(m_skinnedDraws, true);
	}

	const MeshPass::LoadedMesh& MeshPass::GetMesh(const std::string& path)
	{
		if (const auto found = m_meshes.find(path); found != m_meshes.end())
		{
			return found->second;
		}
		Meshes::MeshData data = Meshes::LoadMeshFile(Scene::AssetFilePath(m_assetRoot, path));
		LoadedMesh mesh =
		{
			.vertices = CreateBuffer(m_device, data.vertices, path, "vertices"),
			.meshletVertices = CreateBuffer(m_device, data.meshletVertices, path, "meshlet vertices"),
			.triangles = CreateBuffer(m_device, data.triangles, path, "triangles"),
			.meshlets = CreateBuffer(m_device, data.meshlets, path, "meshlets"),
			.skin = data.skin.empty() ? nullptr : CreateBuffer(m_device, data.skin, path, "skin vertices"),
			.skeleton = std::move(data.skeleton),
		};
		std::vector<MeshMaterial> materials;
		for (const Meshes::Submesh& submesh : data.submeshes)
		{
			mesh.submeshes.push_back({ submesh.firstMeshlet, submesh.meshletCount });
			// glTF 2.0 §3.9: the colors are sRGB, the other textures linear.
			materials.push_back({
				.baseColor = submesh.baseColor,
				.emissive = submesh.emissive,
				.metallic = submesh.metallic,
				.roughness = submesh.roughness,
				.normalScale = submesh.normalScale,
				.baseColorTexture = GetTexture(submesh.texture, RHI::Format::R8G8B8A8Srgb),
				.metallicRoughnessTexture = GetTexture(submesh.metallicRoughnessTexture, RHI::Format::R8G8B8A8Unorm),
				.normalTexture = GetTexture(submesh.normalTexture, RHI::Format::R8G8B8A8Unorm),
				.emissiveTexture = GetTexture(submesh.emissiveTexture, RHI::Format::R8G8B8A8Srgb),
				.occlusionTexture = GetTexture(submesh.occlusionTexture, RHI::Format::R8G8B8A8Unorm),
				.occlusionStrength = submesh.occlusionStrength,
			});
		}
		mesh.materials = CreateBuffer(m_device, materials, path, "materials");
		return m_meshes.emplace(path, std::move(mesh)).first->second;
	}

	uint32_t MeshPass::GetTexture(const std::string& path, RHI::Format format)
	{
		if (path.empty())
		{
			return c_noTexture;
		}
		std::pair<std::string, RHI::Format> key = { path, format };
		if (const auto found = m_textures.find(key); found != m_textures.end())
		{
			return found->second->GetBindlessIndex();
		}
		// Opaque surfaces and data keep the color of every pixel as the file has it.
		const Sprites::Image image = Sprites::LoadPngFile(Scene::AssetFilePath(m_assetRoot, path), RHI::c_maxTextureSize, Sprites::PngAlpha::Straight);
		const std::unique_ptr<RHI::SampledTexture>& texture = m_textures.emplace(std::move(key), m_device.CreateTexture(image.width, image.height,
			format, image.pixels, path.c_str())).first->second;
		return texture->GetBindlessIndex();
	}
}
