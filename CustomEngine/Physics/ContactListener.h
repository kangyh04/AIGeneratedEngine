#pragma once

#include "..\Scene\GameObject.h"

namespace Physics
{
	class Collider;

	// A component that hears the contacts of the collider on its game object. A component that wants them derives from this
	// instead of Scene::Component, because a reflected class has one parent.
	// A pair of colliders makes events only if one of them has a Rigidbody: collision events while they touch and push each other
	// (one of them dynamic, neither a trigger), trigger events while they overlap and one of them is a trigger. Each step compares
	// the pairs with those of the step before. A pair that meets within a step only because a body is continuous
	// (Rigidbody::continuous) touches in that step, also if it parts again before the end of it. After the steps of a frame,
	// Simulate of the physics module calls the listeners of both game objects with the collider of the other one, in the order of
	// the steps and within a step in a fixed order.
	// A pair whose collider is removed or whose game object becomes inactive ends without an exit event. A pair that changes
	// between collision and trigger exits as one and enters as the other in the same step.
	// A listener hears an event only while World would update it and both colliders can tick (Scene::World::CanTick), checked
	// at each call: a listener can destroy or deactivate either game object, move it or add components during an event.
	CLASS()
	class ContactListener : public Scene::Component
	{
		GENERATED_BODY()
	public:
		virtual void OnCollisionEnter([[maybe_unused]] Collider& other) {}
		virtual void OnCollisionExit([[maybe_unused]] Collider& other) {}
		virtual void OnTriggerEnter([[maybe_unused]] Collider& other) {}
		virtual void OnTriggerExit([[maybe_unused]] Collider& other) {}

	protected:
		ContactListener() = default;
	};
}
