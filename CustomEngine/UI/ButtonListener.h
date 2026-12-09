#pragma once

namespace UI
{
	class Button;

	// An interface for a component that hears the clicks of the buttons on its game object (Button.h). The component derives from
	// it besides its reflected parent: class Listener : public Scene::Component, public UI::ButtonListener.
	// The UI module sends a click in its Simulate, after the updates of the PrePhysics group and before those of DuringPhysics, in
	// the frame whose input releases the press (UIModule.h). It calls the listeners of the game object of the button in the order of
	// its components, with the button. A listener hears a click only once it has started and while World would update both it and
	// the button (Scene::World::CanTick), checked at each call: a listener can destroy or deactivate the game object, the button or
	// another listener, move game objects or add components during a click.
	class ButtonListener
	{
	public:
		virtual void OnButtonClicked(Button& button) = 0;

	protected:
		// The game object owns the component, which is not deleted through the interface.
		~ButtonListener() = default;
	};
}
