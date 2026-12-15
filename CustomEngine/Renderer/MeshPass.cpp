#include "pch.h"
#include "MeshPass.h"

#include "..\Common\Win32Helper.h"
#include "..\Meshes\MeshFile.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Textures\TextureFile.h"

#include <iterator>

namespace CustomEngine
{
	namespace
	{
		// Matches MeshDrawConstants in Mesh.hlsli.
		struct MeshDrawConstants
		{
			InstanceDraw instances;
			uint32_t frameConstants;
			uint32_t vertices;
			uint32_t meshletVertices;
			uint32_t meshlets;
			uint32_t triangles;
			uint32_t firstMeshlet;
			uint32_t materials;
			uint32_t material;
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
			uint32_t baseColorSampler;
			uint32_t metallicRoughnessSampler;
			uint32_t normalSampler;
			uint32_t emissiveSampler;
			uint32_t occlusionSampler;
		};
		static_assert(sizeof(MeshMaterial) == 96);

		uint32_t SamplerOf(const Meshes::TextureWraps& wraps)
		{
			return RHI::AnisotropicSampler(wraps.u, wraps.v);
		}

		template <typename T>
		std::unique_ptr<RHI::Buffer> CreateBuffer(RHI::Device& device, const std::vector<T>& data, const std::string& mesh, std::string_view what)
		{
			return device.CreateBuffer(std::as_bytes(std::span(data)), sizeof(T), std::format("{} {}", mesh, what).c_str());
		}
	}

	MeshPass::MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount, RHI::Format shadowFormat,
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
			.Cull = RHI::CullMode::Back,
			.SampleCount = sampleCount }, "Static mesh pipeline");
		const std::vector<std::byte> skinnedMeshShader = ReadData(L"SkinnedMeshShader.cso");
		m_skinnedPipeline = device.CreateGraphicsPipeline({
			.MeshShader = skinnedMeshShader,
			.PixelShader = pixelShader,
			.RenderTargetFormat = renderTargetFormat,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back,
			.SampleCount = sampleCount }, "Skinned mesh pipeline");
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
		m_depthPipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back }, "Static mesh depth pipeline");
		m_skinnedDepthPipeline = device.CreateGraphicsPipeline({
			.MeshShader = skinnedMeshShader,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::Back }, "Skinned mesh depth pipeline");
	}

	// shortcut: poses every skinned mesh of the game objects in every frame, also those that no pass draws; pose only those that
	// a view holds if many skinned meshes stand outside the views.
	void MeshPass::Prepare(std::span<Scene::GameObject* const> gameObjects)
	{
		m_staticInstances.clear();
		m_skinnedInstances.clear();
		m_jointMatrices.clear();
		std::vector<Meshes::JointPose> bindPoses;
		for (uint32_t index = 0; index < gameObjects.size(); index++)
		{
			Scene::GameObject& gameObject = *gameObjects[index];
			const Scene::MeshRenderer* const renderer = gameObject.GetComponent<Scene::MeshRenderer>();
			if (renderer == nullptr || renderer->mesh.empty())
			{
				continue;
			}
			const LoadedMesh& mesh = GetMesh(renderer->mesh);
			const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
			if (const Scene::MeshInstances* const objects = gameObject.GetComponent<Scene::MeshInstances>())
			{
				const uint32_t count = objects->GetCount();
				for (uint32_t object = 0; object < count; object++)
				{
					m_staticInstances.push_back({ index, object, &mesh, Math::Transpose(objects->GetLocalMatrix(object) * world), 0, objects->castShadows });
				}
			}
			else
			{
				m_staticInstances.push_back({ index, c_noObject, &mesh, Math::Transpose(world), 0, true });
			}
		}

		for (uint32_t index = 0; index < gameObjects.size(); index++)
		{
			Scene::GameObject& gameObject = *gameObjects[index];
			const Scene::SkinnedMeshRenderer* const renderer = gameObject.GetComponent<Scene::SkinnedMeshRenderer>();
			if (renderer == nullptr)
			{
				continue;
			}
			if (gameObject.GetComponent<Scene::MeshInstances>() != nullptr)
			{
				throw std::logic_error(std::format("The game object \"{}\" has a MeshInstances and a SkinnedMeshRenderer, which its objects do not "
					"copy.", gameObject.name));
			}
			if (renderer->mesh.empty())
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
			const size_t firstJoint = m_jointMatrices.size();
			m_jointMatrices.resize(firstJoint + joints.size());
			const std::span<Math::Matrix4x4> jointMatrices = std::span(m_jointMatrices).subspan(firstJoint);
			Meshes::ComputeJointMatrices(mesh.skeleton, poses, jointMatrices);
			for (Math::Matrix4x4& matrix : jointMatrices)
			{
				matrix = Math::Transpose(matrix);
			}
			m_skinnedInstances.push_back({ index, c_noObject, &mesh, Math::Transpose(gameObject.transform.GetWorldMatrix()),
				static_cast<uint32_t>(firstJoint), true });
		}
		if (!m_jointMatrices.empty())
		{
			m_jointMatricesIndex = m_jointBuffer.Write(m_device, m_jointMatrices);
		}
	}

	void MeshPass::AddInstances(InstanceCulling& instances, Spatial::SpatialModule& spatial)
	{
		AddBatches(instances, spatial, m_staticInstances, m_staticBatches);
		AddBatches(instances, spatial, m_skinnedInstances, m_skinnedBatches);
	}

	// Puts the instances of each mesh that cast shadows or not together, in the order in which they first come.
	void MeshPass::AddBatches(InstanceCulling& instances, Spatial::SpatialModule& spatial, std::span<const MeshInstance> meshInstances,
		std::vector<MeshBatch>& batches)
	{
		const std::span<const Spatial::Bounds> bounds = spatial.GetBounds();
		std::vector<std::pair<std::pair<const LoadedMesh*, bool>, std::vector<Instance>>> meshes;
		std::map<std::pair<const LoadedMesh*, bool>, size_t> places;
		std::span<const Spatial::Bounds> objectBounds;
		uint32_t objectBoundsIndex = c_noObject;
		for (const MeshInstance& instance : meshInstances)
		{
			const auto key = std::pair(instance.mesh, instance.castsShadows);
			const auto [place, added] = places.try_emplace(key, meshes.size());
			if (added)
			{
				meshes.push_back({ key, {} });
			}
			if (instance.object != c_noObject && instance.index != objectBoundsIndex)
			{
				objectBounds = spatial.GetInstanceBounds(instance.index);
				objectBoundsIndex = instance.index;
			}
			const Spatial::Bounds& box = instance.object == c_noObject ? bounds[instance.index] : objectBounds[instance.object];
			meshes[place->second].second.push_back({ instance.model, box.min, instance.firstJoint, box.max });
		}

		batches.clear();
		for (const auto& [key, ofMesh] : meshes)
		{
			for (const InstanceCulling::Batch& batch : instances.Add(ofMesh, key.first->meshletCounts))
			{
				batches.push_back({ key.first, key.second, batch });
			}
		}
	}

	void MeshPass::Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view)
	{
		commandList.BeginEvent("Draw meshes");
		Draw(commandList, frameConstants, instances, view, *m_pipeline, *m_skinnedPipeline, false);
		commandList.EndEvent();
	}

	void MeshPass::DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view)
	{
		commandList.BeginEvent("Draw meshes into the shadow map");
		Draw(commandList, frameConstants, instances, view, *m_shadowPipeline, *m_skinnedShadowPipeline, true);
		commandList.EndEvent();
	}

	void MeshPass::DrawDepth(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view)
	{
		Draw(commandList, frameConstants, instances, view, *m_depthPipeline, *m_skinnedDepthPipeline, false);
	}

	void MeshPass::Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view,
		const RHI::GraphicsPipeline& pipeline, const RHI::GraphicsPipeline& skinnedPipeline, bool shadows)
	{
		const auto drawMeshes = [&](std::span<const MeshBatch> batches, bool skinned)
		{
			for (const MeshBatch& meshBatch : batches)
			{
				// shortcut: InstanceCulling::Cull still tests these for the shadow views; let a batch skip views if that time shows.
				if (shadows && !meshBatch.castsShadows)
				{
					continue;
				}
				const LoadedMesh& mesh = *meshBatch.mesh;
				MeshDrawConstants constants =
				{
					.instances = instances.GetInstanceDraw(meshBatch.batch, view),
					.frameConstants = frameConstants,
					.vertices = mesh.vertices->GetBindlessIndex(),
					.meshletVertices = mesh.meshletVertices->GetBindlessIndex(),
					.meshlets = mesh.meshlets->GetBindlessIndex(),
					.triangles = mesh.triangles->GetBindlessIndex(),
					.materials = mesh.materials->GetBindlessIndex(),
					.skin = skinned ? mesh.skin->GetBindlessIndex() : 0,
					.jointMatrices = m_jointMatricesIndex,
				};
				for (uint32_t index = 0; index < mesh.draws.size(); index++)
				{
					constants.firstMeshlet = mesh.draws[index].firstMeshlet;
					constants.material = mesh.draws[index].material;
					commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
					instances.Draw(commandList, meshBatch.batch, view, index);
				}
			}
		};

		commandList.SetPipeline(pipeline);
		drawMeshes(m_staticBatches, false);
		commandList.SetPipeline(skinnedPipeline);
		drawMeshes(m_skinnedBatches, true);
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
			// A dispatch has at most c_maxMeshGroupCount groups, so a submesh with more meshlets takes several.
			for (uint32_t drawn = 0; drawn < submesh.meshletCount; drawn += RHI::c_maxMeshGroupCount)
			{
				mesh.draws.push_back({ submesh.firstMeshlet + drawn, static_cast<uint32_t>(materials.size()) });
				mesh.meshletCounts.push_back(std::min(submesh.meshletCount - drawn, RHI::c_maxMeshGroupCount));
			}
			// glTF 2.0 §3.9: the colors are sRGB, the other textures linear.
			materials.push_back({
				.baseColor = submesh.baseColor,
				.emissive = submesh.emissive,
				.metallic = submesh.metallic,
				.roughness = submesh.roughness,
				.normalScale = submesh.normalScale,
				.baseColorTexture = GetTexture(submesh.texture, true),
				.metallicRoughnessTexture = GetTexture(submesh.metallicRoughnessTexture, false),
				.normalTexture = GetTexture(submesh.normalTexture, false),
				.emissiveTexture = GetTexture(submesh.emissiveTexture, true),
				.occlusionTexture = GetTexture(submesh.occlusionTexture, false),
				.occlusionStrength = submesh.occlusionStrength,
				.baseColorSampler = SamplerOf(submesh.textureWraps),
				.metallicRoughnessSampler = SamplerOf(submesh.metallicRoughnessWraps),
				.normalSampler = SamplerOf(submesh.normalWraps),
				.emissiveSampler = SamplerOf(submesh.emissiveWraps),
				.occlusionSampler = SamplerOf(submesh.occlusionWraps),
			});
		}
		mesh.materials = CreateBuffer(m_device, materials, path, "materials");
		return m_meshes.emplace(path, std::move(mesh)).first->second;
	}

	uint32_t MeshPass::GetTexture(const std::string& path, bool colors)
	{
		if (path.empty())
		{
			return c_noTexture;
		}
		std::pair<std::string, bool> key = { path, colors };
		if (const auto found = m_textures.find(key); found != m_textures.end())
		{
			return found->second->GetBindlessIndex();
		}
		const Textures::TextureData data = Textures::LoadTextureFile(Scene::AssetFilePath(m_assetRoot, path));
		const bool srgb = data.format == RHI::Format::BC7Srgb || data.format == RHI::Format::R8G8B8A8Srgb;
		if (data.sliceCount != 1 || srgb != colors)
		{
			throw std::runtime_error(std::format("The texture {} of a mesh is not one image of {}.", path, colors ? "colors" : "linear data"));
		}
		const std::unique_ptr<RHI::SampledTexture>& texture = m_textures.emplace(std::move(key), m_device.CreateTextureArray(data.width, data.height,
			data.sliceCount, data.mipCount, data.format, data.texels, path.c_str())).first->second;
		return texture->GetBindlessIndex();
	}
}
