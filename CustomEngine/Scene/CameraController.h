#pragma once

#include "Camera.h"

#include <algorithm>

namespace Scene
{
	// Short of straight up or down, where the yaw would no longer turn the direction of view.
	constexpr float c_maxPitch = 89.0f * std::numbers::pi_v<float> / 180.0f;

	constexpr float c_moveSpeed = 1.5f;	// World units per second. The cube is 1 unit wide.
	constexpr float c_fastMoveFactor = 4.0f;

	// The turn of a camera without roll.
	struct CameraAngles
	{
		float yaw;		// Radians around the world y axis, from -pi to pi. 0 looks along -z; positive turns to the left.
		float pitch;	// Radians up from the horizon, from -c_maxPitch to c_maxPitch.
	};

	// The angles that look from the eye at the target, which has to be within c_maxPitch of the horizon.
	inline CameraAngles LookAtAngles(const Math::Vector3& eye, const Math::Vector3& target)
	{
		const Math::Vector3 direction = target - eye;
		const float horizontal = std::sqrt(direction.x * direction.x + direction.z * direction.z);
		const float pitch = std::atan2(direction.y, horizontal);
		assert(horizontal > 0.0f && std::abs(pitch) <= c_maxPitch);
		return { std::atan2(-direction.x, -direction.z), pitch };
	}

	// a * b applies a first: the camera tilts around its own x axis, then turns around the world y axis.
	inline Math::Quaternion CameraRotation(const CameraAngles& angles)
	{
		return Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, angles.pitch) *
			Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, angles.yaw);
	}

	// The angles that CameraRotation turns back into a rotation without roll, which has to have the length 1. The pitch is limited
	// to c_maxPitch, so a rotation that looks closer to straight up or down comes back short of it.
	inline CameraAngles CameraAnglesFromRotation(const Math::Quaternion& rotation)
	{
		// The tilt leaves the x axis of the camera alone, so the yaw alone turns it, also where the view is vertical. Its y axis
		// keeps the cosine of the pitch, and the direction of view the sine.
		const Math::Vector3 right = Math::Rotate({ 1.0f, 0.0f, 0.0f }, rotation);
		const Math::Vector3 up = Math::Rotate({ 0.0f, 1.0f, 0.0f }, rotation);
		const Math::Vector3 forward = Math::Rotate({ 0.0f, 0.0f, -1.0f }, rotation);
		return { std::atan2(-right.z, right.x), std::clamp(std::atan2(forward.y, up.y), -c_maxPitch, c_maxPitch) };
	}

	// Turns by look, in radians with x to the right and y up, and then moves along move: x to the right and z backward in the
	// camera, which moves along the direction of view, and y up in the world. The length of move scales the speed.
	inline void UpdateCamera(Camera& camera, CameraAngles& angles, const Math::Vector3& move, const Math::Vector2& look, bool fast,
		float elapsedSeconds)
	{
		// The remainder keeps the yaw small, and so its precision, however often the camera turns around.
		constexpr float c_fullTurn = 2.0f * std::numbers::pi_v<float>;
		angles.yaw = std::remainder(angles.yaw - look.x, c_fullTurn);
		angles.pitch = std::clamp(angles.pitch + look.y, -c_maxPitch, c_maxPitch);
		camera.rotation = CameraRotation(angles);

		const float distance = c_moveSpeed * (fast ? c_fastMoveFactor : 1.0f) * elapsedSeconds;
		const Math::Vector3 inCamera = Math::Rotate({ move.x, 0.0f, move.z }, camera.rotation);
		camera.position = camera.position + (inCamera + Math::Vector3{ 0.0f, move.y, 0.0f }) * distance;
	}
}
