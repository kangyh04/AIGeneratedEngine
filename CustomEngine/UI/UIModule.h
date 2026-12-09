#pragma once

#include "..\Scene\Module.h"

#include <memory>

namespace Scene
{
	class World;
}

namespace UI
{
	class Button;
	enum class ButtonState;

	// The UI of a world, as its components see it: World::GetModule<UI::UIModule>(). In Simulate, after the updates of the
	// PrePhysics group, it reads the pointer of the input module (Input::InputModule::GetPointer) and clicks the buttons (Button.h):
	// - The button under the pointer is the one that the graphics module draws on top there. Of the buttons that have started and
	//   that World would update (Scene::World::CanTick), and whose rectangle holds the position of the pointer, it is the one with
	//   the largest order of its ScreenRect, and of equal orders the last in the order of the game objects. A rectangle holds the
	//   points from its left and top edges up to, but not including, its right and bottom edges.
	// - A press of the left button is held by the button under the pointer, or by none. Releasing it clicks that button if it is
	//   under the pointer then, wherever the pointer went in between, and sends the click to its listeners (ButtonListener.h). A
	//   frame with both a press and a release took them in the order that ends with the button as it is at the end of the frame.
	// - A press ends without a click when the pointer goes away (GetPointer gives nothing, as while the camera looks around), and
	//   when World would no longer update its button or deletes it.
	// - The state of a button for the frame is Pressed while it holds the press and is under the pointer, Hover while it is under
	//   the pointer with the left button up, and Normal otherwise.
	class UIModule : public Scene::Module
	{
	protected:
		UIModule() = default;

		// For the implementations, which Button does not befriend.
		static void SetState(Button& button, ButtonState state);

	private:
		friend class Button;

		// From OnDestroy of the buttons that started.
		virtual void RemoveButton(Button& button) = 0;
	};

	// The UI module of the world, which has to hold an Input::InputModule whenever the UI module simulates.
	std::unique_ptr<UIModule> CreateUIModule(const Scene::World& world);
}
