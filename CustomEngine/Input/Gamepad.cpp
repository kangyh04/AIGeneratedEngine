#include "pch.h"
#include "Gamepad.h"

#include "..\Common\Win32Helper.h"

#include <limits>

namespace Input
{
	namespace
	{
		// The largest value of a stick axis. -32768 and the diagonals reach further and are clipped to it.
		constexpr float c_maxStickMagnitude = 32767.0f;

		float ReadTrigger(BYTE value)
		{
			constexpr int c_deadZone = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
			return static_cast<float>(std::max(value - c_deadZone, 0)) / static_cast<float>(std::numeric_limits<BYTE>::max() - c_deadZone);
		}
	}

	Math::Vector2 ApplyDeadZone(SHORT x, SHORT y, SHORT deadZone)
	{
		const float magnitude = std::sqrt(static_cast<float>(x) * x + static_cast<float>(y) * y);
		if (magnitude <= deadZone)
		{
			return { 0.0f, 0.0f };
		}
		const float scale = (std::min(magnitude, c_maxStickMagnitude) - deadZone) / (c_maxStickMagnitude - deadZone) / magnitude;
		return { x * scale, y * scale };
	}

	GamepadState ReadGamepad(const XINPUT_STATE& state)
	{
		const XINPUT_GAMEPAD& gamepad = state.Gamepad;
		return {
			ApplyDeadZone(gamepad.sThumbLX, gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE),
			ApplyDeadZone(gamepad.sThumbRX, gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE),
			gamepad.wButtons,
			ReadTrigger(gamepad.bLeftTrigger),
			ReadTrigger(gamepad.bRightTrigger) };
	}

	GamepadPoller::GamepadPoller(GetStateFunction getState) :
		m_getState(getState)
	{
	}

	GamepadState GamepadPoller::Poll(float elapsedSeconds)
	{
		XINPUT_STATE state = {};
		if (m_userIndex && GetState(*m_userIndex, state))
		{
			return ReadGamepad(state);
		}
		m_userIndex.reset();

		m_secondsUntilScan -= elapsedSeconds;
		if (m_secondsUntilScan > 0.0f)
		{
			return {};
		}
		m_secondsUntilScan = c_scanIntervalSeconds;
		for (DWORD userIndex = 0; userIndex < XUSER_MAX_COUNT; userIndex++)
		{
			if (GetState(userIndex, state))
			{
				m_userIndex = userIndex;
				return ReadGamepad(state);
			}
		}
		return {};
	}

	bool GamepadPoller::GetState(DWORD userIndex, XINPUT_STATE& state) const
	{
		const DWORD result = m_getState(userIndex, &state);
		if (result == ERROR_DEVICE_NOT_CONNECTED)
		{
			return false;
		}
		if (result != ERROR_SUCCESS)
		{
			// XInputGetState returns the error code and does not set the last error.
			CustomEngine::ThrowWin32Error(result);
		}
		return true;
	}
}
