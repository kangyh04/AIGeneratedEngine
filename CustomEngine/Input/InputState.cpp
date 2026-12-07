#include "pch.h"
#include "InputState.h"

namespace Input
{
	void InputState::OnMessage(UINT message, WPARAM wParam)
	{
		switch (message)
		{
		// shortcut: both Shift keys send VK_SHIFT (Ctrl and Alt likewise), so releasing one while the other is held reads as
		// released. Tell them apart by the scan code when the left and right keys get different actions.
		case WM_KEYDOWN:
		case WM_SYSKEYDOWN:
			Press(wParam);
			break;

		case WM_KEYUP:
		case WM_SYSKEYUP:
			Release(wParam);
			break;

		case WM_LBUTTONDOWN:
			Press(VK_LBUTTON);
			break;

		case WM_LBUTTONUP:
			Release(VK_LBUTTON);
			break;

		case WM_RBUTTONDOWN:
			Press(VK_RBUTTON);
			break;

		case WM_RBUTTONUP:
			Release(VK_RBUTTON);
			break;

		case WM_MBUTTONDOWN:
			Press(VK_MBUTTON);
			break;

		case WM_MBUTTONUP:
			Release(VK_MBUTTON);
			break;

		case WM_XBUTTONDOWN:
			Press(GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
			break;

		case WM_XBUTTONUP:
			Release(GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
			break;

		case WM_MOUSEWHEEL:
			m_wheelDelta += GET_WHEEL_DELTA_WPARAM(wParam);
			break;

		case WM_KILLFOCUS:
			// Keys that go up while another window has the focus send their WM_KEYUP there.
			m_released |= m_down;
			m_down.reset();
			break;

		case WM_ACTIVATEAPP:
			m_active = (wParam != FALSE);
			break;
		}
	}

	void InputState::OnRawMouse(const RAWMOUSE& mouse)
	{
		if ((mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0)
		{
			m_mouseDelta.x += mouse.lLastX;
			m_mouseDelta.y += mouse.lLastY;
		}
	}

	bool InputState::IsDown(int key) const
	{
		return m_down.test(static_cast<size_t>(key));
	}

	bool InputState::WasPressed(int key) const
	{
		return m_pressed.test(static_cast<size_t>(key));
	}

	bool InputState::WasReleased(int key) const
	{
		return m_released.test(static_cast<size_t>(key));
	}

	POINT InputState::GetMouseDelta() const
	{
		return m_mouseDelta;
	}

	int InputState::GetWheelDelta() const
	{
		return m_wheelDelta;
	}

	bool InputState::IsActive() const
	{
		return m_active;
	}

	void InputState::EndFrame()
	{
		m_pressed.reset();
		m_released.reset();
		m_mouseDelta = {};
		m_wheelDelta = 0;
	}

	// Auto-repeat sends WM_KEYDOWN again while the key is held.
	void InputState::Press(WPARAM key)
	{
		if (!m_down.test(key))
		{
			m_down.set(key);
			m_pressed.set(key);
		}
	}

	// A key that went down while another window had the focus sends only its WM_KEYUP here.
	void InputState::Release(WPARAM key)
	{
		if (m_down.test(key))
		{
			m_down.reset(key);
			m_released.set(key);
		}
	}
}
