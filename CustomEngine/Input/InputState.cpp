#include "pch.h"
#include "InputState.h"

namespace Input
{
	namespace
	{
		struct MouseButton
		{
			WPARAM key;
			WPARAM flag;	// Of WM_MOUSEMOVE.
		};
		constexpr MouseButton c_mouseButtons[] = {
			{ VK_LBUTTON, MK_LBUTTON },
			{ VK_RBUTTON, MK_RBUTTON },
			{ VK_MBUTTON, MK_MBUTTON },
			{ VK_XBUTTON1, MK_XBUTTON1 },
			{ VK_XBUTTON2, MK_XBUTTON2 },
		};

		// From the corner of a pixel to its center.
		constexpr float c_pixelCenter = 0.5f;
	}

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

		case WM_MOUSELEAVE:
			m_hasCursor = false;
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

	void InputState::OnMouseMove(POINT clientPosition, WPARAM keys)
	{
		m_cursor = clientPosition;
		m_hasCursor = true;
		for (const MouseButton& button : c_mouseButtons)
		{
			if ((keys & button.flag) == 0)
			{
				Release(button.key);
			}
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

	std::optional<Pointer> InputState::GetPointer(uint32_t windowWidth, uint32_t windowHeight) const
	{
		if (!m_active || !m_hasCursor || windowWidth == 0 || windowHeight == 0)
		{
			return std::nullopt;
		}
		return Pointer{
			{ static_cast<float>(m_cursor.x) + c_pixelCenter, static_cast<float>(m_cursor.y) + c_pixelCenter },
			windowWidth,
			windowHeight,
			IsDown(VK_LBUTTON),
			WasPressed(VK_LBUTTON),
			WasReleased(VK_LBUTTON) };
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
