#pragma once

#include "..\..\Physics\PhysicsModule.h"
#include "..\..\Scene\GameObject.h"

#include <cstdint>
#include <numbers>

namespace AI
{
	// What its game object sees: the target, from an eye eyeHeight above the position of the game object, if the target is within
	// the range, within the cone of the field of view around the local +z axis of the game object, and no collider on the layers of
	// the mask is in between (PhysicsModule::Raycast), but for one of the target. Positions are of the world transforms; the target
	// has to outlive the pointer.
	CLASS()
	class Sight : public Scene::Component
	{
		GENERATED_BODY()
	public:
		// False without a target or while not enabled. Throws std::invalid_argument for a property out of its range, and
		// std::logic_error if the world has no physics module.
		bool CanSeeTarget() const;

		PROPERTY() Scene::GameObject* target = nullptr;
		PROPERTY() float range = 10.0f;	// Meters, 0 or more.
		PROPERTY() float fieldOfView = 2.0f * std::numbers::pi_v<float> / 3.0f;	// Radians across the cone, from 0 to 2 pi.
		PROPERTY() float eyeHeight = 0.0f;	// Meters along the world y axis.
		// Of the colliders that hide the target. Without the layer of a collider of its own game object, that collider hides nothing.
		PROPERTY() uint32_t layerMask = Physics::c_allLayers;
	};
}
