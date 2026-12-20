#pragma once

#include "Key.h"

#include "..\Math\Vector.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Input
{
	// When an action triggers. A key here is also a mouse button, or an axis that is off its center.
	enum class Trigger : uint8_t
	{
		Down,		// In every frame in which a key of the action is down.
		Pressed,	// In the frame in which a key goes down.
		Released,	// In the frame in which the keys are up again.
		Hold,		// Once, in the frame in which the keys have been down for the seconds of the action.
		Tap,		// As Released, unless the keys were down for more than the seconds of the action.
	};

	// What a player does, like "Jump", whichever key does it.
	struct ActionDefinition
	{
		std::string name;
		Trigger trigger = Trigger::Down;
		float seconds = 0.0f;	// Of Hold and Tap.
		float maxLength = std::numeric_limits<float>::infinity();	// The value is cut to it, so that two keys are not faster than one.
	};

	// A key that moves the value of an action.
	struct Mapping
	{
		size_t action;					// Index in ActionMap::actions.
		Key key;
		std::optional<Key> whileKey;	// The mapping reads 0 while this key is up.
		Math::Vector3 direction;		// What the action gets for a key that reads 1.
		bool perSecond;					// Times the seconds of the frame, for an axis that gives a speed.
	};

	// The keys of a situation of the game, like walking or a menu, which turns them on and off together.
	struct MappingContext
	{
		std::string name;
		std::vector<Mapping> mappings;
	};

	// The actions of a game and their keys, from its action file.
	struct ActionMap
	{
		std::vector<ActionDefinition> actions;
		std::vector<MappingContext> contexts;
	};

	// Reads the JSON data of an action file, whose format is in InputActions.cpp. Throws std::runtime_error, which names the source
	// and the place in the data, for anything that does not fit the format.
	ActionMap LoadActionMap(std::span<const std::byte> data, std::string_view source);

	// An action in a frame. It starts when a key of it goes down and ends when all are up, or when its contexts stop mapping them.
	struct ActionState
	{
		Math::Vector3 value;	// The sum of its mappings from its start to its end, 0 outside.
		float seconds = 0.0f;	// Since its start, also in the frame in which it ends.
		bool started = false;	// In this frame, like the next ones.
		bool triggered = false;	// ActionDefinition::trigger.
		bool completed = false;	// Ended after it triggered.
		bool canceled = false;	// Ended without, like a Hold that is let go early.
	};

	// The actions of a game, which read the keys of the contexts that are active. At the start none is.
	class InputActions
	{
	public:
		// The priority of each context of the map, in their order, or nothing for one that is not active.
		using ActiveContexts = std::vector<std::optional<int32_t>>;

		InputActions() = default;
		explicit InputActions(ActionMap map);

		// Turns a context on from the next frame, or changes its priority if it is on. A key that contexts of different priorities
		// map counts only for those of the highest one. A key that is down already when its mapping comes on does not go down for
		// it: only actions with Trigger::Down see it before it goes up once. Throws std::logic_error for a name that the map lacks.
		void AddContext(std::string_view name, int32_t priority);

		// Turns a context off from the next frame, if it is on. Throws std::logic_error for a name that the map lacks.
		void RemoveContext(std::string_view name);

		// The action in this frame, which stays the same during the updates. Throws std::logic_error for a name that the map lacks.
		const ActionState& Get(std::string_view name) const;

		// Starts a new frame with what each key reads in it (ReadKey). The input module calls it.
		void Update(float deltaSeconds, const std::function<float(Key key)>& readKey);

		const ActionMap& GetMap() const { return m_map; }
		const ActiveContexts& GetActiveContexts() const { return m_active; }
		void SetActiveContexts(ActiveContexts contexts);

	private:
		// The mappings of an action in the frame, of those that count.
		struct Reading
		{
			Math::Vector3 value;
			bool down;
			bool pressed;
			bool released;
		};

		// What an action keeps from frame to frame.
		struct Progress
		{
			bool running = false;	// Started and not ended.
			bool triggered = false;	// Since its start.
		};

		size_t FindContext(std::string_view name) const;
		static void UpdateAction(const ActionDefinition& definition, const Reading& reading, float deltaSeconds, ActionState& state,
			Progress& progress);

		ActionMap m_map;
		ActiveContexts m_active;
		std::vector<uint8_t> m_wasDown;	// Of each mapping of each context, in their order, also while the context is not active.
		std::vector<Reading> m_readings;	// Of each action, like the next ones.
		std::vector<ActionState> m_states;
		std::vector<Progress> m_progress;
	};
}
