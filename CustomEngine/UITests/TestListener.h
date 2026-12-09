// A button listener for the tests, which logs the clicks it hears and runs the action that a test gives it, and components that
// run an action before the UI module of the frame or after every other update of it.
#pragma once

#include "..\Scene\GameObject.h"
#include "..\UI\Button.h"
#include "..\UI\ButtonListener.h"

#include <functional>
#include <string>
#include <vector>

namespace Testing
{
	// Every click that the listeners hear, as "<listener game object> <button game object>", in order.
	inline std::vector<std::string> g_clicks;

	CLASS()
	class ClickLog : public Scene::Component, public UI::ButtonListener
	{
		GENERATED_BODY()
	public:
		void OnButtonClicked(UI::Button& button) override
		{
			g_clicks.push_back(GetGameObject().name + " " + button.GetGameObject().name);
			if (onClick)
			{
				onClick(button);
			}
		}

		// Runs after the click is logged.
		std::function<void(UI::Button& button)> onClick;
	};

	CLASS()
	class EarlyUpdate : public Scene::Component
	{
		GENERATED_BODY()
	public:
		EarlyUpdate() : Component(Scene::TickGroup::PrePhysics) {}

		void Update(float) override
		{
			if (action)
			{
				action();
			}
		}

		std::function<void()> action;
	};

	CLASS()
	class LateUpdate : public Scene::Component
	{
		GENERATED_BODY()
	public:
		LateUpdate() : Component(Scene::TickGroup::PostUpdateWork) {}

		void Update(float) override
		{
			if (action)
			{
				action();
			}
		}

		std::function<void()> action;
	};
}
