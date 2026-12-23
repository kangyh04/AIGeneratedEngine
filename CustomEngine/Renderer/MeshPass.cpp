#include "pch.h"
#include "MeshPass.h"

#include "..\Common\Win32Helper.h"
#include "..\Meshes\MeshFile.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Textures\TextureFile.h"

#include <cassert>
#include <cstring>
#include <iterator>
#include <optional>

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
			uint32_t meshletCount;
			uint32_t meshletBounds;
			uint32_t views;
			uint32_t view;
			uint32_t cullMeshlets;
			uint32_t drawnMeshlets;
		};
		static_assert(sizeof(MeshDrawConstants) <= RHI::c_maxDrawConstantsSize);

		// These match MeshletCulling.hlsli.
		constexpr uint32_t c_meshletsPerTask = 32;
		constexpr uint32_t c_noCounter = UINT32_MAX;
		static_assert(sizeof(Meshes::MeshletBounds) == 32);

		// Matches ClearCountConstants in ClearCountComputeShader.hlsl.
		struct ClearCountConstants
		{
			uint32_t count;
		};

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
		const std::vector<std::byte> taskShader = ReadData(L"StaticMeshTaskShader.cso");
		const std::vector<std::byte> meshShader = ReadData(L"StaticMeshShader.cso");
		const std::vector<std::byte> pixelShader = ReadData(L"MeshPixelShader.cso");
		m_pipeline = device.CreateGraphicsPipeline({
			.TaskShader = taskShader,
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
			.TaskShader = taskShader,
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
			.TaskShader = taskShader,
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
		m_clearCountPipeline = device.CreateComputePipeline(ReadData(L"ClearCountComputeShader.cso"), "Clear count pipeline");
		m_drawnMeshlets = device.CreateWritableBuffer(sizeof(uint32_t), 1, {}, "Drawn meshlets");
		m_drawnMeshletsReadback = device.CreateReadbackBuffer(sizeof(uint32_t), "Drawn meshlets readback");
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
			if (renderer == nullptr || !renderer->enabled || renderer->mesh.empty())
			{
				continue;
			}
			const LoadedMesh& mesh = GetMesh(renderer->mesh);
			const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
			const uint32_t emissive = PackEmissive(renderer->emissive);
			if (const Scene::MeshInstances* const objects = gameObject.GetComponent<Scene::MeshInstances>())
			{
				const uint32_t count = objects->GetCount();
				for (uint32_t object = 0; object < count; object++)
				{
					m_staticInstances.push_back({ index, object, &mesh, Math::Transpose(objects->GetLocalMatrix(object) * world), 0,
						objects->castShadows, emissive });
				}
			}
			else
			{
				m_staticInstances.push_back({ index, c_noObject, &mesh, Math::Transpose(world), 0, true, emissive });
			}
		}

		for (uint32_t index = 0; index < gameObjects.size(); index++)
		{
			Scene::GameObject& gameObject = *gameObjects[index];
			const Scene::SkinnedMeshRenderer* const renderer = gameObject.GetComponent<Scene::SkinnedMeshRenderer>();
			if (renderer == nullptr || !renderer->enabled)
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
				static_cast<uint32_t>(firstJoint), renderer->castShadows });
		}
		if (!m_jointMatrices.empty())
		{
			m_jointMatricesIndex = m_jointBuffer.Write(m_device, m_jointMatrices);
		}
	}

	void MeshPass::AddInstances(InstanceCulling& instances, Spatial::SpatialModule& spatial)
	{
		AddBatches(instances, spatial, m_staticInstances, false, m_staticBatches);
		AddBatches(instances, spatial, m_skinnedInstances, true, m_skinnedBatches);
		m_meshletCount = 0;
		for (const MeshInstance& instance : m_staticInstances)
		{
			m_meshletCount += instance.mesh->meshletCount;
		}
	}

	void MeshPass::BeginViews(RHI::CommandList& commandList, std::span<const Math::Matrix4x4> viewProjections, std::span<const Math::Vector4> eyes,
		bool cullMeshlets)
	{
		assert(viewProjections.size() == eyes.size());
		m_views.clear();
		for (size_t view = 0; view < viewProjections.size(); view++)
		{
			m_views.push_back({ Spatial::ToFrustum(viewProjections[view]), eyes[view] });
		}
		m_viewsIndex = m_viewBuffer.Write(m_device, m_views);
		m_cullMeshlets = cullMeshlets;

		const ClearCountConstants constants = { m_drawnMeshlets->GetWritableIndex() };
		commandList.SetPipeline(*m_clearCountPipeline);
		commandList.SetComputeConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.Dispatch(1, 1, 1);
		commandList.BufferBarrier(*m_drawnMeshlets, RHI::BufferState::ComputeReadWrite, RHI::BufferState::DrawReadWrite);
	}

	void MeshPass::EndCount(RHI::CommandList& commandList)
	{
		commandList.BufferBarrier(*m_drawnMeshlets, RHI::BufferState::DrawReadWrite, RHI::BufferState::CopySource);
		commandList.CopyToReadback(*m_drawnMeshlets, *m_drawnMeshletsReadback);
	}

	MeshPass::MeshletStats MeshPass::GetMeshletStats()
	{
		if (const std::optional<std::vector<std::byte>> drawn = m_drawnMeshletsReadback->Read())
		{
			std::memcpy(&m_lastDrawnMeshlets, drawn->data(), sizeof(m_lastDrawnMeshlets));
		}
		return { m_lastDrawnMeshlets, m_meshletCount };
	}

	// Puts the instances of each mesh that cast shadows or not together, in the order in which they first come.
	void MeshPass::AddBatches(InstanceCulling& instances, Spatial::SpatialModule& spatial, std::span<const MeshInstance> meshInstances,
		bool skinned, std::vector<MeshBatch>& batches)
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
			meshes[place->second].second.push_back({ instance.model, box.min, instance.firstJoint, box.max, instance.emissive });
		}

		batches.clear();
		for (const auto& [key, ofMesh] : meshes)
		{
			for (const InstanceCulling::Batch& batch : instances.Add(ofMesh, skinned ? key.first->meshletCounts : key.first->taskGroupCounts))
			{
				batches.push_back({ key.first, key.second, batch });
			}
		}
	}

	void MeshPass::Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view)
	{
		commandList.BeginEvent("Draw meshes");
		Draw(commandList, frameConstants, instances, view, *m_pipeline, *m_skinnedPipeline, false, true);
		commandList.EndEvent();
	}

	void MeshPass::DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view)
	{
		commandList.BeginEvent("Draw meshes into the shadow map");
		Draw(commandList, frameConstants, instances, view, *m_shadowPipeline, *m_skinnedShadowPipeline, true, false);
		commandList.EndEvent();
	}

	void MeshPass::DrawDepth(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view)
	{
		Draw(commandList, frameConstants, instances, view, *m_depthPipeline, *m_skinnedDepthPipeline, false, false);
	}

	void MeshPass::Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view,
		const RHI::GraphicsPipeline& pipeline, const RHI::GraphicsPipeline& skinnedPipeline, bool shadows, bool count)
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
					.meshletBounds = mesh.meshletBounds->GetBindlessIndex(),
					.views = m_viewsIndex,
					.view = view,
					.cullMeshlets = m_cullMeshlets ? 1u : 0u,
					.drawnMeshlets = count && !skinned ? m_drawnMeshlets->GetWritableIndex() : c_noCounter,
				};
				for (uint32_t index = 0; index < mesh.draws.size(); index++)
				{
					constants.firstMeshlet = mesh.draws[index].firstMeshlet;
					constants.material = mesh.draws[index].material;
					constants.meshletCount = mesh.meshletCounts[index];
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
			.meshletBounds = CreateBuffer(m_device, data.meshletBounds, path, "meshlet bounds"),
			.skin = data.skin.empty() ? nullptr : CreateBuffer(m_device, data.skin, path, "skin vertices"),
			.meshletCount = static_cast<uint32_t>(data.meshlets.size()),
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
				mesh.taskGroupCounts.push_back((mesh.meshletCounts.back() + c_meshletsPerTask - 1) / c_meshletsPerTask);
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
