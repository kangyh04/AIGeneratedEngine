#pragma once

#include "CameraControls.h"
#include "Pointer.h"

#include "..\Scene\Module.h"

#include <optional>

namespace Input
{
	// The input of a world, as its components see it: World::GetModule<Input::InputModule>().
	class InputModule : public Scene::Module
	{
	public:
		// Polls the gamepad and maps the input of this frame to the camera.
		virtual CameraControls GetCameraControls(float elapsedSeconds) = 0;

		// Whether the key, a virtual-key code like 'M', went down during this frame.
		virtual bool WasKeyPressed(int key) const = 0;

		// The cursor and the left button in this frame, or nothing while the cursor is outside the client area of the window, while
		// the right button turns the camera (CameraControls.h), while the app is inactive and while the client area is empty, as
		// when the window is minimized.
		virtual std::optional<Pointer> GetPointer() const = 0;
	};
}
