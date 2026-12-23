#pragma once

#include "..\Math\Quaternion.h"
#include "..\Math\Vector.h"
#include "..\Scene\Module.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace Physics
{
	class CharacterController;
	class Collider;
	class MeshCollider;
	class Rigidbody;
	struct CollisionMesh;
	struct ControllerCollisions;

	// Steps of the simulation have this length. Simulate adds up the frame times and runs as many steps as fit, at most
	// c_maxStepsPerFrame in one frame; whole steps beyond that are dropped, so a slow frame does not make the next ones slower.
	constexpr float c_fixedStepSeconds = 1.0f / 60.0f;
	constexpr int c_maxStepsPerFrame = 4;

	// Right-handed with y up, in meters per second squared.
	constexpr Math::Vector3 c_defaultGravity = { 0.0f, -9.81f, 0.0f };

	// A collider is on one layer, from 0 to c_layerCount - 1. A layer mask has the bit 1 << layer of each layer it holds.
	constexpr int32_t c_layerCount = 32;
	constexpr uint32_t c_allLayers = 0xFFFFFFFF;

	// How the physics module finds the pairs of colliders whose bounds overlap, which it then tests exactly. The results are the
	// same to the bit; only the time differs.
	enum class BroadPhaseKind
	{
		AllPairs,		// Tests the bounds of every pair.
		SweepAndPrune,	// Sorts the bounds along one axis and tests the pairs that overlap on it.
		AabbTree,		// A tree of bounds with room to move, which it updates only for colliders that leave their room.
		Octree,			// A loose octree on a grid of cubes (Spatial::Octree), which moves a collider only when it leaves the room of its cube.
	};

	// Where a ray hit a collider.
	struct RaycastHit
	{
		Collider* collider;
		Math::Vector3 point;	// On the surface of the collider.
		Math::Vector3 normal;	// Unit length, out of the surface at the point.
		float distance;			// From the origin of the ray to the point.
	};

	// Where a moving shape first came within reach of a collider.
	struct SweepHit
	{
		Collider* collider;
		Math::Vector3 point;	// On the surface of the collider, where the shape touches it.
		Math::Vector3 normal;	// Unit length, out of the surface of the collider at the point.
		float distance;			// How far the shape moved along the direction until it touched the collider.
	};

	// What the last Simulate did, for showing how long physics takes.
	struct PhysicsStats
	{
		BroadPhaseKind broadPhase;	// The one that the module was created with.
		uint32_t steps;				// Fixed steps, 0 before the first Simulate.
		float stepMilliseconds;		// Of the steps together, without sending the contact events.
	};

	// The physics of a world, as its components see it: World::GetModule<Physics::PhysicsModule>(). Moves the game objects that
	// have a Rigidbody and collides the ones that have a collider (Collider.h).
	class PhysicsModule : public Scene::Module
	{
	public:
		virtual PhysicsStats GetStats() const = 0;

		// Whether GetStats gives the time of the steps, as it does until this says otherwise, or 0, so that what a game shows or saves
		// of the stats is the same each time that the same frames run.
		void SetStepsTimed(bool timed) { m_stepsTimed = timed; }

		virtual void SetGravity(const Math::Vector3& gravity) = 0;

		// Whether colliders on the two layers collide, trigger and make events, both ways round; rays take a mask instead. Every
		// pair of layers does until this says otherwise. Takes effect with the next step: a pair that it ends exits with an event.
		// Not saved in level files. Throws std::invalid_argument for a layer outside 0 to c_layerCount - 1.
		virtual void SetLayersCollide(int32_t layerA, int32_t layerB, bool collide) = 0;

		// The nearest collider that the ray from the origin along the direction hits within the distance, or nothing. Reads the
		// transforms when it is called, so between frames and in any Update it sees the bodies where the last step left them plus
		// whatever code moved since. Skips triggers, colliders on layers outside the mask, colliders that have not started,
		// colliders that are not enabled or of inactive game objects and colliders that the origin is inside; a ray that starts on a
		// surface hits it if it points inwards. A collider destroyed in this frame is hit, as it collides, until World deletes it at the end of the frame.
		// Throws std::invalid_argument if the origin is not finite, the direction is not of length 1 or the distance is negative or
		// NaN, and like a step for a collider it cannot use.
		virtual std::optional<RaycastHit> Raycast(const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance,
			uint32_t layerMask) const = 0;

		// The nearest collider that the shape moving from where it is along the direction, without turning, touches within the
		// distance, or nothing: a sphere around the center, a capsule of the spheres around the two points and the segment between
		// them, or a box with the half extents along the axes that the rotation turns. Reads the transforms as Raycast does and
		// skips the colliders that it skips, the ignored collider if there is one (a CharacterController leaves out its own this
		// way), and colliders that the shape overlaps at the start or, for two boxes, touches then. Throws std::invalid_argument
		// for a center, point or rotation that is not finite, a rotation that is not of length 1, a radius or half extent that is
		// not more than 0, and as Raycast for the direction and the distance, and like a step for a collider it cannot use.
		virtual std::optional<SweepHit> SweepSphere(const Math::Vector3& center, float radius, const Math::Vector3& direction,
			float maxDistance, uint32_t layerMask, const Collider* ignored) const = 0;
		virtual std::optional<SweepHit> SweepCapsule(const Math::Vector3& pointA, const Math::Vector3& pointB, float radius,
			const Math::Vector3& direction, float maxDistance, uint32_t layerMask, const Collider* ignored) const = 0;
		virtual std::optional<SweepHit> SweepBox(const Math::Vector3& center, const Math::Vector3& halfExtents,
			const Math::Quaternion& rotation, const Math::Vector3& direction, float maxDistance, uint32_t layerMask,
			const Collider* ignored) const = 0;

		// Replace the colliders with those that the shape touches or holds or that hold it: the sphere around the center, the box with
		// the half extents along the axes that the rotation turns, or the capsule of the spheres around the two points and the segment
		// between them. A triangle MeshCollider counts if the shape touches one of its triangles from either side or, for a closed
		// mesh, lies inside it, as for a trigger. Each collider is there once, also one that the shape touches at several objects of
		// a Scene::MeshInstances. The colliders go in the order in which the module took the first Rigidbody or collider of their game
		// objects, which a game object keeps while it has either. Read the transforms as Raycast does and
		// skip triggers, colliders on layers outside the mask, colliders that have not started and colliders that are not
		// enabled or of inactive game objects; a collider destroyed in this frame counts until World deletes it at the end of the
		// frame. Throw std::invalid_argument for a center or point that is not finite, a radius or half extent that is not more than 0 or a
		// rotation that is not of length 1, and like a step for a collider they cannot use.
		virtual void OverlapSphere(const Math::Vector3& center, float radius, uint32_t layerMask, std::vector<Collider*>& colliders) const = 0;
		virtual void OverlapBox(const Math::Vector3& center, const Math::Vector3& halfExtents, const Math::Quaternion& rotation,
			uint32_t layerMask, std::vector<Collider*>& colliders) const = 0;
		virtual void OverlapCapsule(const Math::Vector3& pointA, const Math::Vector3& pointB, float radius, uint32_t layerMask,
			std::vector<Collider*>& colliders) const = 0;

	protected:
		// Gives the collider what AddCollider loaded for it.
		static void SetCollisionMesh(MeshCollider& collider, std::shared_ptr<const CollisionMesh> mesh);

		bool m_stepsTimed = true;

	private:
		friend class CharacterController;
		friend class Collider;
		friend class Rigidbody;

		// From Start and OnDestroy of the components. Add throws std::logic_error for a second component of the same kind on a game
		// object, which a loaded level can hold.
		virtual void AddRigidbody(Rigidbody& rigidbody) = 0;
		virtual void RemoveRigidbody(Rigidbody& rigidbody) = 0;
		virtual void AddCollider(Collider& collider) = 0;
		virtual void RemoveCollider(Collider& collider) = 0;

		// CharacterController::Move, which documents it.
		virtual ControllerCollisions MoveController(CharacterController& controller, const Math::Vector3& displacement) = 0;
	};

	// Each implementation has one function that creates it. MeshCollider paths are relative to the asset root.
	using CreatePhysicsFunction = std::unique_ptr<PhysicsModule> (*)(BroadPhaseKind broadPhase, const std::filesystem::path& assetRoot);

	// Rigid bodies with boxes, spheres and meshes, solved with impulses.
	std::unique_ptr<PhysicsModule> CreateImpulsePhysicsModule(BroadPhaseKind broadPhase, const std::filesystem::path& assetRoot);

	// Moves nothing, collides nothing, hits nothing with rays or sweeps and overlaps nothing; character controllers stay where they
	// are, touch nothing and are never grounded. The broad phase, the layers and the asset root change nothing but the stats, which
	// show no steps, and mesh colliders load nothing.
	std::unique_ptr<PhysicsModule> CreateNullPhysicsModule(BroadPhaseKind broadPhase, const std::filesystem::path& assetRoot);
}
