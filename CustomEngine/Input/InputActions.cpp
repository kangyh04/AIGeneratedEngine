#include "InputActions.h"

#include "..\Animation\JsonNode.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <Xinput.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <format>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <utility>

// The data is a JSON object (Json.h) with these members and no others:
//   "format": "CustomEngine.InputActions", "version": 1
//   "actions": an array of objects with "name" (not empty, each once) and, if not the default:
//     "trigger": "down" (the default), "pressed", "released", "hold" or "tap" (Trigger)
//     "seconds": more than 0, for "hold" and "tap" only, which need it
//     "maxLength": more than 0, the length that the value is cut to (no limit by default)
//   "contexts": an array of objects with "name" (not empty, each once) and "mappings", an array of objects with "action" (the name of
//     an action), "key" (a letter from A to Z, a digit or a name of c_namedKeys below) and, if not the default:
//     "axis": "x" (the default), "y" or "z", the part of the value of the action that the key moves
//     "scale": a number, 1 by default, that the key is multiplied by; -1 turns it around
//     "perSecond": a bool, false by default: multiplies the key by the seconds of the frame, for a stick that turns a camera
//     "while": a key that has to be down for the mapping to count
// For example:
//   { "format": "CustomEngine.InputActions", "version": 1,
//     "actions": [{ "name": "Move", "maxLength": 1 }, { "name": "Jump", "trigger": "pressed" }],
//     "contexts": [{ "name": "Walking", "mappings": [
//       { "action": "Move", "key": "D" }, { "action": "Move", "key": "A", "scale": -1 },
//       { "action": "Move", "key": "W", "axis": "y" }, { "action": "Move", "key": "S", "axis": "y", "scale": -1 },
//       { "action": "Jump", "key": "Space" }, { "action": "Jump", "key": "GamepadA" }] }] }

namespace Input
{
	namespace
	{
		using Animation::JsonNode;

		constexpr std::string_view c_format = "CustomEngine.InputActions";
		constexpr uint32_t c_version = 1;

		// In the order of Trigger.
		constexpr std::array<std::string_view, 5> c_triggerNames = { "down", "pressed", "released", "hold", "tap" };

		constexpr std::array<std::string_view, 3> c_axisNames = { "x", "y", "z" };
		constexpr std::array<Math::Vector3, 3> c_axes = { { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } } };

		constexpr Key VirtualKey(int code)
		{
			return static_cast<Key>(code);
		}

		constexpr Key GamepadButton(WORD flag)
		{
			return static_cast<Key>(static_cast<int>(Key::GamepadButtons) + std::countr_zero(flag));
		}

		struct NamedKey
		{
			std::string_view name;
			Key key;
		};

		constexpr NamedKey c_namedKeys[] =
		{
			{ "Space", VirtualKey(VK_SPACE) },
			{ "Enter", VirtualKey(VK_RETURN) },
			{ "Escape", VirtualKey(VK_ESCAPE) },
			{ "Tab", VirtualKey(VK_TAB) },
			{ "Backspace", VirtualKey(VK_BACK) },
			{ "Shift", VirtualKey(VK_SHIFT) },
			{ "Ctrl", VirtualKey(VK_CONTROL) },
			{ "Alt", VirtualKey(VK_MENU) },
			{ "Left", VirtualKey(VK_LEFT) },
			{ "Right", VirtualKey(VK_RIGHT) },
			{ "Up", VirtualKey(VK_UP) },
			{ "Down", VirtualKey(VK_DOWN) },
			{ "Insert", VirtualKey(VK_INSERT) },
			{ "Delete", VirtualKey(VK_DELETE) },
			{ "Home", VirtualKey(VK_HOME) },
			{ "End", VirtualKey(VK_END) },
			{ "PageUp", VirtualKey(VK_PRIOR) },
			{ "PageDown", VirtualKey(VK_NEXT) },
			{ "F1", VirtualKey(VK_F1) },
			{ "F2", VirtualKey(VK_F2) },
			{ "F3", VirtualKey(VK_F3) },
			{ "F4", VirtualKey(VK_F4) },
			{ "F5", VirtualKey(VK_F5) },
			{ "F6", VirtualKey(VK_F6) },
			{ "F7", VirtualKey(VK_F7) },
			{ "F8", VirtualKey(VK_F8) },
			{ "F9", VirtualKey(VK_F9) },
			{ "F10", VirtualKey(VK_F10) },
			{ "F11", VirtualKey(VK_F11) },
			{ "F12", VirtualKey(VK_F12) },
			{ "MouseLeft", VirtualKey(VK_LBUTTON) },
			{ "MouseRight", VirtualKey(VK_RBUTTON) },
			{ "MouseMiddle", VirtualKey(VK_MBUTTON) },
			{ "MouseBack", VirtualKey(VK_XBUTTON1) },
			{ "MouseForward", VirtualKey(VK_XBUTTON2) },
			{ "MouseX", Key::MouseX },
			{ "MouseY", Key::MouseY },
			{ "MouseWheel", Key::MouseWheel },
			{ "GamepadLeftX", Key::GamepadLeftX },
			{ "GamepadLeftY", Key::GamepadLeftY },
			{ "GamepadRightX", Key::GamepadRightX },
			{ "GamepadRightY", Key::GamepadRightY },
			{ "GamepadLT", Key::GamepadLT },
			{ "GamepadRT", Key::GamepadRT },
			{ "GamepadUp", GamepadButton(XINPUT_GAMEPAD_DPAD_UP) },
			{ "GamepadDown", GamepadButton(XINPUT_GAMEPAD_DPAD_DOWN) },
			{ "GamepadLeft", GamepadButton(XINPUT_GAMEPAD_DPAD_LEFT) },
			{ "GamepadRight", GamepadButton(XINPUT_GAMEPAD_DPAD_RIGHT) },
			{ "GamepadStart", GamepadButton(XINPUT_GAMEPAD_START) },
			{ "GamepadBack", GamepadButton(XINPUT_GAMEPAD_BACK) },
			{ "GamepadLeftStick", GamepadButton(XINPUT_GAMEPAD_LEFT_THUMB) },
			{ "GamepadRightStick", GamepadButton(XINPUT_GAMEPAD_RIGHT_THUMB) },
			{ "GamepadLB", GamepadButton(XINPUT_GAMEPAD_LEFT_SHOULDER) },
			{ "GamepadRB", GamepadButton(XINPUT_GAMEPAD_RIGHT_SHOULDER) },
			{ "GamepadA", GamepadButton(XINPUT_GAMEPAD_A) },
			{ "GamepadB", GamepadButton(XINPUT_GAMEPAD_B) },
			{ "GamepadX", GamepadButton(XINPUT_GAMEPAD_X) },
			{ "GamepadY", GamepadButton(XINPUT_GAMEPAD_Y) },
		};

		// A misspelled member would otherwise go unnoticed, as most have defaults.
		void CheckMembers(const Json::Value& value, const JsonNode& node, std::initializer_list<std::string_view> names)
		{
			for (const Json::Member& member : *value.AsObject())
			{
				if (std::ranges::find(names, member.name) == names.end())
				{
					node.Fail(std::format("it has a member \"{}\", which does not belong there", member.name));
				}
			}
		}

		// The name of the action or the context, which none of those before has.
		template <typename T>
		std::string ReadNewName(const JsonNode& node, const std::vector<T>& before)
		{
			const std::string& name = node.GetString("name");
			if (name.empty())
			{
				node.Fail("the name is empty");
			}
			if (std::ranges::find(before, name, &T::name) != before.end())
			{
				node.Fail(std::format("the name \"{}\" is there before", name));
			}
			return name;
		}

		// The index of the member in the names, or the first without the member.
		template <size_t count>
		size_t ReadChoice(const JsonNode& node, std::string_view member, const std::array<std::string_view, count>& names)
		{
			if (node.Find(member) == nullptr)
			{
				return 0;
			}
			const std::string& name = node.GetString(member);
			const auto found = std::ranges::find(names, name);
			if (found == names.end())
			{
				node.Fail(std::format("\"{}\" is \"{}\", which it cannot be", member, name));
			}
			return static_cast<size_t>(found - names.begin());
		}

		float ReadPositive(const JsonNode& node, std::string_view member)
		{
			const float number = node.GetFloat(member);
			if (!(number > 0.0f))
			{
				node.Fail(std::format("\"{}\" is {}, which is not more than 0", member, number));
			}
			return number;
		}

		Key ReadKeyName(const JsonNode& node, std::string_view member)
		{
			const std::string& name = node.GetString(member);
			if (name.size() == 1 && ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= '0' && name[0] <= '9')))
			{
				return VirtualKey(name[0]);	// The codes of letters and digits are their characters.
			}
			const auto found = std::ranges::find(c_namedKeys, name, &NamedKey::name);
			if (found == std::end(c_namedKeys))
			{
				node.Fail(std::format("\"{}\" is \"{}\", which is not the name of a key", member, name));
			}
			return found->key;
		}

		ActionDefinition ReadAction(const Json::Value& value, const JsonNode& node, const std::vector<ActionDefinition>& before)
		{
			CheckMembers(value, node, { "name", "trigger", "seconds", "maxLength" });
			ActionDefinition action;
			action.name = ReadNewName(node, before);
			action.trigger = static_cast<Trigger>(ReadChoice(node, "trigger", c_triggerNames));
			if (action.trigger == Trigger::Hold || action.trigger == Trigger::Tap)
			{
				action.seconds = ReadPositive(node, "seconds");
			}
			else if (node.Find("seconds") != nullptr)
			{
				node.Fail("\"seconds\" is only for the triggers \"hold\" and \"tap\"");
			}
			if (node.Find("maxLength") != nullptr)
			{
				action.maxLength = ReadPositive(node, "maxLength");
			}
			return action;
		}

		Mapping ReadMapping(const Json::Value& value, const JsonNode& node, const std::vector<ActionDefinition>& actions)
		{
			CheckMembers(value, node, { "action", "key", "axis", "scale", "perSecond", "while" });
			const std::string& name = node.GetString("action");
			const auto action = std::ranges::find(actions, name, &ActionDefinition::name);
			if (action == actions.end())
			{
				node.Fail(std::format("\"action\" is \"{}\", which no action is named", name));
			}
			const float scale = node.Find("scale") != nullptr ? node.GetFloat("scale") : 1.0f;
			return {
				static_cast<size_t>(action - actions.begin()),
				ReadKeyName(node, "key"),
				node.Find("while") != nullptr ? std::optional<Key>(ReadKeyName(node, "while")) : std::nullopt,
				c_axes[ReadChoice(node, "axis", c_axisNames)] * scale,
				node.Find("perSecond") != nullptr && node.GetBool("perSecond") };
		}

		template <typename T>
		size_t FindIndex(const std::vector<T>& named, std::string_view name, std::string_view kind)
		{
			const auto found = std::ranges::find(named, name, &T::name);
			if (found == named.end())
			{
				throw std::logic_error(std::format("The action file of the game has no {} \"{}\".", kind, name));
			}
			return static_cast<size_t>(found - named.begin());
		}
	}

	ActionMap LoadActionMap(std::span<const std::byte> data, std::string_view source)
	{
		const Json::Value root = Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), source);
		const JsonNode file(root, source, "the root");
		if (file.GetString("format") != c_format)
		{
			file.Fail(std::format("the format is not \"{}\"", c_format));
		}
		const std::optional<uint32_t> version = file.Get("version").AsNumber<uint32_t>();
		if (version != c_version)
		{
			file.Fail(version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
		}
		CheckMembers(root, file, { "format", "version", "actions", "contexts" });

		ActionMap map;
		const Json::Array& actions = file.GetArray("actions");
		for (size_t i = 0; i < actions.size(); i++)
		{
			map.actions.push_back(ReadAction(actions[i], JsonNode(actions[i], source, std::format("actions[{}]", i)), map.actions));
		}
		const Json::Array& contexts = file.GetArray("contexts");
		for (size_t i = 0; i < contexts.size(); i++)
		{
			const JsonNode node(contexts[i], source, std::format("contexts[{}]", i));
			CheckMembers(contexts[i], node, { "name", "mappings" });
			MappingContext context = { ReadNewName(node, map.contexts), {} };
			const Json::Array& mappings = node.GetArray("mappings");
			for (size_t j = 0; j < mappings.size(); j++)
			{
				context.mappings.push_back(ReadMapping(mappings[j], node.Element("mappings", j), map.actions));
			}
			map.contexts.push_back(std::move(context));
		}
		return map;
	}

	InputActions::InputActions(ActionMap map) :
		m_map(std::move(map)),
		m_active(m_map.contexts.size()),
		m_readings(m_map.actions.size()),
		m_states(m_map.actions.size()),
		m_progress(m_map.actions.size())
	{
		size_t mappings = 0;
		for (const MappingContext& context : m_map.contexts)
		{
			mappings += context.mappings.size();
		}
		m_wasDown.resize(mappings);
	}

	void InputActions::AddContext(std::string_view name, int32_t priority)
	{
		m_active[FindContext(name)] = priority;
	}

	void InputActions::RemoveContext(std::string_view name)
	{
		m_active[FindContext(name)].reset();
	}

	const ActionState& InputActions::Get(std::string_view name) const
	{
		return m_states[FindIndex(m_map.actions, name, "action")];
	}

	void InputActions::SetActiveContexts(ActiveContexts contexts)
	{
		assert(contexts.size() == m_map.contexts.size() && "there is not a priority for each context");
		m_active = std::move(contexts);
	}

	size_t InputActions::FindContext(std::string_view name) const
	{
		return FindIndex(m_map.contexts, name, "context");
	}

	void InputActions::Update(float deltaSeconds, const std::function<float(Key key)>& readKey)
	{
		// The highest priority of the active contexts that map each key. Nothing is less than any priority.
		std::array<std::optional<int32_t>, c_keyCount> highest = {};
		for (size_t i = 0; i < m_active.size(); i++)
		{
			for (const Mapping& mapping : m_map.contexts[i].mappings)
			{
				std::optional<int32_t>& priority = highest[static_cast<size_t>(mapping.key)];
				priority = std::max(priority, m_active[i]);
			}
		}

		std::ranges::fill(m_readings, Reading{});
		size_t index = 0;
		for (size_t i = 0; i < m_active.size(); i++)
		{
			for (const Mapping& mapping : m_map.contexts[i].mappings)
			{
				const float value = !mapping.whileKey || readKey(*mapping.whileKey) != 0.0f ? readKey(mapping.key) : 0.0f;
				const bool down = value != 0.0f;
				// Kept for the mappings that do not count too, so that a key that is held when they do does not go down for them.
				const bool wasDown = std::exchange(m_wasDown[index++], down) != 0;
				if (!m_active[i] || m_active[i] != highest[static_cast<size_t>(mapping.key)])
				{
					continue;
				}
				Reading& reading = m_readings[mapping.action];
				reading.value = reading.value + mapping.direction * (mapping.perSecond ? value * deltaSeconds : value);
				reading.down = reading.down || down;
				reading.pressed = reading.pressed || (down && !wasDown);
				reading.released = reading.released || (!down && wasDown);
			}
		}

		for (size_t i = 0; i < m_states.size(); i++)
		{
			UpdateAction(m_map.actions[i], m_readings[i], deltaSeconds, m_states[i], m_progress[i]);
		}
	}

	void InputActions::UpdateAction(const ActionDefinition& definition, const Reading& reading, float deltaSeconds, ActionState& state,
		Progress& progress)
	{
		const bool starts = !progress.running && (definition.trigger == Trigger::Down ? reading.down : reading.pressed);
		const float seconds = progress.running ? state.seconds + deltaSeconds : 0.0f;
		if (starts)
		{
			progress = { .running = true };
		}
		// Not if the keys are only no longer mapped.
		const bool released = progress.running && !reading.down && reading.released;

		state = { .seconds = seconds, .started = starts };
		switch (definition.trigger)
		{
		case Trigger::Down:
			state.triggered = reading.down;
			break;
		case Trigger::Pressed:
			state.triggered = reading.pressed;
			break;
		case Trigger::Released:
			state.triggered = released;
			break;
		case Trigger::Hold:
			state.triggered = progress.running && reading.down && !progress.triggered && seconds >= definition.seconds;
			break;
		case Trigger::Tap:
			state.triggered = released && seconds <= definition.seconds;
			break;
		}
		progress.triggered = progress.triggered || state.triggered;

		if (progress.running && reading.down)
		{
			const float length = Math::Length(reading.value);
			state.value = length > definition.maxLength ? reading.value * (definition.maxLength / length) : reading.value;
		}
		else if (progress.running)
		{
			state.completed = progress.triggered;
			state.canceled = !progress.triggered;
			progress.running = false;
		}
	}
}
