#include "pch.h"
#include "CameraControls.h"

#include "Gamepad.h"
#include "InputState.h"

namespace Input
{
	namespace
	{
		// 1 if only the positive key is down, -1 if only the negative one.
		float Axis(const InputState& input, int negativeKey, int positiveKey)
		{
			return static_cast<float>(input.IsDown(positiveKey)) - static_cast<float>(input.IsDown(negativeKey));
		}

		float Axis(WORD buttons, WORD negativeButton, WORD positiveButton)
		{
			return static_cast<float>((buttons & positiveButton) != 0) - static_cast<float>((buttons & negativeButton) != 0);
		}
	}

	CameraControls ReadCameraControls(const InputState& input, const GamepadState& polledGamepad, float elapsedSeconds)
	{
		// XInput keeps reporting the gamepad while another app is active. XInputEnable, which the XInput documentation offers for
		// this, is deprecated.
		const GamepadState gamepad = input.IsActive() ? polledGamepad : GamepadState{};

		Math::Vector3 move =
		{
			Axis(input, 'A', 'D') + gamepad.leftStick.x,
			Axis(input, 'Q', 'E') + Axis(gamepad.buttons, XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER),
			Axis(input, 'W', 'S') - gamepad.leftStick.y,
		};

		// Otherwise two keys at once, or keyboard and stick together, would move faster than one.
		const float length = Math::Length(move);
		if (length > 1.0f)
		{
			move = move / length;
		}

		// The stick sets how fast to turn, while the mouse reports how far it moved.
		Math::Vector2 look = gamepad.rightStick * (c_stickRadiansPerSecond * elapsedSeconds);
		if (input.IsDown(VK_RBUTTON))
		{
			// Raw Input y grows downward.
			const POINT mouse = input.GetMouseDelta();
			look = look + Math::Vector2{ static_cast<float>(mouse.x), static_cast<float>(-mouse.y) } * c_mouseRadiansPerCount;
		}

		const bool fast = input.IsDown(VK_SHIFT) || (gamepad.buttons & XINPUT_GAMEPAD_LEFT_THUMB) != 0;
		return { move, look, fast };
	}
}
