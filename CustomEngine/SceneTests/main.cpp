// Tests game objects, components, transforms, levels, the modules and the frame of a World, the reflection of the scene classes,
// saving and loading levels, and collecting the lights of a world. Prints every failed check and returns 1 if there is one.

#include "TestComponents.h"

#include "..\Common\PhaseTimes.h"
#include "..\Json\Json.h"
#include "..\Scene\EnvironmentComponent.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\LightComponents.h"
#include "..\Scene\PostProcessComponent.h"
#include "..\Scene\PrefabModule.h"
#include "..\Scene\SceneJson.h"

#include <process.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <new>
#include <numbers>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
	size_t g_allocations = 0;
}

// Counts allocations, to check that a frame without changes allocates nothing.
void* operator new(size_t size)
{
	g_allocations++;
	if (void* const memory = std::malloc(size == 0 ? 1 : size))
	{
		return memory;
	}
	throw std::bad_alloc();
}

void operator delete(void* memory) noexcept
{
	std::free(memory);
}

void operator delete(void* memory, size_t) noexcept
{
	std::free(memory);
}

namespace
{
	using Scene::GameObject;
	using Scene::Level;
	using Scene::LevelFile;
	using Scene::TickGroup;
	using Scene::Transform;
	using Scene::World;
	using Testing::AllTypes;
	using Testing::Arrays;
	using Testing::Base;
	using Testing::Calls;
	using Testing::Child;
	using Testing::Derived;
	using Testing::g_log;
	using Testing::Interfaced;
	using Testing::Labeled;
	using Testing::Parent;
	using Testing::Probe;

	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	void CheckNear(const std::string& name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;

		// Written so that NaN fails.
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g, off by %.3g with %.3g allowed\n", location.line(), name.c_str(),
				actual, expected, std::abs(actual - expected), tolerance);
		}
	}

	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		try
		{
			function();
		}
		catch (const TException&)
		{
			thrown = true;
		}
		Check(thrown, expectation, location);
	}

	constexpr float c_deltaSeconds = 0.25f;

	void CheckLog(const std::vector<std::string>& expected, const std::source_location& location = std::source_location::current())
	{
		std::string actualText;
		for (const std::string& call : g_log)
		{
			actualText += call + " ";
		}
		std::string expectedText;
		for (const std::string& call : expected)
		{
			expectedText += call + " ";
		}
		Check(g_log == expected, std::format("the calls are [ {}] instead of [ {}]", actualText, expectedText), location);
		g_log.clear();
	}

	Probe* AddProbe(GameObject* gameObject, Calls& calls, std::string label = "", TickGroup tickGroup = TickGroup::DuringPhysics)
	{
		return gameObject->AddComponent<Probe>(calls, std::move(label), tickGroup);
	}

	bool Contains(const Level& level, const GameObject* gameObject)
	{
		for (const std::unique_ptr<GameObject>& owned : level.GetGameObjects())
		{
			if (owned.get() == gameObject)
			{
				return true;
			}
		}
		return false;
	}

	struct ModuleCalls
	{
		int beginFrames = 0;
		int simulates = 0;
		int animates = 0;
		int endUpdates = 0;
		int renders = 0;
		float deltaSeconds = 0.0f;
		float animateSeconds = 0.0f;
	};

	// Counts the calls of its world, logs them and its destruction with its label unless the label is empty, and runs the actions
	// that a test gives it.
	class ProbeModule : public Scene::Module
	{
	public:
		ProbeModule(ModuleCalls& calls, std::string label) : m_calls(calls), m_label(std::move(label)) {}

		~ProbeModule() override
		{
			Log("~");
			if (onDestroy)
			{
				onDestroy();
			}
		}

		void BeginFrame() override
		{
			m_calls.beginFrames++;
			Log("BeginFrame");
		}

		void Simulate(float deltaSeconds) override
		{
			m_calls.simulates++;
			m_calls.deltaSeconds = deltaSeconds;
			Log("Simulate");
		}

		void Animate(float deltaSeconds) override
		{
			m_calls.animates++;
			m_calls.animateSeconds = deltaSeconds;
			Log("Animate");
		}

		void EndUpdate() override
		{
			m_calls.endUpdates++;
			Log("EndUpdate");
		}

		void Render(const World& world) override
		{
			m_calls.renders++;
			Log("Render");
			if (onRender)
			{
				onRender(world);
			}
		}

		std::function<void(const World&)> onRender;
		std::function<void()> onDestroy;

	private:
		void Log(const char* call)
		{
			if (!m_label.empty())
			{
				g_log.push_back(m_label + "." + call);
			}
		}

		ModuleCalls& m_calls;
		std::string m_label;
	};

	class OtherModule : public Scene::Module
	{
	};

	// ---------------------------------------------------------------------------------------------------------------- Components

	void TestComponents()
	{
		World world;
		Level& level = world.AddLevel();
		GameObject* const gameObject = level.CreateGameObject("Player");

		Check(gameObject->name == "Player" && gameObject->active, "a new game object has its name and is active");
		Check(&gameObject->GetLevel() == &level && level.GetGameObjects().size() == 1, "the level owns the new game object");
		Check(&gameObject->transform.GetGameObject() == gameObject, "the transform belongs to its game object");
		Check(gameObject->GetComponent<Transform>() == &gameObject->transform, "GetComponent<Transform> finds the transform");
		Check(gameObject->GetComponent<Scene::Component>() == &gameObject->transform, "the transform is the first component");
		Check(gameObject->GetComponent<Base>() == nullptr, "GetComponent of a missing type is nullptr");

		Derived* const derived = gameObject->AddComponent<Derived>(7);
		Check(derived->number == 7, "AddComponent passes the arguments to the constructor");
		Check(&derived->GetGameObject() == gameObject, "an added component belongs to its game object");
		Check(derived->GetTickGroup() == TickGroup::DuringPhysics, "the default tick group is DuringPhysics");
		Check(gameObject->GetComponent<Derived>() == derived, "GetComponent finds a component by its type");
		Check(gameObject->GetComponent<Base>() == derived, "GetComponent finds a component by a parent type");

		Calls calls;
		Probe* const first = AddProbe(gameObject, calls, "", TickGroup::PostPhysics);
		AddProbe(gameObject, calls);
		Check(gameObject->GetComponent<Probe>() == first, "GetComponent finds the first of two components of a type");
		Check(first->GetTickGroup() == TickGroup::PostPhysics, "a component has the tick group its constructor gives");

		const std::span<const std::unique_ptr<Scene::Component>> components = gameObject->GetComponents();
		Check(components.size() == 3 && components[0].get() == derived && components[1].get() == first,
			"GetComponents lists the added components in order, without the transform");
	}

	// The queries that modules use to call components outside Update.
	void TestTickQueries()
	{
		Calls calls;
		World world;
		Level& level = world.AddLevel();
		GameObject* const parent = level.CreateGameObject("Parent");
		GameObject* const child = level.CreateGameObject("Child");
		child->transform.SetParent(&parent->transform);
		Probe* const probe = AddProbe(child, calls);
		Check(!probe->HasStarted() && World::CanTick(*probe), "a new component has not started and can tick");

		world.Update(c_deltaSeconds);
		Check(probe->HasStarted(), "a component has started after its first frame");
		parent->active = false;
		Check(!World::CanTick(*probe), "a component under an inactive ancestor cannot tick");
		parent->active = true;
		parent->Destroy();
		Check(!World::CanTick(*probe) && probe->HasStarted(), "a component under a destroyed ancestor cannot tick until it is deleted");

		bool startedInOnDestroy = true;
		probe->onDestroy = [&] { startedInOnDestroy = probe->HasStarted(); };
		world.Update(c_deltaSeconds);
		Check(!startedInOnDestroy, "a component has not started any more in OnDestroy");

		Calls removed;
		Level& other = world.AddLevel();
		Probe* const removedProbe = AddProbe(other.CreateGameObject("Removed"), removed);
		world.RemoveLevel(other);
		Check(!World::CanTick(*removedProbe), "a component of a removed level cannot tick");
	}

	// ---------------------------------------------------------------------------------------------------------------- Frame

	void TestStartBeforeUpdate()
	{
		Calls calls;
		{
			World world;
			AddProbe(world.AddLevel().CreateGameObject("A"), calls, "A");
			CheckLog({});

			world.Update(c_deltaSeconds);
			world.Update(c_deltaSeconds);
			world.Update(c_deltaSeconds);
			CheckLog({ "A.Start", "A.Update", "A.Update", "A.Update" });
			Check(calls.starts == 1 && calls.updates == 3, "Start comes once, before the first Update");
			CheckNear("delta seconds of Update", calls.deltaSeconds, c_deltaSeconds, 0.0);
		}
		CheckLog({ "A.OnDestroy" });
	}

	void TestTickGroups()
	{
		Calls calls;
		{
			World world;
			Level& level = world.AddLevel();

			// Added in reverse order, on two game objects.
			GameObject* const first = level.CreateGameObject("First");
			GameObject* const second = level.CreateGameObject("Second");
			AddProbe(first, calls, "PostUpdateWork", TickGroup::PostUpdateWork);
			AddProbe(second, calls, "PostPhysics", TickGroup::PostPhysics);
			AddProbe(first, calls, "DuringPhysics", TickGroup::DuringPhysics);
			AddProbe(second, calls, "PrePhysics", TickGroup::PrePhysics);

			world.Update(c_deltaSeconds);
			g_log.erase(g_log.begin(), g_log.begin() + 4);	// The Start calls.
			CheckLog({ "PrePhysics.Update", "DuringPhysics.Update", "PostPhysics.Update", "PostUpdateWork.Update" });
		}
		g_log.clear();	// The OnDestroy calls of the destroyed world.
	}

	void TestCreatedDuringFrame()
	{
		constexpr int c_createdCount = 100;	// Enough to make the lists of the level and the game object grow.

		Calls existing;
		Calls addedToExisting;
		Calls created;
		Calls inNewLevel;
		World world;
		Level& level = world.AddLevel();
		GameObject* const gameObject = level.CreateGameObject("Existing");
		bool createdOnce = false;
		AddProbe(gameObject, existing)->onUpdate = [&]
		{
			if (createdOnce)
			{
				return;
			}
			createdOnce = true;
			for (int i = 0; i < c_createdCount; i++)
			{
				AddProbe(level.CreateGameObject("Created"), created);
				AddProbe(gameObject, addedToExisting);
			}
			AddProbe(world.AddLevel().CreateGameObject("In a new level"), inNewLevel);
		};

		world.Update(c_deltaSeconds);
		Check(existing.starts == 1 && existing.updates == 1, "the existing component starts and updates");
		Check(created.starts == 0 && created.updates == 0, "a game object created during a frame does not start in it");
		Check(addedToExisting.starts == 0 && addedToExisting.updates == 0, "a component added during a frame does not start in it");
		Check(inNewLevel.starts == 0 && inNewLevel.updates == 0, "a level added during a frame does not start in it");
		Check(level.GetGameObjects().size() == 1 + c_createdCount && world.GetLevels().size() == 2, "the created objects are kept");

		world.Update(c_deltaSeconds);
		Check(created.starts == c_createdCount && created.updates == c_createdCount, "created game objects start in the next frame");
		Check(addedToExisting.starts == c_createdCount && addedToExisting.updates == c_createdCount,
			"added components start in the next frame");
		Check(inNewLevel.starts == 1 && inNewLevel.updates == 1, "the game objects of an added level start in the next frame");
	}

	void TestInactive()
	{
		Calls own;
		Calls child;
		Calls started;
		World world;
		Level& level = world.AddLevel();

		GameObject* const inactive = level.CreateGameObject("Inactive");
		inactive->active = false;
		AddProbe(inactive, own);

		GameObject* const parent = level.CreateGameObject("Parent");
		GameObject* const middle = level.CreateGameObject("Middle");
		GameObject* const leaf = level.CreateGameObject("Leaf");
		middle->transform.SetParent(&parent->transform);
		leaf->transform.SetParent(&middle->transform);
		parent->active = false;
		AddProbe(leaf, child);

		world.Update(c_deltaSeconds);
		Check(own.starts == 0 && own.updates == 0, "an inactive game object gets no Start or Update");
		Check(child.starts == 0 && child.updates == 0, "a game object with an inactive ancestor gets no Start or Update");
		Check(!leaf->IsActiveInHierarchy() && leaf->active, "a game object is inactive in the hierarchy under an inactive ancestor");

		inactive->active = true;
		parent->active = true;
		world.Update(c_deltaSeconds);
		Check(own.starts == 1 && own.updates == 1, "an activated game object starts and updates");
		Check(child.starts == 1 && child.updates == 1, "a game object starts and updates once its ancestors are active");
		Check(leaf->IsActiveInHierarchy(), "a game object is active in the hierarchy when it and its ancestors are");

		// Deactivated after it started, and again by a component that updates before it in the same frame.
		GameObject* const later = level.CreateGameObject("Later");
		AddProbe(later, started);
		world.Update(c_deltaSeconds);
		later->active = false;
		world.Update(c_deltaSeconds);
		Check(started.starts == 1 && started.updates == 1, "a started component gets no Update while inactive");
		later->active = true;
		world.Update(c_deltaSeconds);
		Check(started.starts == 1 && started.updates == 2, "a reactivated component updates without a second Start");

		Calls deactivator;
		AddProbe(level.CreateGameObject("Deactivator"), deactivator, "", TickGroup::PrePhysics)->onUpdate = [&] { later->active = false; };
		world.Update(c_deltaSeconds);
		Check(started.updates == 2, "a component deactivated earlier in the frame gets no Update");
	}

	void TestEnabled()
	{
		Calls own;
		Calls other;
		World world;
		Level& level = world.AddLevel();
		GameObject* const gameObject = level.CreateGameObject("A");
		Probe* const probe = AddProbe(gameObject, own);
		AddProbe(gameObject, other);
		Check(probe->enabled && gameObject->transform.enabled, "a new component is enabled");

		probe->enabled = false;
		world.Update(c_deltaSeconds);
		Check(own.starts == 0 && own.updates == 0 && !probe->HasStarted() && !World::CanTick(*probe), "a component that was never enabled gets no Start");
		Check(other.starts == 1 && other.updates == 1, "another component of the game object starts and updates");
		Check(gameObject->GetComponent<Probe>() == probe && gameObject->active, "GetComponent finds a component that is not enabled");

		probe->enabled = true;
		Check(own.starts == 0, "enabling calls nothing by itself");
		world.Update(c_deltaSeconds);
		Check(own.starts == 1 && own.updates == 1, "a component starts in the frame after it is first enabled");
		probe->enabled = false;
		world.Update(c_deltaSeconds);
		Check(own.updates == 1 && own.destroys == 0 && probe->HasStarted(), "a started component gets no Update and no OnDestroy while not enabled");
		probe->enabled = true;
		world.Update(c_deltaSeconds);
		Check(own.starts == 1 && own.updates == 2, "a component enabled again updates without a second Start");

		gameObject->active = false;
		world.Update(c_deltaSeconds);
		Check(own.updates == 2, "an enabled component of an inactive game object gets no Update");
		gameObject->active = true;

		// By components that update before and after it in the same frame, then by itself.
		Calls switches;
		bool enable = false;
		GameObject* const switcher = level.CreateGameObject("Switch");
		Probe* const before = AddProbe(switcher, switches, "", TickGroup::PrePhysics);
		before->onUpdate = [&] { probe->enabled = enable; };
		world.Update(c_deltaSeconds);
		Check(own.updates == 2, "a component disabled earlier in the frame gets no Update");
		enable = true;
		world.Update(c_deltaSeconds);
		Check(own.updates == 3, "a component enabled earlier in the frame updates in it");
		before->enabled = false;
		Probe* const after = AddProbe(switcher, switches, "", TickGroup::PostPhysics);
		after->onUpdate = [&] { probe->enabled = false; };
		world.Update(c_deltaSeconds);
		Check(own.updates == 4, "a component disabled later in the frame has updated in it");
		world.Update(c_deltaSeconds);
		Check(own.updates == 4, "and does not in the next");
		after->enabled = false;
		probe->enabled = true;
		probe->onUpdate = [&] { probe->enabled = false; };
		world.Update(c_deltaSeconds);
		world.Update(c_deltaSeconds);
		Check(own.updates == 5, "a component that disables itself gets no more Updates");

		// Disabled by the Start of the component before it.
		Calls starter;
		Calls started;
		GameObject* const pair = level.CreateGameObject("Pair");
		Probe* const first = AddProbe(pair, starter);
		Probe* const second = AddProbe(pair, started);
		first->onStart = [&] { second->enabled = false; };
		world.Update(c_deltaSeconds);
		Check(starter.starts == 1 && started.starts == 0, "a component disabled by an earlier Start does not start");

		probe->Destroy();
		second->Destroy();
		world.Update(c_deltaSeconds);
		Check(own.destroys == 1 && started.destroys == 0, "OnDestroy comes for a started component that is not enabled, not for one that never started");
	}

	// ---------------------------------------------------------------------------------------------------------------- Destroy


	void TestDestroyGameObject()
	{
		Calls target;
		Calls destroyer;
		Calls observer;
		World world;
		Level& level = world.AddLevel();
		GameObject* const victim = level.CreateGameObject("Victim");
		AddProbe(victim, target);

		// The first group destroys it after it started, and the last group still finds it.
		bool destroyed = false;
		bool validInFrame = false;
		AddProbe(level.CreateGameObject("Destroyer"), destroyer, "", TickGroup::PrePhysics)->onUpdate = [&]
		{
			if (!destroyed)
			{
				destroyed = true;
				victim->Destroy();
			}
		};
		AddProbe(level.CreateGameObject("Observer"), observer, "", TickGroup::PostUpdateWork)->onUpdate = [&]
		{
			if (destroyed && !validInFrame)
			{
				validInFrame = Contains(level, victim) && victim->name == "Victim" && victim->GetComponent<Probe>() != nullptr;
			}
		};
		world.Update(c_deltaSeconds);
		Check(validInFrame, "a game object destroyed during a frame stays valid until the end of the frame");
		Check(!Contains(level, victim) && level.GetGameObjects().size() == 2, "the game object is deleted at the end of the frame");
		Check(target.starts == 1 && target.updates == 0 && target.destroys == 1,
			"a destroyed game object gets no Update after Destroy and one OnDestroy");

		Calls between;
		GameObject* const later = level.CreateGameObject("Later");
		AddProbe(later, between);
		world.Update(c_deltaSeconds);
		later->Destroy();
		Check(Contains(level, later), "Destroy between frames only marks the game object");
		world.Update(c_deltaSeconds);
		Check(!Contains(level, later) && between.updates == 1 && between.destroys == 1,
			"a game object destroyed between frames is deleted in the next one, without an Update");

		// A root that stays, a game object under it that is destroyed, and the descendants of that one.
		Calls family;
		Calls rootCalls;
		GameObject* const root = level.CreateGameObject("Root");
		GameObject* const parent = level.CreateGameObject("Parent");
		GameObject* const child = level.CreateGameObject("Child");
		GameObject* const grandchild = level.CreateGameObject("Grandchild");
		parent->transform.SetParent(&root->transform);
		child->transform.SetParent(&parent->transform);
		grandchild->transform.SetParent(&child->transform);
		AddProbe(root, rootCalls);
		AddProbe(parent, family);
		AddProbe(child, family);
		AddProbe(grandchild, family);
		world.Update(c_deltaSeconds);
		parent->Destroy();
		world.Update(c_deltaSeconds);
		Check(!Contains(level, parent) && !Contains(level, child) && !Contains(level, grandchild),
			"destroying a game object destroys its descendants");
		Check(family.destroys == 3 && family.updates == 3, "each destroyed descendant gets one OnDestroy and no Update after Destroy");
		Check(Contains(level, root) && root->transform.GetChildren().empty() && rootCalls.destroys == 0,
			"the parent of a destroyed game object stays and loses the child");
	}

	void TestDestroyComponent()
	{
		Calls removed;
		Calls kept;
		World world;
		Level& level = world.AddLevel();
		GameObject* const gameObject = level.CreateGameObject("A");
		Probe* const removedProbe = AddProbe(gameObject, removed);
		Probe* const keptProbe = AddProbe(gameObject, kept);
		world.Update(c_deltaSeconds);

		removedProbe->Destroy();
		Check(gameObject->GetComponent<Probe>() == removedProbe, "Destroy only marks the component");
		world.Update(c_deltaSeconds);
		Check(gameObject->GetComponent<Probe>() == keptProbe, "a destroyed component leaves its game object at the end of the frame");
		Check(removed.updates == 1 && removed.destroys == 1, "a destroyed component gets no Update after Destroy and one OnDestroy");
		Check(Contains(level, gameObject) && kept.updates == 2 && kept.destroys == 0, "the game object and its other components stay");
	}

	void TestDeleteCount()
	{
		Calls calls;
		World world;
		Level& level = world.AddLevel();
		GameObject* const gameObject = level.CreateGameObject("A");
		Probe* const component = AddProbe(gameObject, calls);
		AddProbe(gameObject, calls);
		world.Update(c_deltaSeconds);
		uint64_t count = world.GetDeleteCount();
		world.Update(c_deltaSeconds);
		Check(world.GetDeleteCount() == count, "a frame that deletes nothing keeps the delete count");

		component->Destroy();
		world.Update(c_deltaSeconds);
		Check(world.GetDeleteCount() > count, "deleting a component raises the delete count");
		count = world.GetDeleteCount();
		gameObject->Destroy();
		world.Update(c_deltaSeconds);
		Check(world.GetDeleteCount() > count, "deleting a game object raises the delete count");
		count = world.GetDeleteCount();
		Level& removed = world.AddLevel();
		world.Update(c_deltaSeconds);
		world.RemoveLevel(removed);
		world.Update(c_deltaSeconds);
		Check(world.GetDeleteCount() > count, "removing a level raises the delete count");

		// The second game object is destroyed by OnDestroy of the first, so it goes in a second pass after the first is deleted.
		GameObject* const first = level.CreateGameObject("First");
		GameObject* const second = level.CreateGameObject("Second");
		Probe* const firstProbe = AddProbe(first, calls);
		Probe* const secondProbe = AddProbe(second, calls);
		world.Update(c_deltaSeconds);
		count = world.GetDeleteCount();
		uint64_t inFirstPass = 0;
		uint64_t inSecondPass = 0;
		firstProbe->onDestroy = [&]
		{
			inFirstPass = world.GetDeleteCount();
			second->Destroy();
		};
		secondProbe->onDestroy = [&] { inSecondPass = world.GetDeleteCount(); };
		first->Destroy();
		world.Update(c_deltaSeconds);
		Check(inFirstPass == count, "OnDestroy sees the delete count before its own game object is deleted");
		Check(inSecondPass > inFirstPass, "OnDestroy of a later pass sees the delete count raised by the deletes of the pass before");
		Check(world.GetDeleteCount() > inSecondPass, "the deletes of the last pass raise the delete count again");
	}

	void TestOnDestroy()
	{
		{
			Calls early;
			Calls inactive;
			World world;
			Level& level = world.AddLevel();
			GameObject* const destroyedFirst = level.CreateGameObject("Destroyed before the first frame");
			AddProbe(destroyedFirst, early);
			destroyedFirst->Destroy();
			GameObject* const neverActive = level.CreateGameObject("Never active");
			neverActive->active = false;
			AddProbe(neverActive, inactive);
			world.Update(c_deltaSeconds);
			neverActive->Destroy();
			world.Update(c_deltaSeconds);
			Check(early.starts == 0 && early.destroys == 0 && inactive.starts == 0 && inactive.destroys == 0,
				"a component that never started gets no OnDestroy");
			Check(level.GetGameObjects().empty(), "game objects whose components never started are deleted too");
		}
		{
			Calls removed;
			Calls other;
			World world;
			Level& level = world.AddLevel();
			Level& kept = world.AddLevel();
			AddProbe(level.CreateGameObject("A"), removed);
			AddProbe(level.CreateGameObject("B"), removed);
			AddProbe(kept.CreateGameObject("C"), other);
			world.Update(c_deltaSeconds);
			world.RemoveLevel(level);
			Check(world.GetLevels().size() == 2, "RemoveLevel only marks the level");
			world.Update(c_deltaSeconds);
			Check(world.GetLevels().size() == 1 && world.GetLevels()[0].get() == &kept,
				"a level removed between frames is removed at the end of the next frame");
			Check(removed.updates == 2 && removed.destroys == 2, "the components of a removed level get no Update after it and one OnDestroy");
			Check(other.updates == 2 && other.destroys == 0, "the other level stays");
		}
		{
			Calls calls;
			World world;
			GameObject* const gameObject = world.AddLevel().CreateGameObject("Deactivated after it started");
			AddProbe(gameObject, calls);
			world.Update(c_deltaSeconds);
			gameObject->active = false;
			world.Update(c_deltaSeconds);
			gameObject->Destroy();
			world.Update(c_deltaSeconds);
			Check(calls.starts == 1 && calls.updates == 1 && calls.destroys == 1,
				"a component that started and then became inactive gets one OnDestroy");
		}
		{
			Calls started;
			Calls unstarted;
			{
				World world;
				Level& level = world.AddLevel();
				AddProbe(level.CreateGameObject("Started"), started);
				world.Update(c_deltaSeconds);
				AddProbe(level.CreateGameObject("Unstarted"), unstarted);
			}
			Check(started.destroys == 1 && unstarted.destroys == 0, "destroying the world calls OnDestroy of the started components once");
		}
		{
			// OnDestroy destroys a game object, moves another one under the dying game object and creates a third one.
			Calls first;
			Calls second;
			Calls moved;
			Calls created;
			World world;
			Level& level = world.AddLevel();
			GameObject* const a = level.CreateGameObject("A");
			GameObject* const b = level.CreateGameObject("B");
			GameObject* const c = level.CreateGameObject("C");
			GameObject* spawned = nullptr;
			AddProbe(a, first)->onDestroy = [&]
			{
				b->Destroy();
				c->transform.SetParent(&a->transform);
				spawned = level.CreateGameObject("Spawned");
				AddProbe(spawned, created);
			};
			AddProbe(b, second);
			AddProbe(c, moved);
			world.Update(c_deltaSeconds);
			a->Destroy();
			world.Update(c_deltaSeconds);
			Check(first.destroys == 1 && second.destroys == 1 && moved.destroys == 1,
				"what OnDestroy destroys or moves under a dying game object gets one OnDestroy in the same frame");
			Check(level.GetGameObjects().size() == 1 && level.GetGameObjects()[0].get() == spawned,
				"only the game object that OnDestroy created stays");
			Check(created.starts == 0, "a game object created by OnDestroy does not start in that frame");
			world.Update(c_deltaSeconds);
			Check(created.starts == 1 && created.updates == 1, "a game object created by OnDestroy starts in the next frame");
		}
		{
			Calls calls;
			Calls created;
			{
				World world;
				Level& level = world.AddLevel();
				GameObject* const a = level.CreateGameObject("A");
				GameObject* const b = level.CreateGameObject("B");
				AddProbe(a, calls)->onDestroy = [&]
				{
					b->Destroy();
					AddProbe(level.CreateGameObject("Created"), created);
					AddProbe(world.AddLevel().CreateGameObject("In a new level"), created);
				};
				AddProbe(b, calls);
				world.Update(c_deltaSeconds);
			}
			Check(calls.destroys == 2 && created.starts == 0 && created.destroys == 0,
				"OnDestroy can destroy and create while the world is destroyed");
		}
	}

	// ---------------------------------------------------------------------------------------------------------------- Transform

	using Vector = std::array<double, 3>;

	struct Pose
	{
		Vector position;
		Vector axis;	// Of any length but 0.
		double angle;
		Vector scale;
	};

	Vector Cross(const Vector& a, const Vector& b)
	{
		return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
	}

	// Scales, rotates by the quaternion of the axis and the angle, and moves.
	Vector Apply(const Pose& pose, const Vector& point)
	{
		const double axisLength = std::sqrt(pose.axis[0] * pose.axis[0] + pose.axis[1] * pose.axis[1] + pose.axis[2] * pose.axis[2]);
		const double sine = std::sin(pose.angle / 2.0) / axisLength;
		const Vector u = { pose.axis[0] * sine, pose.axis[1] * sine, pose.axis[2] * sine };
		const double w = std::cos(pose.angle / 2.0);
		const Vector scaled = { point[0] * pose.scale[0], point[1] * pose.scale[1], point[2] * pose.scale[2] };

		// q v q* = v + 2w (u x v) + 2 u x (u x v)
		const Vector uv = Cross(u, scaled);
		const Vector uuv = Cross(u, uv);
		Vector result;
		for (size_t i = 0; i < result.size(); i++)
		{
			result[i] = scaled[i] + 2.0 * w * uv[i] + 2.0 * uuv[i] + pose.position[i];
		}
		return result;
	}

	Math::Vector3 ToFloat(const Vector& vector)
	{
		return { static_cast<float>(vector[0]), static_cast<float>(vector[1]), static_cast<float>(vector[2]) };
	}

	void TestWorldMatrix()
	{
		// Float results of three chained transforms on values up to about 20.
		constexpr double c_tolerance = 1e-4;
		const Pose poses[] =
		{
			{ { 1.0, -2.0, 3.0 }, { 0.0, 1.0, 0.0 }, 0.7, { 2.0, 2.0, 2.0 } },
			{ { -0.5, 1.5, 0.25 }, { 1.0, 2.0, 3.0 }, -1.3, { 1.0, 0.5, 3.0 } },
			{ { 2.0, 0.0, -1.0 }, { 1.0, 0.0, 0.0 }, 2.1, { 0.5, 1.0, 1.5 } },
		};
		const Vector points[] = { { 0.0, 0.0, 0.0 }, { 1.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0 }, { 0.0, 0.0, 1.0 }, { 0.3, -1.2, 2.5 } };

		World world;
		Level& level = world.AddLevel();
		std::array<Transform*, std::size(poses)> transforms = {};
		for (size_t depth = 0; depth < transforms.size(); depth++)
		{
			Transform& transform = level.CreateGameObject(std::format("Depth {}", depth))->transform;
			transform.position = ToFloat(poses[depth].position);
			transform.rotation = Math::QuaternionFromAxisAngle(ToFloat(poses[depth].axis), static_cast<float>(poses[depth].angle));
			transform.scale = ToFloat(poses[depth].scale);
			if (depth > 0)
			{
				transform.SetParent(transforms[depth - 1]);
			}
			transforms[depth] = &transform;
		}
		CheckNear("x of the position after SetParent", transforms[2]->position.x, poses[2].position[0], 0.0);

		for (size_t depth = 0; depth < transforms.size(); depth++)
		{
			const Math::Matrix4x4 world = transforms[depth]->GetWorldMatrix();
			for (const Vector& point : points)
			{
				Vector expected = point;
				for (size_t ancestor = depth + 1; ancestor-- > 0;)
				{
					expected = Apply(poses[ancestor], expected);
				}
				const Math::Vector3 actual = Math::TransformPoint(ToFloat(point), world);
				const std::string name = std::format("({}, {}, {}) at depth {}", point[0], point[1], point[2], depth);
				CheckNear("x of " + name, actual.x, expected[0], c_tolerance);
				CheckNear("y of " + name, actual.y, expected[1], c_tolerance);
				CheckNear("z of " + name, actual.z, expected[2], c_tolerance);
			}
		}
	}

	void TestSetParent()
	{
		World world;
		Level& level = world.AddLevel();
		Transform& a = level.CreateGameObject("A")->transform;
		Transform& b = level.CreateGameObject("B")->transform;
		Transform& c = level.CreateGameObject("C")->transform;
		Transform& d = level.CreateGameObject("D")->transform;
		const auto childrenAre = [](const Transform& parent, std::initializer_list<const Transform*> expected)
		{
			const std::span<Transform* const> children = parent.GetChildren();
			return std::equal(children.begin(), children.end(), expected.begin(), expected.end());
		};

		c.position = { 1.0f, 2.0f, 3.0f };
		c.SetParent(&a);
		d.SetParent(&a);
		Check(c.GetParent() == &a && d.GetParent() == &a && childrenAre(a, { &c, &d }), "SetParent adds the child to the parent");
		Check(c.position.x == 1.0f && c.position.y == 2.0f && c.position.z == 3.0f, "SetParent keeps the local position");

		c.SetParent(&b);
		Check(c.GetParent() == &b && childrenAre(a, { &d }) && childrenAre(b, { &c }), "SetParent moves the child to the new parent");

		c.SetParent(&b);
		Check(childrenAre(b, { &c }), "setting the same parent again keeps one entry");

		c.SetParent(nullptr);
		Check(c.GetParent() == nullptr && childrenAre(b, {}), "SetParent(nullptr) makes the transform a root");
	}

	// ---------------------------------------------------------------------------------------------------------------- Reflection

	const Reflection::PropertyInfo* FindProperty(const Reflection::TypeInfo& type, std::string_view name)
	{
		for (const Reflection::PropertyInfo& property : type.properties)
		{
			if (property.name == name)
			{
				return &property;
			}
		}
		return nullptr;
	}

	void CheckProperty(const Reflection::TypeInfo& type, size_t index, std::string_view name, Reflection::PropertyType propertyType,
		const std::source_location& location = std::source_location::current())
	{
		Check(index < type.properties.size() && type.properties[index].name == name && type.properties[index].type == propertyType,
			std::format("property {} of {} is {}", index, type.name, name), location);
	}

	void TestReflection()
	{
		using Reflection::PropertyType;

		const Reflection::TypeInfo* const component = Reflection::FindType("Scene::Component");
		const Reflection::TypeInfo* const transform = Reflection::FindType("Scene::Transform");
		const Reflection::TypeInfo* const gameObject = Reflection::FindType("Scene::GameObject");
		Check(component == &Scene::Component::StaticType() && transform == &Transform::StaticType() &&
			gameObject == &GameObject::StaticType(), "the scene classes are registered by name");
		if (component == nullptr || transform == nullptr || gameObject == nullptr)
		{
			return;
		}

		Check(component->parent == nullptr && transform->parent == component && gameObject->parent == nullptr,
			"Transform is a Component, which has no parent, and GameObject has none either");
		Check(component->properties.size() == 1 && transform->properties.size() == 3 && gameObject->properties.size() == 2,
			"the numbers of properties");
		CheckProperty(*component, 0, "enabled", PropertyType::Bool);
		CheckProperty(*transform, 0, "position", PropertyType::Vector3);
		CheckProperty(*transform, 1, "rotation", PropertyType::Quaternion);
		CheckProperty(*transform, 2, "scale", PropertyType::Vector3);
		CheckProperty(*gameObject, 0, "name", PropertyType::String);
		CheckProperty(*gameObject, 1, "active", PropertyType::Bool);
		Check(component->create == nullptr && transform->create == nullptr && gameObject->create == nullptr,
			"none of them is created by name: only a game object or a level creates them");

		World world;
		GameObject* const object = world.AddLevel().CreateGameObject("Before");
		Check(&object->GetType() == gameObject && &object->transform.GetType() == transform, "GetType returns the registered types");

		const Reflection::PropertyInfo* const position = FindProperty(*transform, "position");
		const Reflection::PropertyInfo* const rotation = FindProperty(*transform, "rotation");
		const Reflection::PropertyInfo* const name = FindProperty(*gameObject, "name");
		const Reflection::PropertyInfo* const active = FindProperty(*gameObject, "active");
		if (position == nullptr || rotation == nullptr || name == nullptr || active == nullptr)
		{
			return;
		}
		void* const transformPart = Reflection::PartOf(object->transform, *transform);
		position->Value<Math::Vector3>(transformPart) = { 1.0f, 2.0f, 3.0f };
		Check(object->transform.position.y == 2.0f, "writing the position property changes the transform");
		Check(rotation->Value<Math::Quaternion>(transformPart).w == 1.0f, "reading the rotation property returns the rotation");

		void* const objectPart = Reflection::PartOf(*object, *gameObject);
		name->Value<std::string>(objectPart) = "After";
		active->Value<bool>(objectPart) = false;
		Check(object->name == "After" && !object->active, "writing the name and active properties changes the game object");
	}

	// ---------------------------------------------------------------------------------------------------------------- Allocations

	void TestNoAllocationPerFrame()
	{
		constexpr int c_warmUpFrames = 2;
		constexpr int c_measuredFrames = 10;

		Calls calls;
		World world;
		Level& level = world.AddLevel();
		GameObject* const parent = level.CreateGameObject("Parent");
		for (TickGroup tickGroup : { TickGroup::PrePhysics, TickGroup::DuringPhysics, TickGroup::PostPhysics, TickGroup::PostUpdateWork })
		{
			AddProbe(parent, calls, "", tickGroup);
		}
		GameObject* const child = level.CreateGameObject("Child");
		child->transform.SetParent(&parent->transform);
		AddProbe(child, calls);
		GameObject* const inactive = level.CreateGameObject("Inactive");
		inactive->active = false;
		AddProbe(inactive, calls);
		ModuleCalls moduleCalls;
		world.AddModule(std::make_unique<ProbeModule>(moduleCalls, ""));

		for (int frame = 0; frame < c_warmUpFrames; frame++)
		{
			world.Update(c_deltaSeconds);
		}
		const size_t before = g_allocations;
		for (int frame = 0; frame < c_measuredFrames; frame++)
		{
			world.Update(c_deltaSeconds);
		}
		const size_t allocations = g_allocations - before;
		Check(allocations == 0, std::format("{} frames without changes allocate {} times instead of never", c_measuredFrames, allocations));
		Check(calls.updates == 5 * (c_warmUpFrames + c_measuredFrames), "the active components updated in every frame");
		Check(moduleCalls.renders == c_warmUpFrames + c_measuredFrames, "the module rendered in every frame");
	}

	// ---------------------------------------------------------------------------------------------------------------- World

	void TestWorldOfLevel()
	{
		World world;
		Level& level = world.AddLevel();
		Check(&level.GetWorld() == &world, "a level knows its world");
		CheckThrows<std::logic_error>([&] { world.GetModule<Scene::Module>(); }, "GetModule of a world without modules throws");
	}

	// ---------------------------------------------------------------------------------------------------------------- Modules

	void TestModuleFramePoints()
	{
		ModuleCalls moduleCalls;
		Calls calls;
		World world;
		auto module = std::make_unique<ProbeModule>(moduleCalls, "M");
		size_t renderedGameObjects = 0;
		module->onRender = [&](const World& rendered) { renderedGameObjects = rendered.GetLevels()[0]->GetGameObjects().size(); };
		world.AddModule(std::move(module));

		Level& level = world.AddLevel();
		GameObject* const gameObject = level.CreateGameObject("A");
		GameObject* const doomed = level.CreateGameObject("Doomed");
		AddProbe(gameObject, calls, "Pre", TickGroup::PrePhysics);
		AddProbe(gameObject, calls, "Last", TickGroup::PostUpdateWork)->onUpdate = [&] { doomed->Destroy(); };
		AddProbe(gameObject, calls, "Post", TickGroup::PostPhysics);
		AddProbe(doomed, calls, "Doomed");

		world.Update([]
		{
			g_log.push_back("time");
			return c_deltaSeconds;
		});
		CheckLog({ "M.BeginFrame", "time", "Pre.Start", "Last.Start", "Post.Start", "Doomed.Start", "Pre.Update", "M.Simulate",
			"Doomed.Update", "M.Animate", "Post.Update", "Last.Update", "Doomed.OnDestroy", "M.EndUpdate", "M.Render" });
		Check(renderedGameObjects == 1, "Render comes after the deletes of the frame");
		CheckNear("delta seconds read after BeginFrame", calls.deltaSeconds, c_deltaSeconds, 0.0);
		CheckNear("delta seconds of Simulate", moduleCalls.deltaSeconds, c_deltaSeconds, 0.0);
		CheckNear("delta seconds of Animate", moduleCalls.animateSeconds, c_deltaSeconds, 0.0);

		world.Update(c_deltaSeconds);
		Check(moduleCalls.beginFrames == 2 && moduleCalls.simulates == 2 && moduleCalls.animates == 2 && moduleCalls.endUpdates == 2 &&
			moduleCalls.renders == 2, "every frame calls every point once");
		g_log.clear();
	}

	// BeginUpdate comes once the time of the frame is known and before anything uses what the module reads in it.
	void TestModuleBeginUpdate()
	{
		class BeginUpdateProbe : public Scene::Module
		{
		public:
			void BeginFrame() override { g_log.push_back("BeginFrame"); }
			void BeginUpdate(float deltaSeconds) override { g_log.push_back(std::format("BeginUpdate {}", deltaSeconds)); }
		};

		Calls calls;
		World world;
		world.AddModule(std::make_unique<BeginUpdateProbe>());
		world.AddModule(std::make_unique<BeginUpdateProbe>());
		AddProbe(world.AddLevel().CreateGameObject("A"), calls, "Pre", TickGroup::PrePhysics);
		g_log.clear();	// The calls of worlds that were destroyed before.
		world.Update([]
		{
			g_log.push_back("time");
			return c_deltaSeconds;
		});
		CheckLog({ "BeginFrame", "BeginFrame","time", "BeginUpdate 0.25", "BeginUpdate 0.25", "Pre.Start", "Pre.Update" });
	}

	// Logs every call of a frame with its label.
	class FrameProbeModule : public Scene::Module
	{
	public:
		explicit FrameProbeModule(std::string label) : m_label(std::move(label)) {}

		void BeginFrame() override { g_log.push_back(m_label + ".BeginFrame"); }
		void BeginUpdate(float) override { g_log.push_back(m_label + ".BeginUpdate"); }
		void Simulate(float) override { g_log.push_back(m_label + ".Simulate"); }
		void Animate(float) override { g_log.push_back(m_label + ".Animate"); }
		void EndUpdate() override { g_log.push_back(m_label + ".EndUpdate"); }
		void Render(const World&) override { g_log.push_back(m_label + ".Render"); }
		void EndFrame(World&) override { g_log.push_back(m_label + ".EndFrame"); }

	private:
		std::string m_label;
	};

	// A world calls the same in the same order with and without PhaseTimes, and adds the times of the calls to them.
	void TestPhaseTimes()
	{
		constexpr std::chrono::milliseconds c_updateTime(2);

		Common::PhaseTimes times;
		for (Common::PhaseTimes* const used : { static_cast<Common::PhaseTimes*>(nullptr), &times })
		{
			g_log.clear();
			Calls calls;
			{
				World world;
				Check(world.GetPhaseTimes() == nullptr, "a new world measures nothing");
				world.SetPhaseTimes(used);
				Check(world.GetPhaseTimes() == used, "a world gives its modules the phase times it adds to");
				world.AddModule(std::make_unique<FrameProbeModule>("A"));
				world.AddModule(std::make_unique<FrameProbeModule>("B"));
				GameObject* const gameObject = world.AddLevel().CreateGameObject("Object");
				AddProbe(gameObject, calls, "During")->onUpdate = [&]
				{
					const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
					while (std::chrono::steady_clock::now() - start < c_updateTime)
					{
					}
				};
				AddProbe(gameObject, calls, "Pre", TickGroup::PrePhysics);

				world.Update(c_deltaSeconds);
				CheckLog({ "A.BeginFrame", "B.BeginFrame", "A.BeginUpdate", "B.BeginUpdate", "During.Start", "Pre.Start", "Pre.Update",
					"A.Simulate", "B.Simulate", "During.Update", "A.Animate", "B.Animate", "A.EndUpdate", "B.EndUpdate", "A.Render", "B.Render",
					"A.EndFrame", "B.EndFrame" });
			}
			g_log.clear();	// The OnDestroy calls of the destroyed world.

			times.EndFrame();
			const std::vector<Common::PhaseTimes::Phase> phases = times.Take();
			if (used == nullptr)
			{
				Check(phases.empty(), "a world without phase times adds none");
				continue;
			}

			// The two modules and the two components have a class each, so each of their phases is one entry.
			const std::string_view moduleName = typeid(FrameProbeModule).name();
			const std::string_view componentName = typeid(Probe).name();
			const std::pair<std::string_view, std::string_view> expected[] =
			{
				{ "TickLists", "" }, { "BeginFrame", moduleName }, { "BeginUpdate", moduleName }, { "Start", componentName },
				{ "Update", componentName }, { "Simulate", moduleName }, { "Animate", moduleName }, { "DeleteDestroyed", "" },
				{ "EndUpdate", moduleName }, { "Render", moduleName }, { "EndFrame", moduleName },
			};
			Check(phases.size() == std::size(expected), std::format("a frame has {} phases instead of {}", phases.size(), std::size(expected)));
			for (const auto& [name, owner] : expected)
			{
				Check(std::ranges::count_if(phases, [&](const Common::PhaseTimes::Phase& phase) { return phase.name == name && phase.owner == owner; }) == 1,
					std::format("the phase {} of \"{}\" is measured", name, owner));
			}
			const double updateSeconds = std::chrono::duration<double>(c_updateTime).count();
			Check(std::ranges::any_of(phases, [&](const Common::PhaseTimes::Phase& phase)
				{
					return phase.name == "Update" && phase.averageSeconds >= updateSeconds && phase.maxSeconds >= updateSeconds;
				}), "the phase Update has the time that the components took");
		}
	}

	void TestModulesPerWorld()
	{
		ModuleCalls firstCalls;
		ModuleCalls secondCalls;
		World first;
		World second;
		auto firstModule = std::make_unique<ProbeModule>(firstCalls, "");
		auto secondModule = std::make_unique<ProbeModule>(secondCalls, "");
		ProbeModule* const firstInstance = firstModule.get();
		ProbeModule* const secondInstance = secondModule.get();
		first.AddModule(std::move(firstModule));
		second.AddModule(std::move(secondModule));
		Check(&first.GetModule<ProbeModule>() == firstInstance && &second.GetModule<ProbeModule>() == secondInstance,
			"each world finds its own instance of a module");

		Calls calls;
		ProbeModule* found = nullptr;
		Probe* const probe = AddProbe(first.AddLevel().CreateGameObject("A"), calls);
		probe->onUpdate = [&] { found = &probe->GetGameObject().GetLevel().GetWorld().GetModule<ProbeModule>(); };
		first.Update(c_deltaSeconds);
		Check(found == firstInstance, "a component finds the module of its world");
		Check(firstCalls.beginFrames == 1 && firstCalls.endUpdates == 1 && firstCalls.renders == 1, "a world calls its modules");
		Check(secondCalls.beginFrames == 0 && secondCalls.endUpdates == 0 && secondCalls.renders == 0,
			"a world does not call the modules of another world");
	}

	void TestFindModule()
	{
		ModuleCalls calls;
		World world;
		world.AddModule(std::make_unique<ProbeModule>(calls, ""));
		Check(&world.GetModule<Scene::Module>() == world.GetModules()[0].get(), "GetModule finds a module by a parent type");

		std::string message;
		try
		{
			world.GetModule<OtherModule>();
		}
		catch (const std::logic_error& exception)
		{
			message = exception.what();
		}
		Check(message.find("OtherModule") != std::string::npos,
			std::format("GetModule of a type the world lacks throws and names the type, not \"{}\"", message));
	}

	void TestModuleLifetime()
	{
		ModuleCalls firstCalls;
		ModuleCalls secondCalls;
		Calls calls;
		bool foundInOnDestroy = false;
		size_t modulesLeft = 0;
		bool foundEarlierModule = false;
		{
			World world;
			auto firstModule = std::make_unique<ProbeModule>(firstCalls, "First");
			ProbeModule* const firstInstance = firstModule.get();
			world.AddModule(std::move(firstModule));
			auto secondModule = std::make_unique<ProbeModule>(secondCalls, "Second");
			secondModule->onDestroy = [&]
			{
				modulesLeft = world.GetModules().size();
				foundEarlierModule = &world.GetModule<ProbeModule>() == firstInstance;
			};
			world.AddModule(std::move(secondModule));

			Probe* const probe = AddProbe(world.AddLevel().CreateGameObject("A"), calls, "A");
			probe->onDestroy = [&] { foundInOnDestroy = &probe->GetGameObject().GetLevel().GetWorld().GetModule<ProbeModule>() == firstInstance; };
			world.Update(c_deltaSeconds);
			g_log.clear();
		}
		CheckLog({ "A.OnDestroy", "Second.~", "First.~" });
		Check(foundInOnDestroy, "OnDestroy of a component finds a module while the world is destroyed");
		Check(modulesLeft == 1, "a module leaves the world before its destructor runs");
		Check(foundEarlierModule, "the destructor of a module finds the modules added before it");
	}

	// ---------------------------------------------------------------------------------------------------------------- Save and load

	constexpr int c_firstTransformId = 100;	// Of the game objects that WithParents writes.

	std::vector<std::byte> Bytes(std::string_view text)
	{
		const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}

	// Level data written by hand, with these game objects, as JSON text.
	std::string LevelText(std::string_view gameObjects, std::string_view version = "1")
	{
		return std::format(R"({{"format": "CustomEngine.Level", "version": {}, "gameObjects": [{}]}})", version, gameObjects);
	}

	// A game object without properties, with these components given as JSON text.
	std::string GameObjectText(int id, std::string_view parent, int transformId, std::string_view components = "")
	{
		return std::format(R"({{"id": {}, "parent": {}, "properties": {{}}, "transform": {{"id": {}, "properties": {{}}}}, "components": [{}]}})",
			id, parent, transformId, components);
	}

	// Game objects with the ids 0, 1, ... and these parents, whose transforms have ids from c_firstTransformId, without
	// properties or components.
	std::string WithParents(std::initializer_list<std::string_view> parents)
	{
		std::string gameObjects;
		int id = 0;
		for (const std::string_view parent : parents)
		{
			gameObjects += (id == 0 ? "" : ", ") + GameObjectText(id, parent, c_firstTransformId + id);
			id++;
		}
		return LevelText(gameObjects);
	}

	// A game object with the id 0, whose transform has the id 1, with these components.
	std::string OneGameObject(std::string_view components)
	{
		return LevelText(GameObjectText(0, "null", 1, components));
	}

	// A game object with a component of this type, with the id 2, without properties.
	std::string OneComponent(std::string_view typeName)
	{
		return OneGameObject(std::format(R"({{"id": 2, "type": "{}", "properties": {{}}}})", typeName));
	}

	// A game object with an AllTypes component that has these properties, given as JSON members. Its objects are the game object
	// (id 0), its transform (1) and the component (2).
	std::string AllTypesWith(std::string_view properties)
	{
		return OneGameObject(std::format(R"({{"id": 2, "type": "Testing::AllTypes", "properties": {{"Testing::AllTypes": {{{}}}}}}})", properties));
	}

	void CheckLoadFails(std::string_view text, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		World world;
		world.AddLevel();
		std::string message;
		try
		{
			LevelFile::Load(world, std::as_bytes(std::span(text)));
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.find(reason) != std::string::npos,
			std::format("loading {} throws an error about \"{}\", not \"{}\"", expectation, reason, message), location);
		Check(world.GetLevels().size() == 1, std::format("loading {} leaves the world as it was", expectation), location);
	}

	void CheckSaveFails(const Level& level, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		std::string message;
		try
		{
			LevelFile::Save(level);
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.find(reason) != std::string::npos,
			std::format("saving {} throws an error about \"{}\", not \"{}\"", expectation, reason, message), location);
	}

	// Three generations created before their parents, an inactive game object and one without a name, components whose properties
	// all differ from their initial values, and pointers to every kind of object.
	void FillSample(Level& level)
	{
		GameObject* const leaf = level.CreateGameObject("Leaf");
		GameObject* const middle = level.CreateGameObject("Middle");
		GameObject* const root = level.CreateGameObject("Root \xED\x95\x9C");	// Ends with a Hangul syllable in UTF-8.
		GameObject* const unnamed = level.CreateGameObject("");
		leaf->transform.SetParent(&middle->transform);
		middle->transform.SetParent(&root->transform);
		middle->active = false;
		leaf->transform.position = { 1.5f, -2.25f, 1e-30f };
		leaf->transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 2.0f, 3.0f }, 0.7f);
		leaf->transform.scale = { 2.0f, 0.5f, -1.0f };
		root->transform.position = { -4.0f, 8.0f, 16.0f };

		AllTypes* const values = root->AddComponent<AllTypes>();
		values->flag = true;
		values->signedNumber = -123456;
		values->unsignedNumber = 4000000000u;
		values->scalar = -2.25f;
		values->uv = { 3.0f, 4.0f };
		values->position = { 5.0f, 6.0f, 7.0f };
		values->color = { 0.5f, 0.6f, 0.7f, 0.8f };
		values->rotation = { 0.5f, 0.5f, 0.5f, 0.5f };
		values->label = "a label longer than the small string buffer, with \"quotes\", a \\ and a\nline break";

		Child* const child = leaf->AddComponent<Child>();
		child->shared = 30;
		static_cast<Parent&>(*child).shared = 10;
		child->parentOnly = 20.0f;
		middle->AddComponent<Labeled>()->label = "middle";
		AllTypes* const second = unnamed->AddComponent<AllTypes>();

		values->gameObject = middle;
		values->transform = &leaf->transform;
		values->component = child;
		values->other = second;
		values->parent = child;
		second->other = values;
		second->component = second;
	}

	std::vector<std::byte> SampleData()
	{
		World world;
		Level& level = world.AddLevel();
		FillSample(level);
		return LevelFile::Save(level);
	}

	void TestSaveAndLoad()
	{
		World world;
		Level& level = world.AddLevel();
		FillSample(level);
		const std::vector<std::byte> data = LevelFile::Save(level);
		Level& loaded = LevelFile::Load(world, data);
		Check(world.GetLevels().size() == 2 && &loaded == world.GetLevels()[1].get() && &loaded.GetWorld() == &world,
			"Load adds a level to the world");

		const std::span<const std::unique_ptr<GameObject>> objects = loaded.GetGameObjects();
		Check(objects.size() == 4, "the loaded level has all game objects");
		if (objects.size() != 4)
		{
			return;
		}
		GameObject& leaf = *objects[0];
		GameObject& middle = *objects[1];
		GameObject& root = *objects[2];
		GameObject& unnamed = *objects[3];
		Check(leaf.name == "Leaf" && middle.name == "Middle" && root.name == "Root \xED\x95\x9C" && unnamed.name.empty(), "the names");
		Check(leaf.active && !middle.active && root.active && unnamed.active, "the active flags");
		Check(leaf.transform.GetParent() == &middle.transform && middle.transform.GetParent() == &root.transform &&
			root.transform.GetParent() == nullptr && unnamed.transform.GetParent() == nullptr, "the parents");
		Check(root.transform.GetChildren().size() == 1 && middle.transform.GetChildren().size() == 1, "the children");

		const Transform& original = level.GetGameObjects()[0]->transform;
		Check(leaf.transform.position.x == original.position.x && leaf.transform.position.y == original.position.y &&
			leaf.transform.position.z == original.position.z, "the position");
		Check(leaf.transform.rotation.x == original.rotation.x && leaf.transform.rotation.y == original.rotation.y &&
			leaf.transform.rotation.z == original.rotation.z && leaf.transform.rotation.w == original.rotation.w, "the rotation");
		Check(leaf.transform.scale.x == 2.0f && leaf.transform.scale.y == 0.5f && leaf.transform.scale.z == -1.0f, "the scale");
		Check(root.transform.position.x == -4.0f && root.transform.position.y == 8.0f && root.transform.position.z == 16.0f,
			"the position of another game object");

		const AllTypes* const values = root.GetComponent<AllTypes>();
		const Child* const child = leaf.GetComponent<Child>();
		const Labeled* const labeled = middle.GetComponent<Labeled>();
		const AllTypes* const second = unnamed.GetComponent<AllTypes>();
		Check(values != nullptr && child != nullptr && labeled != nullptr && second != nullptr, "the components and their types");
		if (values == nullptr || child == nullptr || labeled == nullptr || second == nullptr)
		{
			return;
		}
		Check(values->flag && values->signedNumber == -123456 && values->unsignedNumber == 4000000000u && values->scalar == -2.25f,
			"the bool and numbers");
		Check(values->uv.x == 3.0f && values->uv.y == 4.0f && values->position.x == 5.0f && values->position.y == 6.0f &&
			values->position.z == 7.0f, "the Vector2 and Vector3");
		Check(values->color.x == 0.5f && values->color.y == 0.6f && values->color.z == 0.7f && values->color.w == 0.8f &&
			values->rotation.x == 0.5f && values->rotation.w == 0.5f, "the Vector4 and Quaternion");
		Check(values->label == "a label longer than the small string buffer, with \"quotes\", a \\ and a\nline break" && labeled->label == "middle",
			"the strings");
		Check(child->shared == 30 && static_cast<const Parent&>(*child).shared == 10 && child->parentOnly == 20.0f,
			"a property and the one of the same name in the parent");
		Check(values->gameObject == &middle && values->transform == &leaf.transform && values->component == child &&
			values->other == second && values->parent == child, "pointers to a game object, a transform, components and a parent class");
		Check(second->other == values && second->component == second && second->gameObject == nullptr && second->parent == nullptr,
			"pointers back, to the component itself, and nullptr");

		Check(LevelFile::Save(loaded) == data, "saving the loaded level gives the same text");
	}

	// The reflected parts of a component with interfaces, and pointers to it through its parents.
	void TestSaveAndLoadInterfaces()
	{
		World world;
		Level& level = world.AddLevel();
		Interfaced* const first = level.CreateGameObject("First")->AddComponent<Interfaced>();
		GameObject* const secondObject = level.CreateGameObject("Second");
		Interfaced* const second = secondObject->AddComponent<Interfaced>();
		AllTypes* const pointing = secondObject->AddComponent<AllTypes>();
		first->label = "first";
		first->count = 7;
		first->shared = 11;
		first->parentOnly = 12.5f;
		first->other = second;
		second->label = "second";
		second->other = first;
		pointing->component = first;
		pointing->parent = first;
		const std::vector<std::byte> data = LevelFile::Save(level);

		World other;
		Level& loaded = LevelFile::Load(other, data);
		Check(loaded.GetGameObjects().size() == 2, "the loaded level has both game objects");
		if (loaded.GetGameObjects().size() != 2)
		{
			return;
		}
		Interfaced* const loadedFirst = loaded.GetGameObjects()[0]->GetComponent<Interfaced>();
		Interfaced* const loadedSecond = loaded.GetGameObjects()[1]->GetComponent<Interfaced>();
		const AllTypes* const loadedPointing = loaded.GetGameObjects()[1]->GetComponent<AllTypes>();
		Check(loadedFirst != nullptr && loadedSecond != nullptr && loadedPointing != nullptr, "the components with interfaces and their types");
		if (loadedFirst == nullptr || loadedSecond == nullptr || loadedPointing == nullptr)
		{
			return;
		}
		Check(loadedFirst->label == "first" && loadedFirst->count == 7 && loadedSecond->label == "second" && loadedSecond->count == 0,
			"the properties of a component with interfaces");
		Check(loadedFirst->shared == 11 && loadedFirst->parentOnly == 12.5f, "the properties of its reflected parent");
		Check(loadedFirst->other == loadedSecond && loadedSecond->other == loadedFirst, "pointers between components with interfaces");
		Check(loadedPointing->component == loadedFirst && loadedPointing->parent == loadedFirst,
			"pointers to a component with interfaces through its reflected parents");

		Scene::Component* const component = loaded.GetGameObjects()[0]->GetComponents()[0].get();
		const Testing::Named* const named = dynamic_cast<const Testing::Named*>(component);
		const Testing::Counted* const counted = dynamic_cast<const Testing::Counted*>(component);
		Check(named != nullptr && named->Name() == "first" && counted != nullptr && counted->Count() == 7,
			"dynamic_cast finds the interfaces of a loaded component");

		Check(LevelFile::Save(loaded) == data, "saving the loaded level with interfaces gives the same text");
	}

	void TestSavePointersToDestroyed()
	{
		World world;
		Level& level = world.AddLevel();
		GameObject* const kept = level.CreateGameObject("Kept");
		GameObject* const doomed = level.CreateGameObject("Doomed");
		GameObject* const doomedChild = level.CreateGameObject("Child of doomed");
		doomedChild->transform.SetParent(&doomed->transform);
		AllTypes* const pointing = kept->AddComponent<AllTypes>();
		AllTypes* const removed = kept->AddComponent<AllTypes>();
		AllTypes* const onDoomed = doomedChild->AddComponent<AllTypes>();
		onDoomed->other = pointing;
		pointing->gameObject = doomed;
		pointing->transform = &doomedChild->transform;
		pointing->component = removed;
		pointing->other = onDoomed;
		doomed->Destroy();
		removed->Destroy();

		World other;
		Level& loaded = LevelFile::Load(other, LevelFile::Save(level));
		Check(loaded.GetGameObjects().size() == 1 && loaded.GetGameObjects()[0]->name == "Kept",
			"destroyed game objects and their descendants are left out");
		AllTypes* const loadedPointing = loaded.GetGameObjects()[0]->GetComponent<AllTypes>();
		Check(loadedPointing != nullptr && loadedPointing->label == "initial", "the component that is kept");
		if (loadedPointing == nullptr)
		{
			return;
		}
		Check(loadedPointing->gameObject == nullptr && loadedPointing->transform == nullptr && loadedPointing->component == nullptr &&
			loadedPointing->other == nullptr, "pointers to destroyed objects are loaded as nullptr");

		GameObject& loadedKept = *loaded.GetGameObjects()[0];
		loadedPointing->Destroy();
		other.Update(c_deltaSeconds);
		Check(loadedKept.GetComponent<AllTypes>() == nullptr, "a destroyed component is left out");
	}

	void TestPropertyCompatibility()
	{
		const std::string text = LevelText(R"({"id": 0, "parent": null, "properties": {},
			"transform": {"id": 1, "properties": {"Scene::Transform": {"scale": [2, 3, 4]}}},
			"components": [
				{"id": 2, "type": "Testing::AllTypes", "properties": {
					"Testing::AllTypes": {"scalar": 9, "flag": 1, "removed": "gone"},
					"Testing::Removed": {"label": "from a removed class"},
					"Testing::Child": {"unsignedNumber": 99}}},
				{"id": 3, "type": "Testing::Child", "properties": {
					"Testing::Child": {"shared": 30, "parentOnly": -1},
					"Testing::Parent": {"shared": 10},
					"Scene::Component": {"shared": 99}}}]})");

		World world;
		Level& level = LevelFile::Load(world, Bytes(text));
		GameObject& gameObject = *level.GetGameObjects()[0];
		Check(gameObject.name.empty() && gameObject.active, "a game object without saved properties keeps the initial values");
		const Transform& transform = gameObject.transform;
		Check(transform.scale.x == 2.0f && transform.scale.y == 3.0f && transform.scale.z == 4.0f, "the saved property of the transform");
		Check(transform.position.x == 0.0f && transform.rotation.w == 1.0f, "the other properties of the transform keep the initial values");

		const AllTypes* const values = gameObject.GetComponent<AllTypes>();
		const Child* const child = gameObject.GetComponent<Child>();
		if (values == nullptr || child == nullptr)
		{
			Check(false, "the components load");
			return;
		}
		Check(values->scalar == 9.0f, "a property whose class and name match and whose value fits loads");
		Check(!values->flag, "a property whose value is of another kind is skipped");
		Check(values->label == "initial" && values->unsignedNumber == 7u && values->signedNumber == -5,
			"properties of other names and classes are skipped, and missing ones keep the initial values");
		Check(child->shared == 30 && static_cast<const Parent&>(*child).shared == 10,
			"properties of the same name in a class and its parent load into their own classes");
		Check(child->parentOnly == 2.0f, "a property saved with a class that does not declare it is skipped");

		// Each value cannot be one of the type of its property, which keeps its initial value: the level saves as one with an
		// AllTypes component that was just created.
		std::vector<std::byte> initial;
		{
			World created;
			Level& createdLevel = created.AddLevel();
			createdLevel.CreateGameObject("")->AddComponent<AllTypes>();
			initial = LevelFile::Save(createdLevel);
		}
		const std::string_view skipped[] =
		{
			R"("flag": 1)", R"("flag": "true")", R"("flag": null)",
			R"("signedNumber": 2147483648)", R"("signedNumber": -2147483649)", R"("signedNumber": 1.5)", R"("signedNumber": 1.0)",
			R"("signedNumber": 1e2)", R"("signedNumber": true)",
			R"("unsignedNumber": -1)", R"("unsignedNumber": 4294967296)", R"("unsignedNumber": "7")",
			R"("scalar": 1e39)", R"("scalar": [1])", R"("scalar": "1")",
			R"("uv": [1])", R"("uv": [1, 2, 3])", R"("position": [1, 2, "3"])", R"("position": {})", R"("color": [1, 2, 3])",
			R"("rotation": [1, 2, 3, 4, 5])", R"("rotation": [1, 2, 3, -1e39])",
			R"("label": 5)", R"("label": null)", R"("label": ["text"])",
			R"("other": "2")", R"("other": -1)", R"("other": 1.5)", R"("other": [2])", R"("other": false)",
		};
		for (const std::string_view property : skipped)
		{
			World other;
			Check(LevelFile::Save(LevelFile::Load(other, Bytes(AllTypesWith(property)))) == initial,
				std::format("the property {} is skipped", property));
		}

		World edges;
		const AllTypes* const loaded = LevelFile::Load(edges, Bytes(AllTypesWith(R"(
			"signedNumber": -2147483648, "unsignedNumber": 4294967295, "scalar": -0, "uv": [2, 1e-30],
			"position": [3.4028235e+38, -1.4e-45, 0.1], "other": 2)"))).GetGameObjects()[0]->GetComponent<AllTypes>();
		if (loaded == nullptr)
		{
			Check(false, "the component with the values at the edges loads");
			return;
		}
		Check(loaded->signedNumber == std::numeric_limits<int32_t>::min() && loaded->unsignedNumber == std::numeric_limits<uint32_t>::max(),
			"the ends of the integer types load");
		Check(loaded->scalar == 0.0f && std::signbit(loaded->scalar) && loaded->uv.x == 2.0f && loaded->uv.y == 1e-30f,
			"-0, an integer and an exponent load into floats");
		Check(loaded->position.x == std::numeric_limits<float>::max() && loaded->position.y == -std::numeric_limits<float>::denorm_min() &&
			loaded->position.z == 0.1f, "the largest float, a denormal and the nearest float to 0.1 load");
		Check(loaded->other == loaded, "a pointer to the component itself");
	}

	// A game object with an Arrays component that has these properties, given as JSON members.
	std::string ArraysWith(std::string_view properties)
	{
		return OneGameObject(std::format(R"({{"id": 2, "type": "Testing::Arrays", "properties": {{"Testing::Arrays": {{{}}}}}}})", properties));
	}

	// Arrays of each type save and load, as text and as binary JSON, also empty ones and one longer than 16 bits count.
	void TestSaveAndLoadArrays()
	{
		constexpr size_t c_longCount = 70000;
		World world;
		Arrays* const arrays = world.AddLevel().CreateGameObject("Arrays")->AddComponent<Arrays>();
		arrays->flags = { false, true, false };
		arrays->signedNumbers = { std::numeric_limits<int32_t>::min(), 0, std::numeric_limits<int32_t>::max() };
		arrays->unsignedNumbers = {};
		arrays->scalars = { -0.0f, 0.1f, std::numeric_limits<float>::max() };
		arrays->uvs = { { 3.0f, 4.0f }, { -1.0f, 1e-30f } };
		arrays->positions.clear();
		for (size_t i = 0; i < c_longCount; i++)
		{
			const float value = static_cast<float>(i);
			arrays->positions.push_back({ value, value * 0.5f, -value });
		}
		arrays->colors = {};
		arrays->rotations = { { 0.5f, 0.5f, 0.5f, 0.5f } };
		arrays->labels = { "", "\xED\x95\x9C", "a \"quoted\" one" };
		const std::vector<std::byte> data = LevelFile::Save(*world.GetLevels()[0]);

		const auto check = [&](const Arrays* loaded, std::string_view from)
		{
			if (loaded == nullptr)
			{
				Check(false, std::format("the arrays load from {}", from));
				return;
			}
			Check(loaded->flags == arrays->flags && loaded->signedNumbers == arrays->signedNumbers && loaded->unsignedNumbers.empty(),
				std::format("the bools and integers from {}, and an empty array", from));
			Check(loaded->scalars.size() == 3 && std::signbit(loaded->scalars[0]) && loaded->scalars[1] == 0.1f &&
				loaded->scalars[2] == std::numeric_limits<float>::max(), std::format("the floats from {}", from));
			Check(loaded->uvs.size() == 2 && loaded->uvs[1].x == -1.0f && loaded->uvs[1].y == 1e-30f && loaded->rotations.size() == 1 &&
				loaded->rotations[0].x == 0.5f && loaded->rotations[0].w == 0.5f && loaded->colors.empty(),
				std::format("the Vector2s, Quaternions and empty Vector4s from {}", from));
			bool same = loaded->positions.size() == c_longCount;
			for (size_t i = 0; same && i < c_longCount; i++)
			{
				const Math::Vector3& a = loaded->positions[i];
				const Math::Vector3& b = arrays->positions[i];
				same = a.x == b.x && a.y == b.y && a.z == b.z;
			}
			Check(same, std::format("the {} Vector3s from {}", c_longCount, from));
			Check(loaded->labels == arrays->labels, std::format("the strings from {}", from));
		};

		World text;
		Level& fromText = LevelFile::Load(text, data);
		check(fromText.GetGameObjects()[0]->GetComponent<Arrays>(), "text");
		Check(LevelFile::Save(fromText) == data, "saving the loaded arrays gives the same text");

		const std::string binary = Json::WriteBinary(Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()),
			"arrays"));
		World fromBinary;
		check(LevelFile::Load(fromBinary, Bytes(binary)).GetGameObjects()[0]->GetComponent<Arrays>(), "binary JSON");
		Check(LevelFile::Save(*fromBinary.GetLevels()[0]) == data, "saving the arrays loaded from binary JSON gives the same text");
	}

	// An array property whose value is not an array, or that has one element that its type cannot hold, keeps its initial value
	// as a whole, like a property of another type whose value does not fit.
	void TestArrayCompatibility()
	{
		std::vector<std::byte> initial;
		{
			World created;
			Level& createdLevel = created.AddLevel();
			createdLevel.CreateGameObject("")->AddComponent<Arrays>();
			initial = LevelFile::Save(createdLevel);
		}
		const std::string_view skipped[] =
		{
			R"("flags": true)", R"("flags": [true, 1])", R"("flags": null)", R"("flags": {})",
			R"("signedNumbers": [1, 2147483648])", R"("signedNumbers": [1.5])", R"("signedNumbers": -5)",
			R"("unsignedNumbers": [7, -1])", R"("unsignedNumbers": ["7"])",
			R"("scalars": 0.5)", R"("scalars": [0.5, 1e39])", R"("scalars": [[0.5]])",
			R"("uvs": [1, 2])", R"("uvs": [[1, 2], [1]])",
			R"("positions": [[1, 2, 3], [1, 2, "3"]])", R"("positions": [1, 2, 3])",
			R"("colors": [[0.1, 0.2, 0.3]])", R"("rotations": [[0, 0, 0, 1, 0]])",
			R"("labels": "initial")", R"("labels": ["initial", 5])", R"("labels": [null])",
		};
		for (const std::string_view property : skipped)
		{
			World other;
			Check(LevelFile::Save(LevelFile::Load(other, Bytes(ArraysWith(property)))) == initial,
				std::format("the array property {} is skipped", property));
		}

		World emptied;
		const Arrays* const loaded = LevelFile::Load(emptied, Bytes(ArraysWith(R"("positions": [], "labels": [], "scalars": [1, 2.5])")))
			.GetGameObjects()[0]->GetComponent<Arrays>();
		Check(loaded != nullptr && loaded->positions.empty() && loaded->labels.empty() && loaded->scalars == std::vector<float>{ 1.0f, 2.5f } &&
			loaded->flags == std::vector<bool>{ true }, "empty arrays replace the initial ones, and integers load into floats");
	}

	// The lines about what reading these classes, given as JSON members, into the component skips.
	template <typename T>
	std::vector<std::string> SkippedLines(T& component, std::string_view classes)
	{
		const Json::Value value = Json::Parse(std::format(R"({{"properties": {{{}}}}})", classes), "test");
		std::vector<Scene::Data::PendingPointer> pointers;
		std::vector<std::string> lines;
		Scene::Data::ReadProperties(Scene::Data::Node(value, "File.json", "components[1]"), "properties", &Reflection::TypeInfo::properties,
			Scene::Data::TargetOf(component), pointers, [&](std::string_view line) { lines.emplace_back(line); });
		return lines;
	}

	void CheckSkipped(const std::vector<std::string>& lines, const std::vector<std::string>& expected, std::string_view classes,
		const std::source_location& location = std::source_location::current())
	{
		std::string text;
		for (const std::string& line : lines)
		{
			text += "\n  " + line;
		}
		Check(lines == expected, std::format("reading {} reports {} lines, not:{}", classes, expected.size(), text), location);
	}

	// Reading properties reports each class, property and value that it skips, with its source, path and reason, and nothing else.
	void TestSkippedProperties()
	{
		{
			AllTypes values;
			constexpr std::string_view c_classes = R"("Testing::Removed": {"label": "a", "flag": true}, "Scene::Component": {"gone": 1},
				"Testing::AllTypes": {"signedNumber": 12, "sclar": 9, "flag": 1, "label": "read"})";
			CheckSkipped(SkippedLines(values, c_classes),
				{
					R"(File.json, components[1].properties["Testing::Removed"]: skipped, Testing::AllTypes has no class of this name, itself or a parent.)",
					R"(File.json, components[1].properties["Scene::Component"].gone: skipped, Scene::Component has no property of this name.)",
					R"(File.json, components[1].properties["Testing::AllTypes"].sclar: skipped, Testing::AllTypes has no property of this name.)",
					R"(File.json, components[1].properties["Testing::AllTypes"].flag: skipped, the value is not true or false.)",
				}, c_classes);
			Check(values.signedNumber == 12 && values.label == "read", "the values around the skipped ones are read");
			Check(!values.flag && values.scalar == 0.5f, "the skipped ones keep the initial values");
		}
		{
			Child child;
			constexpr std::string_view c_inherited = R"("Testing::Parent": {"shared": 10, "parentOnly": 4}, "Testing::Child": {"shared": 30},
				"Scene::Component": {"enabled": false})";
			CheckSkipped(SkippedLines(child, c_inherited), {}, c_inherited);
			Check(child.shared == 30 && static_cast<const Parent&>(child).shared == 10 && child.parentOnly == 4.0f && !child.enabled,
				"the properties under the names of the parents are read");
			constexpr std::string_view c_wrongClass = R"("Testing::Child": {"parentOnly": 5})";
			CheckSkipped(SkippedLines(child, c_wrongClass),
				{ R"(File.json, components[1].properties["Testing::Child"].parentOnly: skipped, Testing::Child has no property of this name.)" },
				c_wrongClass);
		}

		struct WrongValue
		{
			std::string_view name;
			std::string_view value;
			std::string_view kind;
		};
		const auto checkWrong = []<typename T>(std::string_view className, std::span<const WrongValue> wrongValues)
		{
			for (const WrongValue& wrong : wrongValues)
			{
				T component;
				const std::string classes = std::format(R"("{}": {{"{}": {}}})", className, wrong.name, wrong.value);
				CheckSkipped(SkippedLines(component, classes),
					{ std::format(R"(File.json, components[1].properties["{}"].{}: skipped, the value is not {}.)", className, wrong.name, wrong.kind) },
					classes);
			}
		};
		constexpr std::string_view c_int32 = "an integer from -2147483648 to 2147483647 without a fraction or an exponent";
		constexpr std::string_view c_uint32 = "an integer from 0 to 4294967295 without a fraction or an exponent";
		constexpr std::string_view c_pointer = "an id, an array of two ids or null";
		const WrongValue wrongValues[] =
		{
			{ "flag", "\"true\"", "true or false" },
			{ "signedNumber", "1.5", c_int32 },
			{ "signedNumber", "2147483648", c_int32 },
			{ "unsignedNumber", "-1", c_uint32 },
			{ "scalar", "\"1\"", "a number in the range of a float" },
			{ "uv", "[1]", "an array of 2 numbers" },
			{ "position", "[1, 2]", "an array of 3 numbers" },
			{ "position", "[1, 2, \"3\"]", "an array of 3 numbers" },
			{ "color", "[1, 2, 3]", "an array of 4 numbers" },
			{ "rotation", "[1, 2, 3, 4, 5]", "an array of 4 numbers" },
			{ "label", "5", "a string" },
			{ "other", "\"2\"", c_pointer },
			{ "other", "[2]", c_pointer },
		};
		checkWrong.operator()<AllTypes>("Testing::AllTypes", wrongValues);
		const WrongValue wrongArrays[] =
		{
			{ "flags", "true", "an array with every element true or false" },
			{ "signedNumbers", "[1, 1.5]", "an array with every element an integer from -2147483648 to 2147483647 without a fraction or an exponent" },
			{ "positions", "[[1, 2, 3], [1, 2]]", "an array with every element an array of 3 numbers" },
			{ "labels", "[\"a\", null]", "an array with every element a string" },
		};
		checkWrong.operator()<Arrays>("Testing::Arrays", wrongArrays);

		AllTypes values;
		constexpr std::string_view c_right = R"("Testing::AllTypes": {"flag": true, "signedNumber": -1, "unsignedNumber": 1, "scalar": 2,
			"uv": [1, 2], "position": [1, 2, 3], "color": [1, 2, 3, 4], "rotation": [0, 0, 0, 1], "label": "", "gameObject": null,
			"transform": 1, "other": [3, 4]})";
		CheckSkipped(SkippedLines(values, c_right), {}, c_right);
		Arrays arrays;
		constexpr std::string_view c_rightArrays = R"("Testing::Arrays": {"flags": [false], "signedNumbers": [], "unsignedNumbers": [1],
			"scalars": [1, 2.5], "uvs": [[1, 2]], "positions": [[1, 2, 3]], "colors": [[1, 2, 3, 4]], "rotations": [[0, 0, 0, 1]], "labels": ["a"]})";
		CheckSkipped(SkippedLines(arrays, c_rightArrays), {}, c_rightArrays);
	}

	// Written by hand: other indentation, the members in another order, ids that are not in order or numbered from 0.
	constexpr std::string_view c_handWritten = R"(
{"gameObjects":[
	{"components": [{"properties": {"Testing::Labeled": {"label": "child"}}, "type": "Testing::Labeled", "id": 18446744073709551615}],
	 "transform": {"properties": {"Scene::Transform": {"scale": [1, 1, 1], "position": [1, 2, 3]}}, "id": 30},
	 "properties": {"Scene::GameObject": {"name": "Child"}}, "parent": 10, "id": 20},
	{"id": 10, "parent": null, "transform": {"id": 11, "properties": {}}, "components": [
		{"type": "Testing::AllTypes", "id": 12, "properties": {"Testing::AllTypes": {
			"other": 12, "transform": 30, "gameObject": 20, "component": 18446744073709551615}}}],
	 "properties": {"Scene::GameObject": {"active": false, "name": "Parent"}}}
], "version": 1, "format": "CustomEngine.Level"}
)";

	// The same level without indentation, with a CR LF, and the members and the properties of each class in another order.
	constexpr std::string_view c_reordered =
		"{\"format\":\"CustomEngine.Level\",\"version\":1,\"gameObjects\":[{\"id\":20,\"parent\":10,\r\n\"properties\":{\"Scene::GameObject\":"
		"{\"name\":\"Child\"}},\"transform\":{\"id\":30,\"properties\":{\"Scene::Transform\":{\"position\":[1,2,3],\"scale\":[1,1,1]}}},"
		"\"components\":[{\"id\":18446744073709551615,\"type\":\"Testing::Labeled\",\"properties\":{\"Testing::Labeled\":{\"label\":\"child\"}}}]},"
		"{\"id\":10,\"parent\":null,\"properties\":{\"Scene::GameObject\":{\"name\":\"Parent\",\"active\":false}},\"transform\":{\"id\":11,"
		"\"properties\":{}},\"components\":[{\"id\":12,\"type\":\"Testing::AllTypes\",\"properties\":{\"Testing::AllTypes\":{\"component\":"
		"18446744073709551615,\"gameObject\":20,\"transform\":30,\"other\":12}}}]}]}";

	void TestHandWritten()
	{
		std::vector<std::byte> expected;
		{
			World world;
			Level& level = world.AddLevel();
			GameObject* const child = level.CreateGameObject("Child");
			GameObject* const parent = level.CreateGameObject("Parent");
			child->transform.SetParent(&parent->transform);
			child->transform.position = { 1.0f, 2.0f, 3.0f };
			Labeled* const labeled = child->AddComponent<Labeled>();
			labeled->label = "child";
			parent->active = false;
			AllTypes* const values = parent->AddComponent<AllTypes>();
			values->other = values;
			values->transform = &child->transform;
			values->gameObject = child;
			values->component = labeled;
			expected = LevelFile::Save(level);
		}

		World world;
		Level& loaded = LevelFile::Load(world, Bytes(c_handWritten));
		Check(loaded.GetGameObjects().size() == 2, "the hand-written level has both game objects");
		if (loaded.GetGameObjects().size() != 2)
		{
			return;
		}
		GameObject& child = *loaded.GetGameObjects()[0];
		GameObject& parent = *loaded.GetGameObjects()[1];
		const AllTypes* const values = parent.GetComponent<AllTypes>();
		const Labeled* const labeled = child.GetComponent<Labeled>();
		Check(child.name == "Child" && parent.name == "Parent" && !parent.active && child.transform.GetParent() == &parent.transform &&
			child.transform.position.y == 2.0f, "the game objects in the order of the data");
		Check(values != nullptr && labeled != nullptr && labeled->label == "child" && values->other == values &&
			values->transform == &child.transform && values->gameObject == &child && values->component == labeled, "the pointers by id");
		Check(LevelFile::Save(loaded) == expected, "the hand-written level saves as the same level made in code, numbered from 0");

		World other;
		Check(LevelFile::Save(LevelFile::Load(other, Bytes(c_reordered))) == expected,
			"the same level on one line, with CR LF and the properties in another order, loads the same");
	}

	void TestLoadErrors()
	{
		CheckLoadFails("", "JSON line 1, column 1", "no data");
		CheckLoadFails("level", "JSON line 1, column 1", "text that is not JSON");
		CheckLoadFails(R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [] 0})", "expected , or } instead of '0'",
			"a JSON error inside the level");
		CheckLoadFails(LevelText("") + " 0", "goes on after the value", "data after the level");
		CheckLoadFails(AllTypesWith(R"("flag": True)"), "expected a value instead of 'T'", "a bool that is not JSON");
		CheckLoadFails(AllTypesWith(R"("label": "no end)"), "string does not end", "a string that does not end");

		CheckLoadFails("[]", "the root: it is not an object", "an array instead of a level");
		CheckLoadFails(R"({"version": 1, "gameObjects": []})", "the root: \"format\" is missing", "no format");
		CheckLoadFails(R"({"format": "Other", "version": 1, "gameObjects": []})", "the format is not \"CustomEngine.Level\"", "another format");
		CheckLoadFails(R"({"format": 1, "version": 1, "gameObjects": []})", "\"format\" is not a string", "a format that is not a string");
		CheckLoadFails(LevelText("", "2"), "the version is 2 instead of 1", "another version");
		CheckLoadFails(LevelText("", "\"1\""), "the version is not 1", "a version that is a string");
		CheckLoadFails(LevelText("", "1.0"), "the version is not 1", "a version with a fraction");
		CheckLoadFails(R"({"format": "CustomEngine.Level", "gameObjects": []})", "\"version\" is missing", "no version");
		CheckLoadFails(R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": {}})", "\"gameObjects\" is not an array",
			"game objects that are not an array");
		CheckLoadFails(LevelText("1"), "gameObjects[0]: it is not an object", "a game object that is not an object");

		const std::string gameObject = WithParents({ "null" });
		const auto without = [&](std::string_view member)
		{
			std::string text = gameObject;
			return text.replace(text.find(member), member.size(), "");
		};
		CheckLoadFails(without(R"("id": 0, )"), "gameObjects[0]: \"id\" is missing", "a game object without an id");
		CheckLoadFails(without(R"("parent": null, )"), "gameObjects[0]: \"parent\" is missing", "a game object without a parent");
		CheckLoadFails(without(R"("properties": {}, )"), "gameObjects[0]: \"properties\" is missing", "a game object without properties");
		CheckLoadFails(without(R"(, "components": [])"), "gameObjects[0]: \"components\" is missing", "a game object without components");
		CheckLoadFails(without(R"("transform": {"id": 100, "properties": {}}, )"), "gameObjects[0]: \"transform\" is missing",
			"a game object without a transform");
		CheckLoadFails(without(R"("id": 100, )"), "gameObjects[0].transform: \"id\" is missing", "a transform without an id");
		CheckLoadFails(LevelText(R"({"id": "0", "parent": null})"), "gameObjects[0]: \"id\" is not an id", "an id that is a string");
		CheckLoadFails(LevelText(R"({"id": -1, "parent": null})"), "\"id\" is not an id", "a negative id");
		CheckLoadFails(LevelText(R"({"id": 1.5, "parent": null})"), "\"id\" is not an id", "an id with a fraction");
		CheckLoadFails(LevelText(R"({"id": 18446744073709551616, "parent": null})"), "\"id\" is not an id", "an id beyond 64 bits");
		CheckLoadFails(LevelText(R"({"id": 0, "parent": "1"})"), "\"parent\" is not an id", "a parent that is a string");
		CheckLoadFails(LevelText(R"({"id": 0, "parent": null, "properties": []})"), "gameObjects[0].properties: it is not an object",
			"properties that are not an object");
		CheckLoadFails(LevelText(R"({"id": 0, "parent": null, "properties": {"Scene::GameObject": "Name"}})"),
			"gameObjects[0].properties: \"Scene::GameObject\" is not an object", "the properties of a class that are not an object");
		CheckLoadFails(LevelText(R"({"id": 0, "parent": null, "properties": {}, "transform": 1})"), "gameObjects[0].transform: it is not an object",
			"a transform that is not an object");
		CheckLoadFails(OneGameObject("1"), "gameObjects[0].components[0]: it is not an object", "a component that is not an object");
		CheckLoadFails(OneGameObject(R"({"id": 2, "properties": {}})"), "gameObjects[0].components[0]: \"type\" is missing", "a component without a type");
		CheckLoadFails(OneGameObject(R"({"id": 2, "type": 5, "properties": {}})"), "\"type\" is not a string", "a type that is not a string");

		CheckLoadFails(OneComponent("Testing::Missing"), "gameObjects[0].components[0]: there is no type Testing::Missing", "a type that does not exist");
		CheckLoadFails(OneComponent("Testing::Probe"), "Testing::Probe has no public default constructor", "a type without a default constructor");
		CheckLoadFails(OneComponent("Scene::Transform"), "Scene::Transform has no public default constructor", "a transform as a component");
		CheckLoadFails(OneComponent("Scene::GameObject"), "Scene::GameObject is not a component", "a type that is not a component");

		CheckLoadFails(LevelText(GameObjectText(0, "null", 100) + ", " + GameObjectText(0, "null", 101)),
			"gameObjects[1]: the id 0 is the id of an object before it", "two game objects with the same id");
		CheckLoadFails(LevelText(GameObjectText(0, "null", 100) + ", " + GameObjectText(1, "null", 0)),
			"gameObjects[1].transform: the id 0 is the id of an object before it", "a transform with the id of a game object");
		CheckLoadFails(OneGameObject(R"({"id": 1, "type": "Testing::Labeled", "properties": {}})"),
			"gameObjects[0].components[0]: the id 1 is the id of an object before it", "a component with the id of its transform");

		CheckLoadFails(WithParents({ "null", "2" }), "gameObjects[1]: the parent is 2, which is not the id of a game object", "a parent that is no id");
		CheckLoadFails(WithParents({ "null", "100" }), "gameObjects[1]: the parent is 100, which is not the id of a game object",
			"a transform as the parent");
		CheckLoadFails(WithParents({ "0" }), "gameObjects[0]: the game object is its own ancestor", "a game object as its own parent");
		CheckLoadFails(WithParents({ "null", "2", "1" }), "own ancestor", "two game objects as each other's parent");
		CheckLoadFails(WithParents({ "1", "2", "0", "null" }), "own ancestor", "a cycle of three parents");

		CheckLoadFails(AllTypesWith(R"("other": 3)"), "gameObjects[0].components[0].properties[\"Testing::AllTypes\"].other: the pointer is 3, "
			"which is not an id in the level", "a pointer to an id that is not in the level");
		CheckLoadFails(AllTypesWith(R"("transform": 0)"), "the pointer is 0, the id of a Scene::GameObject, which is not a Scene::Transform",
			"a pointer to an object of another type");
		CheckLoadFails(AllTypesWith(R"("other": 1)"), "a Scene::Transform, which is not a Testing::AllTypes", "a pointer to a transform as a component");
	}

	void TestSaveErrors()
	{
		Calls calls;
		World world;
		Level& level = world.AddLevel();
		Level& otherLevel = world.AddLevel();
		AllTypes* const values = level.CreateGameObject("A")->AddComponent<AllTypes>();

		values->gameObject = otherLevel.CreateGameObject("Elsewhere");
		CheckSaveFails(level, "Testing::AllTypes::gameObject of the game object \"A\" points to something that is not in the level",
			"a pointer to a game object of another level");
		values->gameObject = nullptr;

		AllTypes loose;
		values->other = &loose;
		CheckSaveFails(level, "Testing::AllTypes::other", "a pointer to a component outside every level");
		values->other = nullptr;

		values->scalar = std::numeric_limits<float>::quiet_NaN();
		CheckSaveFails(level, "Testing::AllTypes::scalar of the game object \"A\" holds nan", "a float that is NaN");
		values->scalar = 0.0f;
		values->position.y = -std::numeric_limits<float>::infinity();
		CheckSaveFails(level, "Testing::AllTypes::position of the game object \"A\" holds -inf", "a vector with an infinity");
		values->position.y = 0.0f;
		values->label = "not \xFF UTF-8";
		CheckSaveFails(level, "not UTF-8", "a string that is not UTF-8");
		values->label.clear();

		AddProbe(level.CreateGameObject("B"), calls);
		CheckSaveFails(level, "Testing::Probe of the game object \"B\"", "a component without a default constructor");
	}

	void TestTruncatedData()
	{
		const std::vector<std::byte> data = SampleData();
		size_t wrong = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			World world;
			bool thrown = false;
			try
			{
				LevelFile::Load(world, std::span(data).first(size));
			}
			catch (const std::runtime_error&)
			{
				thrown = true;
			}
			if (!thrown || !world.GetLevels().empty())
			{
				wrong++;
			}
		}
		Check(wrong == 0, std::format("{} of the {} shortened data load or change the world", wrong, data.size()));
	}

	void TestCorruptedData()
	{
		constexpr int c_corruptions = 5000;
		constexpr int c_maxChangedBytes = 4;
		constexpr unsigned c_seed = 12345;

		const std::vector<std::byte> data = SampleData();
		std::mt19937 random(c_seed);
		std::uniform_int_distribution<size_t> position(0, data.size() - 1);
		std::uniform_int_distribution<int> byteValue(0, std::numeric_limits<uint8_t>::max());
		std::uniform_int_distribution<int> changedBytes(1, c_maxChangedBytes);
		int loaded = 0;
		int rejected = 0;
		int changedWorld = 0;
		std::string otherErrors;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			std::vector<std::byte> corrupted = data;
			for (int changed = changedBytes(random); changed > 0; changed--)
			{
				corrupted[position(random)] = static_cast<std::byte>(byteValue(random));
			}
			World world;
			try
			{
				LevelFile::Load(world, corrupted);
				loaded++;
			}
			catch (const std::runtime_error&)
			{
				rejected++;
				changedWorld += world.GetLevels().empty() ? 0 : 1;
			}
			catch (const std::exception& exception)
			{
				otherErrors += std::string(exception.what()) + "; ";
			}
		}
		Check(otherErrors.empty(), "corrupted data throws only std::runtime_error, not " + otherErrors);
		Check(changedWorld == 0, "corrupted data that throws leaves the world as it was");
		Check(loaded > 0 && rejected > 0 && loaded + rejected == c_corruptions,
			std::format("of {} corrupted data, {} load and {} are rejected", c_corruptions, loaded, rejected));
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("SceneTests-{}", _getpid()))
		{
			std::filesystem::create_directories(path);
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		const std::filesystem::path path;
	};

	void TestFile()
	{
		std::filesystem::path folderPath;
		{
			const TemporaryFolder folder;
			folderPath = folder.path;
			World world;
			Level& level = world.AddLevel();
			FillSample(level);
			LevelFile::SaveFile(level, folder.path / "level.json");
			const Level& loaded = LevelFile::LoadFile(world, folder.path / "level.json");
			Check(LevelFile::Save(loaded) == LevelFile::Save(level), "a level saved to a file loads the same");

			CheckThrows<std::runtime_error>([&] { LevelFile::LoadFile(world, folder.path / "missing.json"); }, "loading a missing file throws");

			constexpr std::string_view c_otherFormat = R"({"format": "Other", "version": 1, "gameObjects": []})";
			std::ofstream(folder.path / "other.json", std::ios::binary).write(c_otherFormat.data(), static_cast<std::streamsize>(c_otherFormat.size()));
			const std::u8string otherPath = (folder.path / "other.json").u8string();
			const std::string expected = std::format("Level file {}, the root: the format is not", std::string(otherPath.begin(), otherPath.end()));
			std::string message;
			try
			{
				LevelFile::LoadFile(world, folder.path / "other.json");
			}
			catch (const std::runtime_error& error)
			{
				message = error.what();
			}
			Check(message.starts_with(expected), std::format("an error in the data of a file names the file: \"{}\"", message));
			CheckLoadFails(c_otherFormat, "Level data, the root: the format is not", "data that is not from a file");
			CheckThrows<std::runtime_error>([&] { LevelFile::SaveFile(level, folder.path / "missing folder" / "level.json"); },
				"saving into a missing folder throws");
			Check(world.GetLevels().size() == 2, "failed file loads leave the world as it was");
		}
		Check(!std::filesystem::exists(folderPath), "the temporary folder is deleted");
	}

	void TestLoadedStartNextFrame()
	{
		std::vector<std::byte> data;
		{
			World world;
			world.AddLevel().CreateGameObject("A")->AddComponent<Labeled>()->label = "A";
			data = LevelFile::Save(*world.GetLevels()[0]);
		}

		World world;
		world.Update(c_deltaSeconds);
		LevelFile::Load(world, data);
		CheckLog({});
		world.Update(c_deltaSeconds);
		CheckLog({ "A.Start", "A.Update" });

		Calls calls;
		World during;
		bool loadedOnce = false;
		AddProbe(during.AddLevel().CreateGameObject("Loader"), calls)->onUpdate = [&]
		{
			if (!loadedOnce)
			{
				loadedOnce = true;
				LevelFile::Load(during, data);
			}
		};
		during.Update(c_deltaSeconds);
		CheckLog({});
		Check(during.GetLevels().size() == 2, "a level loaded during a frame is added");
		during.Update(c_deltaSeconds);
		CheckLog({ "A.Start", "A.Update" });
	}

	// ---------------------------------------------------------------------------------------------------------------- Prefabs

	constexpr std::string_view c_turret = "Prefabs/Turret.json";
	constexpr std::string_view c_testPrefab = "Prefabs/Test.json";

	// The ids that SavePrefab gives the objects of FillTurret, numbered in the order of the level: each game object, its transform,
	// then its components: the barrel is 0.
	constexpr int c_barrelTransformId = 1;
	constexpr int c_aimId = 2;
	constexpr int c_turretId = 3;
	constexpr int c_turretValuesId = 5;
	constexpr int c_muzzleId = 6;

	constexpr Math::Vector3 c_turretPosition = { 9.0f, 9.0f, 9.0f };
	constexpr Math::Vector3 c_barrelPosition = { 0.0f, 0.5f, 0.0f };

	bool Same(const Math::Vector3& a, const Math::Vector3& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z;
	}

	std::string Utf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	void WriteTestFile(const std::filesystem::path& path, std::span<const std::byte> data)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	void WriteTestFile(const std::filesystem::path& path, std::string_view text)
	{
		WriteTestFile(path, std::as_bytes(std::span(text)));
	}

	std::vector<std::byte> ReadTestFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		return Bytes(text);
	}

	// A turret with a barrel, created before it, and a muzzle at the end of the barrel. The aim of the barrel points to the turret,
	// to its own transform, to the values of the turret, to itself and to the child component of the muzzle.
	GameObject& FillTurret(Level& level)
	{
		GameObject* const barrel = level.CreateGameObject("Barrel");
		GameObject* const turret = level.CreateGameObject("Turret");
		GameObject* const muzzle = level.CreateGameObject("Muzzle");
		barrel->transform.SetParent(&turret->transform);
		muzzle->transform.SetParent(&barrel->transform);
		barrel->transform.position = c_barrelPosition;
		turret->transform.position = c_turretPosition;
		AllTypes* const aim = barrel->AddComponent<AllTypes>();
		AllTypes* const values = turret->AddComponent<AllTypes>();
		Child* const child = muzzle->AddComponent<Child>();
		aim->label = "aim";
		values->label = "turret";
		child->shared = 30;
		aim->gameObject = turret;
		aim->transform = &barrel->transform;
		aim->component = values;
		aim->other = aim;
		aim->parent = child;
		return *turret;
	}

	// Saves FillTurret as the prefab c_turret under the asset root.
	void SaveTurret(const std::filesystem::path& assetRoot)
	{
		World world;
		std::filesystem::create_directories((assetRoot / c_turret).parent_path());
		LevelFile::SavePrefabFile(FillTurret(world.AddLevel()), assetRoot / c_turret);
	}

	GameObject* FindChild(const GameObject& gameObject, std::string_view name)
	{
		for (Transform* const child : gameObject.transform.GetChildren())
		{
			if (child->GetGameObject().name == name)
			{
				return &child->GetGameObject();
			}
		}
		return nullptr;
	}

	// The game object of the level with the name, after `skipped` others of that name; nullptr if there is none.
	GameObject* FindNamed(const Level& level, std::string_view name, size_t skipped)
	{
		for (const std::unique_ptr<GameObject>& gameObject : level.GetGameObjects())
		{
			if (gameObject->name == name && skipped-- == 0)
			{
				return gameObject.get();
			}
		}
		return nullptr;
	}

	// The parts of a copy of FillTurret by its root, nullptr where they are missing.
	struct Turret
	{
		explicit Turret(GameObject* turret) :
			root(turret),
			barrel(turret != nullptr ? FindChild(*turret, "Barrel") : nullptr),
			muzzle(barrel != nullptr ? FindChild(*barrel, "Muzzle") : nullptr),
			values(turret != nullptr ? turret->GetComponent<AllTypes>() : nullptr),
			aim(barrel != nullptr ? barrel->GetComponent<AllTypes>() : nullptr),
			child(muzzle != nullptr ? muzzle->GetComponent<Child>() : nullptr)
		{
		}

		bool Complete() const { return root != nullptr && barrel != nullptr && muzzle != nullptr && values != nullptr && aim != nullptr && child != nullptr; }

		// The pointers of the aim go to the objects of this copy.
		bool PointsIntoItself() const
		{
			return aim->gameObject == root && aim->transform == &barrel->transform && aim->component == values && aim->other == aim &&
				aim->parent == child;
		}

		GameObject* root;
		GameObject* barrel;
		GameObject* muzzle;
		AllTypes* values;
		AllTypes* aim;
		Child* child;
	};

	std::string PrefabText(std::string_view gameObjects, std::string_view version = "1")
	{
		return std::format(R"({{"format": "CustomEngine.Prefab", "version": {}, "gameObjects": [{}]}})", version, gameObjects);
	}

	// An AllTypes component with the id 2 and these properties, given as JSON members.
	std::string AllTypesText(std::string_view properties)
	{
		return std::format(R"({{"id": 2, "type": "Testing::AllTypes", "properties": {{"Testing::AllTypes": {{{}}}}}}})", properties);
	}

	// A placement of the prefab with this id and parent, without properties.
	std::string PlacementText(int id, std::string_view parent, std::string_view prefab = c_turret)
	{
		return std::format(R"({{"id": {}, "prefab": "{}", "parent": {}, "properties": {{}}, "transform": {{"properties": {{}}}}}})", id, prefab,
			parent);
	}

	std::string PlacingLevelText(std::string_view gameObjects, std::string_view placements)
	{
		return std::format(R"({{"format": "CustomEngine.Level", "version": 1, "gameObjects": [{}], "prefabs": [{}]}})", gameObjects, placements);
	}

	void CheckInstantiateFails(const std::filesystem::path& assetRoot, std::string_view prefab, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		World world;
		Level& level = world.AddLevel();
		GameObject* const parent = level.CreateGameObject("Parent");
		std::string message;
		try
		{
			LevelFile::Instantiate(level, assetRoot, prefab, &parent->transform);
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.find(reason) != std::string::npos,
			std::format("instantiating {} throws an error about \"{}\", not \"{}\"", expectation, reason, message), location);
		Check(level.GetGameObjects().size() == 1 && parent->transform.GetChildren().empty(),
			std::format("instantiating {} leaves the level as it was", expectation), location);
	}

	// Writes the text as the prefab c_testPrefab and checks that instantiating it fails.
	void CheckPrefabFails(const std::filesystem::path& assetRoot, std::string_view text, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		WriteTestFile(assetRoot / c_testPrefab, text);
		CheckInstantiateFails(assetRoot, c_testPrefab, reason, expectation, location);
	}

	void CheckSavePrefabFails(const GameObject& root, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		std::string message;
		try
		{
			LevelFile::SavePrefab(root);
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.find(reason) != std::string::npos,
			std::format("saving {} as a prefab throws an error about \"{}\", not \"{}\"", expectation, reason, message), location);
	}

	void CheckPlacingLoadFails(const std::filesystem::path& assetRoot, std::string_view text, std::string_view reason,
		const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		World world;
		world.AddLevel();
		std::string message;
		try
		{
			LevelFile::Load(world, std::as_bytes(std::span(text)), assetRoot);
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.find(reason) != std::string::npos,
			std::format("loading {} throws an error about \"{}\", not \"{}\"", expectation, reason, message), location);
		Check(world.GetLevels().size() == 1, std::format("loading {} leaves the world as it was", expectation), location);
	}

	void TestInstantiate()
	{
		const TemporaryFolder folder;
		std::vector<std::byte> saved;
		{
			World world;
			saved = LevelFile::SavePrefab(FillTurret(world.AddLevel()));
		}
		SaveTurret(folder.path);
		Check(ReadTestFile(folder.path / c_turret) == saved, "SavePrefabFile writes what SavePrefab returns");

		World world;
		Level& level = world.AddLevel();
		GameObject* const holder = level.CreateGameObject("Holder");
		GameObject& first = LevelFile::Instantiate(level, folder.path, c_turret, nullptr);
		GameObject& second = LevelFile::Instantiate(level, folder.path, c_turret, &holder->transform);
		Check(level.GetGameObjects().size() == 7, "each copy adds the three game objects of the prefab to the level");
		Check(first.name == "Turret" && Same(first.transform.position, c_turretPosition) && first.transform.GetParent() == nullptr,
			"Instantiate returns the root with the transform of the prefab, under no parent");
		Check(second.transform.GetParent() == &holder->transform, "Instantiate puts the root under the parent");

		const Turret a(&first);
		const Turret b(&second);
		Check(a.Complete() && b.Complete(), "each copy has the game objects and the components of the prefab");
		if (!a.Complete() || !b.Complete())
		{
			return;
		}
		Check(Same(a.barrel->transform.position, c_barrelPosition) && a.aim->label == "aim" && a.values->label == "turret" && a.child->shared == 30,
			"the properties of the prefab");
		Check(a.barrel != b.barrel && a.aim != b.aim && a.child != b.child, "the copies are separate objects");
		Check(a.PointsIntoItself(), "the pointers of the first copy point into it");
		Check(b.PointsIntoItself(), "the pointers of the second copy point into it");
		a.values->label = "changed";
		a.barrel->transform.position.x = 5.0f;
		Check(b.values->label == "turret" && b.barrel->transform.position.x == 0.0f, "changing one copy leaves the other as it was");
	}

	void TestInstantiateStartsNextFrame()
	{
		const TemporaryFolder folder;
		WriteTestFile(folder.path / c_testPrefab,
			PrefabText(GameObjectText(0, "null", 1, R"({"id": 2, "type": "Testing::Labeled", "properties": {"Testing::Labeled": {"label": "P"}}})")));
		Calls calls;
		World world;
		Level& level = world.AddLevel();
		bool instantiated = false;
		AddProbe(level.CreateGameObject("Spawner"), calls)->onUpdate = [&]
		{
			if (!instantiated)
			{
				instantiated = true;
				LevelFile::Instantiate(level, folder.path, c_testPrefab, nullptr);
			}
		};
		world.Update(c_deltaSeconds);
		CheckLog({});
		Check(level.GetGameObjects().size() == 2, "a prefab instantiated during a frame is added to the level");
		world.Update(c_deltaSeconds);
		CheckLog({ "P.Start", "P.Update" });
	}

	void TestInstantiateErrors()
	{
		const TemporaryFolder folder;
		const std::filesystem::path& root = folder.path;
		CheckInstantiateFails(root, "Prefabs/Missing.json", "Cannot read the prefab file", "a prefab file that does not exist");
		CheckInstantiateFails(root, "/Prefabs/Test.json", "starts with '/'", "a path that is not relative to the asset root");
		CheckInstantiateFails(root, "Prefabs/../Test.json", "has the name \"..\"", "a path that leaves its folder");

		CheckPrefabFails(root, "", "JSON line 1, column 1", "an empty file");
		CheckPrefabFails(root, "[]", "the root: it is not an object", "an array instead of a prefab");
		CheckPrefabFails(root, LevelText(GameObjectText(0, "null", 1)), "the format is not \"CustomEngine.Prefab\"", "a level as a prefab");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1), "2"), "the version is 2 instead of 1", "another version");
		CheckPrefabFails(root, R"({"format": "CustomEngine.Prefab", "version": 1})", "the root: \"gameObjects\" is missing", "no game objects");
		CheckPrefabFails(root, PrefabText(""), "gameObjects: no game object is without a parent", "a prefab without game objects");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1) + ", " + GameObjectText(2, "null", 3)),
			"gameObjects[1]: the game object is a second one without a parent", "two roots");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1) + ", " + GameObjectText(2, "4", 3) + ", " + GameObjectText(4, "2", 5)),
			"own ancestor", "a cycle beside the root");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "7", 1)), "gameObjects[0]: the parent is 7, which is not the id of a game object in the prefab",
			"a parent that is not in the prefab");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "[0, 0]", 1)), "the parent is [0, 0], and 0 is not the id of a placement",
			"a parent in a placement");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1, AllTypesText(R"("other": 7)"))), "the pointer is 7, which is not an id in the prefab",
			"a pointer out of the prefab");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1, AllTypesText(R"("other": [0, 2])"))),
			"the pointer is [0, 2], and 0 is not the id of a placement", "a pointer into a placement");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1, AllTypesText(R"("transform": 0)"))),
			"the pointer is 0, the id of a Scene::GameObject, which is not a Scene::Transform", "a pointer to an object of another type");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1, R"({"id": 2, "type": "Testing::Missing", "properties": {}})")),
			"there is no type Testing::Missing", "a component type that does not exist");
		CheckPrefabFails(root, PrefabText(GameObjectText(0, "null", 1) + ", " + GameObjectText(0, "null", 2)), "the id 0 is the id of an object before it",
			"two game objects with the same id");

		WriteTestFile(root / c_testPrefab, PrefabText(GameObjectText(0, "null", 1) + ", " + GameObjectText(2, "null", 3)));
		std::string message;
		try
		{
			World world;
			LevelFile::Instantiate(world.AddLevel(), root, c_testPrefab, nullptr);
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.starts_with(std::format("Prefab file {}, gameObjects[1]: ", Utf8(root / c_testPrefab))),
			std::format("an error in a prefab names its file and the place in it: \"{}\"", message));

		SaveTurret(root);
		const std::vector<std::byte> data = ReadTestFile(root / c_turret);
		size_t wrong = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			WriteTestFile(root / c_testPrefab, std::span(data).first(size));
			World world;
			Level& level = world.AddLevel();
			bool thrown = false;
			try
			{
				LevelFile::Instantiate(level, root, c_testPrefab, nullptr);
			}
			catch (const std::runtime_error&)
			{
				thrown = true;
			}
			if (!thrown || !level.GetGameObjects().empty())
			{
				wrong++;
			}
		}
		Check(wrong == 0, std::format("{} of the {} shortened prefabs instantiate or change the level", wrong, data.size()));
	}

	void TestSavePrefabErrors()
	{
		const TemporaryFolder folder;
		SaveTurret(folder.path);
		World world;
		Level& level = world.AddLevel();
		Level& otherLevel = world.AddLevel();
		GameObject* const outside = level.CreateGameObject("Outside");
		GameObject* const root = level.CreateGameObject("Root");
		root->transform.SetParent(&outside->transform);
		AllTypes* const values = root->AddComponent<AllTypes>();

		values->gameObject = outside;
		CheckSavePrefabFails(*root, "Cannot save the prefab: the property Testing::AllTypes::gameObject of the game object \"Root\" points to "
			"something that is not in the prefab", "a pointer to the parent of the root");
		values->gameObject = nullptr;
		values->other = otherLevel.CreateGameObject("Elsewhere")->AddComponent<AllTypes>();
		CheckSavePrefabFails(*root, "Testing::AllTypes::other of the game object \"Root\" points to something that is not in the prefab",
			"a pointer to another level");
		values->other = nullptr;
		values->scalar = std::numeric_limits<float>::quiet_NaN();
		CheckSavePrefabFails(*root, "Cannot save the prefab: the property Testing::AllTypes::scalar of the game object \"Root\" holds nan",
			"a float that is NaN");
		values->scalar = 0.0f;

		Calls calls;
		GameObject* const probed = level.CreateGameObject("Probed");
		probed->transform.SetParent(&root->transform);
		Probe* const probe = AddProbe(probed, calls);
		CheckSavePrefabFails(*root, "Cannot save the prefab: the component Testing::Probe of the game object \"Probed\" has no public default constructor",
			"a component without a default constructor");
		probe->Destroy();

		GameObject& turret = LevelFile::Instantiate(level, folder.path, c_turret, &root->transform);
		CheckSavePrefabFails(*root, "belongs to an instance of the prefab Prefabs/Turret.json, and a prefab cannot hold prefab instances",
			"a prefab instance under the root");
		CheckSavePrefabFails(turret, "belongs to an instance of the prefab Prefabs/Turret.json", "a prefab instance as the root");
		turret.Destroy();
		Check(!LevelFile::SavePrefab(*root).empty(), "a destroyed prefab instance and a destroyed component are left out");

		CheckThrows<std::runtime_error>([&] { LevelFile::SavePrefabFile(*root, folder.path / "missing folder" / "prefab.json"); },
			"saving a prefab into a missing folder throws");
		outside->Destroy();
		CheckSavePrefabFails(*root, "Cannot save the prefab: the game object \"Root\" is destroyed", "a root with a destroyed parent");
	}

	void TestSavePrefabLeavesOutDestroyed()
	{
		const TemporaryFolder folder;
		{
			World world;
			GameObject& turret = FillTurret(world.AddLevel());
			const Turret parts(&turret);
			parts.muzzle->Destroy();
			parts.values->Destroy();
			LevelFile::SavePrefabFile(turret, folder.path / "Turret.json");
		}
		World world;
		Level& level = world.AddLevel();
		GameObject& copy = LevelFile::Instantiate(level, folder.path, "Turret.json", nullptr);
		const Turret parts(&copy);
		Check(level.GetGameObjects().size() == 2 && parts.barrel != nullptr && parts.muzzle == nullptr && parts.values == nullptr,
			"destroyed game objects and components are left out of a prefab");
		Check(parts.aim != nullptr && parts.aim->gameObject == &copy && parts.aim->component == nullptr && parts.aim->parent == nullptr,
			"pointers to destroyed objects are saved as null in a prefab");
	}

	void TestSaveAndLoadPlacements()
	{
		const TemporaryFolder folder;
		SaveTurret(folder.path);
		const Math::Quaternion turn = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 0.5f);

		World world;
		Level& level = world.AddLevel();
		GameObject* const base = level.CreateGameObject("Base");
		GameObject& left = LevelFile::Instantiate(level, folder.path, c_turret, &base->transform);
		left.name = "Left";
		left.active = false;
		left.transform.position = { 1.0f, 2.0f, 3.0f };
		left.transform.rotation = turn;
		left.transform.scale = { 2.0f, 2.0f, 2.0f };
		GameObject& right = LevelFile::Instantiate(level, folder.path, c_turret, nullptr);
		right.name = "Right";
		const Turret l(&left);
		const Turret r(&right);
		if (!l.Complete() || !r.Complete())
		{
			Check(false, "the turrets are complete");
			return;
		}
		// The second turret on the muzzle of the first, and a game object of the level on the barrel of the first that points into both.
		right.transform.SetParent(&l.muzzle->transform);
		GameObject* const sight = level.CreateGameObject("Sight");
		sight->transform.SetParent(&l.barrel->transform);
		AllTypes* const pointing = sight->AddComponent<AllTypes>();
		pointing->gameObject = r.muzzle;
		pointing->transform = &left.transform;
		pointing->component = r.aim;
		pointing->other = l.values;
		pointing->parent = l.child;

		const std::vector<std::byte> data = LevelFile::Save(level);
		const Json::Value file = Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), "the saved level");
		const Json::Value* const gameObjects = file.Find("gameObjects");
		const Json::Value* const prefabs = file.Find("prefabs");
		Check(gameObjects != nullptr && gameObjects->AsArray() != nullptr && gameObjects->AsArray()->size() == 2 && prefabs != nullptr &&
			prefabs->AsArray() != nullptr && prefabs->AsArray()->size() == 2, "the level saves its two game objects and two placements, not the instances");

		World other;
		Level& loaded = LevelFile::Load(other, data, folder.path);
		const std::span<const std::unique_ptr<GameObject>> objects = loaded.GetGameObjects();
		Check(objects.size() == 8, "the loaded level has its game objects and those of both instances");
		if (objects.size() != 8)
		{
			return;
		}
		GameObject& loadedBase = *objects[0];
		GameObject& loadedSight = *objects[1];
		GameObject* const loadedLeft = FindChild(loadedBase, "Left");
		const Turret ll(loadedLeft);
		const Turret lr(ll.muzzle != nullptr ? FindChild(*ll.muzzle, "Right") : nullptr);
		if (!ll.Complete() || !lr.Complete())
		{
			Check(false, "the loaded turrets are complete, and the second is on the muzzle of the first");
			return;
		}
		Check(loadedBase.name == "Base" && loadedSight.name == "Sight", "the game objects of the level come first");
		Check(!loadedLeft->active && lr.root->active, "the active flags of the placements");
		Check(Same(loadedLeft->transform.position, { 1.0f, 2.0f, 3.0f }) && loadedLeft->transform.rotation.y == turn.y &&
			loadedLeft->transform.rotation.w == turn.w && Same(loadedLeft->transform.scale, { 2.0f, 2.0f, 2.0f }) &&
			Same(lr.root->transform.position, c_turretPosition), "the transforms of the roots of the placements");
		Check(ll.PointsIntoItself() && lr.PointsIntoItself(), "the pointers in each instance point into it");
		Check(loadedSight.transform.GetParent() == &ll.barrel->transform, "a game object of the level on a game object of an instance");
		const AllTypes* const loadedPointing = loadedSight.GetComponent<AllTypes>();
		Check(loadedPointing != nullptr && loadedPointing->gameObject == lr.muzzle && loadedPointing->transform == &loadedLeft->transform &&
			loadedPointing->component == lr.aim && loadedPointing->other == ll.values && loadedPointing->parent == ll.child,
			"pointers into instances, to game objects, transforms, components and through a parent class");
		Check(LevelFile::Save(loaded) == data, "saving the loaded level gives the same text");

		size_t wrong = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			World shortened;
			bool thrown = false;
			try
			{
				LevelFile::Load(shortened, std::span(data).first(size), folder.path);
			}
			catch (const std::runtime_error&)
			{
				thrown = true;
			}
			if (!thrown || !shortened.GetLevels().empty())
			{
				wrong++;
			}
		}
		Check(wrong == 0, std::format("{} of the {} shortened levels with placements load or change the world", wrong, data.size()));
	}

	void TestPlacementsFollowPrefab()
	{
		const TemporaryFolder folder;
		SaveTurret(folder.path);
		std::vector<std::byte> data;
		{
			World world;
			Level& level = world.AddLevel();
			LevelFile::Instantiate(level, folder.path, c_turret, nullptr).transform.position = { 1.0f, 2.0f, 3.0f };
			data = LevelFile::Save(level);
		}

		// The prefab changes: the barrel moves, the aim is labeled anew, and the muzzle gets a second component after its last object.
		{
			World world;
			GameObject& turret = FillTurret(world.AddLevel());
			const Turret parts(&turret);
			parts.barrel->transform.position = { 0.0f, 2.0f, 0.0f };
			parts.aim->label = "edited";
			parts.muzzle->AddComponent<AllTypes>()->label = "added";
			LevelFile::SavePrefabFile(turret, folder.path / c_turret);
		}

		World world;
		Level& loaded = LevelFile::Load(world, data, folder.path);
		const Turret parts(FindNamed(loaded, "Turret", 0));
		const AllTypes* const added = parts.muzzle != nullptr ? parts.muzzle->GetComponent<AllTypes>() : nullptr;
		Check(parts.Complete() && parts.barrel->transform.position.y == 2.0f && parts.aim->label == "edited" && added != nullptr &&
			added->label == "added", "loading the level again gives the prefab as it is now");
		Check(Same(parts.root->transform.position, { 1.0f, 2.0f, 3.0f }), "the placement keeps its transform");
		const Turret copy(&LevelFile::Instantiate(loaded, folder.path, c_turret, nullptr));
		Check(copy.Complete() && copy.aim->label == "edited", "Instantiate reads the prefab as it is now");
	}

	void TestPlacementRuntimeChanges()
	{
		const TemporaryFolder folder;
		SaveTurret(folder.path);
		World world;
		Level& level = world.AddLevel();
		const Turret changed(&LevelFile::Instantiate(level, folder.path, c_turret, nullptr));
		const Turret broken(&LevelFile::Instantiate(level, folder.path, c_turret, nullptr));
		const Turret removed(&LevelFile::Instantiate(level, folder.path, c_turret, nullptr));
		if (!changed.Complete() || !broken.Complete() || !removed.Complete())
		{
			Check(false, "the turrets are complete");
			return;
		}
		changed.barrel->name = "Renamed";
		changed.barrel->transform.position = { 7.0f, 7.0f, 7.0f };
		changed.aim->label = "changed";
		changed.child->Destroy();
		AllTypes* const added = changed.barrel->AddComponent<AllTypes>();
		broken.barrel->Destroy();
		removed.root->Destroy();

		// A game object of the level on the muzzle of the changed turret, pointing to what is kept, added and destroyed.
		GameObject* const spawned = level.CreateGameObject("Spawned");
		spawned->transform.SetParent(&changed.muzzle->transform);
		AllTypes* const pointing = spawned->AddComponent<AllTypes>();
		pointing->transform = &changed.muzzle->transform;
		pointing->component = added;
		pointing->parent = changed.child;
		pointing->gameObject = broken.barrel;
		pointing->other = removed.values;

		World other;
		Level& loaded = LevelFile::Load(other, LevelFile::Save(level), folder.path);
		Check(loaded.GetGameObjects().size() == 7, "the level saves the game object that it added and the instances whose roots are not destroyed");
		if (loaded.GetGameObjects().size() != 7)
		{
			return;
		}
		GameObject& loadedSpawned = *loaded.GetGameObjects()[0];
		const Turret c(FindNamed(loaded, "Turret", 0));
		const Turret b(FindNamed(loaded, "Turret", 1));
		if (!c.Complete() || !b.Complete())
		{
			Check(false, "the loaded turrets are complete");
			return;
		}
		Check(c.barrel->name == "Barrel" && Same(c.barrel->transform.position, c_barrelPosition) && c.aim->label == "aim",
			"changed properties of an instance are not saved");
		Check(c.barrel->GetComponents().size() == 1, "a component added to an instance is not saved");
		Check(b.barrel != nullptr && c.child != nullptr, "destroyed game objects and components of an instance come back from the prefab");
		Check(loadedSpawned.name == "Spawned" && loadedSpawned.transform.GetParent() == &c.muzzle->transform,
			"a game object added under an instance is saved in the level with its parent in the instance");
		const AllTypes* const loadedPointing = loadedSpawned.GetComponent<AllTypes>();
		Check(loadedPointing != nullptr && loadedPointing->transform == &c.muzzle->transform, "a pointer into an instance");
		Check(loadedPointing != nullptr && loadedPointing->component == nullptr && loadedPointing->parent == nullptr &&
			loadedPointing->gameObject == nullptr && loadedPointing->other == nullptr,
			"pointers to a component added to an instance, to destroyed objects of instances and into a destroyed instance are null");
	}

	void TestPlacementLoadErrors()
	{
		const TemporaryFolder folder;
		const std::filesystem::path& root = folder.path;
		SaveTurret(root);

		const std::string placing = PlacingLevelText(GameObjectText(0, "null", 1), PlacementText(5, "0"));
		{
			World world;
			const Turret parts(FindNamed(LevelFile::Load(world, Bytes(placing), root), "Turret", 0));
			Check(parts.Complete() && parts.root->transform.GetParent() == &world.GetLevels()[0]->GetGameObjects()[0]->transform &&
				Same(parts.root->transform.position, c_turretPosition), "a hand-written placement without properties keeps those of the prefab");
		}
		CheckLoadFails(placing, "Level data, prefabs: the level places prefabs, which loading needs an asset root for",
			"a level that places prefabs without an asset root");
		{
			World world;
			Check(LevelFile::Load(world, Bytes(PlacingLevelText("", ""))).GetGameObjects().empty(),
				"a level without placements loads without an asset root");
		}
		{
			std::string message;
			World world;
			WriteTestFile(root / "level.json", placing);
			try
			{
				LevelFile::LoadFile(world, root / "level.json");
			}
			catch (const std::runtime_error& error)
			{
				message = error.what();
			}
			Check(message.find("prefabs: the level places prefabs") != std::string::npos && world.GetLevels().empty(),
				"a level file that places prefabs needs an asset root");
			Check(LevelFile::LoadFile(world, root / "level.json", root).GetGameObjects().size() == 4, "a level file loads with an asset root");
		}

		const auto aimOf = [](std::string_view pointer) { return GameObjectText(0, "null", 1, AllTypesText(pointer)); };
		const std::string pointingTurret = std::format(R"("other": [5, {}], "component": [5, {}], "gameObject": [5, {}], "transform": [5, {}])",
			c_aimId, c_turretValuesId, c_muzzleId, c_barrelTransformId);
		{
			World world;
			Level& loaded = LevelFile::Load(world, Bytes(PlacingLevelText(aimOf(pointingTurret), PlacementText(5, "null"))), root);
			const AllTypes* const values = loaded.GetGameObjects()[0]->GetComponent<AllTypes>();
			const Turret parts(FindNamed(loaded, "Turret", 0));
			Check(values != nullptr && parts.Complete() && values->other == parts.aim && values->component == parts.values &&
				values->gameObject == parts.muzzle && values->transform == &parts.barrel->transform, "hand-written pointers by the ids in the prefab");
		}

		CheckPlacingLoadFails(root, R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [], "prefabs": {}})", "the root: \"prefabs\" is not an array",
			"placements that are not an array");
		CheckPlacingLoadFails(root, PlacingLevelText("", "1"), "prefabs[0]: it is not an object", "a placement that is not an object");
		const std::string placement = PlacementText(5, "null");
		const auto without = [&](std::string_view member)
		{
			std::string text = placement;
			return PlacingLevelText("", text.replace(text.find(member), member.size(), ""));
		};
		CheckPlacingLoadFails(root, without(R"("id": 5, )"), "prefabs[0]: \"id\" is missing", "a placement without an id");
		CheckPlacingLoadFails(root, without(R"("prefab": "Prefabs/Turret.json", )"), "prefabs[0]: \"prefab\" is missing", "a placement without a prefab");
		CheckPlacingLoadFails(root, without(R"("parent": null, )"), "prefabs[0]: \"parent\" is missing", "a placement without a parent");
		CheckPlacingLoadFails(root, without(R"("properties": {}, )"), "prefabs[0]: \"properties\" is missing", "a placement without properties");
		CheckPlacingLoadFails(root, without(R"(, "transform": {"properties": {}})"), "prefabs[0]: \"transform\" is missing",
			"a placement without a transform");
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, "\"0\"")), "prefabs[0]: \"parent\" is not an id", "a parent that is a string");
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, "[1, 2, 3]")), "prefabs[0]: \"parent\" is not an id",
			"a parent of three ids");
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, "null", "/Prefabs/Turret.json")),
			"prefabs[0]: the prefab path \"/Prefabs/Turret.json\" starts with '/'", "a prefab path that is not an asset path");
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, "null", "Prefabs/Missing.json")),
			std::format("Level data, prefabs[0]: cannot read the prefab file {}", Utf8(root / "Prefabs/Missing.json")), "a prefab file that does not exist");
		WriteTestFile(root / c_testPrefab, PrefabText(GameObjectText(0, "null", 1) + ", " + GameObjectText(2, "null", 3)));
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, "null", c_testPrefab)),
			std::format("Prefab file {}, gameObjects[1]: the game object is a second one", Utf8(root / c_testPrefab)), "a placed prefab with two roots");

		CheckPlacingLoadFails(root, PlacingLevelText(GameObjectText(5, "null", 1), PlacementText(5, "null")),
			"prefabs[0]: the id 5 is the id of an object or a placement before it", "a placement with the id of a game object");
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, "null") + ", " + PlacementText(5, "null")),
			"prefabs[1]: the id 5 is the id of an object or a placement before it", "two placements with the same id");

		CheckPlacingLoadFails(root, PlacingLevelText(aimOf(R"("other": [9, 2])"), placement),
			"gameObjects[0].components[0].properties[\"Testing::AllTypes\"].other: the pointer is [9, 2], and 9 is not the id of a placement",
			"a pointer into a placement that does not exist");
		CheckPlacingLoadFails(root, PlacingLevelText(aimOf(R"("other": [5, 99])"), placement),
			"the pointer is [5, 99], and 99 is not an id in the prefab Prefabs/Turret.json", "a pointer to an id that the prefab lacks");
		CheckPlacingLoadFails(root, PlacingLevelText(aimOf(std::format(R"("transform": [5, {}])", c_turretId)), placement),
			std::format("the pointer is [5, {}], the id of a Scene::GameObject, which is not a Scene::Transform", c_turretId),
			"a pointer into a placement to an object of another type");
		CheckPlacingLoadFails(root, PlacingLevelText(aimOf(R"("gameObject": 5)"), placement),
			"the pointer is 5, the id of a placement and not of an object", "a pointer to a placement");
		CheckPlacingLoadFails(root, PlacingLevelText(GameObjectText(0, std::format("[5, {}]", c_barrelTransformId), 1), placement),
			std::format("gameObjects[0]: the parent is [5, {}], and {} is not the id of a game object in the prefab Prefabs/Turret.json",
				c_barrelTransformId, c_barrelTransformId), "a parent in a placement that is not a game object");
		CheckPlacingLoadFails(root, PlacingLevelText(GameObjectText(0, "[9, 0]", 1), placement),
			"gameObjects[0]: the parent is [9, 0], and 9 is not the id of a placement", "a parent in a placement that does not exist");
		CheckPlacingLoadFails(root, PlacingLevelText(GameObjectText(0, "5", 1), placement),
			"gameObjects[0]: the parent is 5, the id of a placement and not of an object", "a placement as a parent");
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, std::format("[5, {}]", c_muzzleId))),
			"prefabs[0]: the game object is its own ancestor", "a placement on a game object of its own instance");
		CheckPlacingLoadFails(root, PlacingLevelText("", PlacementText(5, std::format("[6, {}]", c_muzzleId)) + ", " +
			PlacementText(6, std::format("[5, {}]", c_muzzleId))), "own ancestor", "two placements on each other");
	}

	void TestPrefabModule()
	{
		const TemporaryFolder folder;
		SaveTurret(folder.path);
		World world;
		world.AddModule(Scene::CreatePrefabModule(folder.path));
		Level& level = world.AddLevel();
		GameObject* const holder = level.CreateGameObject("Holder");
		Scene::PrefabModule& prefabs = world.GetModule<Scene::PrefabModule>();
		const Turret copy(&prefabs.Instantiate(level, c_turret, &holder->transform));
		Check(copy.Complete() && copy.PointsIntoItself() && copy.root->transform.GetParent() == &holder->transform &&
			Same(copy.root->transform.position, c_turretPosition), "the prefab module copies a prefab below its asset root under the parent");

		std::string message;
		try
		{
			prefabs.Instantiate(level, "/Prefabs/Turret.json", nullptr);
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.find("starts with '/'") != std::string::npos && level.GetGameObjects().size() == 4,
			std::format("the prefab module throws for a path that is not an asset path and leaves the level as it was: \"{}\"", message));
	}

	// A component that copies prefabs through the module keeps its default constructor, so a level that holds it saves and loads.
	void TestSaveSpawner()
	{
		const TemporaryFolder folder;
		SaveTurret(folder.path);
		std::vector<std::byte> data;
		{
			World world;
			Level& level = world.AddLevel();
			level.CreateGameObject("Spawner")->AddComponent<Testing::Spawner>()->prefab = c_turret;
			data = LevelFile::Save(level);
		}
		World world;
		world.AddModule(Scene::CreatePrefabModule(folder.path));
		Level& loaded = LevelFile::Load(world, data);
		const Testing::Spawner* const spawner = loaded.GetGameObjects().size() == 1 ? loaded.GetGameObjects()[0]->GetComponent<Testing::Spawner>() : nullptr;
		Check(spawner != nullptr && spawner->prefab == c_turret, "a level with a component that copies prefabs saves and loads");
		world.Update(c_deltaSeconds);
		const Turret copy(spawner != nullptr ? FindChild(spawner->GetGameObject(), "Turret") : nullptr);
		Check(loaded.GetGameObjects().size() == 4 && copy.Complete() && copy.PointsIntoItself(),
			"the loaded component copies its prefab through the prefab module at Start");
	}

	// ---------------------------------------------------------------------------------------------------------------- Invalid input

	void CheckVector(const std::string& name, const Math::Vector3& actual, const Math::Vector3& expected,
		const std::source_location& location = std::source_location::current())
	{
		constexpr double c_tolerance = 1e-6;
		CheckNear(name + " x", actual.x, expected.x, c_tolerance, location);
		CheckNear(name + " y", actual.y, expected.y, c_tolerance, location);
		CheckNear(name + " z", actual.z, expected.z, c_tolerance, location);
	}

	constexpr Scene::LightLimits c_defaultLimits;

	void CheckCollectFails(const World& world, const Scene::LightLimits& limits, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		Scene::Lights lights;
		std::string message;
		try
		{
			Scene::CollectLights(world, limits, lights);
		}
		catch (const std::runtime_error& error)
		{
			message = error.what();
		}
		Check(message.find(reason) != std::string::npos,
			std::format("collecting {} throws an error about \"{}\", not \"{}\"", expectation, reason, message), location);
	}

	void TestCollectLights()
	{
		constexpr float c_quarterTurn = std::numbers::pi_v<float> / 2.0f;
		World world;
		Level& level = world.AddLevel();

		GameObject* const sun = level.CreateGameObject("Sun");
		sun->transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, -c_quarterTurn);
		Scene::DirectionalLightComponent* const directional = sun->AddComponent<Scene::DirectionalLightComponent>();
		directional->color = { 1.0f, 0.5f, 0.25f };
		directional->intensity = 3.0f;

		GameObject* const holder = level.CreateGameObject("Holder");
		holder->transform.position = { 1.0f, 2.0f, 3.0f };
		holder->transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, c_quarterTurn);
		holder->transform.scale = { 2.0f, 2.0f, 2.0f };
		GameObject* const bulb = level.CreateGameObject("Bulb");
		bulb->transform.SetParent(&holder->transform);
		bulb->transform.position = { 0.0f, 0.0f, -1.0f };
		Scene::PointLightComponent* const point = bulb->AddComponent<Scene::PointLightComponent>();
		point->range = 4.0f;
		Scene::SpotLightComponent* const spot = bulb->AddComponent<Scene::SpotLightComponent>();
		spot->innerConeAngle = 0.25f;
		spot->outerConeAngle = 0.5f;

		GameObject* const off = level.CreateGameObject("Off");
		off->active = false;
		off->AddComponent<Scene::PointLightComponent>();
		GameObject* const underOff = level.CreateGameObject("Under off");
		underOff->transform.SetParent(&off->transform);
		underOff->AddComponent<Scene::SpotLightComponent>();

		Scene::Lights lights;
		Scene::CollectLights(world, c_defaultLimits, lights);
		Scene::CollectLights(world, c_defaultLimits, lights);
		Check(lights.directionalCount == 1 && lights.pointCount == 1 && lights.spotCount == 1,
			"one light of each kind from the active game objects, also when collected again");
		CheckVector("the directional light turned a quarter around -x", lights.directional[0].direction, { 0.0f, -1.0f, 0.0f });
		Check(lights.directional[0].color.y == 0.5f && lights.directional[0].intensity == 3.0f, "the directional light keeps its color and intensity");
		// The holder turns -z of the bulb to -x and scales it to 2 units before moving it.
		CheckVector("the point light moved with its parent", lights.point[0].position, { -1.0f, 2.0f, 3.0f });
		Check(lights.point[0].range == 4.0f, "the point light keeps its range, not scaled with its parent");
		CheckVector("the spot light moved with its parent", lights.spot[0].position, { -1.0f, 2.0f, 3.0f });
		CheckVector("the spot light turned with its parent, at unit length", lights.spot[0].direction, { -1.0f, 0.0f, 0.0f });
		Check(lights.spot[0].innerConeAngle == 0.25f && lights.spot[0].outerConeAngle == 0.5f && lights.spot[0].range == 10.0f,
			"the spot light keeps its angles and range");

		World empty;
		empty.AddLevel();
		Scene::CollectLights(empty, c_defaultLimits, lights);
		Check(lights.directionalCount == 0 && lights.pointCount == 0 && lights.spotCount == 0, "a world without lights has none");
	}

	template <typename TLight>
	void CheckLightLimit(const Scene::LightLimits& limits, uint32_t limit, std::string_view name)
	{
		World world;
		Level& level = world.AddLevel();
		for (uint32_t i = 0; i < limit; i++)
		{
			level.CreateGameObject(std::format("Light {}", i))->AddComponent<TLight>();
		}
		Scene::Lights lights;
		Scene::CollectLights(world, limits, lights);
		Check(lights.directionalCount + lights.pointCount + lights.spotCount == limit, std::format("{} lights at their limit of {}", name, limit));
		level.CreateGameObject("Extra")->AddComponent<TLight>();
		CheckCollectFails(world, limits, std::format("\"Extra\": the world has more than the limit of {} such lights.", limit),
			std::format("{} lights over their limit", name));
	}

	void CheckLightLimits(const Scene::LightLimits& limits)
	{
		CheckLightLimit<Scene::DirectionalLightComponent>(limits, limits.directional, "directional");
		CheckLightLimit<Scene::PointLightComponent>(limits, limits.point, "point");
		CheckLightLimit<Scene::SpotLightComponent>(limits, limits.spot, "spot");
	}

	// A world with one game object, "Lamp", whose light of the type gets the change.
	template <typename TLight, typename TChange>
	void CheckLightFails(TChange change, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		World world;
		GameObject* const lamp = world.AddLevel().CreateGameObject("Lamp");
		change(*lamp, *lamp->AddComponent<TLight>());
		CheckCollectFails(world, c_defaultLimits, reason, expectation, location);
	}

	void TestLightErrors()
	{
		using Scene::DirectionalLightComponent;
		using Scene::PointLightComponent;
		using Scene::SpotLightComponent;
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		constexpr float c_nan = std::numeric_limits<float>::quiet_NaN();

		CheckLightLimits(c_defaultLimits);

		CheckLightFails<DirectionalLightComponent>([](GameObject&, DirectionalLightComponent& light) { light.color.x = 1.5f; },
			"The DirectionalLightComponent of the game object \"Lamp\": the color (1.5, 1, 1) is not from 0 to 1", "a color above 1");
		CheckLightFails<PointLightComponent>([&](GameObject&, PointLightComponent& light) { light.color.z = c_nan; }, "the color (1, 1, nan)",
			"a color that is not a number");
		CheckLightFails<SpotLightComponent>([](GameObject&, SpotLightComponent& light) { light.color.y = -0.5f; }, "the color (1, -0.5, 1)",
			"a color below 0");
		CheckLightFails<DirectionalLightComponent>([](GameObject&, DirectionalLightComponent& light) { light.intensity = -1.0f; },
			"the intensity -1 is not a finite number from 0", "a negative intensity");
		CheckLightFails<PointLightComponent>([&](GameObject&, PointLightComponent& light) { light.intensity = c_infinity; },
			"the intensity inf is not a finite number from 0", "an infinite intensity");
		CheckLightFails<PointLightComponent>([](GameObject&, PointLightComponent& light) { light.range = 0.0f; },
			"the range 0 is not a finite number above 0", "a point light without range");
		CheckLightFails<SpotLightComponent>([&](GameObject&, SpotLightComponent& light) { light.range = c_infinity; },
			"the range inf is not a finite number above 0", "a spot light with an infinite range");
		CheckLightFails<SpotLightComponent>([](GameObject&, SpotLightComponent& light) { light.innerConeAngle = light.outerConeAngle; },
			"are not 0 <= inner < outer <= pi / 2", "equal cone angles");
		CheckLightFails<SpotLightComponent>([](GameObject&, SpotLightComponent& light) { light.innerConeAngle = -0.1f; },
			"the cone angles -0.1 and", "a negative inner cone angle");
		CheckLightFails<SpotLightComponent>([](GameObject&, SpotLightComponent& light) { light.outerConeAngle = 1.6f; },
			"and 1.6 are not", "an outer cone angle beyond a quarter turn");
		CheckLightFails<SpotLightComponent>([&](GameObject&, SpotLightComponent& light) { light.outerConeAngle = c_nan; },
			"and nan are not", "an outer cone angle that is not a number");
		CheckLightFails<DirectionalLightComponent>([](GameObject& lamp, DirectionalLightComponent&) { lamp.transform.scale = { 1.0f, 1.0f, 0.0f }; },
			"the world matrix takes its -z axis to no direction", "a directional light scaled flat along z");
		CheckLightFails<SpotLightComponent>([](GameObject& lamp, SpotLightComponent&) { lamp.transform.scale = { 1.0f, 1.0f, 0.0f }; },
			"The SpotLightComponent of the game object \"Lamp\": the world matrix takes", "a spot light scaled flat along z");
	}

	void TestLoadLights()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Lamp"}}, "transform": {"id": 2, "properties": {}},
			 "components": [
				{"id": 3, "type": "Scene::SpotLightComponent", "properties": {"Scene::SpotLightComponent":
					{"color": [1, 0.5, 0.25], "intensity": 3, "range": 4, "innerConeAngle": 0.25, "outerConeAngle": 0.5}}},
				{"id": 4, "type": "Scene::PointLightComponent", "properties": {"Scene::PointLightComponent": {"range": 2}}},
				{"id": 5, "type": "Scene::DirectionalLightComponent", "properties": {"Scene::DirectionalLightComponent": {"intensity": 0.5}}}]}]})";
		World world;
		Level& level = LevelFile::Load(world, Bytes(c_level));
		GameObject& lamp = *level.GetGameObjects()[0];
		const Scene::SpotLightComponent* const spot = lamp.GetComponent<Scene::SpotLightComponent>();
		const Scene::PointLightComponent* const point = lamp.GetComponent<Scene::PointLightComponent>();
		const Scene::DirectionalLightComponent* const directional = lamp.GetComponent<Scene::DirectionalLightComponent>();
		Check(spot != nullptr && spot->color.y == 0.5f && spot->intensity == 3.0f && spot->range == 4.0f && spot->innerConeAngle == 0.25f &&
			spot->outerConeAngle == 0.5f, "a level creates a spot light with its properties");
		Check(point != nullptr && point->range == 2.0f && point->intensity == 1.0f, "a level creates a point light");
		Check(directional != nullptr && directional->intensity == 0.5f, "a level creates a directional light");
	}

	void TestShadowLight()
	{
		World world;
		Level& level = world.AddLevel();
		level.CreateGameObject("Fill")->AddComponent<Scene::DirectionalLightComponent>();
		Scene::Lights lights;
		Scene::CollectLights(world, c_defaultLimits, lights);
		Check(lights.shadowLight == Scene::c_noShadowLight, "a world without a directional light that casts shadows has no shadow light");

		GameObject* const off = level.CreateGameObject("Off");
		off->active = false;
		off->AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
		level.CreateGameObject("Sun")->AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
		Scene::CollectLights(world, c_defaultLimits, lights);
		Check(lights.directionalCount == 2 && lights.shadowLight == 1,
			"the shadow light is the index of the active directional light that casts shadows, not of an inactive one");

		World withoutShadows;
		withoutShadows.AddLevel().CreateGameObject("Fill")->AddComponent<Scene::DirectionalLightComponent>();
		Scene::CollectLights(withoutShadows, c_defaultLimits, lights);
		Check(lights.shadowLight == Scene::c_noShadowLight, "collecting another world forgets the shadow light");

		level.CreateGameObject("Second sun")->AddComponent<Scene::DirectionalLightComponent>()->castShadows = true;
		CheckCollectFails(world, c_defaultLimits, std::format("\"Second sun\": the world has more than the limit of {} such lights that cast shadows",
			Scene::c_maxShadowDirectionalLights), "more directional lights that cast shadows than their limit");
	}

	void TestSpotPointShadowLights()
	{
		World world;
		Level& level = world.AddLevel();
		level.CreateGameObject("Fill")->AddComponent<Scene::PointLightComponent>();
		level.CreateGameObject("Wash")->AddComponent<Scene::SpotLightComponent>();
		Scene::Lights lights;
		Scene::CollectLights(world, c_defaultLimits, lights);
		Check(lights.pointShadowLight == Scene::c_noShadowLight && lights.spotShadowLight == Scene::c_noShadowLight,
			"a world without point and spot lights that cast shadows has no such shadow lights");

		GameObject* const off = level.CreateGameObject("Off");
		off->active = false;
		off->AddComponent<Scene::PointLightComponent>()->castShadows = true;
		off->AddComponent<Scene::SpotLightComponent>()->castShadows = true;
		level.CreateGameObject("Lamp")->AddComponent<Scene::PointLightComponent>()->castShadows = true;
		level.CreateGameObject("Torch")->AddComponent<Scene::SpotLightComponent>()->castShadows = true;
		Scene::CollectLights(world, c_defaultLimits, lights);
		Check(lights.pointCount == 2 && lights.pointShadowLight == 1,
			"the point shadow light is the index of the active point light that casts shadows, not of an inactive one");
		Check(lights.spotCount == 2 && lights.spotShadowLight == 1,
			"the spot shadow light is the index of the active spot light that casts shadows, not of an inactive one");
		Check(lights.shadowLight == Scene::c_noShadowLight, "point and spot lights that cast shadows are not the directional one");

		World withoutShadows;
		withoutShadows.AddLevel().CreateGameObject("Fill")->AddComponent<Scene::PointLightComponent>();
		Scene::CollectLights(withoutShadows, c_defaultLimits, lights);
		Check(lights.pointShadowLight == Scene::c_noShadowLight && lights.spotShadowLight == Scene::c_noShadowLight,
			"collecting another world forgets the point and spot shadow lights");

		World points;
		Level& pointLevel = points.AddLevel();
		pointLevel.CreateGameObject("Lamp")->AddComponent<Scene::PointLightComponent>()->castShadows = true;
		pointLevel.CreateGameObject("Second lamp")->AddComponent<Scene::PointLightComponent>()->castShadows = true;
		CheckCollectFails(points, c_defaultLimits, std::format("The PointLightComponent of the game object \"Second lamp\": the world has more than the limit of {} "
			"such lights that cast shadows", Scene::c_maxShadowPointLights), "more point lights that cast shadows than their limit");

		const auto shadowRange = std::format("the range {} of a light that casts shadows does not reach beyond the near plane of its shadow map, "
			"{} meters from it", Scene::c_shadowNearZ, Scene::c_shadowNearZ);
		CheckLightFails<Scene::PointLightComponent>([](GameObject&, Scene::PointLightComponent& light)
			{
				light.castShadows = true;
				light.range = Scene::c_shadowNearZ;
			}, shadowRange, "a point light that casts shadows with its range at the near plane of its map");
		CheckLightFails<Scene::SpotLightComponent>([](GameObject&, Scene::SpotLightComponent& light)
			{
				light.castShadows = true;
				light.range = Scene::c_shadowNearZ;
			}, shadowRange, "a spot light that casts shadows with its range at the near plane of its map");
		CheckLightFails<Scene::SpotLightComponent>([](GameObject&, Scene::SpotLightComponent& light)
			{
				light.castShadows = true;
				light.outerConeAngle = std::numbers::pi_v<float> / 2.0f;
			}, std::format("the outer cone angle {} of a light that casts shadows is not below pi / 2", std::numbers::pi_v<float> / 2.0f),
			"a spot light that casts shadows with an outer cone angle of a quarter turn");

		World edges;
		Level& edgeLevel = edges.AddLevel();
		Scene::PointLightComponent* const nearLamp = edgeLevel.CreateGameObject("Near lamp")->AddComponent<Scene::PointLightComponent>();
		nearLamp->range = std::nextafter(Scene::c_shadowNearZ, 1.0f);
		nearLamp->castShadows = true;
		Scene::SpotLightComponent* const wide = edgeLevel.CreateGameObject("Wide")->AddComponent<Scene::SpotLightComponent>();
		wide->outerConeAngle = std::nextafter(std::numbers::pi_v<float> / 2.0f, 0.0f);
		wide->castShadows = true;
		edgeLevel.CreateGameObject("Flood")->AddComponent<Scene::SpotLightComponent>()->outerConeAngle = std::numbers::pi_v<float> / 2.0f;
		Scene::CollectLights(edges, c_defaultLimits, lights);
		Check(lights.pointShadowLight == 0 && lights.spotShadowLight == 0 && lights.spotCount == 2,
			"a range just beyond the near plane and an outer cone angle just below a quarter turn cast shadows, and a spot light of a "
			"quarter turn that casts none is still a light");
	}

	// Up to the limit, the spot lights that cast shadows get the maps in their order, and one more fails. The limits allow at least one
	// such light and two more spot lights.
	void TestSpotShadowMaps(const Scene::LightLimits& limits)
	{
		World world;
		Level& level = world.AddLevel();
		// The lights at 0 and 2 cast no shadows.
		const uint32_t count = limits.shadowSpot + 2;
		const auto casts = [](uint32_t s) { return s != 0 && s != 2; };
		for (uint32_t s = 0; s < count; s++)
		{
			level.CreateGameObject("Torch")->AddComponent<Scene::SpotLightComponent>()->castShadows = casts(s);
		}
		Scene::Lights lights;
		Scene::CollectLights(world, limits, lights);
		Check(lights.spotCount == count && lights.spotShadowLight == 1,
			"the spot shadow light is the first of as many that cast shadows as can");
		bool inOrder = true;
		uint32_t nextMap = 0;
		for (uint32_t s = 0; s < count; s++)
		{
			inOrder = inOrder && lights.spot[s].shadowMap == (casts(s) ? nextMap++ : Scene::c_noShadowLight);
		}
		Check(inOrder, "the spot lights that cast shadows have the shadow maps in their order, and the others none");

		level.CreateGameObject("Last torch")->AddComponent<Scene::SpotLightComponent>()->castShadows = true;
		CheckCollectFails(world, limits, std::format("The SpotLightComponent of the game object \"Last torch\": the world has more than the limit "
			"of {} such lights that cast shadows", limits.shadowSpot), "one more spot light that casts shadows than their limit");
	}

	// Limits below and above the defaults and of 0, and the same Lights under one after the other.
	void TestLightLimits()
	{
		CheckLightLimits({ .directional = 1, .point = 2, .spot = 3, .shadowSpot = 1 });
		CheckLightLimits({ .directional = 9, .point = 40, .spot = 33, .shadowSpot = 20 });
		CheckLightLimits({ .directional = 0, .point = 0, .spot = 0, .shadowSpot = 0 });
		TestSpotShadowMaps({ .spot = 3, .shadowSpot = 1 });
		TestSpotShadowMaps({ .spot = 33, .shadowSpot = 20 });

		World world;
		Level& level = world.AddLevel();
		for (const float range : { 1.0f, 2.0f, 3.0f })
		{
			level.CreateGameObject("Lamp")->AddComponent<Scene::PointLightComponent>()->range = range;
			level.CreateGameObject("Torch")->AddComponent<Scene::SpotLightComponent>()->range = range;
		}
		Scene::Lights lights;
		const auto collects = [&](const Scene::LightLimits& limits)
		{
			Scene::CollectLights(world, limits, lights);
			bool all = lights.pointCount == 3 && lights.spotCount == 3 && lights.point.size() == limits.point && lights.spot.size() == limits.spot;
			for (uint32_t i = 0; i < 3; i++)
			{
				const float range = static_cast<float>(i + 1);
				all = all && lights.point[i].range == range && lights.spot[i].range == range;
			}
			return all;
		};
		constexpr Scene::LightLimits c_exact = { .directional = 0, .point = 3, .spot = 3, .shadowSpot = 0 };
		Check(collects(c_exact), "as many lights as the limits, in arrays as long as the limits");
		Check(lights.directional.size() == 1, "the array of a kind with the limit 0 has one element");
		Check(collects({ .point = 50, .spot = 60 }), "the same lights under higher limits");
		Check(collects(c_exact), "the same lights when the limits are down again");
		const Scene::PointLight* const point = lights.point.data();
		const Scene::SpotLight* const spot = lights.spot.data();
		Check(collects(c_exact) && lights.point.data() == point && lights.spot.data() == spot, "collecting under the same limits allocates nothing");
		CheckCollectFails(world, { .point = 2 }, "the world has more than the limit of 2 such lights.", "more point lights than a lowered limit");
		CheckCollectFails(world, { .spot = 2 }, "the world has more than the limit of 2 such lights.", "more spot lights than a lowered limit");

		level.CreateGameObject("Shadow torch")->AddComponent<Scene::SpotLightComponent>()->castShadows = true;
		CheckCollectFails(world, { .shadowSpot = 0 }, "\"Shadow torch\": the world has more than the limit of 0 such lights that cast shadows",
			"a spot light that casts shadows where none can");
		Scene::CollectLights(world, { .spot = 4, .shadowSpot = 9 }, lights);
		Check(lights.spotCount == 4 && lights.spot[3].shadowMap == 0, "more shadows than spot lights are allowed");
	}

	void TestLoadSpotPointShadowLights()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Lamp"}}, "transform": {"id": 2, "properties": {}},
			 "components": [
				{"id": 3, "type": "Scene::PointLightComponent", "properties": {"Scene::PointLightComponent": {"castShadows": true}}},
				{"id": 4, "type": "Scene::SpotLightComponent", "properties": {"Scene::SpotLightComponent": {"castShadows": true}}}]},
			{"id": 5, "parent": null, "properties": {"Scene::GameObject": {"name": "Fill"}}, "transform": {"id": 6, "properties": {}},
			 "components": [
				{"id": 7, "type": "Scene::PointLightComponent", "properties": {"Scene::PointLightComponent": {}}},
				{"id": 8, "type": "Scene::SpotLightComponent", "properties": {"Scene::SpotLightComponent": {}}}]}]})";
		const auto castsShadows = [](const Level& loaded, size_t index)
		{
			GameObject& gameObject = *loaded.GetGameObjects()[index];
			return std::pair(gameObject.GetComponent<Scene::PointLightComponent>()->castShadows,
				gameObject.GetComponent<Scene::SpotLightComponent>()->castShadows);
		};
		World world;
		Level& level = LevelFile::Load(world, Bytes(c_level));
		Check(castsShadows(level, 0) == std::pair(true, true), "a level creates point and spot lights that cast shadows");
		Check(castsShadows(level, 1) == std::pair(false, false), "point and spot lights cast no shadows unless the level says so");

		World reloaded;
		Level& again = LevelFile::Load(reloaded, LevelFile::Save(level));
		Check(castsShadows(again, 0) == std::pair(true, true) && castsShadows(again, 1) == std::pair(false, false),
			"saving and loading a level keeps whether its point and spot lights cast shadows");
	}

	void TestLoadShadowLight()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Sun"}}, "transform": {"id": 2, "properties": {}},
			 "components": [{"id": 3, "type": "Scene::DirectionalLightComponent",
				"properties": {"Scene::DirectionalLightComponent": {"castShadows": true}}}]},
			{"id": 4, "parent": null, "properties": {"Scene::GameObject": {"name": "Fill"}}, "transform": {"id": 5, "properties": {}},
			 "components": [{"id": 6, "type": "Scene::DirectionalLightComponent", "properties": {"Scene::DirectionalLightComponent": {}}}]}]})";
		World world;
		Level& level = LevelFile::Load(world, Bytes(c_level));
		const auto castsShadows = [](const Level& loaded, size_t index)
		{
			return loaded.GetGameObjects()[index]->GetComponent<Scene::DirectionalLightComponent>()->castShadows;
		};
		Check(castsShadows(level, 0), "a level creates a directional light that casts shadows");
		Check(!castsShadows(level, 1), "a directional light casts no shadows unless the level says so");

		World reloaded;
		Level& again = LevelFile::Load(reloaded, LevelFile::Save(level));
		Check(castsShadows(again, 0) && !castsShadows(again, 1), "saving and loading a level keeps whether its lights cast shadows");
	}

	void TestFindEnvironment()
	{
		World world;
		Level& level = world.AddLevel();
		Check(Scene::FindEnvironment(world) == nullptr, "a world without an environment has none");

		GameObject* const off = level.CreateGameObject("Off");
		off->active = false;
		off->AddComponent<Scene::EnvironmentComponent>();
		GameObject* const underOff = level.CreateGameObject("Under off");
		underOff->transform.SetParent(&off->transform);
		underOff->AddComponent<Scene::EnvironmentComponent>();
		Check(Scene::FindEnvironment(world) == nullptr, "an environment of an inactive game object or below one does not count");

		GameObject* const sky = level.CreateGameObject("Sky");
		Scene::EnvironmentComponent* const first = sky->AddComponent<Scene::EnvironmentComponent>();
		first->environment = "Environments/Sky.environment";
		Level& second = world.AddLevel();
		second.CreateGameObject("Second sky")->AddComponent<Scene::EnvironmentComponent>();
		Check(Scene::FindEnvironment(world) == first, "the first active environment of the levels in order");

		const auto checkFails = [&](float intensity, std::string_view reason, const std::string& expectation)
		{
			first->intensity = intensity;
			std::string message;
			try
			{
				Scene::FindEnvironment(world);
			}
			catch (const std::runtime_error& error)
			{
				message = error.what();
			}
			Check(message.find(reason) != std::string::npos, std::format("{} throws an error about \"{}\", not \"{}\"", expectation, reason, message));
		};
		checkFails(-1.0f, "The EnvironmentComponent of the game object \"Sky\": the intensity -1 is not a finite number from 0", "a negative intensity");
		checkFails(std::numeric_limits<float>::infinity(), "the intensity inf is not", "an infinite intensity");
		checkFails(std::numeric_limits<float>::quiet_NaN(), "the intensity nan is not", "an intensity that is not a number");
	}

	void TestLoadEnvironment()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Sky"}}, "transform": {"id": 2, "properties": {}},
			 "components": [
				{"id": 3, "type": "Scene::EnvironmentComponent", "properties": {"Scene::EnvironmentComponent":
					{"environment": "Environments/Sky.environment", "intensity": 0.5}}}]}]})";
		World world;
		LevelFile::Load(world, Bytes(c_level));
		const Scene::EnvironmentComponent* const environment = Scene::FindEnvironment(world);
		Check(environment != nullptr && environment->environment == "Environments/Sky.environment" && environment->intensity == 0.5f,
			"a level creates an environment with its properties");
	}

	void TestFindPostProcess()
	{
		World world;
		Level& level = world.AddLevel();
		GameObject& camera = *level.CreateGameObject("Main camera");
		Check(Scene::FindPostProcess(camera) == nullptr, "a camera without post-processing has none");
		Scene::PostProcessComponent& component = *camera.AddComponent<Scene::PostProcessComponent>();
		Check(Scene::FindPostProcess(camera) == &component, "the post-processing of the game object of a camera");
		component.exposure = component.contrast = component.saturation = component.vignette = 0.0f;
		component.colorFilter = { 0.0f, 0.0f, 0.0f };
		component.temperature = -2.0f;
		Check(Scene::FindPostProcess(camera) == &component, "every setting can be 0 and the temperature below that");
		component.exposure = component.contrast = component.saturation = component.vignette = component.temperature = 1000.0f;
		Check(Scene::FindPostProcess(camera) == &component, "no setting has an upper limit");

		struct Setting
		{
			const char* name;
			float& value;
		};
		const Setting settings[] = { { "exposure", component.exposure }, { "contrast", component.contrast }, { "saturation", component.saturation },
			{ "temperature", component.temperature }, { "red of the colorFilter", component.colorFilter.x },
			{ "green of the colorFilter", component.colorFilter.y }, { "blue of the colorFilter", component.colorFilter.z },
			{ "vignette", component.vignette } };
		for (const Setting& setting : settings)
		{
			const bool canBeNegative = &setting.value == &component.temperature;
			const float before = setting.value;
			for (const float value : { -0.5f, std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
				std::numeric_limits<float>::quiet_NaN() })
			{
				setting.value = value;
				std::string message;
				try
				{
					Scene::FindPostProcess(camera);
				}
				catch (const std::runtime_error& error)
				{
					message = error.what();
				}
				const std::string expected = value == -0.5f && canBeNegative ? "" : std::format("The PostProcessComponent of the game object \"Main "
					"camera\": the {} {} is not a finite number{}.", setting.name, value, canBeNegative ? "" : " from 0");
				Check(message == expected, std::format("the {} {} throws \"{}\", not \"{}\"", setting.name, value, expected, message));
			}
			setting.value = before;
		}
	}

	void TestLoadPostProcess()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Camera"}}, "transform": {"id": 2, "properties": {}},
			 "components": [
				{"id": 3, "type": "Scene::PostProcessComponent", "properties": {"Scene::PostProcessComponent":
					{"exposure": 0.5, "contrast": 1.5, "saturation": 0.25, "temperature": -1, "colorFilter": [1, 0.5, 0.25], "vignette": 0.75}}}]}]})";
		World world;
		Level& level = LevelFile::Load(world, Bytes(c_level));
		World reloaded;
		for (const Level* const loaded : { &level, &LevelFile::Load(reloaded, LevelFile::Save(level)) })
		{
			const Scene::PostProcessComponent* const component = Scene::FindPostProcess(*loaded->GetGameObjects()[0]);
			Check(component != nullptr && component->exposure == 0.5f && component->contrast == 1.5f && component->saturation == 0.25f &&
				component->temperature == -1.0f && component->colorFilter.x == 1.0f && component->colorFilter.y == 0.5f &&
				component->colorFilter.z == 0.25f && component->vignette == 0.75f, "a level creates, saves and loads post-processing with its properties");
		}
	}

	void TestFindBloomAndAutoExposure()
	{
		World world;
		GameObject& camera = *world.AddLevel().CreateGameObject("Main camera");
		Scene::PostProcessComponent& component = *camera.AddComponent<Scene::PostProcessComponent>();
		Check(!component.autoExposure && component.autoExposureMin == 0.25f && component.autoExposureMax == 4.0f && component.autoExposureSpeed == 1.5f &&
			component.bloomIntensity == 0.0f && component.bloomThreshold == 1.0f, "a new component has neither bloom nor auto exposure, but their defaults");
		constexpr float c_largest = std::numeric_limits<float>::max();
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		constexpr float c_nan = std::numeric_limits<float>::quiet_NaN();
		const auto check = [&](const char* name, float& value, float tested, const std::string& reason)
		{
			const float before = value;
			value = tested;
			std::string message;
			try
			{
				Scene::FindPostProcess(camera);
			}
			catch (const std::runtime_error& error)
			{
				message = error.what();
			}
			value = before;
			const std::string expected = reason.empty() ? "" :
				std::format("The PostProcessComponent of the game object \"Main camera\": the {} {} is not {}.", name, tested, reason);
			Check(message == expected, std::format("the {} {} throws \"{}\", not \"{}\"", name, tested, expected, message));
		};
		for (const auto& [name, value] : { std::pair<const char*, float&>{ "autoExposureMin", component.autoExposureMin },
			std::pair<const char*, float&>{ "autoExposureMax", component.autoExposureMax },
			std::pair<const char*, float&>{ "autoExposureSpeed", component.autoExposureSpeed },
			std::pair<const char*, float&>{ "bloomIntensity", component.bloomIntensity },
			std::pair<const char*, float&>{ "bloomThreshold", component.bloomThreshold } })
		{
			for (const float wrong : { -0.5f, c_infinity, -c_infinity, c_nan })
			{
				check(name, value, wrong, "a finite number from 0");
			}
		}
		for (float* const value : { &component.autoExposureSpeed, &component.bloomIntensity, &component.bloomThreshold })
		{
			check("setting", *value, 0.0f, "");
			check("setting", *value, c_largest, "");
		}
		check("autoExposureMin", component.autoExposureMin, 0.0f, "above 0 and at most the autoExposureMax 4");
		check("autoExposureMin", component.autoExposureMin, 4.5f, "above 0 and at most the autoExposureMax 4");
		check("autoExposureMin", component.autoExposureMin, 4.0f, "");
		check("autoExposureMin", component.autoExposureMin, std::numeric_limits<float>::min(), "");
		check("autoExposureMax", component.autoExposureMax, c_largest, "");
	}

	void TestLoadBloomAndAutoExposure()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Camera"}}, "transform": {"id": 2, "properties": {}},
			 "components": [
				{"id": 3, "type": "Scene::PostProcessComponent", "properties": {"Scene::PostProcessComponent":
					{"autoExposure": true, "autoExposureMin": 0.5, "autoExposureMax": 2, "autoExposureSpeed": 0.75, "bloomIntensity": 0.25,
					"bloomThreshold": 1.5}}}]}]})";
		World world;
		Level& level = LevelFile::Load(world, Bytes(c_level));
		World reloaded;
		for (const Level* const loaded : { &level, &LevelFile::Load(reloaded, LevelFile::Save(level)) })
		{
			const Scene::PostProcessComponent* const component = Scene::FindPostProcess(*loaded->GetGameObjects()[0]);
			Check(component != nullptr && component->autoExposure && component->autoExposureMin == 0.5f && component->autoExposureMax == 2.0f &&
				component->autoExposureSpeed == 0.75f && component->bloomIntensity == 0.25f && component->bloomThreshold == 1.5f,
				"a level creates, saves and loads bloom and auto exposure with their properties");
		}
	}

	void TestFindAmbientOcclusion()
	{
		World world;
		GameObject& camera = *world.AddLevel().CreateGameObject("Main camera");
		Scene::PostProcessComponent& component = *camera.AddComponent<Scene::PostProcessComponent>();
		Check(component.ambientOcclusionIntensity == 0.0f && component.ambientOcclusionRadius == 0.5f,
			"a new component has no ambient occlusion, but its default radius");
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		for (const auto& [name, value] : { std::pair<const char*, float&>{ "ambientOcclusionIntensity", component.ambientOcclusionIntensity },
			std::pair<const char*, float&>{ "ambientOcclusionRadius", component.ambientOcclusionRadius } })
		{
			const float before = value;
			for (const float tested : { -0.5f, c_infinity, -c_infinity, std::numeric_limits<float>::quiet_NaN(), 0.0f, std::numeric_limits<float>::max() })
			{
				value = tested;
				std::string message;
				try
				{
					Scene::FindPostProcess(camera);
				}
				catch (const std::runtime_error& error)
				{
					message = error.what();
				}
				const std::string expected = tested >= 0.0f && tested < c_infinity ? "" :
					std::format("The PostProcessComponent of the game object \"Main camera\": the {} {} is not a finite number from 0.", name, tested);
				Check(message == expected, std::format("the {} {} throws \"{}\", not \"{}\"", name, tested, expected, message));
			}
			value = before;
		}
	}

	void TestLoadAmbientOcclusion()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Camera"}}, "transform": {"id": 2, "properties": {}},
			 "components": [
				{"id": 3, "type": "Scene::PostProcessComponent", "properties": {"Scene::PostProcessComponent":
					{"ambientOcclusionIntensity": 0.75, "ambientOcclusionRadius": 0.25}}}]}]})";
		World world;
		Level& level = LevelFile::Load(world, Bytes(c_level));
		World reloaded;
		for (const Level* const loaded : { &level, &LevelFile::Load(reloaded, LevelFile::Save(level)) })
		{
			const Scene::PostProcessComponent* const component = Scene::FindPostProcess(*loaded->GetGameObjects()[0]);
			Check(component != nullptr && component->ambientOcclusionIntensity == 0.75f && component->ambientOcclusionRadius == 0.25f,
				"a level creates, saves and loads ambient occlusion with its properties");
		}
	}

	void TestFindDepthOfField()
	{
		World world;
		GameObject& camera = *world.AddLevel().CreateGameObject("Main camera");
		Scene::PostProcessComponent& component = *camera.AddComponent<Scene::PostProcessComponent>();
		Check(component.depthOfFieldBlur == 0.0f && component.focusDistance == 2.0f,
			"a new component has no depth of field, but its default focus");
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		for (const auto& [name, value] : { std::pair<const char*, float&>{ "depthOfFieldBlur", component.depthOfFieldBlur },
			std::pair<const char*, float&>{ "focusDistance", component.focusDistance } })
		{
			const float before = value;
			for (const float tested : { -0.5f, c_infinity, -c_infinity, std::numeric_limits<float>::quiet_NaN(), 0.0f, std::numeric_limits<float>::max() })
			{
				value = tested;
				std::string message;
				try
				{
					Scene::FindPostProcess(camera);
				}
				catch (const std::runtime_error& error)
				{
					message = error.what();
				}
				const std::string expected = tested >= 0.0f && tested < c_infinity ? "" :
					std::format("The PostProcessComponent of the game object \"Main camera\": the {} {} is not a finite number from 0.", name, tested);
				Check(message == expected, std::format("the {} {} throws \"{}\", not \"{}\"", name, tested, expected, message));
			}
			value = before;
		}
	}

	void TestLoadDepthOfField()
	{
		constexpr std::string_view c_level = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Camera"}}, "transform": {"id": 2, "properties": {}},
			 "components": [
				{"id": 3, "type": "Scene::PostProcessComponent", "properties": {"Scene::PostProcessComponent":
					{"depthOfFieldBlur": 0.015625, "focusDistance": 3.5}}}]}]})";
		World world;
		Level& level = LevelFile::Load(world, Bytes(c_level));
		World reloaded;
		for (const Level* const loaded : { &level, &LevelFile::Load(reloaded, LevelFile::Save(level)) })
		{
			const Scene::PostProcessComponent* const component = Scene::FindPostProcess(*loaded->GetGameObjects()[0]);
			Check(component != nullptr && component->depthOfFieldBlur == 0.015625f && component->focusDistance == 3.5f,
				"a level creates, saves and loads depth of field with its properties");
		}
	}

	// The lights, the environment and the post-processing of a component that is not enabled do not count, and count again after.
	void TestEnabledSettings()
	{
		World world;
		GameObject& gameObject = *world.AddLevel().CreateGameObject("All");
		Scene::DirectionalLightComponent& directional = *gameObject.AddComponent<Scene::DirectionalLightComponent>();
		Scene::PointLightComponent& point = *gameObject.AddComponent<Scene::PointLightComponent>();
		Scene::SpotLightComponent& spot = *gameObject.AddComponent<Scene::SpotLightComponent>();
		Scene::EnvironmentComponent& environment = *gameObject.AddComponent<Scene::EnvironmentComponent>();
		Scene::PostProcessComponent& postProcess = *gameObject.AddComponent<Scene::PostProcessComponent>();
		directional.castShadows = point.castShadows = spot.castShadows = true;
		Scene::Component* const components[] = { &directional, &point, &spot, &environment, &postProcess };
		const auto check = [&](const std::string& when)
		{
			Scene::Lights lights;
			Scene::CollectLights(world, c_defaultLimits, lights);
			Check(lights.directionalCount == (directional.enabled ? 1u : 0u) && lights.pointCount == (point.enabled ? 1u : 0u) &&
				lights.spotCount == (spot.enabled ? 1u : 0u), when + ": the lights are those that are enabled");
			Check((lights.shadowLight != Scene::c_noShadowLight) == directional.enabled && (lights.pointShadowLight != Scene::c_noShadowLight) ==
				point.enabled && (lights.spotShadowLight != Scene::c_noShadowLight) == spot.enabled, when + ": so are the lights that cast shadows");
			Check(Scene::FindEnvironment(world) == (environment.enabled ? &environment : nullptr), when + ": the environment");
			Check(Scene::FindPostProcess(gameObject) == (postProcess.enabled ? &postProcess : nullptr), when + ": the post-processing");
		};
		check("all enabled");
		for (size_t i = 0; i < std::size(components); i++)
		{
			components[i]->enabled = false;
			check(std::format("component {} not enabled", i));
			components[i]->enabled = true;
			check(std::format("component {} enabled again", i));
		}

		environment.enabled = false;
		Scene::EnvironmentComponent* const next = world.AddLevel().CreateGameObject("Next")->AddComponent<Scene::EnvironmentComponent>();
		Check(Scene::FindEnvironment(world) == next, "the next environment counts while the first is not enabled");
	}

	// Level and prefab files keep whether a component is enabled, and one that they say nothing about is enabled.
	void TestSaveEnabled()
	{
		using Scene::PointLightComponent;
		using Scene::SpotLightComponent;
		World world;
		GameObject& lamp = *world.AddLevel().CreateGameObject("Lamp");
		lamp.AddComponent<PointLightComponent>()->enabled = false;
		lamp.AddComponent<SpotLightComponent>();
		const auto check = [](const GameObject& loaded, const std::string& from)
		{
			const PointLightComponent* const point = loaded.GetComponent<PointLightComponent>();
			const SpotLightComponent* const spot = loaded.GetComponent<SpotLightComponent>();
			Check(point != nullptr && !point->enabled && spot != nullptr && spot->enabled && loaded.transform.enabled,
				from + " keeps which components are enabled");
		};
		const std::vector<std::byte> saved = LevelFile::Save(lamp.GetLevel());
		World reloaded;
		const Level& level = LevelFile::Load(reloaded, saved);
		check(*level.GetGameObjects()[0], "a level");
		Check(LevelFile::Save(level) == saved, "the loaded level saves to the same bytes");

		const TemporaryFolder folder;
		WriteTestFile(folder.path / c_testPrefab, LevelFile::SavePrefab(lamp));
		World placed;
		check(LevelFile::Instantiate(placed.AddLevel(), folder.path, c_testPrefab, nullptr), "an instantiated prefab");
		const std::string placing = PlacingLevelText("", PlacementText(1, "null", c_testPrefab));
		check(*LevelFile::Load(placed, std::as_bytes(std::span(placing)), folder.path).GetGameObjects()[0], "a prefab that a level places");

		constexpr std::string_view c_oldLevel = R"({"format": "CustomEngine.Level", "version": 1, "gameObjects": [
			{"id": 1, "parent": null, "properties": {"Scene::GameObject": {"name": "Old"}}, "transform": {"id": 2, "properties": {}},
			 "components": [{"id": 3, "type": "Scene::PointLightComponent", "properties": {"Scene::PointLightComponent": {"range": 2}}}]}]})";
		World old;
		const GameObject& oldLamp = *LevelFile::Load(old, Bytes(c_oldLevel)).GetGameObjects()[0];
		Check(oldLamp.transform.enabled && oldLamp.GetComponent<PointLightComponent>()->enabled,
			"components of a level that does not say whether they are enabled are");
	}

#if !defined(NDEBUG)
	struct InvalidInput
	{
		const char* Name;
		void (*Call)();
	};

	const InvalidInput c_invalidInputs[] =
	{
		{ "Destroying a transform asserts", []
			{
				World world;
				GameObject* const gameObject = world.AddLevel().CreateGameObject("A");
				static_cast<Scene::Component&>(gameObject->transform).Destroy();
			} },
		{ "A transform as its own parent asserts", []
			{
				World world;
				Transform& transform = world.AddLevel().CreateGameObject("A")->transform;
				transform.SetParent(&transform);
			} },
		{ "A descendant as the parent asserts", []
			{
				World world;
				Level& level = world.AddLevel();
				Transform& parent = level.CreateGameObject("Parent")->transform;
				Transform& child = level.CreateGameObject("Child")->transform;
				Transform& grandchild = level.CreateGameObject("Grandchild")->transform;
				child.SetParent(&parent);
				grandchild.SetParent(&child);
				parent.SetParent(&grandchild);
			} },
		{ "A parent in another level asserts", []
			{
				World world;
				Transform& transform = world.AddLevel().CreateGameObject("A")->transform;
				transform.SetParent(&world.AddLevel().CreateGameObject("B")->transform);
			} },
		{ "Calling World::Update from a component asserts", []
			{
				Calls calls;
				World world;
				AddProbe(world.AddLevel().CreateGameObject("A"), calls)->onUpdate = [&] { world.Update(c_deltaSeconds); };
				world.Update(c_deltaSeconds);
			} },
		{ "Removing the level of another world asserts", []
			{
				World first;
				World second;
				second.RemoveLevel(first.AddLevel());
			} },
		{ "GetGameObject in the constructor of a component asserts", []
			{
				World world;
				world.AddLevel().CreateGameObject("A")->AddComponent<Testing::Early>();
			} },
		{ "Adding a module during World::Update asserts", []
			{
				Calls calls;
				World world;
				AddProbe(world.AddLevel().CreateGameObject("A"), calls)->onUpdate = [&] { world.AddModule(std::make_unique<OtherModule>()); };
				world.Update(c_deltaSeconds);
			} },
		{ "Calling World::Update from a module asserts", []
			{
				ModuleCalls calls;
				World world;
				auto module = std::make_unique<ProbeModule>(calls, "");
				module->onRender = [&](const World&) { world.Update(c_deltaSeconds); };
				world.AddModule(std::move(module));
				world.Update(c_deltaSeconds);
			} },
		{ "Instantiating into a level of another world through the prefab module asserts", []
			{
				World first;
				first.AddModule(Scene::CreatePrefabModule(std::filesystem::temp_directory_path()));
				World second;
				// Without the assert the missing file throws, which an uncaught exception would turn into the same abort.
				try
				{
					first.GetModule<Scene::PrefabModule>().Instantiate(second.AddLevel(), c_turret, nullptr);
				}
				catch (const std::runtime_error&)
				{
				}
			} },
	};

	// A failed assert ends the process, so every input gets its own one.
	void TestInvalidInput()
	{
		constexpr intptr_t c_abortExitCode = 3;
		char* path = nullptr;
		_get_pgmptr(&path);
		for (size_t i = 0; i < std::size(c_invalidInputs); i++)
		{
			Check(_spawnl(_P_WAIT, path, "SceneTests", std::to_string(i).c_str(), nullptr) == c_abortExitCode, c_invalidInputs[i].Name);
		}
	}
#endif
}

// In Debug, the argument is the index of an invalid input that has to end the process.
int main(int argumentCount, char* arguments[])
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

#if !defined(NDEBUG)
	if (argumentCount == 2)
	{
		FILE* ignored = nullptr;
		freopen_s(&ignored, "NUL", "w", stderr);
		c_invalidInputs[std::stoul(arguments[1])].Call();
		return EXIT_SUCCESS;
	}
	TestInvalidInput();
#endif

	try
	{
		TestComponents();
		TestTickQueries();
		TestStartBeforeUpdate();
		TestTickGroups();
		TestCreatedDuringFrame();
		TestInactive();
		TestEnabled();
		TestDestroyGameObject();
		TestDestroyComponent();
		TestOnDestroy();
		TestDeleteCount();
		TestWorldMatrix();
		TestSetParent();
		TestReflection();
		TestNoAllocationPerFrame();
		TestWorldOfLevel();
		TestModuleFramePoints();
		TestModuleBeginUpdate();
		TestPhaseTimes();
		TestModulesPerWorld();
		TestFindModule();
		TestModuleLifetime();
		TestSaveAndLoad();
		TestSaveAndLoadInterfaces();
		TestSavePointersToDestroyed();
		TestPropertyCompatibility();
		TestSaveAndLoadArrays();
		TestArrayCompatibility();
		TestSkippedProperties();
		TestHandWritten();
		TestLoadErrors();
		TestSaveErrors();
		TestTruncatedData();
		TestCorruptedData();
		TestFile();
		TestLoadedStartNextFrame();
		TestInstantiate();
		TestInstantiateStartsNextFrame();
		TestInstantiateErrors();
		TestSavePrefabErrors();
		TestSavePrefabLeavesOutDestroyed();
		TestSaveAndLoadPlacements();
		TestPlacementsFollowPrefab();
		TestPlacementRuntimeChanges();
		TestPlacementLoadErrors();
		TestPrefabModule();
		TestSaveSpawner();
		TestCollectLights();
		TestLightErrors();
		TestLoadLights();
		TestShadowLight();
		TestLoadShadowLight();
		TestSpotPointShadowLights();
		TestSpotShadowMaps(c_defaultLimits);
		TestLightLimits();
		TestLoadSpotPointShadowLights();
		TestFindEnvironment();
		TestLoadEnvironment();
		TestFindPostProcess();
		TestLoadPostProcess();
		TestFindBloomAndAutoExposure();
		TestLoadBloomAndAutoExposure();
		TestFindAmbientOcclusion();
		TestLoadAmbientOcclusion();
		TestFindDepthOfField();
		TestLoadDepthOfField();
		TestEnabledSettings();
		TestSaveEnabled();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
