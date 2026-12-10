#pragma once

#include "..\Math\Matrix4x4.h"
#include "..\Particles\Emitter.h"
#include "..\Particles\ParticleColliders.h"
#include "..\RHI\Device.h"

#include <cstddef>
#include <memory>
#include <span>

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
		std::span<const std::byte> pixel;
		std::span<const std::byte> shadowPixel;
	};

	// The pipelines that every instance of every effect runs: compute pipelines that spawn, move and sort particles, a graphics
	// pipeline that draws them with premultiplied alpha blending, testing depth without writing it, and one that draws their depth into
	// a shadow map with the bias of the map.
	class ParticlePipelines
	{
	public:
		// The device must outlive the pipelines.
		ParticlePipelines(RHI::Device& device, const ParticleShaders& shaders, RHI::Format renderTargetFormat, RHI::Format depthFormat,
			RHI::Format shadowFormat, const RHI::DepthBias& shadowBias);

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

	// What moves the particles of an instance in a frame.
	struct ParticleFrame
	{
		Particles::SpawnStep spawn;
		float deltaSeconds;
		uint32_t seed;					// Of the random values of the instance, with the slot and the spawn sequence number.
		Math::Matrix4x4 emitter;		// World matrix of the emitter, where particles spawn.
		Math::Vector3 cameraPosition;	// For sorting.
		Math::Vector3 cameraForward;
		// For an effect with collision, at most Particles::c_maxColliders shapes that the particles bounce off.
		std::span<const Physics::Shape> colliders;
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

	// The particles of one instance of an effect on the GPU: a ring of maxParticles slots, all dead at first, and for a translucent
	// effect a list that sorts them by depth.
	class ParticleInstance
	{
	public:
		// The device must outlive the instance.
		ParticleInstance(RHI::Device& device, std::shared_ptr<const Particles::ParticleEffect> effect, const char* name);

		// Once in a frame before Draw and DrawShadow, outside BeginRendering and EndRendering: spawns the particles of the step into
		// the ring, moves those that live the time of the frame, bouncing them off the colliders for an effect with collision, and
		// sorts them for a translucent effect. Leaves the buffers for Draw and DrawShadow. Throws std::invalid_argument for more than
		// Particles::c_maxColliders colliders.
		void Update(RHI::CommandList& commandList, const ParticlePipelines& pipelines, const ParticleFrame& frame,
			const RHI::Buffer& lifetimeSamples);

		// Between BeginRendering and EndRendering, after Update in the same frame: a quad facing the camera for each particle that
		// lives, the frame of the sheet of the texture times the color of its life, far to near for a translucent effect, fading out
		// before the depth buffer of the view for an effect with depth fade. Sets the pipeline and the draw constants.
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
