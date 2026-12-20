#pragma once

#include "..\Math\Vector.h"

#include <Xinput.h>

#include <optional>

namespace Input
{
	struct GamepadState
	{
		Math::Vector2 leftStick;	// x to the right and y up, with a length from 0 to 1 after the dead zone.
		Math::Vector2 rightStick;
		WORD buttons;				// XINPUT_GAMEPAD_* bits of the buttons that are down.
		float leftTrigger;			// From 0 to 1 after the dead zone.
		float rightTrigger;
	};

	// Circular dead zone: a stick closer to the center than deadZone reads as 0, and the rest of the way is stretched to 0 to 1.
	Math::Vector2 ApplyDeadZone(SHORT x, SHORT y, SHORT deadZone);

	// Applies the dead zones that Xinput.h recommends.
	GamepadState ReadGamepad(const XINPUT_STATE& state);

	// Reads the first connected gamepad and keeps it until it is disconnected.
	class GamepadPoller
	{
	public:
		// For performance, the XInput documentation recommends checking slots without a gamepad only every few seconds.
		static constexpr float c_scanIntervalSeconds = 2.0f;

		using GetStateFunction = DWORD(WINAPI*)(DWORD userIndex, XINPUT_STATE* state);

		// Takes the function to call, so that tests can replace XInputGetState.
		explicit GamepadPoller(GetStateFunction getState);

		// The state of the gamepad in use, or nothing pushed or pressed without one.
		GamepadState Poll(float elapsedSeconds);

	private:
		// False if no gamepad is connected to the slot.
		bool GetState(DWORD userIndex, XINPUT_STATE& state) const;

		GetStateFunction m_getState;
		std::optional<DWORD> m_userIndex;
		float m_secondsUntilScan = 0.0f;
	};
}
