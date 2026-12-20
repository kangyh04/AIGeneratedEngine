#include "pch.h"
#include "Key.h"

#include "Gamepad.h"
#include "InputState.h"

namespace Input
{
	float ReadKey(Key key, const InputState& input, const GamepadState& polledGamepad)
	{
		if (key < Key::MouseX)
		{
			// shortcut: a key that goes up and down again within one frame reads as held, so that its second press is lost. Pass
			// InputState::WasPressed on to the actions when frames get long enough for two presses.
			const int code = static_cast<int>(key);
			return input.IsDown(code) || input.WasPressed(code) ? 1.0f : 0.0f;
		}

		// XInput keeps reporting the gamepad while another app is active (CameraControls.cpp).
		const GamepadState gamepad = input.IsActive() ? polledGamepad : GamepadState{};
		switch (key)
		{
		case Key::MouseX:
			return static_cast<float>(input.GetMouseDelta().x);
		case Key::MouseY:
			return static_cast<float>(-input.GetMouseDelta().y);	// Raw Input y grows downward.
		case Key::MouseWheel:
			return static_cast<float>(input.GetWheelDelta()) / WHEEL_DELTA;
		case Key::GamepadLeftX:
			return gamepad.leftStick.x;
		case Key::GamepadLeftY:
			return gamepad.leftStick.y;
		case Key::GamepadRightX:
			return gamepad.rightStick.x;
		case Key::GamepadRightY:
			return gamepad.rightStick.y;
		case Key::GamepadLT:
			return gamepad.leftTrigger;
		case Key::GamepadRT:
			return gamepad.rightTrigger;
		default:
			return static_cast<float>(gamepad.buttons >> (static_cast<int>(key) - static_cast<int>(Key::GamepadButtons)) & 1);
		}
	}
}
