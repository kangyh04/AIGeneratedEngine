#pragma once

#include "InstanceCulling.h"

#include "Meshes\Skeleton.h"
#include "RHI\Device.h"
#include "Scene\World.h"
#include "Spatial\SpatialModule.h"

#include <map>
#include <span>
#include <vector>

namespace CustomEngine
{
	// Draws the first Scene::MeshRenderer component with a mesh file (Meshes\MeshFile.h) and the first Scene::SkinnedMeshRenderer
	// component of game objects, one mesh shader group per meshlet, lit by the lights and the environment of the frame
	// (Lighting.hlsli); a skinned mesh in the pose of its joints, or in the bind pose while the component has no poses for its mesh.
	// A game object with a Scene::MeshInstances has its MeshRenderer drawn at each of its objects instead. The game objects and
	// objects with the same mesh draw together (InstanceCulling), in their order.
	// Loads each mesh and each texture once, when a frame first needs it, so a new device needs a new pass. Throws
	// std::runtime_error for a mesh or a texture that cannot be loaded, or a mesh without a skeleton in a SkinnedMeshRenderer, and
	// std::logic_error for a game object with a MeshInstances whose arrays differ in length or that has a SkinnedMeshRenderer.
	class MeshPass
	{
	public:
		// The device must outlive the pass. The sample count is that of the render target and the depth buffer. The shadow format and
		// bias are those of the shadow map that DrawShadows draws into.
		MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount, RHI::Format shadowFormat,
			const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot);

		// Finds the meshes of the game objects, the active ones of the world in order (Spatial::SpatialModule::GetGameObjects), and
		// poses the skinned ones for the frame. Once per frame, before AddInstances.
		void Prepare(std::span<Scene::GameObject* const> gameObjects);

		// Adds the meshes that Prepare found, with the bounds of each of its game objects and objects (Spatial::SpatialModule::GetBounds
		// and GetInstanceBounds) of the same refresh. Once per frame, before InstanceCulling::Cull.
		void AddInstances(InstanceCulling& instances, Spatial::SpatialModule& spatial);

		// Between BeginRendering and EndRendering: the meshes that the view of InstanceCulling::Cull shows, testing and writing depth.
		// frameConstants is the bindless index of the camera and the lights of the frame (FrameConstants of Frame.hlsli).
		void Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view);

		// Between BeginRendering and EndRendering of a slice of a shadow map: only the depth of the meshes that the view shows, through
		// the view and projection of the frame constants, but not of the objects of a MeshInstances that casts no shadows.
		void DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view);

		// Between BeginRendering and EndRendering of a depth texture of the depth format: what Draw draws, only its depth.
		void DrawDepth(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view);

	private:
		// A range of at most RHI::c_maxMeshGroupCount meshlets of a submesh, which take one draw.
		struct LoadedDraw
		{
			uint32_t firstMeshlet;
			uint32_t material;	// The index of the submesh.
		};

		struct LoadedMesh
		{
			std::unique_ptr<RHI::Buffer> vertices;
			std::unique_ptr<RHI::Buffer> meshletVertices;
			std::unique_ptr<RHI::Buffer> triangles;
			std::unique_ptr<RHI::Buffer> meshlets;
			std::unique_ptr<RHI::Buffer> skin;		// nullptr for a static mesh.
			std::unique_ptr<RHI::Buffer> materials;	// One for each submesh, in their order.
			std::vector<LoadedDraw> draws;
			std::vector<uint32_t> meshletCounts;	// Of each draw.
			Meshes::Skeleton skeleton;
		};

		static constexpr uint32_t c_noObject = UINT32_MAX;

		// A mesh of the frame, the index of its game object in Prepare, the index of the object of the MeshInstances of the game object
		// or c_noObject for the game object itself, its world matrix transposed for shaders, for a skinned mesh the place of its first
		// matrix in the joint matrices of the frame, and whether it is drawn into shadow maps.
		struct MeshInstance
		{
			uint32_t index;
			uint32_t object;
			const LoadedMesh* mesh;
			Math::Matrix4x4 model;
			uint32_t firstJoint;
			bool castsShadows;
		};

		struct MeshBatch
		{
			const LoadedMesh* mesh;
			bool castsShadows;
			InstanceCulling::Batch batch;
		};

		static void AddBatches(InstanceCulling& instances, Spatial::SpatialModule& spatial, std::span<const MeshInstance> meshInstances,
			std::vector<MeshBatch>& batches);
		void Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view,
			const RHI::GraphicsPipeline& pipeline, const RHI::GraphicsPipeline& skinnedPipeline, bool shadows);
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
		std::vector<MeshInstance> m_staticInstances;
		std::vector<MeshInstance> m_skinnedInstances;
		std::vector<MeshBatch> m_staticBatches;
		std::vector<MeshBatch> m_skinnedBatches;

		// The joint matrices of the skinned meshes of the frame, one after the other, and their bindless index.
		std::vector<Math::Matrix4x4> m_jointMatrices;
		GrowingFrameBuffer<Math::Matrix4x4> m_jointBuffer{ "Joint matrices" };
		uint32_t m_jointMatricesIndex = 0;

		// By asset path, and textures also by whether they hold colors, so that each is checked for what reads it.
		std::map<std::string, LoadedMesh, std::less<>> m_meshes;
		std::map<std::pair<std::string, bool>, std::unique_ptr<RHI::SampledTexture>> m_textures;
	};
}
