#pragma once

#include "ParticleModule.h"
#include "ParticleSimulation.h"
#include "..\..\Renderer\ImageTexture.h"
#include "..\..\Renderer\WorldPass.h"

#include "Scene\Camera.h"
#include "Scene\World.h"

#include <map>
#include <optional>
#include <vector>

namespace CustomEngine
{
	// Moves and draws the particles of the Particles::ParticleSystem components of a world on the GPU (ParticleSimulation.h), those
	// of each system in a ring of its own: in every frame in which the world would update the system (Scene::World::CanTick), as the
	// particle module moved its emitter, and not at all in the others. Effects with collision bounce off the colliders of the world
	// nearest to their emitter (Particles::SelectNearest). A system that leaves the world loses its particles. Loads each texture
	// once, in Preload or when a frame first needs it, and the triangles of each collision mesh once, when a frame first needs them,
	// and keeps the rings, so a new device needs a new pass, which starts without particles. The particle module saves the rings
	// and gives them back on a load through Particles::GpuParticles. Throws std::runtime_error for a texture that cannot be loaded,
	// and as ParticleMeshes::Get for a collision mesh that particles cannot take.
	class ParticlePass final : public WorldPass, public Particles::GpuParticles
	{
	public:
		// The device must outlive the pass. The sample count is that of the render target and the depth buffer. The shadow format and
		// bias are those of the shadow maps that DrawShadows draws into.
		ParticlePass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount,
			RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot);

		// Loads the effects of the systems of the level, also of those that did not start, with their textures, but makes no rings.
		// Throws as Particles::ParticleModule::LoadEffect for an effect that cannot be loaded.
		void Preload(const Scene::Level& level) override;

		// Once per frame, outside BeginRendering and EndRendering, before DrawShadows and Draw: spawns, moves and sorts the particles.
		void Update(RHI::CommandList& commandList, const Scene::World& world, const Scene::Camera& camera) override;

		// Between BeginRendering and EndRendering of a slice of a shadow map, after Update in the same frame: the depth of the systems
		// that Update moved whose effects cast shadows, through the view-projection matrix of the map, their quads along its right and
		// up. Throws std::logic_error without an Update before it in the frame.
		void DrawShadows(RHI::CommandList& commandList, const Math::Matrix4x4& viewProjection) override;

		// Between BeginRendering and EndRendering after the translucent world sprites, once per frame after Update and the shadows:
		// the systems that Update moved, far to near by the position of their game object, each after the others, testing depth
		// without writing it. Effects with depth fade read the depth buffer, in TextureState::DepthRead, which the camera drew with
		// the view-projection matrix. Throws std::logic_error without an Update before it in the frame.
		void Draw(RHI::CommandList& commandList, const Math::Matrix4x4& viewProjection, const Scene::Camera& camera,
			const RHI::DepthBuffer& depthBuffer) override;

		// The rings of the instances that the last Update moved or kept, or the particles of ReplaceParticles before an Update took them.
		Particles::GpuParticleBytes ReadParticles() const override;
		void ReplaceParticles(Particles::GpuParticleBytes particles) override;

	private:
		struct LoadedEffect
		{
			std::shared_ptr<const Particles::ParticleEffect> effect;	// Keeps the key of m_effects from naming another effect.
			std::unique_ptr<RHI::Buffer> lifetimeSamples;
			const ImageTexture* texture;
		};

		struct Instance
		{
			std::unique_ptr<ParticleInstance> particles;
			const LoadedEffect* effect;
			bool inWorld;	// Found in the world in the last Update.
			std::optional<Math::Vector3> emitterPosition;	// In the last Update, if that moved the system.
		};

		struct DrawItem
		{
			const Instance* instance;
			float viewDepth;	// Of the game object of the system.
			uint32_t sequence;
		};

		// The path, that of the effect, is for the message of the exception.
		const LoadedEffect& GetEffect(const std::shared_ptr<const Particles::ParticleEffect>& effect, const std::string& path);

		// Throws std::logic_error unless Update ran since the last Draw.
		void RequireUpdate(const char* caller) const;

		RHI::Device& m_device;
		std::filesystem::path m_assetRoot;
		ParticlePipelines m_pipelines;
		std::map<std::string, ImageTexture, std::less<>> m_textures;	// By asset path.
		std::map<const Particles::ParticleEffect*, LoadedEffect> m_effects;
		std::map<uint64_t, Instance> m_instances;	// By the instance number of the system.
		// From ReplaceParticles until the next Update starts the instances from them.
		std::optional<Particles::GpuParticleBytes> m_replacement;
		// Of the frame, kept so that their memory is reused.
		std::vector<DrawItem> m_draws;
		std::vector<Particles::Collider> m_colliders;
		std::vector<Particles::Collider> m_nearest;
		std::vector<FrameCollider> m_frameColliders;
		ParticleMeshes m_meshes;
		bool m_updated = false;	// Update ran since the last Draw.
	};

	// A ParticlePass, for the renderer of the graphics module (CreateWorldPassFunction).
	std::unique_ptr<WorldPass> CreateParticlePass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat,
		uint32_t sampleCount, RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, const std::filesystem::path& assetRoot);
}
