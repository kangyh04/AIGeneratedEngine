#pragma once

#include "..\..\Math\Matrix4x4.h"
#include "Emitter.h"
#include "ParticleColliders.h"
#include "..\..\RHI\Device.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace CustomEngine
{
	// The compiled particle shaders, as RHI::Device takes them.
	struct ParticleShaders
	{
		std::span<const std::byte> spawn;
		std::span<const std::byte> simulate;
		std::span<const std::byte> sortKeys;
		std::span<const std::byte> sortStep;
		std::span<const std::byte> mesh;
		std::span<const std::byte> pixel;	// ParticlePixelShader, or ParticleMultisampledPixelShader for more than one sample.
		std::span<const std::byte> shadowPixel;
	};

	// The pipelines that every instance of every effect runs: compute pipelines that spawn, move and sort particles, a graphics
	// pipeline that draws them with premultiplied alpha blending, testing depth without writing it, and one that draws their depth into
	// a shadow map with the bias of the map.
	class ParticlePipelines
	{
	public:
		// The device must outlive the pipelines. The sample count is that of the render target and the depth buffer.
		ParticlePipelines(RHI::Device& device, const ParticleShaders& shaders, RHI::Format renderTargetFormat, RHI::Format depthFormat,
			uint32_t sampleCount, RHI::Format shadowFormat, const RHI::DepthBias& shadowBias);

	private:
		friend class ParticleInstance;

		std::unique_ptr<RHI::ComputePipeline> m_spawn;
		std::unique_ptr<RHI::ComputePipeline> m_simulate;
		std::unique_ptr<RHI::ComputePipeline> m_sortKeys;
		std::unique_ptr<RHI::ComputePipeline> m_sortStep;
		std::unique_ptr<RHI::GraphicsPipeline> m_draw;
		std::unique_ptr<RHI::GraphicsPipeline> m_shadow;
	};

	// The samples of the color and size over the life of the effect, which ParticleInstance reads.
	std::unique_ptr<RHI::Buffer> CreateLifetimeBuffer(RHI::Device& device, const Particles::ParticleEffect& effect, const char* name);

	// The particles collide with meshes of at most this many triangles, so that the triangles and the tree over them each fit in one
	// buffer that both APIs can view (RHI::c_maxWritableBufferSize): a tree of n triangles has fewer than 2n nodes.
	constexpr uint32_t c_maxParticleMeshTriangles = 1u << 21;

	// These structures match the ones of the same names in ParticleSimulateComputeShader.hlsl.

	// A node of the tree of Physics::TriangleMesh::nodes, its bounds in the space of the mesh.
	struct GpuMeshNode
	{
		Math::Vector3 min;
		uint32_t first;	// Of a leaf, its first triangle in GpuMesh::triangles; of an inner node, its second child.
		Math::Vector3 max;
		uint32_t count;	// The triangles of a leaf; 0 for an inner node, whose first child follows it.
	};

	// The corners of a triangle in the space of the mesh, counterclockwise seen from the side that it faces.
	struct GpuMeshTriangle
	{
		Math::Vector3 a;
		// Bit i is set where a neighbor covers the edge from corner i to the next, flat or bending towards the front
		// (Physics::EdgeKind::Inner): only the faces push there.
		uint32_t innerEdges;
		Math::Vector3 b;
		float paddingB;
		Math::Vector3 c;
		float paddingC;
	};

	struct GpuMesh
	{
		std::vector<GpuMeshNode> nodes;			// Physics::TriangleMesh::nodes, in their order.
		std::vector<GpuMeshTriangle> triangles;	// In the order of the leaves (Physics::TriangleMesh::order).
	};

	// The triangles and the tree of the mesh as the particle shader reads them. Throws std::invalid_argument for a mesh of more than
	// c_maxParticleMeshTriangles triangles.
	GpuMesh PackMesh(const Physics::TriangleMesh& mesh, const std::string& path);

	// A box, or a sphere whose radius is halfX, or a mesh: then the center and the axes are those of Physics::MeshMap, which puts its
	// point p at center + axisX p.x + axisY p.y + axisZ p.z, and meshNodes and meshTriangles are the bindless indices of its GpuMesh.
	struct GpuCollider
	{
		Math::Vector3 center;
		uint32_t shape;	// Physics::ShapeType: Box, Sphere or TriangleMesh, also for a convex hull.
		Math::Vector3 axisX;
		float halfX;
		Math::Vector3 axisY;
		float halfY;
		Math::Vector3 axisZ;
		float halfZ;
		uint32_t meshNodes;
		uint32_t meshTriangles;
		uint32_t padding[2];
	};

	// A GpuMesh in buffers that ParticleInstance reads.
	class ParticleMesh
	{
	public:
		// The device must outlive the mesh.
		ParticleMesh(RHI::Device& device, const GpuMesh& mesh, const std::string& name);

		uint32_t GetNodes() const { return m_nodes->GetBindlessIndex(); }
		uint32_t GetTriangles() const { return m_triangles->GetBindlessIndex(); }

	private:
		std::unique_ptr<RHI::Buffer> m_nodes;
		std::unique_ptr<RHI::Buffer> m_triangles;
	};

	// The ParticleMesh of each mesh file and kind that particles collide with, uploaded when first asked for and kept while this lives.
	class ParticleMeshes
	{
	public:
		// The device must outlive the meshes.
		explicit ParticleMeshes(RHI::Device& device) : m_device(device) {}

		// The triangles of the collision mesh (Physics::CollisionMesh::triangles). Throws as PackMesh.
		const ParticleMesh& Get(const Physics::CollisionMesh& mesh);

	private:
		RHI::Device& m_device;
		std::map<std::pair<std::string, bool>, std::unique_ptr<ParticleMesh>> m_meshes;	// By path and convex.
	};

	// A collider that the particles of an instance bounce off.
	struct FrameCollider
	{
		Physics::Shape shape;		// A box, a sphere, a convex hull or a triangle mesh.
		const ParticleMesh* mesh;	// The triangles of a convex hull or a triangle mesh; nullptr for a box or a sphere.
	};

	// The collider as the particle shader reads it. Throws std::invalid_argument for a convex hull or a triangle mesh without a mesh.
	GpuCollider ToGpu(const FrameCollider& collider);

	// What moves the particles of an instance in a frame.
	struct ParticleFrame
	{
		Particles::SpawnStep spawn;
		float deltaSeconds;
		uint32_t seed;					// Of the random values of the instance, with the slot and the spawn sequence number.
		Math::Matrix4x4 emitter;		// World matrix of the emitter, where particles spawn. Affine.
		Math::Vector3 cameraPosition;	// For sorting.
		Math::Vector3 cameraForward;
		// For an effect with collision, at most Particles::c_maxColliders colliders that the particles bounce off.
		std::span<const FrameCollider> colliders;
		// From where the emitter was in the last frame to where it is, in world space (Particles::EmitterMove): the particles of the
		// step spawn evenly along this way, the last one at the end.
		Math::Vector3 emitterMove = {};
	};

	// How the particles are drawn.
	struct ParticleView
	{
		Math::Matrix4x4 viewProjection;
		Math::Vector3 cameraRight;	// In world space, along which the quads lie.
		Math::Vector3 cameraUp;
		// The depth buffer of the scene in TextureState::DepthRead, which effects with depth fade read, drawn with the near and far
		// planes of a perspective projection (Math::PerspectiveFovRH), or nullptr for no depth fade.
		const RHI::DepthBuffer* depthBuffer;
		float nearZ;
		float farZ;
	};

	// The particles of one instance of an effect on the GPU: a ring of maxParticles slots, and for a translucent effect a list that
	// sorts them by depth. The ring is all that carries from one frame to the next: the list and the colliders are written anew in
	// every Update.
	class ParticleInstance
	{
	public:
		// The device must outlive the instance. The ring starts as `particles`, what GetParticles held, maxParticles *
		// Particles::c_gpuParticleBytes bytes, or all dead if that is empty; throws std::invalid_argument for another size.
		ParticleInstance(RHI::Device& device, std::shared_ptr<const Particles::ParticleEffect> effect, const char* name,
			std::span<const std::byte> particles);

		// Once in a frame before Draw and DrawShadow, outside BeginRendering and EndRendering: spawns the particles of the step into
		// the ring, moves those that live the time of the frame, bouncing them off the colliders for an effect with collision, and
		// sorts them for a translucent effect. Leaves the buffers for Draw and DrawShadow. Throws std::invalid_argument for more than
		// Particles::c_maxColliders colliders.
		void Update(RHI::CommandList& commandList, const ParticlePipelines& pipelines, const ParticleFrame& frame,
			const RHI::Buffer& lifetimeSamples);

		// Between BeginRendering and EndRendering, after Update in the same frame: a quad facing the camera for each particle that
		// lives, the frame of the sheet of the texture times the color of its life, far to near for a translucent effect, fading out
		// before the depth buffer of the view for an effect with depth fade. The texture is one of CreateTextureArray, with a slice for
		// each frame of the sheet or with all of them in its only slice. Sets the pipeline and the draw constants.
		void Draw(RHI::CommandList& commandList, const ParticlePipelines& pipelines, const ParticleView& view, const RHI::Buffer& lifetimeSamples,
			const RHI::SampledTexture& texture) const;

		// Between BeginRendering and EndRendering of a slice of a shadow map, after Update in the same frame: the depth of the quads of
		// Draw along the right and up of the view of the map, without the pixels whose alpha is below a half; the view has no depth
		// buffer. Sets the pipeline and the draw constants.
		void DrawShadow(RHI::CommandList& commandList, const ParticlePipelines& pipelines, const ParticleView& view,
			const RHI::Buffer& lifetimeSamples, const RHI::SampledTexture& texture) const;

		RHI::WritableBuffer& GetParticles() const { return *m_particles; }
		RHI::WritableBuffer* GetSortList() const { return m_sortList.get(); }	// Of a translucent effect.

	private:
		void DrawQuads(RHI::CommandList& commandList, const RHI::GraphicsPipeline& pipeline, const ParticleView& view,
			const RHI::Buffer& lifetimeSamples, const RHI::SampledTexture& texture, bool depthFade) const;

		std::shared_ptr<const Particles::ParticleEffect> m_effect;
		std::unique_ptr<RHI::Buffer> m_settings;
		std::unique_ptr<RHI::WritableBuffer> m_particles;
		std::unique_ptr<RHI::WritableBuffer> m_sortList;
		std::unique_ptr<RHI::PerFrameBuffer> m_colliders;	// Of an effect with collision.
		uint32_t m_sortSize = 0;
	};
}
