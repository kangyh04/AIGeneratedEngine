#pragma once

#include "..\Scene\GameObject.h"

namespace Physics
{
	class PhysicsModule;

	// The shape that the physics module collides, centered on its game object, which has to be a root and can have one collider.
	// Without a Rigidbody the collider is static: it stays where its transform puts it. The scale of the transform scales the shape.
	// Two touching colliders use the square root of the product of their friction and the larger restitution. A trigger pushes
	// nothing and is pushed by nothing: it only reports what overlaps it (ContactListener.h), and rays pass through it. Colliders on
	// layers that do not collide (PhysicsModule::SetLayersCollide) pass through each other without events.
	CLASS()
	class Collider : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;

		PROPERTY() float friction = 0.6f;		// 0 or more.
		PROPERTY() float restitution = 0.0f;	// From 0 (no bounce) to 1.
		PROPERTY() bool trigger = false;
		PROPERTY() int32_t layer = 0;			// From 0 to c_layerCount - 1 (PhysicsModule.h).

	protected:
		Collider() = default;

	private:
		PhysicsModule* m_physics = nullptr;	// Set once Start has added the collider.
	};

	// A box along the axes of its game object. The size of each axis is multiplied by the absolute scale factor of the axis.
	CLASS()
	class BoxCollider : public Collider
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector3 size = { 1.0f, 1.0f, 1.0f };	// Edge lengths in meters, each more than 0.
	};

	// The radius is multiplied by the largest absolute scale factor.
	CLASS()
	class SphereCollider : public Collider
	{
		GENERATED_BODY()
	public:
		PROPERTY() float radius = 0.5f;	// Meters, more than 0.
	};
}
