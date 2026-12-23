#include "Emitter.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace Particles
{
	namespace
	{
		// The particles of the bursts from `first` on whose times are before `end`, or up to it if `inclusive`.
		uint64_t CountBursts(const ParticleEffect& effect, size_t& first, float end, bool inclusive)
		{
			uint64_t count = 0;
			for (; first < effect.bursts.size(); first++)
			{
				const float time = effect.bursts[first].time;
				if (inclusive ? time > end : time >= end)
				{
					break;
				}
				count += effect.bursts[first].count;
			}
			return count;
		}

		uint64_t CountAllBursts(const ParticleEffect& effect)
		{
			uint64_t count = 0;
			for (const Burst& burst : effect.bursts)
			{
				count += burst.count;
			}
			return count;
		}
	}

	void Play(EmitterState& state)
	{
		state.playing = true;
		state.time = 0.0f;
		state.rateCredit = 0.0f;
		state.nextBurst = 0;
	}

	SpawnStep Advance(const ParticleEffect& effect, EmitterState& state, float deltaSeconds)
	{
		assert(deltaSeconds >= 0.0f && std::isfinite(deltaSeconds) && "a step is finite and from 0");
		if (!state.playing)
		{
			return { state.head, 0, state.sequence };
		}

		// Counts saturate at the capacity, more than which never spawn in one step.
		const uint64_t capacity = effect.maxParticles;
		const float end = state.time + deltaSeconds;
		uint64_t count = 0;
		float rateSeconds = deltaSeconds;
		if (end < effect.duration)
		{
			count += CountBursts(effect, state.nextBurst, end, false);
			state.time = end;
		}
		else if (!effect.loop)
		{
			count += CountBursts(effect, state.nextBurst, effect.duration, true);
			rateSeconds = effect.duration - state.time;
			state.playing = false;
			state.time = effect.duration;
		}
		else
		{
			// The rest of this cycle, every whole cycle after it, and the start of the cycle in which the step ends.
			count += CountBursts(effect, state.nextBurst, effect.duration, true);
			const double remainder = std::fmod(static_cast<double>(end), static_cast<double>(effect.duration));
			const double wholeCycles = std::round((end - remainder) / effect.duration) - 1.0;
			count += static_cast<uint64_t>(std::min(wholeCycles, static_cast<double>(capacity))) * CountAllBursts(effect);
			state.time = static_cast<float>(remainder);
			state.nextBurst = 0;
			count += CountBursts(effect, state.nextBurst, state.time, false);
		}

		state.rateCredit += effect.rate * rateSeconds;
		const float whole = std::floor(state.rateCredit);
		state.rateCredit -= whole;
		count += static_cast<uint64_t>(std::min(whole, static_cast<float>(capacity)));

		count = std::min(count, capacity);
		const SpawnStep step = { state.head, static_cast<uint32_t>(count), state.sequence };
		state.head = static_cast<uint32_t>((state.head + count) % capacity);
		state.sequence += static_cast<uint32_t>(count);
		return step;
	}

	Math::Vector3 EmitterMove(const std::optional<Math::Vector3>& before, const Math::Vector3& now, float seconds)
	{
		if (!before)
		{
			return {};
		}
		const Math::Vector3 move = now - *before;
		return Math::Length(move) > c_maxEmitterSpeed * seconds ? Math::Vector3{} : move;
	}
}
