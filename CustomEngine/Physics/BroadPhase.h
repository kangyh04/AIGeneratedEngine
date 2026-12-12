#pragma once

#include "Bounds.h"
#include "PhysicsModule.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace Physics
{
	// The key of a pair of ids: the smaller one in the upper half, so that keys sort by the first id and then by the second.
	inline uint64_t PairKey(uint32_t a, uint32_t b)
	{
		return a < b ? (static_cast<uint64_t>(a) << 32) | b : (static_cast<uint64_t>(b) << 32) | a;
	}

	constexpr int32_t c_noProxy = -1;

	// Finds the pairs of colliders whose bounds overlap, so that only those are tested exactly. Each collider has a proxy that holds
	// its bounds and an id of the caller. The bounds can be any box that holds the collider during a step, such as the box that a
	// moving collider sweeps from the start to the end of a step.
	class BroadPhase
	{
	public:
		virtual ~BroadPhase() = default;

		// Returns the proxy, for Move and Remove.
		virtual int32_t Add(uint32_t id, const Bounds& bounds) = 0;
		virtual void Move(int32_t proxy, const Bounds& bounds) = 0;
		virtual void Remove(int32_t proxy) = 0;

		// Replaces the keys with those of the pairs whose bounds overlap or touch, each pair once, in no particular order.
		virtual void FindPairs(std::vector<uint64_t>& keys) = 0;
	};

	std::unique_ptr<BroadPhase> CreateBroadPhase(BroadPhaseKind kind);
}
