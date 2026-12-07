#pragma once

#include "..\Math\Vector.h"
#include "..\Scene\Module.h"

#include <memory>
#include <optional>

namespace Physics
{
	class Collider;
	class Rigidbody;

	// Steps of the simulation have this length. Simulate adds up the frame times and runs as many steps as fit, at most
	// c_maxStepsPerFrame in one frame; whole steps beyond that are dropped, so a slow frame does not make the next ones slower.
	constexpr float c_fixedStepSeconds = 1.0f / 60.0f;
	constexpr int c_maxStepsPerFrame = 4;

	// Right-handed with y up, in meters per second squared.
	constexpr Math::Vector3 c_defaultGravity = { 0.0f, -9.81f, 0.0f };

	// Where a ray hit a collider.
	struct RaycastHit
	{
		Collider* collider;
		Math::Vector3 point;	// On the surface of the collider.
		Math::Vector3 normal;	// Unit length, out of the surface at the point.
		float distance;			// From the origin of the ray to the point.
	};

	// The physics of a world, as its components see it: World::GetModule<Physics::PhysicsModule>(). Moves the game objects that
	// have a Rigidbody and collides the ones that have a collider (Collider.h).
	class PhysicsModule : public Scene::Module
	{
	public:
		virtual void SetGravity(const Math::Vector3& gravity) = 0;

		// The nearest collider that the ray from the origin along the direction hits within the distance, or nothing. Reads the
		// transforms when it is called, so between frames and in any Update it sees the bodies where the last step left them plus
		// whatever code moved since. Skips triggers, colliders that have not started, colliders of inactive game objects and
		// colliders that the origin is inside; a ray that starts on a surface hits it if it points inwards. A collider destroyed in
		// this frame is hit, as it collides, until World deletes it at the end of the frame. Throws std::invalid_argument if the
		// origin is not finite, the direction is not of length 1 or the distance is negative or NaN, and like a step for a collider
		// it cannot use.
		virtual std::optional<RaycastHit> Raycast(const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance) const = 0;

	private:
		friend class Collider;
		friend class Rigidbody;

		// From Start and OnDestroy of the components. Add throws std::logic_error for a second component of the same kind on a game
		// object, which a loaded level can hold.
		virtual void AddRigidbody(Rigidbody& rigidbody) = 0;
		virtual void RemoveRigidbody(Rigidbody& rigidbody) = 0;
		virtual void AddCollider(Collider& collider) = 0;
		virtual void RemoveCollider(Collider& collider) = 0;
	};

	// Each implementation has one function that creates it.
	using CreatePhysicsFunction = std::unique_ptr<PhysicsModule> (*)();

	// Rigid bodies with boxes and spheres, solved with impulses.
	std::unique_ptr<PhysicsModule> CreateImpulsePhysicsModule();

	// Moves nothing, collides nothing and hits nothing with rays.
	std::unique_ptr<PhysicsModule> CreateNullPhysicsModule();
}
