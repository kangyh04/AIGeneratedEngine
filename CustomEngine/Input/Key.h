#pragma once

#include <cstddef>
#include <cstdint>

namespace Input
{
	class InputState;
	struct GamepadState;

	// What a mapping of an input action reads (InputActions.h). Below MouseX it is the virtual-key code of a key or a mouse button.
	enum class Key : uint16_t
	{
		MouseX = 256,	// Mouse counts moved in the frame, to the right.
		MouseY,			// Up.
		MouseWheel,		// Notches turned in the frame, away from the user.
		GamepadLeftX,	// The sticks from -1 to 1 after their dead zones: x to the right, y up.
		GamepadLeftY,
		GamepadRightX,
		GamepadRightY,
		GamepadLT,		// The triggers from 0 to 1.
		GamepadRT,
		GamepadButtons,	// The first of 16, one for each bit of XINPUT_GAMEPAD::wButtons from the lowest.
		Count = GamepadButtons + 16
	};

	constexpr size_t c_keyCount = static_cast<size_t>(Key::Count);

	// The key in this frame: 1 for a key or a button that is down, also if it went up again within the frame, 0 for one that is up,
	// and the value of an axis. The gamepad counts only while the app is active.
	float ReadKey(Key key, const InputState& input, const GamepadState& polledGamepad);
}
