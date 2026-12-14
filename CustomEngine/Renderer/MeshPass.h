#pragma once

#include "Meshes\Skeleton.h"
#include "RHI\Device.h"
#include "Scene\World.h"

#include <map>
#include <span>
#include <vector>

namespace CustomEngine
{
	// Draws the first Scene::MeshRenderer component with a mesh file (Meshes\MeshFile.h) and the first Scene::SkinnedMeshRenderer
	// component of game objects, one mesh shader group per meshlet, lit by the lights and the environment of the frame
	// (Lighting.hlsli); a skinned mesh in the pose of its joints, or in the bind pose while the component has no poses for its mesh.
	// Loads each mesh and each texture once, when a frame first needs it, so a new device needs a new pass. Throws
	// std::runtime_error for a mesh or a texture that cannot be loaded, or a mesh without a skeleton in a SkinnedMeshRenderer.
	class MeshPass
	{
	public:
		// The device must outlive the pass. The sample count is that of the render target and the depth buffer. The shadow format and
		// bias are those of the shadow map that DrawShadows draws into.
		MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount, RHI::Format shadowFormat,
			const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot);

		// Finds the meshes of the game objects, the active ones of the world in order (Spatial::SpatialModule::GetGameObjects), and
		// poses the skinned ones for the frame. Once per frame, before Draw and DrawShadows.
		void Prepare(std::span<Scene::GameObject* const> gameObjects);

		// Between BeginRendering and EndRendering with the opaque meshes of the visible game objects, indices into those of Prepare
		// ascending, testing and writing depth. frameConstants is the bindless index of the camera and the lights of the frame
		// (FrameConstants of Frame.hlsli).
		void Draw(RHI::CommandList& commandList, uint32_t frameConstants, std::span<const uint32_t> visible);

		// Between BeginRendering and EndRendering of a slice of a shadow map: only the depth of the meshes of the visible game
		// objects, through the view and projection of the frame constants.
		void DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants, std::span<const uint32_t> visible);

		// Between BeginRendering and EndRendering of a depth texture of the depth format: what Draw draws, only its depth.
		void DrawDepth(RHI::CommandList& commandList, uint32_t frameConstants, std::span<const uint32_t> visible);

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

		// A mesh of the frame, the index of its game object in Prepare, its world matrix transposed for shaders and, for a skinned
		// mesh, the bindless index of its joint matrices in the frame.
		struct MeshDraw
		{
			uint32_t index;
			const LoadedMesh* mesh;
			Math::Matrix4x4 model;
			uint32_t jointMatrices;
		};

		void Draw(RHI::CommandList& commandList, uint32_t frameConstants, std::span<const uint32_t> visible,
			const RHI::GraphicsPipeline& pipeline, const RHI::GraphicsPipeline& skinnedPipeline);
		const LoadedMesh& GetMesh(const std::string& path);
		// The bindless index of the texture of the texture file at the path (Textures\TextureFile.h), or the index for no texture if
		// the path is empty. Throws std::runtime_error for a file of several slices and one whose format is not sRGB for colors, or
		// is for other data.
		uint32_t GetTexture(const std::string& path, bool colors);

		RHI::Device& m_device;
		std::filesystem::path m_assetRoot;
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_skinnedPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_shadowPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_skinnedShadowPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_depthPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_skinnedDepthPipeline;

		// The meshes that Prepare found. They point into m_meshes, a map, whose elements stay in place as it grows.
		std::vector<MeshDraw> m_staticDraws;
		std::vector<MeshDraw> m_skinnedDraws;

		// The joint matrices of the skinned meshes of a frame, one buffer for each in the order of drawing, as each is written once
		// per frame.
		std::vector<std::unique_ptr<RHI::PerFrameBuffer>> m_jointBuffers;

		// By asset path, and textures also by whether they hold colors, so that each is checked for what reads it.
		std::map<std::string, LoadedMesh, std::less<>> m_meshes;
		std::map<std::pair<std::string, bool>, std::unique_ptr<RHI::SampledTexture>> m_textures;
	};
}
