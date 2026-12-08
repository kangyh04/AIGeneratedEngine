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
	// Loads each mesh and each texture once, on the first draw that needs it, so a new device needs a new pass. Throws
	// std::runtime_error for a mesh or a texture that cannot be loaded, or a mesh without a skeleton in a SkinnedMeshRenderer.
	class MeshPass
	{
	public:
		// The device must outlive the pass.
		MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, std::filesystem::path assetRoot);

		// Between BeginRendering and EndRendering with the opaque meshes, testing and writing depth. frameConstants is the bindless
		// index of the camera and the lights of the frame (FrameConstants of Frame.hlsli).
		void Draw(RHI::CommandList& commandList, const Scene::World& world, uint32_t frameConstants);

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

		const LoadedMesh& GetMesh(const std::string& path);
		// The bindless index of the texture of the PNG file at the path in the format, or the index for no texture if the path is
		// empty.
		uint32_t GetTexture(const std::string& path, RHI::Format format);

		RHI::Device& m_device;
		std::filesystem::path m_assetRoot;
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_skinnedPipeline;

		// The joint matrices of the skinned meshes of a frame, one buffer for each in the order of drawing, as each is written once
		// per frame.
		std::vector<std::unique_ptr<RHI::PerFrameBuffer>> m_jointBuffers;

		// By asset path, and textures also by format, as an image can be both color and data.
		std::map<std::string, LoadedMesh, std::less<>> m_meshes;
		std::map<std::pair<std::string, RHI::Format>, std::unique_ptr<RHI::SampledTexture>> m_textures;
	};
}
