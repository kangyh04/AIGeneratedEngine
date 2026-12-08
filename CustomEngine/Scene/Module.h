#pragma once

namespace Scene
{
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

		// After the updates of the PrePhysics group and before those of DuringPhysics, with the time of the frame.
		virtual void Simulate([[maybe_unused]] float deltaSeconds) {}

		// After the updates of the DuringPhysics group and before those of PostPhysics, with the time of the frame.
		virtual void Animate([[maybe_unused]] float deltaSeconds) {}

		// After the updates of the frame and the deletes at its end.
		virtual void EndUpdate() {}

		// Last in a frame, when the world holds nothing destroyed.
		virtual void Render([[maybe_unused]] const World& world) {}

	protected:
		Module() = default;
	};
}
