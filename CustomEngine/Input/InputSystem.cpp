#include "pch.h"
#include "InputSystem.h"

#include "..\Common\Win32Helper.h"

#include <hidusage.h>
#include <windowsx.h>

#include <utility>

#pragma comment(lib, "xinput.lib")

namespace Input
{
	void RegisterRawMouse(HWND window)
	{
		// Without flags, input arrives only while the window has the focus.
		const RAWINPUTDEVICE device = { HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_MOUSE, 0, window };
		if (!RegisterRawInputDevices(&device, 1, sizeof(device)))
		{
			CustomEngine::ThrowLastError();
		}
	}

	InputSystem::~InputSystem()
	{
		UnlockCursor();
	}

	void InputSystem::HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
	{
		m_state.OnMessage(message, wParam);

		switch (message)
		{
		case WM_INPUT:
		{
			RAWINPUT input = {};
			UINT size = sizeof(input);
			// The documentation does not say whether a failure sets the last error. If it does not, the error code is 0.
			SetLastError(ERROR_SUCCESS);
			if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) ==
				static_cast<UINT>(-1))
			{
				CustomEngine::ThrowLastError();
			}
			if (input.header.dwType == RIM_TYPEMOUSE)
			{
				m_state.OnRawMouse(input.data.mouse);
			}
			break;
		}

		case WM_MOUSEMOVE:
			// GET_X_LPARAM keeps the sign, which positions outside the client area during a capture have.
			m_state.OnMouseMove({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, wParam);
			if (!m_trackingLeave)
			{
				TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, window, 0 };
				if (!TrackMouseEvent(&track))
				{
					CustomEngine::ThrowLastError();
				}
				m_trackingLeave = true;
			}
			break;

		// It ends the tracking, which the next WM_MOUSEMOVE asks for again.
		case WM_MOUSELEAVE:
			m_trackingLeave = false;
			break;

		case WM_RBUTTONDOWN:
			LockCursor(window);
			break;

		// The look ends when the button goes up, when another window gets the focus, and when something takes the capture away.
		case WM_RBUTTONUP:
		case WM_KILLFOCUS:
		case WM_CAPTURECHANGED:
			UnlockCursor();
			break;
		}
	}

	void InputSystem::PollGamepad(float elapsedSeconds)
	{
		m_gamepad = m_gamepadPoller.Poll(elapsedSeconds);
	}

	CameraControls InputSystem::GetCameraControls(float elapsedSeconds) const
	{
		return ReadCameraControls(m_state, m_gamepad, elapsedSeconds);
	}

	bool InputSystem::WasKeyPressed(int key) const
	{
		return m_state.WasPressed(key);
	}

	float InputSystem::ReadKey(Key key) const
	{
		return Input::ReadKey(key, m_state, m_gamepad);
	}

	std::optional<Pointer> InputSystem::GetPointer(HWND window) const
	{
		if (m_cursorWindow != nullptr)
		{
			return std::nullopt;
		}
		RECT client = {};
		if (!GetClientRect(window, &client))
		{
			CustomEngine::ThrowLastError();
		}
		return m_state.GetPointer(static_cast<uint32_t>(client.right), static_cast<uint32_t>(client.bottom));
	}

	void InputSystem::EndFrame()
	{
		m_state.EndFrame();
	}

	void InputSystem::LockCursor(HWND window)
	{
		if (m_cursorWindow != nullptr)
		{
			return;
		}

		POINT position = {};
		if (!GetCursorPos(&position))
		{
			CustomEngine::ThrowLastError();
		}
		// A rectangle of one pixel keeps the cursor where the look started, and Raw Input still reports the movement.
		const RECT clip = { position.x, position.y, position.x + 1, position.y + 1 };
		if (!ClipCursor(&clip))
		{
			CustomEngine::ThrowLastError();
		}
		ShowCursor(FALSE);

		// The button-up message comes here even if something moves the cursor out of the clip.
		SetCapture(window);
		m_cursorWindow = window;
	}

	// Safe to call again, also from the WM_CAPTURECHANGED that ReleaseCapture sends. It runs on every path that ends the look,
	// also while an exception unwinds, so it cannot throw.
	void InputSystem::UnlockCursor() noexcept
	{
		const HWND window = std::exchange(m_cursorWindow, nullptr);
		if (window == nullptr)
		{
			return;
		}
		ClipCursor(nullptr);
		ShowCursor(TRUE);
		if (GetCapture() == window)
		{
			ReleaseCapture();
		}
	}
}
