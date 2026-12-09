#pragma once

#include "..\Math\Vector.h"

#include <cstdint>

namespace Input
{
	// The mouse over the client area of the window in one frame, as UI sees it (InputModule::GetPointer).
	struct Pointer
	{
		// The center of the pixel under the cursor, in pixels from the top left corner of the client area: x to the right and y down,
		// as UI::ScreenRect.
		Math::Vector2 position;
		// The client area in pixels, read with the position: the size that the graphics module draws the UI of the frame in.
		uint32_t windowWidth;
		uint32_t windowHeight;
		bool down;		// The left button.
		bool pressed;	// The left button went down during this frame, even if it is up again.
		bool released;	// The left button went up during this frame, even if it is down again.
	};
}
