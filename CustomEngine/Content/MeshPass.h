#pragma once

#include "Meshes\Skeleton.h"
#include "RHI\Device.h"
#include "Scene\World.h"

#include <map>
#include <vector>

namespace CustomEngine
{
	// Draws the Scene::MeshRenderer components with a mesh file (Meshes\MeshFile.h) and the Scene::SkinnedMeshRenderer components
	// of the active game objects of a world, one mesh shader group per meshlet, lit by the lights and the environment of the frame
	// (Lighting.hlsli); a skinned mesh in the pose of its joints, or in the bind pose while the component has no poses for its mesh.
	// Loads each mesh and each texture once, when a frame first needs it, so a new device needs a new pass. Throws
	// std::runtime_error for a mesh or a texture that cannot be loaded, or a mesh without a skeleton in a SkinnedMeshRenderer.
	class MeshPass
	{
	public:
		// The device must outlive the pass. The shadow format and bias are those of the shadow map that DrawShadows draws into.
		MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, RHI::Format shadowFormat,
			const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot);

		// Finds the meshes of the world and poses the skinned ones for the frame. Once per frame, before Draw and DrawShadows.
		void Prepare(const Scene::World& world);

		// Between BeginRendering and EndRendering with the opaque meshes, testing and writing depth. frameConstants is the bindless
		// index of the camera and the lights of the frame (FrameConstants of Frame.hlsli).
		void Draw(RHI::CommandList& commandList, uint32_t frameConstants);

		// Between BeginRendering and EndRendering of a slice of a shadow map: only the depth of the meshes, through the view and
		// projection of the frame constants.
		void DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants);

	private:
		struct LoadedSubmesh
		{
			uint32_t firstMeshlet;
			uint32_t meshletCount;
		};

		struct LoadedMesh
		{
			std::unique_ptr<RHI::Buffer> vertices;
			std::unique_ptr<RHI::Buffer> meshletVertices;
			std::unique_ptr<RHI::Buffer> triangles;
			std::unique_ptr<RHI::Buffer> meshlets;
			std::unique_ptr<RHI::Buffer> skin;		// nullptr for a static mesh.
			std::unique_ptr<RHI::Buffer> materials;	// One for each submesh, in their order.
			std::vector<LoadedSubmesh> submeshes;
			Meshes::Skeleton skeleton;
		};

		// A mesh of the frame, its world matrix transposed for shaders and, for a skinned mesh, the bindless index of its joint
		// matrices in the frame.
		struct MeshDraw
		{
			const LoadedMesh* mesh;
			Math::Matrix4x4 model;
			uint32_t jointMatrices;
		};

		void Draw(RHI::CommandList& commandList, uint32_t frameConstants, const RHI::GraphicsPipeline& pipeline,
			const RHI::GraphicsPipeline& skinnedPipeline);
		const LoadedMesh& GetMesh(const std::string& path);
		// The bindless index of the texture of the PNG file at the path in the format, or the index for no texture if the path is
		// empty.
		uint32_t GetTexture(const std::string& path, RHI::Format format);

		RHI::Device& m_device;
		std::filesystem::path m_assetRoot;
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_skinnedPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_shadowPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_skinnedShadowPipeline;

		// The meshes that Prepare found. They point into m_meshes, a map, whose elements stay in place as it grows.
		std::vector<MeshDraw> m_staticDraws;
		std::vector<MeshDraw> m_skinnedDraws;

		// The joint matrices of the skinned meshes of a frame, one buffer for each in the order of drawing, as each is written once
		// per frame.
		std::vector<std::unique_ptr<RHI::PerFrameBuffer>> m_jointBuffers;

		// By asset path, and textures also by format, as an image can be both color and data.
		std::map<std::string, LoadedMesh, std::less<>> m_meshes;
		std::map<std::pair<std::string, RHI::Format>, std::unique_ptr<RHI::SampledTexture>> m_textures;
	};
}
