#pragma once

#include <bitset>

namespace Input
{
	// Keyboard and mouse state built from window messages and Raw Input, and whether the app is active. Keys and mouse buttons are
	// virtual-key codes, like 'W', VK_SHIFT and VK_RBUTTON. A frame lasts from one EndFrame call to the next.
	class InputState
	{
	public:
		// Takes key, mouse button, wheel, focus and activation messages and ignores the others.
		void OnMessage(UINT message, WPARAM wParam);

		// Adds the movement of a Raw Input mouse event. Absolute positions, which pens and remote desktops send, are ignored.
		void OnRawMouse(const RAWMOUSE& mouse);

		bool IsDown(int key) const;
		bool WasPressed(int key) const;		// Went down during this frame, even if it is up again.
		bool WasReleased(int key) const;	// Went up during this frame, even if it is down again.

		// Raw Input movement during this frame in mouse counts: x to the right, y down.
		POINT GetMouseDelta() const;

		// Wheel rotation during this frame. WHEEL_DELTA is one notch; positive turns away from the user.
		int GetWheelDelta() const;

		// From WM_ACTIVATEAPP: false until a window of the app is activated, and while another app is active.
		bool IsActive() const;

		// Starts a new frame. Keys that are down stay down.
		void EndFrame();

	private:
		void Press(WPARAM key);
		void Release(WPARAM key);

		// Virtual-key codes fit in a byte.
		static constexpr size_t c_keyCount = 256;

		std::bitset<c_keyCount> m_down;
		std::bitset<c_keyCount> m_pressed;
		std::bitset<c_keyCount> m_released;
		POINT m_mouseDelta = {};
		int m_wheelDelta = 0;
		bool m_active = false;
	};
}
