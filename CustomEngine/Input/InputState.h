#pragma once

#include "Pointer.h"

#include <bitset>
#include <optional>

namespace Input
{
	// Keyboard and mouse state built from window messages and Raw Input, and whether the app is active. Keys and mouse buttons are
	// virtual-key codes, like 'W', VK_SHIFT and VK_RBUTTON. A frame lasts from one EndFrame call to the next.
	class InputState
	{
	public:
		// Takes key, mouse button, wheel, WM_MOUSELEAVE, focus and activation messages and ignores the others.
		void OnMessage(UINT message, WPARAM wParam);

		// Takes the cursor position of a WM_MOUSEMOVE, in the client area, and its MK_ flags. A mouse button that the flags report up
		// is released, because one that went up outside the window sent its WM_*BUTTONUP there; one that they report down without a
		// press here stays up.
		void OnMouseMove(POINT clientPosition, WPARAM keys);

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

		// The cursor of the last WM_MOUSEMOVE and the left button in a client area of this size, or nothing while the app is
		// inactive, from WM_MOUSELEAVE to the next WM_MOUSEMOVE, and while the client area is empty.
		std::optional<Pointer> GetPointer(uint32_t windowWidth, uint32_t windowHeight) const;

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
		POINT m_cursor = {};		// In the client area.
		bool m_hasCursor = false;	// Whether the cursor is over the client area.
	};
}
