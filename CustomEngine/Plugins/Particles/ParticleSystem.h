#pragma once

#include "Emitter.h"

#include "..\..\Scene\GameObject.h"

#include <memory>
#include <optional>
#include <string>

namespace Particles
{
	class ParticleModule;

	// Plays a particle effect (ParticleEffect.h) at its game object: the particle module of the world (ParticleModule.h) loads the
	// effect in Start, at once, and throws there for one that it cannot load, and moves the emitter in every frame in which the world
	// would update the component (Scene::World::CanTick), as the graphics module moves and draws the particles. Particles move in
	// world space and do not follow the game object once spawned. Calls of Play and Stop before Start choose whether it plays then.
	CLASS()
	class ParticleSystem : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;

		// The emitter, with the asset path and fingerprint of its effect. A snapshot whose effect has another fingerprint than the file
		// has now leaves the system as Start would: the effect at `effect`, from the start of its cycle if it plays at start. So does
		// a snapshot without the state of a started system, which also takes a new number from the module (ParticleModule). The
		// particles that live on the GPU are in the state of the module, which gives them only to a system that kept its effect.
		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		// The asset path of the effect, like "Particles/Embers.json". Read in Start.
		PROPERTY() std::string effect;
		PROPERTY() bool playOnStart = true;

		// Starts the first cycle of the effect, also while it plays. The particles that live go on.
		void Play();
		// Stops spawning. The particles that live go on.
		void Stop();
		// False before Start, after Stop and once an effect that does not loop has ended its cycle.
		bool IsPlaying() const;

		// Not saved in levels. Set by the particle module once it has started the system: the effect, a number that no other system
		// of the module has, which seeds the random values of the particles, and what the emitter did in the frame. The graphics module
		// draws nothing for a system without an effect.
		const std::shared_ptr<const ParticleEffect>& GetEffect() const { return m_effect; }
		const std::string& GetEffectPath() const { return m_effectPath; }	// That the effect was loaded from, which `effect` can leave.
		uint64_t GetInstance() const { return m_instance; }
		const SpawnStep& GetSpawn() const { return m_spawn; }
		float GetStepSeconds() const { return m_stepSeconds; }	// The time that the particles move in the frame.

	private:
		friend class ParticleModule;

		// The effect at the path and the emitter as Start leaves them.
		void Restart(ParticleModule& particles, std::string_view path);

		ParticleModule* m_module = nullptr;		// Set once Start has added the system.
		std::optional<bool> m_playAtStart;		// What Play or Stop chose before Start, instead of playOnStart.
		std::shared_ptr<const ParticleEffect> m_effect;
		std::string m_effectPath;
		uint64_t m_instance = 0;
		EmitterState m_emitter;
		SpawnStep m_spawn = {};
		float m_stepSeconds = 0.0f;
	};
}
