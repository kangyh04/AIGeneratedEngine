#pragma once

#include "Level.h"
#include "Module.h"

#include <array>
#include <concepts>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>
#include <typeinfo>
#include <vector>

namespace Common
{
	class PhaseTimes;
}

namespace Scene
{
	// Owns the levels and the modules, and updates the game objects of the levels. Game objects, components and levels added
	// during a frame join the next one.
	class World
	{
	public:
		World() = default;
		World(const World&) = delete;
		World& operator=(const World&) = delete;

		// Calls OnDestroy of every started component, then destroys the modules in the reverse order of AddModule. A module leaves
		// GetModules before its destructor runs. An exception thrown by OnDestroy here ends the program (std::terminate).
		~World();

		// Not during Update. The module lives until the world is destroyed.
		void AddModule(std::unique_ptr<Module> module);

		// The first module that is a T. Throws std::logic_error if there is none: a level loaded into the world can hold a
		// component that asks for a module this world lacks.
		template <typename T>
		T& GetModule() const
		{
			static_assert(std::is_base_of_v<Module, T>, "T has to be a module");
			for (const std::unique_ptr<Module>& module : m_modules)
			{
				if (T* const found = dynamic_cast<T*>(module.get()))
				{
					return *found;
				}
			}
			ThrowMissingModule(typeid(T).name());
		}

		std::span<const std::unique_ptr<Module>> GetModules() const { return m_modules; }

		Level& AddLevel();

		// Removes the level at the end of the frame (the next one if called between frames), after OnDestroy of its components.
		// Until then its game objects stay valid but their components get no Start or Update.
		void RemoveLevel(Level& level);

		// One frame: BeginFrame and BeginUpdate of the modules, Start of the components that wait for it, Update by tick group with
		// Simulate of the modules between the PrePhysics and the DuringPhysics group and Animate between the DuringPhysics and the
		// PostPhysics group, the deletes of what was destroyed, then EndUpdate and Render of the modules, and once the frame is over
		// EndFrame of the modules. Not reentrant: a component or a module cannot call it.
		void Update(float deltaSeconds)
		{
			Update([deltaSeconds] { return deltaSeconds; });
		}

		// Reads the time of the frame after BeginFrame of the modules, which can wait for the GPU, so that the frame shows the
		// moment the wait ends.
		template <std::invocable TReadDeltaSeconds>
		void Update(TReadDeltaSeconds readDeltaSeconds)
		{
			BeginFrame();
			FinishFrame(readDeltaSeconds());
		}

		std::span<const std::unique_ptr<Level>> GetLevels() const { return m_levels; }

		// Whether the world would start or update the component now: it is enabled, and neither it, its game object, an ancestor nor
		// its level is inactive or destroyed. For modules that call components outside Update.
		static bool CanTick(const Component& component);

		// Grows each time the world deletes game objects, components or levels, before any code runs that could find them gone, so
		// that a module that keeps pointers to them between frames can tell when those may no longer be valid.
		uint64_t GetDeleteCount() const { return m_deleteCount; }

		// Where Update adds the time of each call of its modules and components, by the name of their type, and of its own work, or
		// nullptr, as at first, to measure nothing. It has to outlive the world or the next call of this. Update ends no frame of it.
		// Modules can add the parts of their own calls.
		void SetPhaseTimes(Common::PhaseTimes* times) { m_phaseTimes = times; }
		Common::PhaseTimes* GetPhaseTimes() const { return m_phaseTimes; }

	private:
		friend class Level;
		friend class LevelFile;
		friend class WorldSnapshot;

		[[noreturn]] static void ThrowMissingModule(const char* typeName);
		static bool IsDestroyRequestedInHierarchy(const GameObject& gameObject);
		void BeginFrame();
		void FinishFrame(float deltaSeconds);
		void DeleteDestroyed();

		std::vector<std::unique_ptr<Module>> m_modules;
		std::vector<std::unique_ptr<Level>> m_levels;

		// Lists of this frame, kept so that their memory is reused.
		std::vector<Component*> m_starting;
		std::array<std::vector<Component*>, c_tickGroupCount> m_ticking;
		std::vector<Component*> m_destroying;

		Common::PhaseTimes* m_phaseTimes = nullptr;
		uint64_t m_deleteCount = 0;
		uint64_t m_lastLevelNumber = 0;	// Of the last level created for the world (Level::GetNumber).
		bool m_updating = false;
	};
}
