#pragma once

#include "..\Math\Quaternion.h"

namespace Scene
{
	// With the rotation (0, 0, 0, 1) the camera looks along -z with +x to the right and +y up, like LookAtRH.
	struct Camera
	{
		Math::Vector3 position;		// In world space.
		Math::Quaternion rotation;	// Unit length.
		float fovAngleY;			// Vertical field of view in radians.
		float nearZ;				// Distance from the camera to the near plane.
		float farZ;					// Distance from the camera to the far plane.
	};

	// The world transform of the camera turns it and then moves it to its position. The inverse moves back and then turns back,
	// and the inverse of a rotation is its transpose.
	inline Math::Matrix4x4 ViewMatrix(const Camera& camera)
	{
		return Math::Translation(camera.position * -1.0f) * Math::Transpose(Math::ToMatrix(camera.rotation));
	}

	inline Math::Matrix4x4 ProjectionMatrix(const Camera& camera, float aspectRatio)
	{
		return Math::PerspectiveFovRH(camera.fovAngleY, aspectRatio, camera.nearZ, camera.farZ);
	}
}
