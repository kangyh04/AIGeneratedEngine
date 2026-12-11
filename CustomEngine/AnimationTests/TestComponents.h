// Reflected components for the tests: one with a property of every type, a parent and a child with properties of the same name,
// and an event listener that logs what it hears and runs the action that a test gives it.
#pragma once

#include "..\Plugins\Animation\AnimationEventListener.h"
#include "..\Scene\GameObject.h"

#include <format>
#include <functional>
#include <string>
#include <variant>
#include <vector>

namespace Testing
{
	// Every event that the listeners hear, as "<label> <name> <argument> <clip path> <weight>", in order.
	inline std::vector<std::string> g_heard;

	CLASS()
	class Lamp : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() bool on = false;
		PROPERTY() int32_t level = 0;
		PROPERTY() uint32_t count = 0;
		PROPERTY() float brightness = 0.0f;
		PROPERTY() Math::Vector2 uv = { 0.0f, 0.0f };
		PROPERTY() Math::Vector3 offset = { 0.0f, 0.0f, 0.0f };
		PROPERTY() Math::Vector4 color = { 0.0f, 0.0f, 0.0f, 0.0f };
		PROPERTY() Math::Quaternion turn = { 0.0f, 0.0f, 0.0f, 1.0f };
		PROPERTY() std::string label;
		PROPERTY() Scene::GameObject* target = nullptr;
	};

	CLASS()
	class Parent : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() float shared = 1.0f;
	};

	CLASS()
	class Child : public Parent
	{
		GENERATED_BODY()
	public:
		PROPERTY() float shared = 2.0f;
	};

	inline std::string ArgumentText(const Animation::EventArgument& argument)
	{
		if (const std::string* const text = std::get_if<std::string>(&argument))
		{
			return "s:" + *text;
		}
		if (const float* const number = std::get_if<float>(&argument))
		{
			return std::format("f:{}", *number);
		}
		if (const int32_t* const integer = std::get_if<int32_t>(&argument))
		{
			return std::format("i:{}", *integer);
		}
		return "-";
	}

	CLASS()
	class Listener : public Scene::Component, public Animation::AnimationEventListener
	{
		GENERATED_BODY()
	public:
		void OnAnimationEvent(const Animation::AnimationEvent& event) override
		{
			g_heard.push_back(std::format("{} {} {} {} {}", label, event.key.name, ArgumentText(event.key.argument), event.clipPath, event.weight));
			if (onEvent)
			{
				onEvent(event);
			}
		}

		std::string label = "L";

		// Runs after the event is logged.
		std::function<void(const Animation::AnimationEvent&)> onEvent;
	};
}
