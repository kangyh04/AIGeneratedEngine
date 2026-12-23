#pragma once

#include "..\Math\Vector.h"

namespace Physics
{
	class Collider;

	// What a CharacterController touched during a move (CharacterController.h).
	struct ControllerColliderHit
	{
		Collider* collider;
		Math::Vector3 point;			// On the surface of the collider.
		Math::Vector3 normal;			// Unit length, out of the surface of the collider at the point.
		Math::Vector3 moveDirection;	// Unit length: where the controller was moving when it touched the collider.
	};

	// An interface for a component that hears the contacts of the collider on its game object. The component derives from it
	// besides its reflected parent: class Listener : public Scene::Component, public Physics::ContactListener.
	// A pair of colliders makes events only if one of them has a Rigidbody or is a CharacterController, which counts as a kinematic
	// body: collision events while they touch and push each other (one of them dynamic, neither a trigger), trigger events while
	// they overlap and one of them is a trigger. Each step compares the pairs with those of the step before. A pair that meets
	// within a step only because a body is continuous (Rigidbody::continuous) touches in that step, also if it parts again before
	// the end of it. After the steps of a frame, Simulate of the physics module calls the listeners of both game objects with the
	// collider of the other one, in the order of the steps and within a step in a fixed order.
	// A pair whose collider is removed or disabled or whose game object becomes inactive ends without an exit event. A pair that changes
	// between collision and trigger exits as one and enters as the other in the same step. Each object of a Scene::MeshInstances
	// makes its own pairs: a body that touches two objects of one collider hears that collider twice.
	// A listener hears an event only while World would update it and both colliders can tick (Scene::World::CanTick), checked
	// at each call: a listener can destroy or deactivate either game object, move it or add components during an event.
	// OnControllerColliderHit comes from CharacterController::Move instead, for each collider that the move touched, in the order
	// it touched them and under the same conditions, before Move returns.
	class ContactListener
	{
	public:
		virtual void OnCollisionEnter([[maybe_unused]] Collider& other) {}
		virtual void OnCollisionExit([[maybe_unused]] Collider& other) {}
		virtual void OnTriggerEnter([[maybe_unused]] Collider& other) {}
		virtual void OnTriggerExit([[maybe_unused]] Collider& other) {}
		virtual void OnControllerColliderHit([[maybe_unused]] const ControllerColliderHit& hit) {}

	protected:
		// The game object owns the component, which is not deleted through the interface.
		~ContactListener() = default;
	};
}
