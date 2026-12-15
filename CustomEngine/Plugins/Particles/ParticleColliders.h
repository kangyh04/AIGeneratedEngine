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
	// those nearest to its emitter: more than the demo world holds, and 2.5 KiB of colliders in each frame on the GPU.
	constexpr size_t c_maxColliders = 32;

	// A collider that particles bounce off, where its transform puts it now: a box, a sphere, or of a MeshCollider a convex hull or a
	// triangle mesh, whose particles hit the triangles of its collision mesh, also of a convex one, on the side that they face.
	struct Collider
	{
		Physics::Shape shape;
		const Physics::CollisionMesh* mesh;	// Of a MeshCollider, which keeps it while it lives; nullptr for a box or a sphere.
	};

	// Appends the colliders that are not triggers, of the active game objects of the world, where their transforms put them now
	// (Physics::GetPlacements and GetWorldShape, which throw for a collider that physics cannot use): static ones and those of a
	// Rigidbody alike, one for each object of a Scene::MeshInstances, in the order of the levels, their game objects and the objects. Leaves out the capsules of character controllers, which the particles do not
	// collide with, and mesh colliders without a collision mesh, which physics does not collide either: those that have not started
	// and all of them with a physics module that loads no meshes.
	void CollectColliders(const Scene::World& world, std::vector<Collider>& colliders);

	// Sets `nearest` to the colliders, or if there are more than c_maxColliders to that many nearest to the point, by the distance to
	// the surfaces of boxes and spheres and to the bounds of meshes (Physics::GetBounds), 0 inside them, nearest first; colliders at
	// the same distance keep their order.
	void SelectNearest(std::span<const Collider> colliders, const Math::Vector3& point, std::vector<Collider>& nearest);
}
