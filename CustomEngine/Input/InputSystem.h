#pragma once

#include "CameraControls.h"
#include "Gamepad.h"
#include "InputState.h"
#include "Key.h"

namespace Input
{
	// Asks for Raw Input mouse movement, which then arrives as WM_INPUT while the window has the focus.
	void RegisterRawMouse(HWND window);

	// Keyboard, mouse and gamepad input of the app. While the right mouse button is down, the cursor is hidden and held in place.
	class InputSystem
	{
	public:
		InputSystem() = default;
		InputSystem(const InputSystem&) = delete;
		InputSystem& operator=(const InputSystem&) = delete;
		~InputSystem();

		// Takes every window message. The window procedure still passes them to DefWindowProc, which WM_INPUT and the system keys
		// need.
		void HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

		// Polls the gamepad for this frame, with the seconds since the one before.
		void PollGamepad(float elapsedSeconds);

		// Maps the input of this frame to the camera.
		CameraControls GetCameraControls(float elapsedSeconds) const;

		bool WasKeyPressed(int key) const;

		// What the mappings of the input actions read (Key.h).
		float ReadKey(Key key) const;

		// The cursor over the client area of the window that takes the messages, and the left button; nothing while the right
		// button holds the cursor and when InputState::GetPointer gives nothing. Reads the size of the client area now: no window
		// message arrives during a frame, so it is the size that the graphics module took at the start of the frame.
		std::optional<Pointer> GetPointer(HWND window) const;

		// Starts a new frame of presses, releases, mouse movement and wheel rotation.
		void EndFrame();

	private:
		void LockCursor(HWND window);
		void UnlockCursor() noexcept;

		InputState m_state;
		GamepadPoller m_gamepadPoller{ XInputGetState };
		GamepadState m_gamepad = {};	// In this frame.
		HWND m_cursorWindow = nullptr;	// The window that holds the cursor, or nullptr if the cursor is free.
		bool m_trackingLeave = false;	// Whether TrackMouseEvent will send WM_MOUSELEAVE.
	};
}
