// Reflected components for the tests: a probe that counts and logs its calls, parents and children, a component that asks for
// its game object too early, components with properties to save and load, one with interfaces, and one that copies a prefab.
#pragma once

#include "..\Scene\GameObject.h"
#include "..\Scene\PrefabModule.h"
#include "..\Scene\World.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace Testing
{
	// Every call of the probes with a label, in order.
	inline std::vector<std::string> g_log;

	// Outlives the probe, so that the calls can be checked after the World deleted it.
	struct Calls
	{
		int starts = 0;
		int updates = 0;
		int destroys = 0;
		float deltaSeconds = 0.0f;
	};

	// Counts its calls, logs them with its label and runs the actions that a test gives it.
	CLASS()
	class Probe : public Scene::Component
	{
		GENERATED_BODY()
	public:
		Probe(Calls& calls, std::string label, Scene::TickGroup tickGroup) : Component(tickGroup), m_calls(calls), m_label(std::move(label)) {}

		void Start() override
		{
			m_calls.starts++;
			Log("Start");
			if (onStart)
			{
				onStart();
			}
		}

		void Update(float deltaSeconds) override
		{
			m_calls.updates++;
			m_calls.deltaSeconds = deltaSeconds;
			Log("Update");
			if (onUpdate)
			{
				onUpdate();
			}
		}

		void OnDestroy() override
		{
			m_calls.destroys++;
			Log("OnDestroy");
			if (onDestroy)
			{
				onDestroy();
			}
		}

		std::function<void()> onStart;
		std::function<void()> onUpdate;
		std::function<void()> onDestroy;

	private:
		void Log(const char* call)
		{
			if (!m_label.empty())
			{
				g_log.push_back(m_label + "." + call);
			}
		}

		Calls& m_calls;
		std::string m_label;
	};

	CLASS()
	class Base : public Scene::Component
	{
		GENERATED_BODY()
	};

	CLASS()
	class Derived : public Base
	{
		GENERATED_BODY()
	public:
		explicit Derived(int number) : number(number) {}

		int number;
	};

	// Calls GetGameObject in its constructor, before the game object takes it.
	CLASS()
	class Early : public Scene::Component
	{
		GENERATED_BODY()
	public:
		Early() { GetGameObject(); }
	};

	// A parent and a child that both have a property named `shared`.
	CLASS()
	class Parent : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() int32_t shared = 1;
		PROPERTY() float parentOnly = 2.0f;
	};

	CLASS()
	class Child : public Parent
	{
		GENERATED_BODY()
	public:
		PROPERTY() int32_t shared = 3;
	};

	// Every type of property, and pointers to every kind of object in a level.
	CLASS()
	class AllTypes : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() bool flag = false;
		PROPERTY() int32_t signedNumber = -5;
		PROPERTY() uint32_t unsignedNumber = 7;
		PROPERTY() float scalar = 0.5f;
		PROPERTY() Math::Vector2 uv = { 1.0f, 2.0f };
		PROPERTY() Math::Vector3 position = { 1.0f, 2.0f, 3.0f };
		PROPERTY() Math::Vector4 color = { 0.1f, 0.2f, 0.3f, 0.4f };
		PROPERTY() Math::Quaternion rotation = { 0.0f, 0.0f, 0.0f, 1.0f };
		PROPERTY() std::string label = "initial";
		PROPERTY() Scene::GameObject* gameObject = nullptr;
		PROPERTY() Scene::Transform* transform = nullptr;
		PROPERTY() Scene::Component* component = nullptr;
		PROPERTY() AllTypes* other = nullptr;
		PROPERTY() Parent* parent = nullptr;
	};

	// An array of every type that an array can hold.
	CLASS()
	class Arrays : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::vector<bool> flags = { true };
		PROPERTY() std::vector<int32_t> signedNumbers = { -5 };
		PROPERTY() std::vector<uint32_t> unsignedNumbers = { 7 };
		PROPERTY() std::vector<float> scalars = { 0.5f };
		PROPERTY() std::vector<Math::Vector2> uvs = { { 1.0f, 2.0f } };
		PROPERTY() std::vector<Math::Vector3> positions = { { 1.0f, 2.0f, 3.0f } };
		PROPERTY() std::vector<Math::Vector4> colors = { { 0.1f, 0.2f, 0.3f, 0.4f } };
		PROPERTY() std::vector<Math::Quaternion> rotations = { { 0.0f, 0.0f, 0.0f, 1.0f } };
		PROPERTY() std::vector<std::string> labels = { "initial" };
	};

	class Named
	{
	public:
		virtual std::string Name() const = 0;

	protected:
		~Named() = default;
	};

	class Counted
	{
	public:
		virtual int32_t Count() const = 0;

	protected:
		~Counted() = default;
	};

	// A reflected parent with properties, two interfaces, and a pointer to its own class.
	CLASS()
	class Interfaced : public Parent, public Named, public Counted
	{
		GENERATED_BODY()
	public:
		std::string Name() const override { return label; }
		int32_t Count() const override { return count; }

		PROPERTY() std::string label = "initial";
		PROPERTY() int32_t count = 0;
		PROPERTY() Interfaced* other = nullptr;
	};

	// Logs its Start and Update calls with its label.
	CLASS()
	class Labeled : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override { g_log.push_back(label + ".Start"); }
		void Update(float) override { g_log.push_back(label + ".Update"); }

		PROPERTY() std::string label;
	};

	// Copies its prefab under its game object at Start, through the prefab module of the world.
	CLASS()
	class Spawner : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override
		{
			Scene::Level& level = GetGameObject().GetLevel();
			level.GetWorld().GetModule<Scene::PrefabModule>().Instantiate(level, prefab, &GetGameObject().transform);
		}

		PROPERTY() std::string prefab;
	};
}
