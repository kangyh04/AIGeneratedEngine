#pragma once

#include "ParticleEffect.h"

#include "..\..\Scene\Module.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

namespace Particles
{
	class ParticleSystem;

	// The particles that live on the GPU, by the number of their system (ParticleSystem::GetInstance), each maxParticles *
	// c_gpuParticleBytes bytes of the pool of the system.
	using GpuParticleBytes = std::map<uint64_t, std::vector<std::byte>>;

	// What the graphics module keeps of the particles of a world (CustomEngine::ParticlePass), which the particle module saves
	// with its state: a world pass of the graphics module (CustomEngine::GraphicsModule::GetWorldPasses) that is also this.
	class GpuParticles
	{
	public:
		// What the frames submitted so far leave of the systems that the graphics module moved, or what ReplaceParticles gave if
		// no frame took that yet. Waits for the GPU: only between frames, for a save. Throws std::runtime_error once the device is lost.
		virtual GpuParticleBytes ReadParticles() const = 0;
		// Drops the particles of every system: from the next frame that moves them, those of the systems here start as these bytes
		// and the others with none.
		virtual void ReplaceParticles(GpuParticleBytes particles) = 0;

	protected:
		~GpuParticles() = default;
	};

	// The particle emitters of a world, as its components see them: World::GetModule<Particles::ParticleModule>(). In Animate it
	// moves the emitter of each ParticleSystem, in the order they started, by the frame time if the world would update the system
	// (Scene::World::CanTick) and not at all otherwise, and records what it spawned for the graphics module, which moves and draws
	// the particles. The same world with the same frame times gives the same results. A snapshot of the world (Scene\WorldSnapshot.h)
	// holds the particles on the GPU (GpuParticles) of the systems, which loading gives back to the graphics module, so that every
	// system goes on from the particles of the snapshot, or with none if it has none for the system or the effect changed.
	class ParticleModule : public Scene::Module
	{
	public:
		// The effect at the asset path (Scene::AssetFilePath) below the asset root of the module, loaded once and then shared. Throws
		// std::runtime_error for a path that Scene::AssetFilePath rejects, a file that cannot be read, or text that ParticleEffect::Load
		// rejects.
		virtual std::shared_ptr<const ParticleEffect> LoadEffect(std::string_view path) = 0;

	protected:
		ParticleModule() = default;

		// For the implementations, which the components do not befriend: moves the emitter of the system the seconds, or not at all if
		// the world would not update it.
		static void StepSystem(ParticleSystem& system, float deltaSeconds);

		// The number of a system that a snapshot started over without its state (ParticleSystem::LoadState), until the module that
		// takes the snapshot gives it the next free one with SetInstance. No system that the module numbered has it.
		static constexpr uint64_t c_noInstance = std::numeric_limits<uint64_t>::max();
		static void SetInstance(ParticleSystem& system, uint64_t instance);

	private:
		friend class ParticleSystem;

		// From Start and OnDestroy of the components. AddSystem gives the number of the system.
		virtual uint64_t AddSystem(ParticleSystem& system) = 0;
		virtual void RemoveSystem(ParticleSystem& system) = 0;
	};

	// The particle emitters of a world, whose effects are files below the folder assetRoot.
	std::unique_ptr<ParticleModule> CreateParticleModule(std::filesystem::path assetRoot);
}
