#pragma once

#include "GrowingBuffers.h"

#include "Math\Matrix4x4.h"
#include "Spatial\Octree.h"

#include <span>
#include <vector>

namespace CustomEngine
{
	// Matches Instance in Instancing.hlsli.
	struct Instance
	{
		Math::Matrix4x4 model;	// Transposed, because shaders read matrices column by column.
		Math::Vector3 boundsMin;
		uint32_t data;
		Math::Vector3 boundsMax;
		uint32_t emissive;	// PackEmissive, 0 for none.
	};
	static_assert(sizeof(Instance) == 96);

	// The linear color, finite and at least 0, as an R9G9B9E5 value (Instancing.hlsli): 9 bits for each channel and 5 for the exponent
	// that they share, so a channel is exact to 1/512 of the largest one. Channels above 65408, the largest value, become it.
	uint32_t PackEmissive(const Math::Vector3& color);

	// Matches InstanceDraw in Instancing.hlsli.
	struct InstanceDraw
	{
		uint32_t instances;
		uint32_t visible;
		uint32_t firstVisible;
	};

	// Draws many instances of a mesh with one draw for each of its submeshes, and for each view of the frame, like that of the camera
	// and of each shadow map, only the instances whose bounds may meet it, which a compute shader finds. Once per frame: Clear, Add
	// for the instances of each mesh, Cull, and then the draws of the views in any order.
	class InstanceCulling
	{
	public:
		// Instances that each draw shows together: as many as a dispatch can have.
		struct Batch
		{
			uint32_t firstInstance;
			uint32_t instanceCount;
			uint32_t firstDraw;
			uint32_t drawCount;
		};

		// The device must outlive the object.
		explicit InstanceCulling(RHI::Device& device);

		void Clear();

		// The instances of a mesh that takes a draw for each of the group counts, the mesh shader groups that draw one instance, from 1
		// to RHI::c_maxMeshGroupCount. Returns the batches that they take.
		std::vector<Batch> Add(std::span<const Instance> instances, std::span<const uint32_t> groupCounts);

		// Outside BeginRendering and EndRendering: finds the instances that may meet the view of each of the view-projection matrices.
		// Each batch draws them in the order of Add. Throws std::runtime_error for more instances or draws than the buffers of a frame
		// hold.
		void Cull(RHI::CommandList& commandList, std::span<const Math::Matrix4x4> viewProjections);

		// For the constants of the draws of the batch in the view, an index into the matrices of Cull.
		InstanceDraw GetInstanceDraw(const Batch& batch, uint32_t view) const;

		// Dispatches one of the draws of the batch, an index into the group counts of Add, with the pipeline and the constants set
		// before: the x of SV_GroupID is the group of the instance, the y its place for LoadInstance.
		void Draw(RHI::CommandList& commandList, const Batch& batch, uint32_t view, uint32_t draw) const;

		// What Cull found, for tests: the RHI::DispatchMeshArguments of the draws and the indices of the visible instances in the order
		// of Add, of view after view. Each batch has its visible instances from its first instance on.
		const RHI::WritableBuffer& GetArguments() const { return *m_arguments; }
		const RHI::WritableBuffer& GetVisible() const { return *m_visible; }

	private:
		RHI::Device& m_device;
		std::unique_ptr<RHI::ComputePipeline> m_cullPipeline;
		std::unique_ptr<RHI::ComputePipeline> m_placePipeline;
		GrowingFrameBuffer<Instance> m_instanceBuffer{ "Instances" };
		GrowingFrameBuffer<uint32_t> m_groupCountBuffer{ "Group counts of instance draws" };
		GrowingFrameBuffer<Spatial::Frustum> m_frustumBuffer{ "Instance culling frustums" };
		std::unique_ptr<RHI::WritableBuffer> m_arguments;	// The draws of view after view, as Cull leaves them,
		uint32_t m_argumentCapacity = 0;
		std::unique_ptr<RHI::WritableBuffer> m_visible;		// and the indices of the visible instances.
		uint32_t m_visibleCapacity = 0;
		std::unique_ptr<RHI::WritableBuffer> m_marks;		// As large as m_visible: what the first dispatch leaves for the second.
		uint32_t m_markCapacity = 0;

		// Of the frame.
		std::vector<Instance> m_instances;
		std::vector<uint32_t> m_groupCounts;	// Of each draw of a view, for one instance.
		std::vector<Batch> m_batches;
		std::vector<Spatial::Frustum> m_frustums;
		uint32_t m_instancesIndex = 0;	// The bindless index of m_instances.
	};
}
