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
	// Before the mesh shader of a static mesh a task shader may skip meshlets that the view does not show (BeginViews).
	// A game object with a Scene::MeshInstances has its MeshRenderer drawn at each of its objects instead. The game objects and
	// objects with the same mesh draw together (InstanceCulling), in their order.
	// Loads each mesh and each texture once, in Preload or when a frame first needs it, so a new device needs a new pass. Throws
	// std::runtime_error for a mesh or a texture that cannot be loaded, or a mesh without a skeleton in a SkinnedMeshRenderer, and
	// std::logic_error for a game object with a MeshInstances whose arrays differ in length or that has a SkinnedMeshRenderer.
	class MeshPass
	{
	public:
		// The device must outlive the pass. The sample count is that of the render target and the depth buffer. The shadow format and
		// bias are those of the shadow map that DrawShadows draws into.
		MeshPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount, RHI::Format shadowFormat,
			const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot);

		// Loads the mesh file at the asset path with the textures of its materials, unless it is loaded.
		void Preload(const std::string& path) { GetMesh(path); }

		// Finds the meshes of the game objects, the active ones of the world in order (Spatial::SpatialModule::GetGameObjects), and
		// poses the skinned ones for the frame. Once per frame, before AddInstances.
		void Prepare(std::span<Scene::GameObject* const> gameObjects);

		// Adds the meshes that Prepare found, with the bounds of each of its game objects and objects (Spatial::SpatialModule::GetBounds
		// and GetInstanceBounds) of the same refresh. Once per frame, before InstanceCulling::Cull.
		void AddInstances(InstanceCulling& instances, Spatial::SpatialModule& spatial);

		// Outside BeginRendering and EndRendering, once per frame after AddInstances and before the draws: the view-projection matrices of
		// InstanceCulling::Cull and the eye of each view, its position with w 1, or for a parallel projection the direction toward it with
		// w 0. With cullMeshlets the draws of static meshes skip the meshlets wholly outside the view and those whose triangles all face
		// away from the eye, which draws the same picture; without, they draw every meshlet of the instances in the view. Starts the
		// count of the meshlets that Draw draws.
		void BeginViews(RHI::CommandList& commandList, std::span<const Math::Matrix4x4> viewProjections, std::span<const Math::Vector4> eyes,
			bool cullMeshlets);

		// Outside BeginRendering and EndRendering, after Draw: copies the count of the meshlets that it drew for GetMeshletStats.
		void EndCount(RHI::CommandList& commandList);

		// The meshlets of static meshes: of the instances that Draw dispatched, those that it drew in the latest frame whose count the
		// GPU finished, a few frames ago, and all those of every instance of the frame.
		struct MeshletStats
		{
			uint32_t drawn;
			uint32_t total;
		};
		MeshletStats GetMeshletStats();

		// Between BeginRendering and EndRendering: the meshes that the view of InstanceCulling::Cull shows, testing and writing depth.
		// frameConstants is the bindless index of the camera and the lights of the frame (FrameConstants of Frame.hlsli).
		void Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view);

		// Between BeginRendering and EndRendering of a slice of a shadow map: only the depth of the meshes that the view shows, through
		// the view and projection of the frame constants, but not of the objects of a MeshInstances or of a SkinnedMeshRenderer that
		// casts no shadows.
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
			std::unique_ptr<RHI::Buffer> meshletBounds;
			std::unique_ptr<RHI::Buffer> skin;		// nullptr for a static mesh.
			std::unique_ptr<RHI::Buffer> materials;	// One for each submesh, in their order.
			std::vector<LoadedDraw> draws;
			std::vector<uint32_t> meshletCounts;	// Of each draw,
			std::vector<uint32_t> taskGroupCounts;	// and the task shader groups that take them.
			uint32_t meshletCount;
			Meshes::Skeleton skeleton;
		};

		static constexpr uint32_t c_noObject = UINT32_MAX;

		// A mesh of the frame, the index of its game object in Prepare, the index of the object of the MeshInstances of the game object
		// or c_noObject for the game object itself, its world matrix transposed for shaders, for a skinned mesh the place of its first
		// matrix in the joint matrices of the frame, whether it is drawn into shadow maps, and for a static mesh the emissive color of
		// its MeshRenderer.
		struct MeshInstance
		{
			uint32_t index;
			uint32_t object;
			const LoadedMesh* mesh;
			Math::Matrix4x4 model;
			uint32_t firstJoint;
			bool castsShadows;
			uint32_t emissive;	// PackEmissive.
		};

		struct MeshBatch
		{
			const LoadedMesh* mesh;
			bool castsShadows;
			InstanceCulling::Batch batch;
		};

		// Matches MeshletView in MeshletCulling.hlsli.
		struct MeshletView
		{
			Spatial::Frustum frustum;
			Math::Vector4 eye;
		};
		static_assert(sizeof(MeshletView) == 112);

		// The static meshes take a draw for each task shader group count, the skinned ones for each meshlet count.
		static void AddBatches(InstanceCulling& instances, Spatial::SpatialModule& spatial, std::span<const MeshInstance> meshInstances,
			bool skinned, std::vector<MeshBatch>& batches);
		// Counts the meshlets of the static meshes for EndCount.
		void Draw(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view,
			const RHI::GraphicsPipeline& pipeline, const RHI::GraphicsPipeline& skinnedPipeline, bool shadows, bool count);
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

		// The views of the frame and their bindless index, whether the draws of the frame cull meshlets, and the meshlets of its
		// static meshes.
		std::vector<MeshletView> m_views;
		GrowingFrameBuffer<MeshletView> m_viewBuffer{ "Meshlet culling views" };
		uint32_t m_viewsIndex = 0;
		bool m_cullMeshlets = true;
		uint32_t m_meshletCount = 0;

		// The count of the meshlets that Draw draws, which a compute shader clears in BeginViews, and its copies for the CPU.
		std::unique_ptr<RHI::ComputePipeline> m_clearCountPipeline;
		std::unique_ptr<RHI::WritableBuffer> m_drawnMeshlets;
		std::unique_ptr<RHI::ReadbackBuffer> m_drawnMeshletsReadback;
		uint32_t m_lastDrawnMeshlets = 0;

		// The joint matrices of the skinned meshes of the frame, one after the other, and their bindless index.
		std::vector<Math::Matrix4x4> m_jointMatrices;
		GrowingFrameBuffer<Math::Matrix4x4> m_jointBuffer{ "Joint matrices" };
		uint32_t m_jointMatricesIndex = 0;

		// By asset path, and textures also by whether they hold colors, so that each is checked for what reads it.
		std::map<std::string, LoadedMesh, std::less<>> m_meshes;
		std::map<std::pair<std::string, bool>, std::unique_ptr<RHI::SampledTexture>> m_textures;
	};
}
