// Contact listeners for the tests: one that logs what it hears, also the hits of a character controller, and runs the action that a
// test gives it, and one that has another interface besides ContactListener.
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
	class EventLog : public Scene::Component, public Physics::ContactListener
	{
		GENERATED_BODY()
	public:
		void OnCollisionEnter(Physics::Collider& other) override { Log("CollisionEnter", other); }
		void OnCollisionExit(Physics::Collider& other) override { Log("CollisionExit", other); }
		void OnTriggerEnter(Physics::Collider& other) override { Log("TriggerEnter", other); }
		void OnTriggerExit(Physics::Collider& other) override { Log("TriggerExit", other); }
		void OnControllerColliderHit(const Physics::ControllerColliderHit& hit) override
		{
			hits.push_back(hit);
			Log("ControllerHit", *hit.collider);
		}

		// Runs after the event is logged.
		std::function<void(const std::string& event, Physics::Collider& other)> onEvent;
		std::vector<Physics::ControllerColliderHit> hits;	// Every hit that it heard, in order.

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

	class Named
	{
	public:
		virtual std::string Name() const = 0;

	protected:
		~Named() = default;
	};

	// Logs the collisions it hears like EventLog, with the name it gives as a Named in place of the name of its game object.
	CLASS()
	class NamedEventLog : public Scene::Component, public Named, public Physics::ContactListener
	{
		GENERATED_BODY()
	public:
		std::string Name() const override { return "Named " + GetGameObject().name; }
		void OnCollisionEnter(Physics::Collider& other) override { g_events.push_back(Name() + " CollisionEnter " + other.GetGameObject().name); }
		void OnCollisionExit(Physics::Collider& other) override { g_events.push_back(Name() + " CollisionExit " + other.GetGameObject().name); }
	};
}
