#pragma once

#include "..\Json\Json.h"
#include "..\Reflection\Reflection.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Scene
{
	class GameObject;
	class StateReader;
	class StateWriter;

	// The order in which World updates components. Components in the same group update in no particular order.
	enum class TickGroup
	{
		PrePhysics,		// What has to be decided before physics, like movement from input.
		DuringPhysics,	// Most game logic.
		PostPhysics,	// What follows the results of physics, like a camera that follows an object.
		PostUpdateWork,	// What needs every other update of the frame to be done.
	};
	constexpr size_t c_tickGroupCount = static_cast<size_t>(TickGroup::PostUpdateWork) + 1;

	// Behavior and data of a game object, which owns it. Added with GameObject::AddComponent.
	// World calls Start once before the first Update, Update every frame, and OnDestroy once before deleting a component that
	// got Start. Start and Update do not run while the component is not enabled or the game object or one of its ancestors is inactive;
	// OnDestroy does. A destructor must not change the World: it runs while the World deletes objects.
	CLASS()
	class Component
	{
		GENERATED_BODY()
	public:
		Component(const Component&) = delete;
		Component& operator=(const Component&) = delete;
		virtual ~Component() = default;

		// While false, the world and its modules treat this component alone as if its game object were inactive. GetComponent still
		// finds it. A Transform, a ScreenRect and a MeshInstances, which only say where other components are, count also while false.
		PROPERTY() bool enabled = true;

		virtual void Start() {}
		virtual void Update([[maybe_unused]] float deltaSeconds) {}
		virtual void OnDestroy() {}

		// Run-time state for a snapshot of the world (WorldSnapshot.h) that STATE() members cannot hold, like lists, or what a module
		// or an asset keeps for the component. Called between frames, for started components and those that wait for Start. The
		// default saves nothing.
		virtual void SaveState([[maybe_unused]] Json::Object& state, [[maybe_unused]] const StateWriter& writer) const {}

		// Takes back what SaveState wrote, or an empty object for a snapshot without it, while a snapshot loads: after the properties
		// and STATE() members of every object of the snapshot are set, before the component joins the world. A started component
		// does not get Start again, so it takes here what Start gave it, like the module that it uses, which puts it back in its
		// lists (Module::LoadState). Throws std::runtime_error, through StateReader::Fail, for state that it cannot take, which
		// leaves the world as it was. The default takes nothing.
		virtual void LoadState([[maybe_unused]] const Json::Object& state, [[maybe_unused]] const StateReader& reader) {}

		// Not available in the constructor: the game object takes the component after it is constructed.
		GameObject& GetGameObject() const;
		TickGroup GetTickGroup() const { return m_tickGroup; }
		// From just before Start until just before OnDestroy.
		bool HasStarted() const { return m_started; }

		// Deletes the component at the end of the frame (the next one if called between frames), after OnDestroy. Until then it
		// stays valid but gets no Start or Update.
		void Destroy();

	protected:
		Component() = default;
		explicit Component(TickGroup tickGroup) : m_tickGroup(tickGroup) {}

	private:
		friend class GameObject;
		friend class LevelFile;
		friend class World;
		friend class WorldSnapshot;

		GameObject* m_gameObject = nullptr;
		const TickGroup m_tickGroup = TickGroup::DuringPhysics;
		// The id in the prefab of a transform or component that a prefab instance got from its prefab. Nothing for one added later.
		std::optional<uint64_t> m_prefabId;
		bool m_started = false;
		bool m_destroyRequested = false;
		bool m_dying = false;	// Set by World while it deletes objects at the end of a frame.
	};
}
