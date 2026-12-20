#pragma once

#include "..\Json\Json.h"

#include <functional>

namespace Scene
{
	class StateReader;
	class StateWriter;
	class World;

	// A feature of one World that its components use, like input or graphics. Owned by the world, found with World::GetModule and
	// called at fixed points of each frame (see World::Update). The world destroys its modules after its levels, so OnDestroy of a
	// component can still use them. Implementations are created by functions of the app and used through abstract classes only.
	class Module
	{
	public:
		Module(const Module&) = delete;
		Module& operator=(const Module&) = delete;
		virtual ~Module() = default;

		// First in a frame, before the time of the frame is read, so it can wait (for the GPU, for instance).
		virtual void BeginFrame() {}

		// Before the starts and the updates of the frame, with its time.
		virtual void BeginUpdate([[maybe_unused]] float deltaSeconds) {}

		// After the updates of the PrePhysics group and before those of DuringPhysics, with the time of the frame.
		virtual void Simulate([[maybe_unused]] float deltaSeconds) {}

		// After the updates of the DuringPhysics group and before those of PostPhysics, with the time of the frame.
		virtual void Animate([[maybe_unused]] float deltaSeconds) {}

		// After the updates of the frame and the deletes at its end.
		virtual void EndUpdate() {}

		// Last in a frame, when the world holds nothing destroyed.
		virtual void Render([[maybe_unused]] const World& world) {}

		// After Render of every module, once the frame is over: the world can change as between frames, as when the module saves or
		// loads it (WorldSnapshot.h).
		virtual void EndFrame([[maybe_unused]] World& world) {}

		// The state of the module that the next frames depend on, for a snapshot of the world (WorldSnapshot.h): members of
		// `modules` that only this module writes, like one named after it, which name objects of the world through the writer.
		// Between frames. The default saves nothing.
		virtual void SaveState([[maybe_unused]] Json::Object& modules, [[maybe_unused]] const StateWriter& writer) const {}

		// Reads what SaveState wrote while a snapshot loads, after its components took their state (Component::LoadState), and
		// returns what puts it in place, which runs once the levels of the snapshot replaced those of the world, in the order of the
		// modules: the components that the module keeps lists of are those that started. A member that `modules` lacks is the state
		// of a module that holds nothing. Changes nothing itself and throws std::runtime_error, through StateReader::Fail, for state
		// that does not fit, so that a snapshot that fails leaves the world as it was. The default reads nothing and returns an
		// empty function.
		virtual std::function<void()> LoadState([[maybe_unused]] const Json::Object& modules, [[maybe_unused]] const StateReader& reader)
		{
			return {};
		}

	protected:
		Module() = default;
	};
}
