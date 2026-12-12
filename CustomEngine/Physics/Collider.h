#pragma once

#include "Collision.h"

#include "..\Scene\GameObject.h"

namespace Physics
{
	class PhysicsModule;

	// The shape that the physics module collides, centered on its game object, which has to be a root and can have one collider.
	// Without a Rigidbody the collider is static: it stays where its transform puts it. The scale of the transform scales the shape.
	// Two touching colliders use the square root of the product of their friction and the larger restitution. A trigger pushes
	// nothing and is pushed by nothing: it only reports what overlaps it (ContactListener.h), and rays pass through it. Colliders on
	// layers that do not collide (PhysicsModule::SetLayersCollide) pass through each other without events. A CharacterController
	// (CharacterController.h) is a collider too.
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

	// The shape that the physics module collides for the collider, where the transform of its game object, a root, puts it now.
	// Throws std::invalid_argument naming the game object for a position that is not finite, a rotation that is not of length 1,
	// a size that the scale does not leave above 0 or a capsule that physics cannot use, and std::logic_error for a collider that
	// is not a box, a sphere or a CharacterController. Defined with the physics module (ImpulsePhysics.cpp).
	Shape GetWorldShape(const Collider& collider);
}
