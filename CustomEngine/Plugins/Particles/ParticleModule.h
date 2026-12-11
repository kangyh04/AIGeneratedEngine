#pragma once

#include "ParticleEffect.h"

#include "..\..\Scene\Module.h"

#include <filesystem>
#include <memory>
#include <string_view>

namespace Particles
{
	class ParticleSystem;

	// The particle emitters of a world, as its components see them: World::GetModule<Particles::ParticleModule>(). In Animate it
	// moves the emitter of each ParticleSystem, in the order they started, by the frame time if the world would update the system
	// (Scene::World::CanTick) and not at all otherwise, and records what it spawned for the graphics module, which moves and draws
	// the particles. The same world with the same frame times gives the same results.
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

	private:
		friend class ParticleSystem;

		// From Start and OnDestroy of the components. AddSystem gives the number of the system.
		virtual uint64_t AddSystem(ParticleSystem& system) = 0;
		virtual void RemoveSystem(ParticleSystem& system) = 0;
	};

	// The particle emitters of a world, whose effects are files below the folder assetRoot.
	std::unique_ptr<ParticleModule> CreateParticleModule(std::filesystem::path assetRoot);
}
