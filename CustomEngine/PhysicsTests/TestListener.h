// A contact listener for the tests, which logs what it hears and runs the action that a test gives it.
#pragma once

#include "..\Physics\Collider.h"
#include "..\Physics\ContactListener.h"

#include <functional>
#include <string>
#include <vector>

namespace Testing
{
	// Every event that the listeners hear, as "<own game object> <event> <other game object>", in order.
	inline std::vector<std::string> g_events;

	CLASS()
	class EventLog : public Physics::ContactListener
	{
		GENERATED_BODY()
	public:
		void OnCollisionEnter(Physics::Collider& other) override { Log("CollisionEnter", other); }
		void OnCollisionExit(Physics::Collider& other) override { Log("CollisionExit", other); }
		void OnTriggerEnter(Physics::Collider& other) override { Log("TriggerEnter", other); }
		void OnTriggerExit(Physics::Collider& other) override { Log("TriggerExit", other); }

		// Runs after the event is logged.
		std::function<void(const std::string& event, Physics::Collider& other)> onEvent;

	private:
		void Log(const char* event, Physics::Collider& other)
		{
			g_events.push_back(GetGameObject().name + " " + event + " " + other.GetGameObject().name);
			if (onEvent)
			{
				onEvent(event, other);
			}
		}
	};
}
