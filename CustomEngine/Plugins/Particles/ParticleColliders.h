// The colliders that the particles of effects with collision (ParticleEffect::collision) bounce off.
#pragma once

#include "..\..\Physics\Collision.h"

#include <cstddef>
#include <span>
#include <vector>

namespace Scene
{
	class World;
}

namespace Particles
{
	// Every particle of an effect with collision tests each of its colliders in every frame, so an instance takes at most this many,
	// those nearest to its emitter: more than the demo world holds, and 2 KiB of shapes in each frame on the GPU.
	constexpr size_t c_maxColliders = 32;

	// Appends the shapes of the colliders that are not triggers, of the active game objects of the world, where their transforms put
	// them now (Physics::GetWorldShape, which throws for a collider that physics cannot use): static ones and those of a Rigidbody
	// alike, in the order of the levels and their game objects. Leaves out the capsules of character controllers, which the
	// particles do not collide with.
	void CollectColliders(const Scene::World& world, std::vector<Physics::Shape>& shapes);

	// Sets `nearest` to the shapes, or if there are more than c_maxColliders to that many nearest to the point, by the distance to
	// their surfaces, 0 inside them, nearest first; shapes at the same distance keep their order.
	void SelectNearest(std::span<const Physics::Shape> shapes, const Math::Vector3& point, std::vector<Physics::Shape>& nearest);
}
