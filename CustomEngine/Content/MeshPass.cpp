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
			Math::Vector4 baseColor;
			uint32_t frameConstants;
			uint32_t vertices;
			uint32_t meshletVertices;
			uint32_t meshlets;
			uint32_t triangles;
			uint32_t firstMeshlet;
			uint32_t texture;
			uint32_t textureSampler;
			uint32_t skin;
			uint32_t jointMatrices;
		};
		static_assert(sizeof(MeshDrawConstants) <= RHI::c_maxDrawConstantsSize);

		constexpr uint32_t c_noTexture = UINT32_MAX;	// Matches c_noTexture in Mesh.hlsli.

		// The joint matrices of a skinned mesh, which SkinnedMeshShader.hlsl reads by joint index.
		using JointMatrices = std::array<Math::Matrix4x4, Meshes::c_maxJoints>;
		static_assert(sizeof(JointMatrices) <= RHI::c_maxPerFrameBufferSize);

		// The sRGB transfer function (IEC 61966-2-1).
		constexpr float c_srgbLinearLimit = 0.0031308f;
		constexpr float c_srgbLinearSlope = 12.92f;
		constexpr float c_srgbScale = 1.055f;
		constexpr float c_srgbOffset = 0.055f;
		constexpr float c_srgbExponent = 2.4f;

		// The render target takes sRGB values as they are (B8G8R8A8Unorm), and so do textures, which glTF gives in sRGB, but the base
		// color is linear, so it is encoded. Multiplying encoded values equals multiplying linear ones for a pure power curve and is
		// close to it for sRGB.
		Math::Vector4 EncodeSrgb(const Math::Vector4& color)
		{
			const auto encode = [](float value)
			{
				return value <= c_srgbLinearLimit ? value * c_srgbLinearSlope : c_srgbScale * std::pow(value, 1.0f / c_srgbExponent) - c_srgbOffset;
			};
			return { encode(color.x), encode(color.y), encode(color.z), color.w };
		}

		template <typename T>
		std::unique_ptr<RHI::Buffer> CreateBuffer(RHI::Device& device, const std::vector<T>& data, const std::string& mesh, std::string_view what)
		{
			return device.CreateBuffer(std::as_bytes(std::span(data)), sizeof(T), std::format("{} {}", mesh, what).c_str());
		}
	}

	MeshPass::MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, std::filesystem::path assetRoot) :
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
	}

	// shortcut: every frame walks all game objects to find the meshes, as WorldRenderer does for the cubes; keep lists that the
	// components register in when scenes grow to many game objects.
	void MeshPass::Draw(RHI::CommandList& commandList, const Scene::World& world, uint32_t frameConstants)
	{
		// The constants have all but those of the submeshes.
		const auto drawSubmeshes = [&](const LoadedMesh& mesh, MeshDrawConstants& constants)
		{
			for (const LoadedSubmesh& submesh : mesh.submeshes)
			{
				constants.baseColor = submesh.baseColor;
				constants.texture = submesh.texture != nullptr ? submesh.texture->GetBindlessIndex() : c_noTexture;
				// A dispatch has at most c_maxMeshGroupCount groups, so a submesh with more meshlets takes several.
				for (uint32_t drawn = 0; drawn < submesh.meshletCount; drawn += RHI::c_maxMeshGroupCount)
				{
					constants.firstMeshlet = submesh.firstMeshlet + drawn;
					commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
					commandList.DispatchMesh(std::min(submesh.meshletCount - drawn, RHI::c_maxMeshGroupCount));
				}
			}
		};

		commandList.BeginEvent("Draw meshes");
		commandList.SetPipeline(*m_pipeline);
		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				const Scene::MeshRenderer* const renderer = gameObject->GetComponent<Scene::MeshRenderer>();
				if (renderer == nullptr || renderer->mesh.empty() || !gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				const LoadedMesh& mesh = GetMesh(renderer->mesh);
				MeshDrawConstants constants =
				{
					.model = Math::Transpose(gameObject->transform.GetWorldMatrix()),
					.frameConstants = frameConstants,
					.vertices = mesh.vertices->GetBindlessIndex(),
					.meshletVertices = mesh.meshletVertices->GetBindlessIndex(),
					.meshlets = mesh.meshlets->GetBindlessIndex(),
					.triangles = mesh.triangles->GetBindlessIndex(),
					.textureSampler = RHI::c_linearClampSampler,
				};
				drawSubmeshes(mesh, constants);
			}
		}

		commandList.SetPipeline(*m_skinnedPipeline);
		size_t skinnedCount = 0;
		std::vector<Meshes::JointPose> bindPoses;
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

				if (skinnedCount == m_jointBuffers.size())
				{
					m_jointBuffers.push_back(m_device.CreatePerFrameBuffer(sizeof(Math::Matrix4x4), Meshes::c_maxJoints,
						std::format("Joint matrices {}", skinnedCount).c_str()));
				}
				MeshDrawConstants constants =
				{
					.model = Math::Transpose(gameObject->transform.GetWorldMatrix()),
					.frameConstants = frameConstants,
					.vertices = mesh.vertices->GetBindlessIndex(),
					.meshletVertices = mesh.meshletVertices->GetBindlessIndex(),
					.meshlets = mesh.meshlets->GetBindlessIndex(),
					.triangles = mesh.triangles->GetBindlessIndex(),
					.textureSampler = RHI::c_linearClampSampler,
					.skin = mesh.skin->GetBindlessIndex(),
					.jointMatrices = m_jointBuffers[skinnedCount]->Write(std::as_bytes(std::span(matrices))),
				};
				skinnedCount++;
				drawSubmeshes(mesh, constants);
			}
		}
		commandList.EndEvent();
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
		for (const Meshes::Submesh& submesh : data.submeshes)
		{
			mesh.submeshes.push_back({ submesh.firstMeshlet, submesh.meshletCount, EncodeSrgb(submesh.baseColor),
				submesh.texture.empty() ? nullptr : &GetTexture(submesh.texture) });
		}
		return m_meshes.emplace(path, std::move(mesh)).first->second;
	}

	const RHI::SampledTexture& MeshPass::GetTexture(const std::string& path)
	{
		if (const auto found = m_textures.find(path); found != m_textures.end())
		{
			return *found->second;
		}
		const Sprites::Image image = Sprites::LoadPngFile(Scene::AssetFilePath(m_assetRoot, path), RHI::c_maxTextureSize);
		return *m_textures.emplace(path, m_device.CreateTexture(image.width, image.height, image.pixels, path.c_str())).first->second;
	}
}
