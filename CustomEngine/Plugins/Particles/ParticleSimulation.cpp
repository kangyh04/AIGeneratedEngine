#include "ParticleSimulation.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>

namespace CustomEngine
{
	namespace
	{
		// Match the constants of Particle.hlsli, ParticleMeshShader.hlsl and ParticleDraw.hlsli.
		constexpr uint32_t c_computeGroupSize = 128;
		constexpr uint32_t c_particlesPerMeshGroup = 64;
		constexpr uint32_t c_unsorted = 0xFFFFFFFFu;
		constexpr uint32_t c_noDepthFade = 0xFFFFFFFFu;

		// The alpha of the texture times the alpha of the life below which a particle casts no shadow, like the default alpha cutoff
		// of sprites (Sprites::SpriteRenderer::alphaCutoff).
		constexpr float c_shadowAlphaCutoff = 0.5f;

		// These structures match the ones in Particle.hlsli, ParticleDraw.hlsli and ParticleSimulateComputeShader.hlsl.
		struct GpuParticle
		{
			Math::Vector3 position;
			float age;
			Math::Vector3 velocity;
			float lifetime;
		};
		static_assert(sizeof(GpuParticle) == Particles::c_gpuParticleBytes, "c_maxParticles counts particles of 32 bytes");

		struct SortEntry
		{
			float depth;
			uint32_t particle;
		};

		struct GpuLifetimeSample
		{
			Math::Vector4 color;
			float size;
			Math::Vector3 padding;
		};

		struct GpuSettings
		{
			uint32_t additive;
			uint32_t sheetColumns;
			uint32_t sheetRows;
			uint32_t animation;
			float framesPerSecond;
			float shadowAlphaCutoff;
		};

		static_assert(sizeof(GpuCollider) == 80, "c_maxColliders counts colliders of 80 bytes");
		static_assert(sizeof(GpuMeshNode) == 32 && sizeof(GpuMeshTriangle) == 48, "Vulkan aligns structured buffer elements to 16 bytes");
		static_assert(uint64_t{ c_maxParticleMeshTriangles } * sizeof(GpuMeshTriangle) <= RHI::c_maxWritableBufferSize);
		static_assert(uint64_t{ 2 * c_maxParticleMeshTriangles - 1 } * sizeof(GpuMeshNode) <= RHI::c_maxWritableBufferSize);

		// These match the constants of the shaders of the same names.
		struct SpawnConstants
		{
			float emitter[3][4];	// The first three columns, because shaders read matrices column by column.
			Math::Vector3 emitterMove;
			uint32_t particles;
			uint32_t capacity;
			uint32_t first;
			uint32_t count;
			uint32_t sequence;
			uint32_t seed;
			uint32_t shape;
			float radius;
			float coneCos;
			Math::Vector3 boxSize;
			float lifetimeMin;
			float lifetimeMax;
			float speedMin;
			float speedMax;
		};

		struct SimulateConstants
		{
			uint32_t particles;
			uint32_t capacity;
			float deltaSeconds;
			float gravity;
			uint32_t lifetimeSamples;
			uint32_t colliders;
			uint32_t colliderCount;
			float restitution;
			float friction;
		};

		struct SortKeysConstants
		{
			Math::Vector3 cameraPosition;
			uint32_t particles;
			Math::Vector3 cameraForward;
			uint32_t sortList;
			uint32_t capacity;
			uint32_t sortSize;
		};

		struct SortStepConstants
		{
			uint32_t sortList;
			uint32_t sortSize;
			uint32_t blockSize;
			uint32_t distance;
		};

		struct ParticleDrawConstants
		{
			Math::Matrix4x4 viewProjection;	// Transposed.
			Math::Vector3 cameraRight;
			uint32_t particles;
			Math::Vector3 cameraUp;
			uint32_t sortList;
			uint32_t lifetimeSamples;
			uint32_t settings;
			uint32_t texture;
			uint32_t textureSampler;
			uint32_t depthBuffer;
			float nearZ;
			float farZ;
			float fadeDistance;
		};
		static_assert(sizeof(SpawnConstants) <= RHI::c_maxDrawConstantsSize);
		static_assert(sizeof(SimulateConstants) <= RHI::c_maxDrawConstantsSize);
		static_assert(sizeof(SortKeysConstants) <= RHI::c_maxDrawConstantsSize);
		static_assert(sizeof(SortStepConstants) <= RHI::c_maxDrawConstantsSize);
		static_assert(sizeof(ParticleDrawConstants) <= RHI::c_maxDrawConstantsSize);

		constexpr uint32_t GroupCount(uint32_t threads, uint32_t groupSize)
		{
			return (threads + groupSize - 1) / groupSize;
		}

		// The largest ring and its sort list fit in a WritableBuffer and take dispatches within the limits.
		constexpr uint32_t c_maxSortSize = std::bit_ceil(Particles::c_maxParticles);
		static_assert(uint64_t{ Particles::c_maxParticles } * sizeof(GpuParticle) <= RHI::c_maxWritableBufferSize);
		static_assert(uint64_t{ c_maxSortSize } * sizeof(SortEntry) <= RHI::c_maxWritableBufferSize);
		static_assert(GroupCount(Particles::c_maxParticles, c_particlesPerMeshGroup) <= RHI::c_maxMeshGroupCount);
		static_assert(GroupCount(c_maxSortSize, c_computeGroupSize) <= RHI::c_maxComputeGroupCount);

		template <typename T>
		std::span<const std::byte> Bytes(const T& value)
		{
			return std::as_bytes(std::span(&value, 1));
		}

	}

	GpuMesh PackMesh(const Physics::TriangleMesh& mesh, const std::string& path)
	{
		if (mesh.triangles.size() > c_maxParticleMeshTriangles)
		{
			throw std::invalid_argument(std::format("Particles collide with meshes of at most {} triangles, not the {} of \"{}\".",
				c_maxParticleMeshTriangles, mesh.triangles.size(), path));
		}
		GpuMesh packed;
		packed.nodes.reserve(mesh.nodes.size());
		for (const Physics::TriangleMesh::Node& node : mesh.nodes)
		{
			packed.nodes.push_back({ node.bounds.min, node.first, node.bounds.max, node.count });
		}
		packed.triangles.reserve(mesh.order.size());
		for (const uint32_t triangle : mesh.order)
		{
			const Physics::TriangleMesh::Triangle& source = mesh.triangles[triangle];
			uint32_t innerEdges = 0;
			for (uint32_t edge = 0; edge < source.edges.size(); edge++)
			{
				innerEdges |= source.edges[edge] == Physics::EdgeKind::Inner ? 1u << edge : 0u;
			}
			packed.triangles.push_back({ .a = mesh.vertices[source.vertices[0]], .innerEdges = innerEdges, .b = mesh.vertices[source.vertices[1]],
				.c = mesh.vertices[source.vertices[2]] });
		}
		return packed;
	}

	ParticleMesh::ParticleMesh(RHI::Device& device, const GpuMesh& mesh, const std::string& name) :
		m_nodes(device.CreateBuffer(std::as_bytes(std::span(mesh.nodes)), sizeof(GpuMeshNode), (name + " nodes").c_str())),
		m_triangles(device.CreateBuffer(std::as_bytes(std::span(mesh.triangles)), sizeof(GpuMeshTriangle), (name + " triangles").c_str()))
	{
	}

	const ParticleMesh& ParticleMeshes::Get(const Physics::CollisionMesh& mesh)
	{
		std::unique_ptr<ParticleMesh>& found = m_meshes[{ mesh.path, mesh.convex }];
		if (found == nullptr)
		{
			found = std::make_unique<ParticleMesh>(m_device, PackMesh(mesh.triangles, mesh.path), "Particle collision mesh " + mesh.path);
		}
		return *found;
	}

	GpuCollider ToGpu(const FrameCollider& collider)
	{
		const Physics::Shape& shape = collider.shape;
		if (shape.type == Physics::ShapeType::ConvexHull || shape.type == Physics::ShapeType::TriangleMesh)
		{
			if (collider.mesh == nullptr)
			{
				throw std::invalid_argument("A mesh collider of particles needs its ParticleMesh.");
			}
			const Physics::MeshMap map = Physics::GetMeshMap(shape);
			return {
				.center = map.origin,
				.shape = static_cast<uint32_t>(Physics::ShapeType::TriangleMesh),
				.axisX = map.columns[0],
				.axisY = map.columns[1],
				.axisZ = map.columns[2],
				.meshNodes = collider.mesh->GetNodes(),
				.meshTriangles = collider.mesh->GetTriangles(),
			};
		}
		const bool box = shape.type == Physics::ShapeType::Box;
		return {
			.center = shape.center,
			.shape = static_cast<uint32_t>(shape.type),
			.axisX = shape.axes[0],
			.halfX = box ? shape.halfExtents[0] : shape.radius,
			.axisY = shape.axes[1],
			.halfY = box ? shape.halfExtents[1] : 0.0f,
			.axisZ = shape.axes[2],
			.halfZ = box ? shape.halfExtents[2] : 0.0f,
		};
	}

	ParticlePipelines::ParticlePipelines(RHI::Device& device, const ParticleShaders& shaders, RHI::Format renderTargetFormat,
		RHI::Format depthFormat, uint32_t sampleCount, RHI::Format shadowFormat, const RHI::DepthBias& shadowBias) :
		m_spawn(device.CreateComputePipeline(shaders.spawn, "Particle spawn pipeline")),
		m_simulate(device.CreateComputePipeline(shaders.simulate, "Particle simulation pipeline")),
		m_sortKeys(device.CreateComputePipeline(shaders.sortKeys, "Particle sort key pipeline")),
		m_sortStep(device.CreateComputePipeline(shaders.sortStep, "Particle sort step pipeline")),
		m_draw(device.CreateGraphicsPipeline({
			.MeshShader = shaders.mesh,
			.PixelShader = shaders.pixel,
			.RenderTargetFormat = renderTargetFormat,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::PremultipliedAlpha,
			.Depth = RHI::DepthMode::TestOnly,
			.Cull = RHI::CullMode::None,
			.SampleCount = sampleCount }, "Particle pipeline")),
		m_shadow(device.CreateGraphicsPipeline({
			.MeshShader = shaders.mesh,
			.PixelShader = shaders.shadowPixel,
			.DepthFormat = shadowFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::None,
			.Bias = shadowBias }, "Particle shadow pipeline"))
	{
	}

	std::unique_ptr<RHI::Buffer> CreateLifetimeBuffer(RHI::Device& device, const Particles::ParticleEffect& effect, const char* name)
	{
		std::array<GpuLifetimeSample, Particles::c_lifetimeSamples> samples = {};
		for (size_t i = 0; i < samples.size(); i++)
		{
			samples[i].color = effect.lifetimeSamples[i].color;
			samples[i].size = effect.lifetimeSamples[i].size;
		}
		return device.CreateBuffer(std::as_bytes(std::span(samples)), sizeof(GpuLifetimeSample), name);
	}

	ParticleInstance::ParticleInstance(RHI::Device& device, std::shared_ptr<const Particles::ParticleEffect> effect, const char* name,
		std::span<const std::byte> particles) :
		m_effect(std::move(effect))
	{
		const Particles::ParticleEffect& loaded = *m_effect;
		if (!particles.empty() && particles.size() != size_t{ loaded.maxParticles } * sizeof(GpuParticle))
		{
			throw std::invalid_argument(std::format("The {} particles of an effect take {} bytes, not {}.", loaded.maxParticles,
				size_t{ loaded.maxParticles } * sizeof(GpuParticle), particles.size()));
		}
		const GpuSettings settings = { loaded.blend == Particles::Blend::Additive ? 1u : 0u, loaded.sheetColumns, loaded.sheetRows,
			static_cast<uint32_t>(loaded.animation), loaded.framesPerSecond, c_shadowAlphaCutoff };
		m_settings = device.CreateBuffer(Bytes(settings), sizeof(GpuSettings), (std::string(name) + " settings").c_str());
		m_particles = device.CreateWritableBuffer(sizeof(GpuParticle), loaded.maxParticles, particles, name);
		if (loaded.blend == Particles::Blend::Translucent)
		{
			m_sortSize = std::bit_ceil(loaded.maxParticles);
			m_sortList = device.CreateWritableBuffer(sizeof(SortEntry), m_sortSize, {}, (std::string(name) + " sort list").c_str());
		}
		if (loaded.collision)
		{
			m_colliders = device.CreatePerFrameBuffer(sizeof(GpuCollider), Particles::c_maxColliders, (std::string(name) + " colliders").c_str());
		}
	}

	void ParticleInstance::Update(RHI::CommandList& commandList, const ParticlePipelines& pipelines, const ParticleFrame& frame,
		const RHI::Buffer& lifetimeSamples)
	{
		const Particles::ParticleEffect& effect = *m_effect;
		const uint32_t capacity = effect.maxParticles;
		if (frame.colliders.size() > Particles::c_maxColliders)
		{
			throw std::invalid_argument(std::format("Particles bounce off at most {} colliders, not {}.", Particles::c_maxColliders,
				frame.colliders.size()));
		}
		if (frame.spawn.count > 0)
		{
			SpawnConstants spawn =
			{
				.emitterMove = frame.emitterMove,
				.particles = m_particles->GetWritableIndex(),
				.capacity = capacity,
				.first = frame.spawn.first,
				.count = frame.spawn.count,
				.sequence = frame.spawn.sequence,
				.seed = frame.seed,
				.shape = static_cast<uint32_t>(effect.shape),
				.radius = effect.radius,
				.coneCos = std::cos(effect.coneAngle),
				.boxSize = effect.boxSize,
				.lifetimeMin = effect.lifetime.min,
				.lifetimeMax = effect.lifetime.max,
				.speedMin = effect.speed.min,
				.speedMax = effect.speed.max,
			};
			const Math::Matrix4x4 emitter = Math::Transpose(frame.emitter);
			std::memcpy(spawn.emitter, emitter.m, sizeof(spawn.emitter));
			commandList.SetPipeline(*pipelines.m_spawn);
			commandList.SetComputeConstants(Bytes(spawn));
			commandList.Dispatch(GroupCount(frame.spawn.count, c_computeGroupSize), 1, 1);
			commandList.BufferBarrier(*m_particles, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ComputeReadWrite);
		}

		SimulateConstants simulate =
		{
			.particles = m_particles->GetWritableIndex(),
			.capacity = capacity,
			.deltaSeconds = frame.deltaSeconds,
			.gravity = effect.gravity * Particles::c_standardGravity,
			.lifetimeSamples = lifetimeSamples.GetBindlessIndex(),
			.restitution = effect.restitution,
			.friction = effect.friction,
		};
		if (m_colliders != nullptr && !frame.colliders.empty())
		{
			std::array<GpuCollider, Particles::c_maxColliders> colliders = {};
			for (size_t i = 0; i < frame.colliders.size(); i++)
			{
				colliders[i] = ToGpu(frame.colliders[i]);
			}
			simulate.colliders = m_colliders->Write(std::as_bytes(std::span(colliders)));
			simulate.colliderCount = static_cast<uint32_t>(frame.colliders.size());
		}
		commandList.SetPipeline(*pipelines.m_simulate);
		commandList.SetComputeConstants(Bytes(simulate));
		commandList.Dispatch(GroupCount(capacity, c_computeGroupSize), 1, 1);
		commandList.BufferBarrier(*m_particles, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ShaderRead);

		if (m_sortList == nullptr)
		{
			return;
		}
		const SortKeysConstants keys = { frame.cameraPosition, m_particles->GetBindlessIndex(), frame.cameraForward, m_sortList->GetWritableIndex(),
			capacity, m_sortSize };
		commandList.SetPipeline(*pipelines.m_sortKeys);
		commandList.SetComputeConstants(Bytes(keys));
		commandList.Dispatch(GroupCount(m_sortSize, c_computeGroupSize), 1, 1);
		commandList.SetPipeline(*pipelines.m_sortStep);
		for (uint32_t blockSize = 2; blockSize <= m_sortSize; blockSize *= 2)
		{
			for (uint32_t distance = blockSize / 2; distance > 0; distance /= 2)
			{
				const SortStepConstants step = { m_sortList->GetWritableIndex(), m_sortSize, blockSize, distance };
				commandList.BufferBarrier(*m_sortList, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ComputeReadWrite);
				commandList.SetComputeConstants(Bytes(step));
				commandList.Dispatch(GroupCount(m_sortSize / 2, c_computeGroupSize), 1, 1);
			}
		}
		commandList.BufferBarrier(*m_sortList, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ShaderRead);
	}

	void ParticleInstance::Draw(RHI::CommandList& commandList, const ParticlePipelines& pipelines, const ParticleView& view,
		const RHI::Buffer& lifetimeSamples, const RHI::SampledTexture& texture) const
	{
		DrawQuads(commandList, *pipelines.m_draw, view, lifetimeSamples, texture, m_effect->depthFade && view.depthBuffer != nullptr);
	}

	void ParticleInstance::DrawShadow(RHI::CommandList& commandList, const ParticlePipelines& pipelines, const ParticleView& view,
		const RHI::Buffer& lifetimeSamples, const RHI::SampledTexture& texture) const
	{
		DrawQuads(commandList, *pipelines.m_shadow, view, lifetimeSamples, texture, false);
	}

	void ParticleInstance::DrawQuads(RHI::CommandList& commandList, const RHI::GraphicsPipeline& pipeline, const ParticleView& view,
		const RHI::Buffer& lifetimeSamples, const RHI::SampledTexture& texture, bool depthFade) const
	{
		const ParticleDrawConstants constants =
		{
			.viewProjection = Math::Transpose(view.viewProjection),
			.cameraRight = view.cameraRight,
			.particles = m_particles->GetBindlessIndex(),
			.cameraUp = view.cameraUp,
			.sortList = m_sortList != nullptr ? m_sortList->GetBindlessIndex() : c_unsorted,
			.lifetimeSamples = lifetimeSamples.GetBindlessIndex(),
			.settings = m_settings->GetBindlessIndex(),
			.texture = texture.GetBindlessIndex(),
			.textureSampler = RHI::c_linearClampSampler,
			.depthBuffer = depthFade ? view.depthBuffer->GetBindlessIndex() : c_noDepthFade,
			.nearZ = view.nearZ,
			.farZ = view.farZ,
			.fadeDistance = m_effect->depthFadeDistance,
		};
		commandList.SetPipeline(pipeline);
		commandList.SetDrawConstants(Bytes(constants));
		commandList.DispatchMesh(GroupCount(m_effect->maxParticles, c_particlesPerMeshGroup));
	}
}
