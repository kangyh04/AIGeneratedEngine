// Tests game objects, components, transforms, levels, the modules and the frame of a World, the reflection of the scene classes,
// and saving and loading levels. Prints every failed check and returns 1 if there is one.

#include "TestComponents.h"

#include "..\Scene\LevelFile.h"

#include <process.h>

#include <array>
#include <bit>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <limits>
#include <new>
#include <numbers>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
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
	using Reflection::PropertyType;
	using Scene::GameObject;
	using Scene::Level;
	using Scene::LevelFile;
	using Scene::TickGroup;
	using Scene::Transform;
	using Scene::World;
	using Testing::AllTypes;
	using Testing::Base;
	using Testing::Calls;
	using Testing::Child;
	using Testing::Derived;
	using Testing::g_log;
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
		int endUpdates = 0;
		int renders = 0;
		float deltaSeconds = 0.0f;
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
		Check(component->properties.empty() && transform->properties.size() == 3 && gameObject->properties.size() == 2,
			"the numbers of properties");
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
		AddProbe(doomed, calls, "Doomed");

		world.Update([]
		{
			g_log.push_back("time");
			return c_deltaSeconds;
		});
		CheckLog({ "M.BeginFrame", "time", "Pre.Start", "Last.Start", "Doomed.Start", "Pre.Update", "M.Simulate", "Doomed.Update",
			"Last.Update", "Doomed.OnDestroy", "M.EndUpdate", "M.Render" });
		Check(renderedGameObjects == 1, "Render comes after the deletes of the frame");
		CheckNear("delta seconds read after BeginFrame", calls.deltaSeconds, c_deltaSeconds, 0.0);
		CheckNear("delta seconds of Simulate", moduleCalls.deltaSeconds, c_deltaSeconds, 0.0);

		world.Update(c_deltaSeconds);
		Check(moduleCalls.beginFrames == 2 && moduleCalls.simulates == 2 && moduleCalls.endUpdates == 2 && moduleCalls.renders == 2,
			"every frame calls every point once");
		g_log.clear();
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

	constexpr uint32_t c_none = 0xFFFFFFFF;	// A root's parent, and a null pointer, in level data.

	// Level data written by hand, in the layout that LevelFile.cpp describes.
	struct Bytes
	{
		Bytes& UInt8(uint8_t value)
		{
			data.push_back(std::byte{ value });
			return *this;
		}

		Bytes& UInt32(uint32_t value)
		{
			for (size_t i = 0; i < sizeof(value); i++)
			{
				UInt8(static_cast<uint8_t>(value >> (CHAR_BIT * i)));
			}
			return *this;
		}

		Bytes& Float(float value) { return UInt32(std::bit_cast<uint32_t>(value)); }

		Bytes& String(std::string_view text)
		{
			UInt32(static_cast<uint32_t>(text.size()));
			for (const char c : text)
			{
				UInt8(static_cast<uint8_t>(c));
			}
			return *this;
		}

		Bytes& Property(std::string_view className, std::string_view name, PropertyType type, const Bytes& value)
		{
			String(className).String(name).UInt8(static_cast<uint8_t>(type)).UInt32(static_cast<uint32_t>(value.data.size()));
			data.insert(data.end(), value.data.begin(), value.data.end());
			return *this;
		}

		std::vector<std::byte> data;
	};

	// The identifier, the version and the number of game objects.
	Bytes LevelHeader(uint32_t gameObjectCount, uint32_t version = 1)
	{
		Bytes bytes;
		bytes.UInt8('C').UInt8('E').UInt8('L').UInt8('V').UInt32(version).UInt32(gameObjectCount);
		return bytes;
	}

	// Game objects with these parents, without properties or components.
	Bytes WithParents(std::initializer_list<uint32_t> parents)
	{
		Bytes bytes = LevelHeader(static_cast<uint32_t>(parents.size()));
		for (const uint32_t parent : parents)
		{
			bytes.UInt32(parent).UInt32(0).UInt32(0).UInt32(0);
		}
		return bytes;
	}

	// A game object with a component of this type without properties.
	Bytes OneComponent(std::string_view typeName)
	{
		Bytes bytes = LevelHeader(1);
		bytes.UInt32(c_none).UInt32(0).UInt32(0).UInt32(1).String(typeName).UInt32(0);
		return bytes;
	}

	// A game object with an AllTypes component that has one property. Its objects are the game object (0), its transform (1) and
	// the component (2).
	Bytes OneProperty(std::string_view name, PropertyType type, const Bytes& value)
	{
		Bytes bytes = LevelHeader(1);
		bytes.UInt32(c_none).UInt32(0).UInt32(0).UInt32(1).String("Testing::AllTypes").UInt32(1).Property("Testing::AllTypes", name, type, value);
		return bytes;
	}

	void CheckLoadFails(std::span<const std::byte> data, std::string_view reason, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		World world;
		world.AddLevel();
		std::string message;
		try
		{
			LevelFile::Load(world, data);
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
		values->label = "a label longer than the small string buffer";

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
		Check(values->label == "a label longer than the small string buffer" && labeled->label == "middle", "the strings");
		Check(child->shared == 30 && static_cast<const Parent&>(*child).shared == 10 && child->parentOnly == 20.0f,
			"a property and the one of the same name in the parent");
		Check(values->gameObject == &middle && values->transform == &leaf.transform && values->component == child &&
			values->other == second && values->parent == child, "pointers to a game object, a transform, components and a parent class");
		Check(second->other == values && second->component == second && second->gameObject == nullptr && second->parent == nullptr,
			"pointers back, to the component itself, and nullptr");

		Check(LevelFile::Save(loaded) == data, "saving the loaded level gives the same data");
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
		Bytes bytes = LevelHeader(1);
		bytes.UInt32(c_none);
		bytes.UInt32(0);	// No properties of the game object.
		bytes.UInt32(1).Property("Scene::Transform", "scale", PropertyType::Vector3, Bytes().Float(2.0f).Float(3.0f).Float(4.0f));
		bytes.UInt32(2);
		bytes.String("Testing::AllTypes").UInt32(5)
			.Property("Testing::AllTypes", "scalar", PropertyType::Float, Bytes().Float(9.0f))
			.Property("Testing::AllTypes", "flag", PropertyType::Int32, Bytes().UInt32(1))
			.Property("Testing::AllTypes", "removed", PropertyType::String, Bytes().String("gone"))
			.Property("Testing::Removed", "label", PropertyType::String, Bytes().String("from a removed class"))
			.Property("Testing::Child", "unsignedNumber", PropertyType::UInt32, Bytes().UInt32(99));
		bytes.String("Testing::Child").UInt32(4)
			.Property("Testing::Child", "shared", PropertyType::Int32, Bytes().UInt32(30))
			.Property("Testing::Parent", "shared", PropertyType::Int32, Bytes().UInt32(10))
			.Property("Testing::Child", "parentOnly", PropertyType::Float, Bytes().Float(-1.0f))
			.Property("Scene::Component", "shared", PropertyType::Int32, Bytes().UInt32(99));

		World world;
		Level& level = LevelFile::Load(world, bytes.data);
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
		Check(values->scalar == 9.0f, "a property whose class, name and type match loads");
		Check(!values->flag, "a property whose type changed is skipped");
		Check(values->label == "initial" && values->unsignedNumber == 7u && values->signedNumber == -5,
			"properties of other names and classes are skipped, and missing ones keep the initial values");
		Check(child->shared == 30 && static_cast<const Parent&>(*child).shared == 10,
			"properties of the same name in a class and its parent load into their own classes");
		Check(child->parentOnly == 2.0f, "a property saved with a class that does not declare it is skipped");
	}

	void TestLoadErrors()
	{
		CheckLoadFails({}, "the identifier", "no data");
		Bytes wrongIdentifier = WithParents({});
		wrongIdentifier.data[0] = std::byte{ 'X' };
		CheckLoadFails(wrongIdentifier.data, "identifier of a level", "another identifier");
		CheckLoadFails(LevelHeader(0, 2).data, "version is 2", "another version");

		CheckLoadFails(OneComponent("Testing::Missing").data, "no type Testing::Missing", "a type that does not exist");
		CheckLoadFails(OneComponent("Testing::Probe").data, "Testing::Probe has no public default constructor", "a type without a default constructor");
		CheckLoadFails(OneComponent("Scene::Transform").data, "Scene::Transform has no public default constructor", "a transform as a component");
		CheckLoadFails(OneComponent("Scene::GameObject").data, "Scene::GameObject is not a component", "a type that is not a component");

		CheckLoadFails(WithParents({ c_none, 2 }).data, "parent of the game object 1 is 2", "a parent out of range");
		CheckLoadFails(WithParents({ 0 }).data, "own ancestor", "a game object as its own parent");
		CheckLoadFails(WithParents({ c_none, 2, 1 }).data, "own ancestor", "two game objects as each other's parent");
		CheckLoadFails(WithParents({ 1, 2, 0, c_none }).data, "own ancestor", "a cycle of three parents");

		CheckLoadFails(OneProperty("other", PropertyType::Pointer, Bytes().UInt32(3)).data, "object 3, but the level has 3", "a pointer out of range");
		CheckLoadFails(OneProperty("transform", PropertyType::Pointer, Bytes().UInt32(0)).data, "a Scene::GameObject, which is not a Scene::Transform",
			"a pointer to an object of another type");
		CheckLoadFails(OneProperty("other", PropertyType::Pointer, Bytes().UInt32(1)).data, "a Scene::Transform, which is not a Testing::AllTypes",
			"a pointer to a transform as a component");

		Bytes longString = LevelHeader(1);
		longString.UInt32(c_none).UInt32(1).UInt32(0xFFFFFFF0);
		CheckLoadFails(longString.data, "a string needs 4294967280 bytes", "a string longer than the data");
		Bytes unknownType = LevelHeader(1);
		unknownType.UInt32(c_none).UInt32(1).String("Scene::GameObject").String("active").UInt8(200).UInt32(1).UInt8(0);
		CheckLoadFails(unknownType.data, "unknown type 200", "an unknown type of property");
		CheckLoadFails(OneProperty("flag", PropertyType::Bool, Bytes().UInt8(2)).data, "is 2 instead of 0 or 1", "a bool that is 2");
		CheckLoadFails(OneProperty("scalar", PropertyType::Float, Bytes().Float(1.0f).Float(2.0f)).data, "longer than its type", "a value that is too long");
		CheckLoadFails(OneProperty("signedNumber", PropertyType::Int32, Bytes().UInt8(1).UInt8(2)).data, "a number needs 4 bytes",
			"a value that is too short");
		Bytes valuePastEnd = LevelHeader(1);
		valuePastEnd.UInt32(c_none).UInt32(1).String("Scene::GameObject").String("active").UInt8(0).UInt32(1000).UInt8(1);
		CheckLoadFails(valuePastEnd.data, "a value needs 1000 bytes", "a value size beyond the data");
		Bytes trailing = WithParents({ c_none });
		trailing.UInt8(0);
		CheckLoadFails(trailing.data, "ends before the data", "data after the level");
	}

	void TestSaveErrors()
	{
		Calls calls;
		World world;
		Level& level = world.AddLevel();
		Level& otherLevel = world.AddLevel();
		AllTypes* const values = level.CreateGameObject("A")->AddComponent<AllTypes>();

		values->gameObject = otherLevel.CreateGameObject("Elsewhere");
		CheckSaveFails(level, "Testing::AllTypes::gameObject of the game object \"A\"", "a pointer to a game object of another level");
		values->gameObject = nullptr;

		AllTypes loose;
		values->other = &loose;
		CheckSaveFails(level, "Testing::AllTypes::other", "a pointer to a component outside every level");
		values->other = nullptr;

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
			LevelFile::SaveFile(level, folder.path / "level.bin");
			const Level& loaded = LevelFile::LoadFile(world, folder.path / "level.bin");
			Check(LevelFile::Save(loaded) == LevelFile::Save(level), "a level saved to a file loads the same");

			CheckThrows<std::runtime_error>([&] { LevelFile::LoadFile(world, folder.path / "missing.bin"); }, "loading a missing file throws");
			CheckThrows<std::runtime_error>([&] { LevelFile::SaveFile(level, folder.path / "missing folder" / "level.bin"); },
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

	// ---------------------------------------------------------------------------------------------------------------- Invalid input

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
		TestDestroyGameObject();
		TestDestroyComponent();
		TestOnDestroy();
		TestWorldMatrix();
		TestSetParent();
		TestReflection();
		TestNoAllocationPerFrame();
		TestWorldOfLevel();
		TestModuleFramePoints();
		TestModulesPerWorld();
		TestFindModule();
		TestModuleLifetime();
		TestSaveAndLoad();
		TestSavePointersToDestroyed();
		TestPropertyCompatibility();
		TestLoadErrors();
		TestSaveErrors();
		TestTruncatedData();
		TestCorruptedData();
		TestFile();
		TestLoadedStartNextFrame();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
