#pragma once

#include "..\Scene\GameObject.h"

namespace Physics
{
	class PhysicsModule;

	// Lets the physics module of the world move its game object, which has to be a root. A dynamic body falls with gravity and is
	// pushed by contacts. A kinematic body follows its transform, which code moves, and pushes dynamic bodies without being pushed.
	// With a collider on the same game object the body collides; without one it only falls.
	CLASS()
	class Rigidbody : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;

		PROPERTY() float mass = 1.0f;	// Kilograms, more than 0. Unused while kinematic.
		PROPERTY() bool kinematic = false;

		// In world space, in meters and radians per second. Each step of a dynamic body starts from them and writes them back.
		Math::Vector3 linearVelocity = { 0.0f, 0.0f, 0.0f };
		Math::Vector3 angularVelocity = { 0.0f, 0.0f, 0.0f };

	private:
		PhysicsModule* m_physics = nullptr;	// Set once Start has added the rigidbody.
	};
}
