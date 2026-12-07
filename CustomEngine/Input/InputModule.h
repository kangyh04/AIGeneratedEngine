#pragma once

#include "CameraControls.h"

#include "..\Scene\Module.h"

namespace Input
{
	// The input of a world, as its components see it: World::GetModule<Input::InputModule>().
	class InputModule : public Scene::Module
	{
	public:
		// Polls the gamepad and maps the input of this frame to the camera.
		virtual CameraControls GetCameraControls(float elapsedSeconds) = 0;
	};
}
