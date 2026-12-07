#pragma once

#include "Camera.h"
#include "GameObject.h"

#include <numbers>

namespace Scene
{
	// A camera at the position and rotation of its game object, which has to be a root so that its transform is the world one.
	// shortcut: a camera cannot have a parent; take the position and rotation from the world matrix when one has to follow
	// another game object.
	CLASS()
	class CameraComponent : public Component
	{
		GENERATED_BODY()
	public:
		Camera GetCamera() const
		{
			const Transform& transform = GetGameObject().transform;
			assert(transform.GetParent() == nullptr && "a camera has to be on a root game object");
			return { transform.position, transform.rotation, fovAngleY, nearZ, farZ };
		}

		PROPERTY() float fovAngleY = 70.0f * std::numbers::pi_v<float> / 180.0f;	// Vertical field of view in radians.
		PROPERTY() float nearZ = 0.01f;		// Distance from the camera to the near plane.
		PROPERTY() float farZ = 100.0f;		// Distance from the camera to the far plane.
	};
}
