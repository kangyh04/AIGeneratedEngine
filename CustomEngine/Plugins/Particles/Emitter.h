#pragma once

#include "ParticleEffect.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Particles
{
	// Where an emitter is in its cycles and in the ring of particles of its instance, which has maxParticles slots and overwrites
	// the oldest particle when it is full.
	struct EmitterState
	{
		bool playing = false;
		float time = 0.0f;			// Seconds into the cycle.
		float rateCredit = 0.0f;	// The fraction of a particle that the rate has spawned.
		size_t nextBurst = 0;		// The first burst of the cycle that has not spawned.
		uint32_t head = 0;			// The slot of the next particle.
		uint32_t sequence = 0;		// The number of particles spawned before the next one, modulo 2^32.
	};

	// The particles that a step spawns: `count` of them, at most maxParticles, into the slots from `first` on, after the last slot
	// the first one again, with the spawn sequence numbers from `sequence` on.
	struct SpawnStep
	{
		uint32_t first;
		uint32_t count;
		uint32_t sequence;
	};

	// Starts the first cycle, keeping the ring.
	void Play(EmitterState& state);

	// Moves a playing emitter the seconds, from 0, forward: the rate spawns while a cycle lasts, and a burst once its cycle reaches
	// or passes its time. A cycle that ends starts the next one if the effect loops, and otherwise stops the emitter. A step spawns
	// at most maxParticles, which replace every particle of the ring, however many more the rate and the bursts give.
	SpawnStep Advance(const ParticleEffect& effect, EmitterState& state, float deltaSeconds);

	// Meters per second above which an emitter has jumped to its position instead of moving there.
	constexpr float c_maxEmitterSpeed = 100.0f;

	// The way along which the particles of a step of the seconds spawn: from the position of the emitter in the step before to its
	// position now, or 0 without a position before or for a jump.
	// shortcut: a jump that is short enough for c_maxEmitterSpeed spreads the particles of one step over it; add a function with
	// which the game reports a jump when it needs one.
	Math::Vector3 EmitterMove(const std::optional<Math::Vector3>& before, const Math::Vector3& now, float seconds);
}
