#pragma once

#include "..\Math\Vector.h"

namespace Input
{
	// Declared, not included: the input module interface that components see includes this header and does without Win32.
	class InputState;
	struct GamepadState;

	constexpr float c_mouseRadiansPerCount = 0.002f;	// About 90 degrees for 800 counts, an inch with a common mouse.
	constexpr float c_stickRadiansPerSecond = 2.0f;		// About 115 degrees per second with the stick pushed all the way.

	// What the input of one frame does to a free camera.
	struct CameraControls
	{
		Math::Vector3 move;		// x to the right and z backward in the camera, y up in the world. Length at most 1.
		Math::Vector2 look;		// Radians to turn during this frame: x to the right, y up.
		bool fast;
	};

	// Move with WASD and the left stick, up and down with E, Q, RB and LB. Look with the mouse while the right button is down,
	// and with the right stick. Fast with Shift and by pressing the left stick. Keyboard and gamepad add up, and the gamepad counts
	// only while the app is active.
	CameraControls ReadCameraControls(const InputState& input, const GamepadState& polledGamepad, float elapsedSeconds);
}
