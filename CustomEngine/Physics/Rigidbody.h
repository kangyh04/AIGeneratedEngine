#pragma once

#include "..\Scene\GameObject.h"

namespace Physics
{
	class PhysicsModule;

	// Lets the physics module of the world move its game object, which has to be a root. A dynamic body falls with gravity and is
	// pushed by contacts. A kinematic body follows its transform, which code moves, and pushes dynamic bodies without being pushed.
	// With a collider on the same game object the body collides; without one it only falls. A continuous dynamic body also finds
	// the first time within each step at which it meets each collider that is not a trigger, moving or not, and solves the contact
	// there, so that it does not pass through thin colliders between two steps; triggers can still miss it.
	CLASS()
	class Rigidbody : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		PROPERTY() float mass = 1.0f;	// Kilograms, more than 0. Unused while kinematic.
		PROPERTY() bool kinematic = false;
		PROPERTY() bool continuous = false;	// Costs time in each step for each collider near the path. Unused while kinematic.
		PROPERTY() bool upright = false;	// Turns only around the world y axis, so that nothing tips it over. Unused while kinematic.

		// In world space, in meters and radians per second. Each step of a dynamic body starts from them and writes them back.
		STATE() Math::Vector3 linearVelocity = { 0.0f, 0.0f, 0.0f };
		STATE() Math::Vector3 angularVelocity = { 0.0f, 0.0f, 0.0f };

	private:
		PhysicsModule* m_physics = nullptr;	// Set once Start has added the rigidbody.
	};
}
