#pragma once

#include "CameraControls.h"
#include "InputActions.h"
#include "Pointer.h"

#include "..\Scene\Module.h"

#include <functional>
#include <optional>

namespace Input
{
	// The input of a world, as its components see it: World::GetModule<Input::InputModule>().
	class InputModule : public Scene::Module
	{
	public:
		// The actions of the game (InputActions.h), in this frame and with the contexts that are active. A snapshot of the world
		// saves which are, but not the keys that are down, which are the player's.
		InputActions& GetActions() { return m_actions; }

		// Maps the input of this frame to the camera.
		virtual CameraControls GetCameraControls(float elapsedSeconds) = 0;

		// Whether the key, a virtual-key code like 'M', went down during this frame.
		virtual bool WasKeyPressed(int key) const = 0;

		// The cursor and the left button in this frame, or nothing while the cursor is outside the client area of the window, while
		// it is locked, while the right button turns the camera (CameraControls.h), while the app is inactive and while the client
		// area is empty, as when the window is minimized.
		virtual std::optional<Pointer> GetPointer() const = 0;

		// Locking hides the cursor and holds it in the middle of the window, for a game that looks around without a button. It does
		// nothing while another window is in front, and the cursor goes free by itself when another window gets the focus, so
		// IsCursorLocked tells how it is. Unlocking does not end the look of the right button. A snapshot of the world does not save it.
		virtual void SetCursorLocked(bool locked) = 0;
		virtual bool IsCursorLocked() const = 0;

		void SaveState(Json::Object& modules, const Scene::StateWriter& writer) const override;
		std::function<void()> LoadState(const Json::Object& modules, const Scene::StateReader& reader) override;

	protected:
		InputModule() = default;
		explicit InputModule(ActionMap map);

	private:
		InputActions m_actions;
	};
}
