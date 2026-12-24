// Tests saving and loading the world (WorldSnapshot.h) and save slots (SaveModule.h): a scene of every module of the world that
// runs on after a load as it ran on after the save, to the bit, also with another broad phase and in the world it was saved from;
// snapshots that save to the same bytes after a load; Start that loads do not repeat; lenient reading of what this program lacks
// or does not know and of assets that changed; assets in text and in binary data, which are the same to a save; rejected data that
// leaves the world as it was; the playing position of sounds; floats that come back exactly; and slots: saving, listing, loading,
// deleting, names, failures, slots in text, cut and damaged slots and the file that a failed write keeps; what a FootPlacement
// follows; the active contexts of the input actions; and the intervals and phases of -frametimes (FrameTimes.h, PhaseTimes.h). Prints every failed check and returns 1 if there is one.

#include "TestComponents.h"

#include "..\Audio\AudioModule.h"
#include "..\Audio\AudioSource.h"
#include "..\Audio\MiniaudioOffline.h"
#include "..\Common\Base64.h"
#include "..\Common\Fingerprint.h"
#include "..\Common\FrameTimes.h"
#include "..\Common\PhaseTimes.h"
#include "..\Input\InputModule.h"
#include "..\Meshes\MeshFile.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Plugins\AI\AIModule.h"
#include "..\Plugins\AI\BehaviorTreeComponent.h"
#include "..\Plugins\AI\NavAgent.h"
#include "..\Plugins\AI\NavigationLeaves.h"
#include "..\Plugins\Animation\AnimationModule.h"
#include "..\Plugins\Animation\Animator.h"
#include "..\Plugins\Animation\InverseKinematics.h"
#include "..\Plugins\Particles\ParticleModule.h"
#include "..\Plugins\Particles\ParticleSystem.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\PrefabModule.h"
#include "..\Scene\SaveCheck.h"
#include "..\Scene\SaveModule.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <process.h>
#include <wrl/wrappers/corewrappers.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	using Math::Vector3;
	using Scene::GameObject;
	using Scene::Level;
	using Scene::World;
	using Scene::WorldSnapshot;
	using Bytes = std::vector<std::byte>;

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

	// Passes if the function throws a TException whose message contains every part.
	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, const std::string& expectation, std::initializer_list<std::string_view> parts = {},
		const std::source_location& location = std::source_location::current())
	{
		try
		{
			function();
		}
		catch (const TException& exception)
		{
			const std::string_view message = exception.what();
			const bool hasParts = std::ranges::all_of(parts, [&](std::string_view part) { return message.find(part) != std::string_view::npos; });
			Check(hasParts, std::format("{} (message: {})", expectation, message), location);
			return;
		}
		catch (const std::exception& exception)
		{
			Check(false, std::format("{} (threw another exception: {})", expectation, exception.what()), location);
			return;
		}
		Check(false, std::format("{} (did not throw)", expectation), location);
	}

	// Whether the snapshots are the same bytes; prints where they first differ.
	bool Same(const Bytes& actual, const Bytes& expected, std::string_view name)
	{
		if (actual == expected)
		{
			return true;
		}
		constexpr size_t c_context = 200;
		const size_t length = std::min(actual.size(), expected.size());
		size_t at = 0;
		while (at < length && actual[at] == expected[at])
		{
			at++;
		}
		const size_t from = at > c_context ? at - c_context : 0;
		const auto text = [&](const Bytes& bytes)
			{
				const size_t to = std::min(bytes.size(), at + c_context);
				return std::string(reinterpret_cast<const char*>(bytes.data()) + from, to - from);
			};
		std::printf("  %.*s: %zu and %zu bytes, first different at %zu:\n--- actual\n%s\n--- expected\n%s\n---\n", static_cast<int>(name.size()),
			name.data(), actual.size(), expected.size(), at, text(actual).c_str(), text(expected).c_str());
		return false;
	}

	// ------------------------------------------------------------------------------------------------------------- Files

	void WriteFile(const std::filesystem::path& path, std::string_view text)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		if (!file)
		{
			throw std::runtime_error(std::format("Cannot write {}.", path.string()));
		}
	}

	std::string ReadFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
		{
			throw std::runtime_error(std::format("Cannot read {}.", path.string()));
		}
		return std::string(std::istreambuf_iterator<char>(file), {});
	}

	// A folder of its own below the temporary folder, deleted at the end.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("SaveTests-{}-{}", _getpid(), s_count++))
		{
			std::filesystem::create_directories(path);
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		TemporaryFolder(const TemporaryFolder&) = delete;
		TemporaryFolder& operator=(const TemporaryFolder&) = delete;

		const std::filesystem::path path;

	private:
		static inline int s_count = 0;
	};

	// ------------------------------------------------------------------------------------------------------------- Assets

	constexpr std::string_view c_treePath = "AI/Patrol.json";
	constexpr std::string_view c_controllerPath = "Animations/Controller.json";
	constexpr std::string_view c_effectPath = "Particles/Sparks.json";
	constexpr std::string_view c_prefabPath = "Prefabs/Crate.json";

	constexpr std::string_view c_tree = R"({
  "format": "CustomEngine.BehaviorTree", "version": 1, "keys": [],
  "root": { "type": "patrol", "speed": 1 }
})";

	// Its child Body sways while the speed is low and sways wider while it is high, and hops on the trigger.
	constexpr std::string_view c_controller = R"({
  "format": "CustomEngine.AnimatorController", "version": 1,
  "parameters": [{ "name": "speed", "type": "float", "value": 0 }, { "name": "hop", "type": "trigger", "value": false }],
  "layers": [{
    "name": "Base", "blending": "override", "weight": 1, "mask": [], "defaultState": "Sway",
    "states": [
      {
        "name": "Sway",
        "blendTree": { "type": "1d", "parameter": "speed", "children": [
          { "clip": "Animations/Sway.json", "threshold": 0 }, { "clip": "Animations/SwayWide.json", "threshold": 1 }] },
        "transitions": [{ "to": "Hop", "duration": 0.15, "conditions": [{ "parameter": "hop", "mode": "set" }] }]
      },
      {
        "name": "Hop", "clip": "Animations/Hop.json",
        "transitions": [{ "to": "Sway", "duration": 0.3, "exitTime": 1, "conditions": [] }]
      }
    ],
    "anyStateTransitions": []
  }]
})";

	std::string Clip(float length, bool loop, std::string_view values)
	{
		return std::format(R"({{ "format": "CustomEngine.AnimationClip", "version": 1, "length": {}, "loop": {}, "tracks": [{{
  "kind": "transform", "target": "Body", "channel": "position", "interpolation": "linear",
  "times": [0, {}, {}], "values": {} }}] }})", length, loop, length / 2.0f, length, values);
	}

	constexpr std::string_view c_effect = R"({
  "format": "CustomEngine.ParticleEffect", "version": 1, "maxParticles": 64,
  "emitter": { "shape": "cone", "radius": 0.05, "angle": 40 },
  "rate": 14, "bursts": [{ "time": 0, "count": 6 }], "duration": 1.3, "loop": true,
  "lifetime": [0.5, 1], "speed": [0.2, 0.5], "gravity": -0.5,
  "colorOverLife": { "interpolation": "linear", "times": [0, 1], "values": [[1, 1, 1, 1], [1, 1, 1, 0]] },
  "sizeOverLife": { "interpolation": "linear", "times": [0, 1], "values": [0.02, 0.01] },
  "blend": "additive", "texture": "Particles/Spark.png", "sheet": { "columns": 1, "rows": 1, "animation": "off" },
  "collision": { "enabled": false }, "depthFade": { "enabled": false }, "castShadows": false
})";

	// A box that falls with a child that writes down what it hits and a child that the scene deletes.
	constexpr std::string_view c_prefab = R"({
  "format": "CustomEngine.Prefab", "version": 1,
  "gameObjects": [
    { "id": 0, "parent": null, "properties": { "Scene::GameObject": { "name": "Crate", "active": true } },
      "transform": { "id": 1, "properties": { "Scene::Transform": { "position": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } } },
      "components": [
        { "id": 2, "type": "Physics::BoxCollider", "properties": { "Physics::BoxCollider": { "size": [0.6, 0.6, 0.6] } } },
        { "id": 3, "type": "Physics::Rigidbody", "properties": { "Physics::Rigidbody": { "mass": 2 } } },
        { "id": 4, "type": "Testing::Journal", "properties": {} }] },
    { "id": 5, "parent": 0, "properties": { "Scene::GameObject": { "name": "Tag", "active": true } },
      "transform": { "id": 6, "properties": { "Scene::Transform": { "position": [0, 0.5, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } } },
      "components": [{ "id": 7, "type": "Testing::StartCounter", "properties": {} }] },
    { "id": 8, "parent": 0, "properties": { "Scene::GameObject": { "name": "Extra", "active": true } },
      "transform": { "id": 9, "properties": { "Scene::Transform": { "position": [0, 1, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] } } },
      "components": [] }]
})";

	void WriteAssets(const std::filesystem::path& root)
	{
		WriteFile(root / c_treePath, c_tree);
		WriteFile(root / c_controllerPath, c_controller);
		WriteFile(root / "Animations/Sway.json", Clip(2.0f, true, "[[-0.2, 0, 0], [0.2, 0, 0], [-0.2, 0, 0]]"));
		WriteFile(root / "Animations/SwayWide.json", Clip(2.0f, true, "[[-0.5, 0, 0], [0.5, 0, 0], [-0.5, 0, 0]]"));
		WriteFile(root / "Animations/Hop.json", Clip(0.5f, false, "[[0, 0, 0], [0, 0.4, 0], [0, 0, 0]]"));
		WriteFile(root / c_effectPath, c_effect);
		WriteFile(root / c_prefabPath, c_prefab);
	}

	// ------------------------------------------------------------------------------------------------------------- Worlds

	// Not a whole number of physics steps, so that the time that physics carries over changes from frame to frame.
	constexpr float c_frameSeconds = 1.0f / 45.0f;
	constexpr int c_framesBeforeSave = 60;
	constexpr int c_framesAfterSave = 150;
	constexpr Navigation::Settings c_navMeshSettings = { .cellSize = 0.1f, .cellHeight = 0.05f, .agentRadius = 0.2f, .agentHeight = 1.0f,
		.maxClimb = 0.2f, .maxSlopeDegrees = 45.0f };

	// The modules in the order of the app, without input, UI, graphics and spatial queries.
	void AddModules(World& world, const std::filesystem::path& assetRoot, Physics::BroadPhaseKind broadPhase = Physics::BroadPhaseKind::AabbTree,
		std::unique_ptr<Audio::AudioModule> audio = nullptr)
	{
		world.AddModule(Scene::CreatePrefabModule(assetRoot));
		AI::GameObjectLeafTypes leafTypes;
		AI::RegisterNavigationLeaves(leafTypes);
		world.AddModule(AI::CreateAIModule(world, assetRoot, c_navMeshSettings, std::move(leafTypes)));
		world.AddModule(Animation::CreateKeyframeAnimationModule(assetRoot));
		world.AddModule(Particles::CreateParticleModule(assetRoot));
		world.AddModule(Physics::CreateImpulsePhysicsModule(broadPhase, assetRoot));
		world.AddModule(audio != nullptr ? std::move(audio) : Audio::CreateNullAudioModule(assetRoot));
	}

	void Run(World& world, int frames)
	{
		for (int frame = 0; frame < frames; frame++)
		{
			world.Update(c_frameSeconds);
		}
	}

	GameObject* AddObject(Level& level, std::string name, const Vector3& position)
	{
		GameObject* const gameObject = level.CreateGameObject(std::move(name));
		gameObject->transform.position = position;
		return gameObject;
	}

	Physics::BoxCollider* AddBox(Level& level, std::string name, const Vector3& position, const Vector3& size)
	{
		Physics::BoxCollider* const box = AddObject(level, std::move(name), position)->AddComponent<Physics::BoxCollider>();
		box->size = size;
		return box;
	}

	GameObject* FindObject(const World& world, std::string_view name)
	{
		for (const std::unique_ptr<Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<GameObject>& gameObject : level->GetGameObjects())
			{
				if (gameObject->name == name)
				{
					return gameObject.get();
				}
			}
		}
		throw std::logic_error(std::format("The test world has no game object \"{}\".", name));
	}

	constexpr float c_boxSize = 0.5f;
	constexpr int c_stackedBoxes = 3;
	constexpr Vector3 c_stackPosition = { -3.0f, 0.0f, 0.0f };
	constexpr Vector3 c_platformPosition = { 1.0f, 0.5f, 4.0f };
	constexpr float c_platformThickness = 0.2f;
	constexpr Vector3 c_bulletPosition = { -3.0f, 0.1f, -4.0f };

	// A floor with: a stack of boxes in a trigger; a kinematic platform that moves through a trigger, with a box and a character
	// controller on it; a fast ball with continuous collision that the scene shoots at a thin wall after the save; an animator that
	// a controller drives and one that fades between clips; an agent that patrols between two waypoints by a behavior tree;
	// particles; a crate of a prefab with a changed property and a deleted child; and a second level.
	void BuildScene(World& world)
	{
		Level& level = world.AddLevel();
		AddBox(level, "Floor", { 0.0f, -0.1f, 0.0f }, { 20.0f, 0.2f, 20.0f });

		for (int i = 0; i < c_stackedBoxes; i++)
		{
			const float y = c_boxSize / 2.0f + static_cast<float>(i) * (c_boxSize + 0.01f);
			AddBox(level, std::format("Box{}", i), c_stackPosition + Vector3{ 0.0f, y, 0.0f }, { c_boxSize, c_boxSize, c_boxSize })->GetGameObject()
				.AddComponent<Physics::Rigidbody>();
		}
		Physics::BoxCollider* const zone = AddBox(level, "Zone", c_stackPosition + Vector3{ 0.0f, 0.75f, 0.0f }, { 1.5f, 1.5f, 1.5f });
		zone->trigger = true;
		zone->GetGameObject().AddComponent<Testing::Journal>();

		Physics::BoxCollider* const platform = AddBox(level, "Platform", c_platformPosition, { 2.0f, c_platformThickness, 2.0f });
		platform->GetGameObject().AddComponent<Physics::Rigidbody>()->kinematic = true;
		Testing::Mover* const mover = platform->GetGameObject().AddComponent<Testing::Mover>();
		mover->halfPath = 1.5f;
		mover->radiansPerSecond = 1.2f;
		Physics::BoxCollider* const gate = AddBox(level, "Gate", { 2.2f, 0.5f, 4.0f }, { 0.4f, 1.0f, 3.0f });
		gate->trigger = true;
		gate->GetGameObject().AddComponent<Testing::Journal>();

		// Carried by the friction of the platform, which moves it by the velocity that physics gives the kinematic body.
		AddBox(level, "Passenger", c_platformPosition + Vector3{ 0.6f, 0.25f, 0.6f }, { 0.3f, 0.3f, 0.3f })->GetGameObject()
			.AddComponent<Physics::Rigidbody>();

		GameObject* const character = AddObject(level, "Character", c_platformPosition + Vector3{ 0.0f, 0.75f, 0.0f });
		Physics::CharacterController* const controller = character->AddComponent<Physics::CharacterController>();
		controller->radius = 0.3f;
		controller->height = 1.2f;
		character->AddComponent<Testing::Walker>();

		AddBox(level, "Wall", { 1.0f, 1.0f, -4.0f }, { 0.1f, 2.0f, 2.0f });
		GameObject* const bullet = AddObject(level, "Bullet", c_bulletPosition);
		bullet->AddComponent<Physics::SphereCollider>()->radius = 0.1f;
		Physics::Rigidbody* const bulletBody = bullet->AddComponent<Physics::Rigidbody>();
		bulletBody->mass = 0.2f;
		bulletBody->continuous = true;
		Testing::Launcher* const launcher = bullet->AddComponent<Testing::Launcher>();
		launcher->launchFrame = c_framesBeforeSave + 5;
		launcher->velocity = { 60.0f, 0.0f, 0.0f };
		bullet->AddComponent<Testing::Journal>();

		GameObject* const puppet = AddObject(level, "Puppet", { 4.0f, 0.0f, -2.0f });
		AddObject(level, "Body", { 0.0f, 0.0f, 0.0f })->transform.SetParent(&puppet->transform);
		puppet->AddComponent<Animation::Animator>()->controller = c_controllerPath;
		puppet->AddComponent<Testing::Driver>()->hopFrames = 50;
		GameObject* const dancer = AddObject(level, "Dancer", { 4.0f, 0.0f, 0.0f });
		AddObject(level, "Body", { 0.0f, 0.0f, 0.0f })->transform.SetParent(&dancer->transform);
		dancer->AddComponent<Animation::Animator>();
		Testing::Dancer* const dance = dancer->AddComponent<Testing::Dancer>();
		dance->clip = "Animations/Sway.json";
		dance->wideClip = "Animations/SwayWide.json";

		GameObject* const waypointA = AddObject(level, "WaypointA", { -2.0f, 0.0f, 2.5f });
		GameObject* const waypointB = AddObject(level, "WaypointB", { 3.0f, 0.0f, -0.5f });
		waypointA->AddComponent<AI::Waypoint>()->next = waypointB;
		waypointB->AddComponent<AI::Waypoint>()->next = waypointA;
		GameObject* const guard = AddObject(level, "Guard", { -1.0f, 0.0f, 2.0f });
		guard->AddComponent<AI::NavAgent>();
		guard->AddComponent<AI::BehaviorTreeComponent>()->tree = c_treePath;

		AddObject(level, "Sparks", { 0.0f, 1.0f, -2.0f })->AddComponent<Particles::ParticleSystem>()->effect = c_effectPath;
		AddObject(level, "Counter", { 0.0f, 0.0f, 0.0f })->AddComponent<Testing::StartCounter>();

		GameObject& crate = world.GetModule<Scene::PrefabModule>().Instantiate(level, c_prefabPath, nullptr);
		crate.transform.position = { 3.0f, 0.5f, 2.0f };
		crate.GetComponent<Physics::Rigidbody>()->mass = 3.0f;
		for (Scene::Transform* const child : crate.transform.GetChildren())
		{
			if (child->GetGameObject().name == "Extra")
			{
				child->GetGameObject().Destroy();
			}
		}
		crate.GetComponent<Testing::Journal>()->watched = FindObject(world, "Counter")->GetComponent<Testing::StartCounter>();

		Level& second = world.AddLevel();
		AddObject(second, "Beacon", { 0.0f, 5.0f, 0.0f })->AddComponent<Testing::StartCounter>();
	}

	// After the frames before the save: a component that waits for Start.
	void AddWaiting(World& world)
	{
		FindObject(world, "Counter")->GetLevel().CreateGameObject("Late")->AddComponent<Testing::StartCounter>();
	}

	// ------------------------------------------------------------------------------------------------------------- JSON

	Json::Value Parse(const Bytes& bytes)
	{
		return Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), "test snapshot");
	}

	Bytes ToBytes(const Json::Value& value)
	{
		const std::string text = Json::Write(value);
		const auto bytes = std::as_bytes(std::span(text));
		return Bytes(bytes.begin(), bytes.end());
	}

	const Json::Value& Member(const Json::Value& value, std::string_view name)
	{
		const Json::Value* const member = value.Find(name);
		if (member == nullptr)
		{
			throw std::logic_error(std::format("The test JSON lacks \"{}\".", name));
		}
		return *member;
	}

	const Json::Array& Elements(const Json::Value& value)
	{
		if (value.AsArray() == nullptr)
		{
			throw std::logic_error("A test JSON value is not an array.");
		}
		return *value.AsArray();
	}

	template <Json::Number T>
	T Number(const Json::Value& value)
	{
		const std::optional<T> number = value.AsNumber<T>();
		if (!number)
		{
			throw std::logic_error("A test JSON value is not a number of the type.");
		}
		return *number;
	}

	using Edit = std::function<Json::Value(const Json::Value&)>;

	// A copy of the object with the member of the name replaced by what the edit makes of it, or added from null.
	Json::Value WithMember(const Json::Value& object, std::string_view name, const Edit& edit)
	{
		Json::Object members = *object.AsObject();
		for (Json::Member& member : members)
		{
			if (member.name == name)
			{
				member.value = edit(member.value);
				return members;
			}
		}
		members.push_back({ std::string(name), edit(Json::Value()) });
		return members;
	}

	Json::Value WithoutMember(const Json::Value& object, std::string_view name)
	{
		Json::Object members = *object.AsObject();
		std::erase_if(members, [&](const Json::Member& member) { return member.name == name; });
		return members;
	}

	Json::Value WithElements(const Json::Value& array, const Edit& edit)
	{
		Json::Array elements;
		for (const Json::Value& element : Elements(array))
		{
			elements.push_back(edit(element));
		}
		return elements;
	}

	Edit Set(Json::Value value)
	{
		return [value](const Json::Value&) { return value; };
	}

	std::string ObjectName(const Json::Value& gameObject)
	{
		return *Member(Member(Member(gameObject, "properties"), "Scene::GameObject"), "name").AsString();
	}

	// The snapshot with the game object of the name edited.
	Json::Value EditObject(const Json::Value& snapshot, std::string_view name, const Edit& edit)
	{
		return WithMember(snapshot, "levels", [&](const Json::Value& levels)
			{
				return WithElements(levels, [&](const Json::Value& level)
					{
						return WithMember(level, "gameObjects", [&](const Json::Value& gameObjects)
							{
								return WithElements(gameObjects, [&](const Json::Value& gameObject)
									{
										return ObjectName(gameObject) == name ? edit(gameObject) : gameObject;
									});
							});
					});
			});
	}

	// The snapshot with the component of the type of the game object of the name edited.
	Json::Value EditComponent(const Json::Value& snapshot, std::string_view object, std::string_view type, const Edit& edit)
	{
		return EditObject(snapshot, object, [&](const Json::Value& gameObject)
			{
				return WithMember(gameObject, "components", [&](const Json::Value& components)
					{
						return WithElements(components, [&](const Json::Value& component)
							{
								return *Member(component, "type").AsString() == type ? edit(component) : component;
							});
					});
			});
	}

	const Json::Value& FindObjectValue(const Json::Value& snapshot, std::string_view name)
	{
		for (const Json::Value& level : Elements(Member(snapshot, "levels")))
		{
			for (const Json::Value& gameObject : Elements(Member(level, "gameObjects")))
			{
				if (ObjectName(gameObject) == name)
				{
					return gameObject;
				}
			}
		}
		throw std::logic_error(std::format("The test snapshot has no game object \"{}\".", name));
	}

	const Json::Value& FindComponentValue(const Json::Value& snapshot, std::string_view object, std::string_view type)
	{
		for (const Json::Value& component : Elements(Member(FindObjectValue(snapshot, object), "components")))
		{
			if (*Member(component, "type").AsString() == type)
			{
				return component;
			}
		}
		throw std::logic_error(std::format("The test snapshot has no component {} on \"{}\".", type, object));
	}

	const Json::Value& ModuleState(const Json::Value& snapshot, std::string_view name)
	{
		return Member(Member(snapshot, "modules"), name);
	}

	// ------------------------------------------------------------------------------------------------------------- Continuity

	// What makes the continuity test meaningful: the state that the save has to carry is there in the snapshot at the save.
	void CheckSceneAtSave(const Json::Value& snapshot)
	{
		const Json::Value& physics = ModuleState(snapshot, "physics");
		Check(Number<float>(Member(physics, "unsimulatedSeconds")) > 0.0f, "physics carries time over at the save");
		Check(!Elements(Member(physics, "keptPoints")).empty(), "contacts keep impulses for warm starting at the save");
		bool triggerPair = false;
		bool contactPair = false;
		for (const Json::Value& pair : Elements(Member(physics, "pairs")))
		{
			const bool trigger = *Elements(pair)[1].AsBool();
			triggerPair = triggerPair || trigger;
			contactPair = contactPair || !trigger;
		}
		Check(triggerPair && contactPair, "physics has trigger and contact pairs at the save");
		bool onPlatform = false;
		for (const Json::Value& body : Elements(Member(physics, "bodies")))
		{
			onPlatform = onPlatform || !Member(body, "platformId").IsNull();
		}
		Check(onPlatform, "the character stands on the platform at the save");

		const Json::Value& agent = Member(FindComponentValue(snapshot, "Guard", "AI::NavAgent"), "saveState");
		Check(!Elements(Member(agent, "path")).empty(), "the agent follows a path at the save");
		const Json::Value& tree = Member(Member(FindComponentValue(snapshot, "Guard", "AI::BehaviorTreeComponent"), "saveState"), "tree");
		Check(*Elements(Member(tree, "running"))[0].AsBool(), "the patrol leaf runs at the save");
		Check(!Member(Elements(Member(tree, "leaves"))[0], "waypoint").IsNull(), "the patrol leaf has a waypoint at the save");

		const Json::Value& animator = Member(FindComponentValue(snapshot, "Puppet", "Animation::Animator"), "saveState");
		Check(!Member(animator, "controller").IsNull(), "the animator plays its controller at the save");
		const Json::Value& dancer = Member(FindComponentValue(snapshot, "Dancer", "Animation::Animator"), "saveState");
		Check(Elements(Member(Member(dancer, "clips"), "entries")).size() == 2, "the other animator fades between two clips at the save");
		const Json::Value& particles = Member(FindComponentValue(snapshot, "Sparks", "Particles::ParticleSystem"), "saveState");
		Check(*Member(Member(particles, "emitter"), "playing").AsBool(), "the particles play at the save");
		Check(!*Member(FindComponentValue(snapshot, "Late", "Testing::StartCounter"), "started").AsBool(),
			"a component waits for Start at the save");
		Check(!Elements(Member(snapshot, "prefabInstances")).empty(), "the crate is a prefab instance at the save");
	}

	// The snapshot at the save and one after each frame after it, so that state that the save lost shows also when the frames
	// after it would make up for it.
	struct Continuity
	{
		Bytes atSave;
		std::vector<Bytes> afterFrames;
	};

	std::vector<Bytes> RunFrames(World& world)
	{
		std::vector<Bytes> frames;
		for (int frame = 0; frame < c_framesAfterSave; frame++)
		{
			world.Update(c_frameSeconds);
			frames.push_back(WorldSnapshot::Save(world));
		}
		return frames;
	}

	// Whether the frames after a load run as those after the save ran; prints where they first differ.
	bool SameFrames(const std::vector<Bytes>& frames, const std::vector<Bytes>& expected, std::string_view name)
	{
		for (size_t frame = 0; frame < expected.size(); frame++)
		{
			if (!Same(frames[frame], expected[frame], std::format("{}, frame {} after the save", name, frame + 1)))
			{
				return false;
			}
		}
		return true;
	}

	Continuity RunScene(const std::filesystem::path& assetRoot, World& world)
	{
		AddModules(world, assetRoot);
		BuildScene(world);
		Run(world, c_framesBeforeSave);
		AddWaiting(world);
		Continuity continuity;
		continuity.atSave = WorldSnapshot::Save(world);
		continuity.afterFrames = RunFrames(world);
		return continuity;
	}

	void TestContinuity()
	{
		TemporaryFolder assets;
		WriteAssets(assets.path);
		World world;
		const Continuity continuity = RunScene(assets.path, world);
		CheckSceneAtSave(Parse(continuity.atSave));
		Check(continuity.atSave != continuity.afterFrames.back(), "the scene changes after the save");

		const std::vector<std::string>& bulletEntries = FindObject(world, "Bullet")->GetComponent<Testing::Journal>()->entries;
		Check(std::ranges::find(bulletEntries, "collisionEnter Wall") != bulletEntries.end(), "the fast ball hits the thin wall after the save");
		const std::vector<std::string>& gateEntries = FindObject(world, "Gate")->GetComponent<Testing::Journal>()->entries;
		Check(std::ranges::count(gateEntries, "triggerExit Platform") > 0, "the platform leaves the gate");

		for (const Physics::BroadPhaseKind broadPhase : { Physics::BroadPhaseKind::AabbTree, Physics::BroadPhaseKind::AllPairs,
			Physics::BroadPhaseKind::SweepAndPrune, Physics::BroadPhaseKind::Octree })
		{
			World loaded;
			AddModules(loaded, assets.path, broadPhase);
			WorldSnapshot::Load(loaded, continuity.atSave);
			Check(SameFrames(RunFrames(loaded), continuity.afterFrames, "loaded in another world"),
				std::format("another world with the broad phase {} runs on from the save as the world ran on", static_cast<int>(broadPhase)));
		}

		WorldSnapshot::Load(world, continuity.atSave);
		Check(SameFrames(RunFrames(world), continuity.afterFrames, "loaded in the same world"),
			"the world runs on from the save that it loads again as it ran on");
	}

	// The assets that the Release build converts into binary data are to a save those that the Debug build copies as text.
	void TestBinaryAssets()
	{
		TemporaryFolder texts;
		WriteAssets(texts.path);
		TemporaryFolder binaries;
		for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(texts.path))
		{
			if (entry.is_regular_file())
			{
				const std::string text = ReadFile(entry.path());
				const std::string data = Json::WriteBinary(Json::Parse(text, "test asset"));
				const std::filesystem::path asset = entry.path().lexically_relative(texts.path);
				WriteFile(binaries.path / asset, data);
				Check(data != text && Common::Fingerprint(data) == Common::Fingerprint(text),
					std::format("{} has the same fingerprint in text and in binary data", asset.string()));
			}
		}
		Check(Common::Fingerprint("[1, 2]") == Common::Fingerprint(" [1,2]") && Common::Fingerprint("[1, 2]") != Common::Fingerprint("[1, 3]"),
			"the fingerprint is that of the value");

		World textWorld;
		const Continuity continuity = RunScene(texts.path, textWorld);
		CheckSceneAtSave(Parse(continuity.atSave));
		World binaryWorld;
		const Continuity binaryContinuity = RunScene(binaries.path, binaryWorld);
		Check(Same(binaryContinuity.atSave, continuity.atSave, "saved with binary assets"), "the scene with binary assets saves to the same bytes");
		for (const std::filesystem::path& assetRoot : { binaries.path, texts.path })
		{
			World loaded;
			AddModules(loaded, assetRoot);
			WorldSnapshot::Load(loaded, assetRoot == binaries.path ? continuity.atSave : binaryContinuity.atSave);
			Check(SameFrames(RunFrames(loaded), continuity.afterFrames, "loaded with the other assets"),
				std::format("a world with {} assets runs on from a save with the others as the world ran on", assetRoot == binaries.path ? "binary" : "text"));
		}
	}

	void TestRoundTrip()
	{
		TemporaryFolder assets;
		WriteAssets(assets.path);
		World world;
		AddModules(world, assets.path);
		BuildScene(world);
		Run(world, c_framesBeforeSave);
		AddWaiting(world);
		const Bytes saved = WorldSnapshot::Save(world);

		// Loading reads no prefab file.
		std::filesystem::remove(assets.path / c_prefabPath);
		World loaded;
		AddModules(loaded, assets.path);
		WorldSnapshot::Load(loaded, saved);
		Check(Same(WorldSnapshot::Save(loaded), saved, "saved after a load"), "a loaded snapshot saves to the same bytes");
		WorldSnapshot::Load(loaded, saved);
		Check(Same(WorldSnapshot::Save(loaded), saved, "saved after a second load"), "a snapshot loaded over itself saves to the same bytes");

		World empty;
		AddModules(empty, assets.path);
		const Bytes emptySnapshot = WorldSnapshot::Save(empty);
		WorldSnapshot::Load(loaded, emptySnapshot);
		Check(loaded.GetLevels().empty(), "a snapshot of a world without levels leaves none");
		Check(Same(WorldSnapshot::Save(loaded), emptySnapshot, "saved after an empty load"), "an empty snapshot saves to the same bytes");
		Run(loaded, 1);
	}

	// ------------------------------------------------------------------------------------------------------------- Start

	void TestStart()
	{
		World world;
		Level& level = world.AddLevel();
		level.CreateGameObject("First")->AddComponent<Testing::StartCounter>();
		GameObject* const inactive = level.CreateGameObject("Inactive");
		inactive->active = false;
		inactive->AddComponent<Testing::StartCounter>();
		Testing::g_starts = 0;
		Testing::g_destroys = 0;
		Run(world, 1);
		Check(Testing::g_starts == 1, "the active counter starts");
		level.CreateGameObject("Second")->AddComponent<Testing::StartCounter>();
		const Bytes saved = WorldSnapshot::Save(world);

		World loaded;
		Testing::g_starts = 0;
		WorldSnapshot::Load(loaded, saved);
		Check(Testing::g_starts == 0 && Testing::g_destroys == 0, "a load calls no Start and no OnDestroy of the components it loads");
		Run(loaded, 1);
		Check(Testing::g_starts == 1, "the component that waited for Start at the save starts in the next frame, and only it");
		Check(FindObject(loaded, "First")->GetComponent<Testing::StartCounter>()->frames == 2, "a started component goes on from its frames");
		Check(!FindObject(loaded, "Inactive")->GetComponent<Testing::StartCounter>()->HasStarted(), "the inactive one still waits");

		Testing::g_starts = 0;
		WorldSnapshot::Load(loaded, saved);
		Check(Testing::g_destroys == 2 && Testing::g_starts == 0, "a load over a world ends the started components of its levels");
		Run(loaded, 1);
		Check(Testing::g_starts == 1, "after a load over a world, again only the waiting component starts");
		inactive->active = true;
		Run(world, 1);
		Check(Testing::g_starts == 3, "the worlds are apart: the other world starts its own");
	}

	// A snapshot keeps which components are enabled, started or not.
	void TestEnabled()
	{
		using Testing::StartCounter;
		World world;
		Level& level = world.AddLevel();
		StartCounter* const started = level.CreateGameObject("Started")->AddComponent<StartCounter>();
		level.CreateGameObject("Waiting")->AddComponent<StartCounter>()->enabled = false;
		level.CreateGameObject("Enabled")->AddComponent<StartCounter>();
		Run(world, 1);
		started->enabled = false;
		const Bytes saved = WorldSnapshot::Save(world);

		World loaded;
		WorldSnapshot::Load(loaded, saved);
		Check(WorldSnapshot::Save(loaded) == saved, "a loaded snapshot with components that are not enabled saves to the same bytes");
		const auto counter = [&](const char* name) { return FindObject(loaded, name)->GetComponent<StartCounter>(); };
		Check(!counter("Started")->enabled && !counter("Waiting")->enabled && counter("Enabled")->enabled, "a snapshot keeps which components are enabled");
		Testing::g_starts = 0;
		Run(loaded, 1);
		Check(Testing::g_starts == 0 && counter("Started")->HasStarted() && counter("Started")->frames == 1 && counter("Enabled")->frames == 2,
			"after a load only the enabled one goes on");
		counter("Started")->enabled = true;
		counter("Waiting")->enabled = true;
		Run(loaded, 1);
		Check(Testing::g_starts == 1 && counter("Started")->frames == 2 && counter("Waiting")->frames == 1,
			"enabled after a load, the started one goes on and the waiting one starts");
	}

	// Saving and loading happen between frames, when nothing waits to be deleted.
	void TestBetweenFrames()
	{
		World world;
		Level& level = world.AddLevel();
		Testing::Saver* const saver = level.CreateGameObject("Saver")->AddComponent<Testing::Saver>();
		Run(world, 1);
		Check(saver->message.find("between frames") != std::string::npos, "saving during an update is an error");
		const Bytes saved = WorldSnapshot::Save(world);

		GameObject* const doomed = level.CreateGameObject("Doomed");
		doomed->Destroy();
		CheckThrows<std::logic_error>([&] { WorldSnapshot::Save(world); }, "saving while a game object waits to be deleted is an error",
			{ "waits to be deleted" });
		Run(world, 1);
		WorldSnapshot::Save(world);
		saver->GetGameObject().GetComponents()[0]->Destroy();
		CheckThrows<std::logic_error>([&] { WorldSnapshot::Save(world); }, "saving while a component waits to be deleted is an error");
		world.RemoveLevel(level);
		CheckThrows<std::logic_error>([&] { WorldSnapshot::Save(world); }, "saving while a level waits to be deleted is an error");
		Run(world, 1);
		WorldSnapshot::Load(world, saved);
		Check(FindObject(world, "Saver")->GetComponent<Testing::Saver>() != nullptr, "the world loads after the deletes");
	}

	// ------------------------------------------------------------------------------------------------------------- Lenient

	void TestLenient()
	{
		TemporaryFolder assets;
		WriteAssets(assets.path);
		World world;
		AddModules(world, assets.path);
		BuildScene(world);
		Run(world, c_framesBeforeSave);
		FindObject(world, "Puppet")->GetComponent<Animation::Animator>()->speed = 1.5f;
		const Bytes saved = WorldSnapshot::Save(world);
		const Json::Value snapshot = Parse(saved);

		const auto load = [&](const Json::Value& edited)
			{
				auto loaded = std::make_unique<World>();
				AddModules(*loaded, assets.path);
				WorldSnapshot::Load(*loaded, ToBytes(edited));
				return loaded;
			};

		// Names that this program does not know are skipped.
		Json::Value edited = EditObject(snapshot, "Counter", [](const Json::Value& gameObject)
			{
				return WithMember(gameObject, "properties", [](const Json::Value& properties)
					{
						const Json::Value named = WithMember(properties, "Scene::GameObject", [](const Json::Value& values)
							{
								return WithMember(values, "nickname", Set("Counting"));
							});
						return WithMember(named, "Scene::Gone", Set(Json::Object{ { "value", 1 } }));
					});
			});
		edited = EditComponent(edited, "Counter", "Testing::StartCounter", [](const Json::Value& component)
			{
				return WithMember(component, "state", [](const Json::Value& state)
					{
						return WithMember(state, "Testing::StartCounter", [](const Json::Value& values)
							{
								return WithMember(values, "ghost", Set(2));
							});
					});
			});
		edited = WithMember(edited, "modules", [](const Json::Value& modules) { return WithMember(modules, "weather", Set(Json::Object{})); });
		edited = WithMember(edited, "comment", Set("unknown"));
		std::unique_ptr<World> loaded = load(edited);
		Check(Same(WorldSnapshot::Save(*loaded), saved, "loaded with unknown names"), "unknown members, classes and module states are skipped");

		// What the data lacks keeps its initial value.
		edited = EditComponent(snapshot, "Counter", "Testing::StartCounter", [](const Json::Value& component)
			{
				return WithMember(component, "state", Set(Json::Object{}));
			});
		edited = EditComponent(edited, "Zone", "Testing::Journal", [](const Json::Value& component) { return WithoutMember(component, "saveState"); });
		loaded = load(edited);
		Check(FindObject(*loaded, "Counter")->GetComponent<Testing::StartCounter>()->frames == 0, "a missing STATE() member keeps its initial value");
		Check(FindObject(*loaded, "Zone")->GetComponent<Testing::Journal>()->entries.empty(), "missing SaveState data leaves the list empty");
		Check(!FindObject(world, "Zone")->GetComponent<Testing::Journal>()->entries.empty(), "the saved list was not empty");

		// A component of a type that this program lacks is skipped, and pointers to it become null.
		edited = EditComponent(snapshot, "Counter", "Testing::StartCounter", [](const Json::Value& component)
			{
				return WithMember(component, "type", Set("Testing::Gone"));
			});
		loaded = load(edited);
		Check(FindObject(*loaded, "Counter")->GetComponents().empty(), "a component of an unknown type is skipped");
		Check(FindObject(*loaded, "Crate")->GetComponent<Testing::Journal>()->watched == nullptr, "a pointer to a skipped component is null");
		Check(FindObject(world, "Crate")->GetComponent<Testing::Journal>()->watched != nullptr, "the saved pointer was not null");
		Run(*loaded, 1);

		// Changed assets: those components start over as if they had just started, and keep their properties and STATE().
		WriteFile(assets.path / c_treePath, R"({ "format": "CustomEngine.BehaviorTree", "version": 1, "keys": [], "root": { "type": "patrol", "speed": 0.8 } })");
		std::string controller(c_controller);
		controller.replace(controller.find("\"duration\": 0.15"), std::string_view("\"duration\": 0.15").size(), "\"duration\": 0.2");
		WriteFile(assets.path / c_controllerPath, controller);
		std::string effect(c_effect);
		effect.replace(effect.find("\"rate\": 14"), std::string_view("\"rate\": 14").size(), "\"rate\": 20");
		WriteFile(assets.path / c_effectPath, effect);
		loaded = load(snapshot);
		const Json::Value resaved = Parse(WorldSnapshot::Save(*loaded));

		const Json::Value& tree = Member(Member(FindComponentValue(resaved, "Guard", "AI::BehaviorTreeComponent"), "saveState"), "tree");
		Check(Number<uint64_t>(Member(tree, "fingerprint")) == Common::Fingerprint(ReadFile(assets.path / c_treePath)), "the tree of the changed asset loads");
		Check(!*Elements(Member(tree, "running"))[0].AsBool() && Member(Elements(Member(tree, "leaves"))[0], "waypoint").IsNull(),
			"the tree of a changed asset starts over");
		const Json::Value& animator = Member(FindComponentValue(resaved, "Puppet", "Animation::Animator"), "saveState");
		const Json::Value& playback = Member(animator, "controller");
		Check(Number<uint64_t>(Member(playback, "fingerprint")) == Common::Fingerprint(controller), "the changed controller loads");
		const Json::Value& entry = Elements(Member(Member(Elements(Member(playback, "layers"))[0], "states"), "entries"))[0];
		Check(Number<float>(Member(entry, "time")) == 0.0f, "the animator of a changed controller starts over");
		Check(FindObject(*loaded, "Puppet")->GetComponent<Animation::Animator>()->speed == 1.5f, "the restarted animator keeps its properties");
		const Json::Value& driver = Member(Member(FindComponentValue(resaved, "Puppet", "Testing::Driver"), "state"), "Testing::Driver");
		Check(Number<uint32_t>(Member(driver, "m_frames")) == c_framesBeforeSave, "other components of the game object keep their state");
		const Json::Value& particles = Member(FindComponentValue(resaved, "Sparks", "Particles::ParticleSystem"), "saveState");
		Check(Number<uint64_t>(Member(particles, "fingerprint")) == Common::Fingerprint(effect), "the changed effect loads");
		Check(Number<float>(Member(Member(particles, "emitter"), "time")) == 0.0f, "the particles of a changed effect start over");
		const Json::Value& agent = Member(FindComponentValue(resaved, "Guard", "AI::NavAgent"), "saveState");
		Check(Same(ToBytes(agent), ToBytes(Member(FindComponentValue(snapshot, "Guard", "AI::NavAgent"), "saveState")), "agent"),
			"the agent, whose asset did not change, keeps its state");
		Run(*loaded, c_framesAfterSave);
	}

	// A particle system without its state in the snapshot starts over and takes the next free number: in its place in the list of
	// the module, or after the others when the list leaves it out. A system with its number cannot be left out.
	void TestRestartedParticles()
	{
		TemporaryFolder assets;
		WriteAssets(assets.path);
		World world;
		AddModules(world, assets.path);
		Level& level = world.AddLevel();
		for (const char* const name : { "A", "B", "C" })
		{
			AddObject(level, name, {})->AddComponent<Particles::ParticleSystem>()->effect = c_effectPath;
		}
		Run(world, c_framesBeforeSave);
		const Json::Value snapshot = Parse(WorldSnapshot::Save(world));
		const Json::Value& particles = Member(Member(snapshot, "modules"), "particles");
		const uint64_t nextInstance = Number<uint64_t>(Member(particles, "nextInstance"));
		const auto id = [&](std::string_view name) { return Member(FindComponentValue(snapshot, name, "Particles::ParticleSystem"), "id"); };
		const auto withoutState = [](const Json::Value& edited, std::string_view name)
			{
				return EditComponent(edited, name, "Particles::ParticleSystem", [](const Json::Value& component) { return WithoutMember(component, "saveState"); });
			};
		const auto withSystems = [](const Json::Value& edited, Json::Array systems)
			{
				return WithMember(edited, "modules", [&](const Json::Value& modules)
					{
						return WithMember(modules, "particles", [&](const Json::Value& state) { return WithMember(state, "systems", Set(systems)); });
					});
			};
		const auto load = [&](const Json::Value& edited)
			{
				auto loaded = std::make_unique<World>();
				AddModules(*loaded, assets.path);
				WorldSnapshot::Load(*loaded, ToBytes(edited));
				return loaded;
			};
		// The ids of the systems in the list of the module, and the numbers of A, B and C, as a load followed by a save gives them.
		const auto listed = [](const World& loaded)
			{
				const Json::Value resaved = Parse(WorldSnapshot::Save(loaded));
				std::vector<uint64_t> ids;
				for (const Json::Value& system : Elements(Member(Member(Member(resaved, "modules"), "particles"), "systems")))
				{
					ids.push_back(Number<uint64_t>(system));
				}
				return ids;
			};
		const auto number = [](const World& loaded, std::string_view name)
			{
				return FindObject(loaded, name)->GetComponent<Particles::ParticleSystem>()->GetInstance();
			};
		const uint64_t numberA = number(world, "A");
		const uint64_t numberC = number(world, "C");
		const uint64_t idA = Number<uint64_t>(id("A"));
		const uint64_t idB = Number<uint64_t>(id("B"));
		const uint64_t idC = Number<uint64_t>(id("C"));
		Check(Number<float>(Member(Member(Member(FindComponentValue(snapshot, "B", "Particles::ParticleSystem"), "saveState"), "emitter"), "time")) > 0.0f,
			"the system has run at the save");

		std::unique_ptr<World> loaded = load(withoutState(snapshot, "B"));
		Check(listed(*loaded) == std::vector<uint64_t>{ idA, idB, idC }, "a system without its state keeps its place in the list");
		Check(number(*loaded, "B") == nextInstance && number(*loaded, "A") == numberA && number(*loaded, "C") == numberC,
			"a system without its state takes the next number, and the others keep theirs");
		const Json::Value restarted = Parse(WorldSnapshot::Save(*loaded));
		const Json::Value& state = Member(FindComponentValue(restarted, "B", "Particles::ParticleSystem"), "saveState");
		Check(Number<float>(Member(Member(state, "emitter"), "time")) == 0.0f && *Member(Member(state, "emitter"), "playing").AsBool(),
			"a system without its state starts over and plays as it starts");
		Check(Number<uint64_t>(Member(state, "fingerprint")) == Common::Fingerprint(ReadFile(assets.path / c_effectPath)),
			"a system without its state takes the effect of its property");
		Check(Number<uint64_t>(Member(Member(Member(restarted, "modules"), "particles"), "nextInstance")) == nextInstance + 1,
			"the module numbers on after the system that started over");
		Run(*loaded, 1);

		loaded = load(withSystems(withoutState(snapshot, "B"), { id("A"), id("C") }));
		Check(listed(*loaded) == std::vector<uint64_t>{ idA, idC, idB }, "a system left out of the list comes after the others");
		Check(number(*loaded, "B") == nextInstance, "a system left out of the list takes the next number");

		Json::Value bare = WithMember(snapshot, "modules", [](const Json::Value& modules) { return WithoutMember(modules, "particles"); });
		for (const char* const name : { "A", "B", "C" })
		{
			bare = withoutState(bare, name);
		}
		loaded = load(bare);
		Check(listed(*loaded) == std::vector<uint64_t>{ idA, idB, idC } && number(*loaded, "A") == 0 && number(*loaded, "B") == 1 && number(*loaded, "C") == 2,
			"without the state of the module, the systems are numbered in the order of the snapshot");
		Run(*loaded, 1);

		const Bytes before = WorldSnapshot::Save(world);
		CheckThrows<std::runtime_error>([&] { WorldSnapshot::Load(world, ToBytes(withSystems(snapshot, { id("A"), id("C") }))); },
			"a list that leaves out a system with its number is rejected", { "systems", "\"B\"" });
		CheckThrows<std::runtime_error>([&]
			{
				Json::Value full = withoutState(snapshot, "B");
				full = WithMember(full, "modules", [](const Json::Value& modules)
					{
						return WithMember(modules, "particles", [](const Json::Value& state)
							{
								return WithMember(state, "nextInstance", Set(std::numeric_limits<uint64_t>::max()));
							});
					});
				WorldSnapshot::Load(world, ToBytes(full));
			}, "a next number that leaves none for a system that starts over is rejected", { "no numbers" });
		Check(Same(WorldSnapshot::Save(world), before, "after rejected loads"), "the rejected loads leave the world as it was");
	}

	// ------------------------------------------------------------------------------------------------------------- Rejected

	void TestRejected()
	{
		TemporaryFolder assets;
		WriteAssets(assets.path);
		World world;
		AddModules(world, assets.path);
		BuildScene(world);
		Run(world, c_framesBeforeSave);
		const Bytes before = WorldSnapshot::Save(world);
		const Json::Value snapshot = Parse(before);

		const auto checkRejected = [&](const Bytes& data, const std::string& expectation, std::initializer_list<std::string_view> parts,
			const std::source_location& location = std::source_location::current())
			{
				CheckThrows<std::runtime_error>([&] { WorldSnapshot::Load(world, data); }, expectation, parts, location);
				Check(Same(WorldSnapshot::Save(world), before, "after a rejected load"), expectation + ": the world stays as it was", location);
			};
		const auto bytes = [](std::string_view text)
			{
				const auto view = std::as_bytes(std::span(text));
				return Bytes(view.begin(), view.end());
			};

		checkRejected(Bytes(before.begin(), before.begin() + static_cast<std::ptrdiff_t>(before.size() / 2)), "a cut snapshot is rejected", { "Snapshot data" });
		checkRejected(bytes("not JSON"), "text that is not JSON is rejected", {});
		checkRejected(ToBytes(WithMember(snapshot, "format", Set("CustomEngine.Level"))), "another format is rejected", { "format" });
		checkRejected(ToBytes(WithMember(snapshot, "version", Set(2))), "another version is rejected", { "version" });
		checkRejected(ToBytes(WithoutMember(snapshot, "levels")), "a snapshot without levels is rejected", { "levels" });

		const Json::Value& counter = FindComponentValue(snapshot, "Counter", "Testing::StartCounter");
		const Json::Value& zone = FindComponentValue(snapshot, "Zone", "Testing::Journal");
		checkRejected(ToBytes(EditComponent(snapshot, "Zone", "Testing::Journal", [&](const Json::Value& component)
			{
				return WithMember(component, "id", Set(Member(counter, "id")));
			})), "two objects with the same id are rejected", { "id" });
		checkRejected(ToBytes(EditComponent(snapshot, "Zone", "Testing::Journal", [&](const Json::Value& component)
			{
				return WithMember(component, "state", [](const Json::Value& state)
					{
						return WithMember(state, "Testing::Journal", [](const Json::Value& values) { return WithMember(values, "m_lastOther", Set(999999)); });
					});
			})), "a pointer to an id that the snapshot lacks is rejected", { "999999" });
		checkRejected(ToBytes(EditObject(snapshot, "Floor", [&](const Json::Value& gameObject)
			{
				return WithMember(gameObject, "children", Set(Json::Array{ Member(zone, "id") }));
			})), "a child that is not a game object is rejected", {});
		checkRejected(ToBytes(EditComponent(snapshot, "Zone", "Testing::Journal", [](const Json::Value& component)
			{
				return WithMember(component, "saveState", Set(Json::Object{ { "entries", 3 } }));
			})), "state that a component rejects is rejected", { "entries" });
		checkRejected(ToBytes(WithMember(snapshot, "modules", [](const Json::Value& modules)
			{
				return WithMember(modules, "physics", [](const Json::Value& physics) { return WithMember(physics, "unsimulatedSeconds", Set(1.0f)); });
			})), "state that a module rejects is rejected", { "unsimulatedSeconds" });
		checkRejected(ToBytes(WithMember(snapshot, "modules", [](const Json::Value& modules)
			{
				return WithMember(modules, "physics", [](const Json::Value& physics) { return WithMember(physics, "bodies", Set(Json::Array{})); });
			})), "physics state that leaves out started bodies is rejected", {});
		checkRejected(ToBytes(EditComponent(snapshot, "Guard", "AI::NavAgent", [](const Json::Value& component)
			{
				return WithMember(component, "saveState", [](const Json::Value& state) { return WithMember(state, "nextCorner", Set(1000)); });
			})), "an agent past the end of its path is rejected", { "next corner" });
		checkRejected(ToBytes(EditComponent(snapshot, "Puppet", "Animation::Animator", [](const Json::Value& component)
			{
				return WithMember(component, "saveState", [](const Json::Value& state)
					{
						return WithMember(state, "controller", [](const Json::Value& controller)
							{
								return WithMember(controller, "path", Set("Animations/Missing.json"));
							});
					});
			})), "an asset that cannot be read rejects the load", { "Missing.json" });
		Run(world, 1);
	}

	// ------------------------------------------------------------------------------------------------------------- MeshInstances

	constexpr int c_tiles = 5;

	// Two rows of tiles at the objects of a game object each, and a ball that rolls along the first one.
	void BuildTiles(World& world)
	{
		Level& level = world.AddLevel();
		for (const auto& [name, z] : { std::pair("Tiles", 0.0f), std::pair("More tiles", 3.0f) })
		{
			Scene::MeshInstances* const tiles = AddBox(level, name, { 0.0f, -0.25f, z }, { 1.0f, 0.5f, 1.0f })->GetGameObject()
				.AddComponent<Scene::MeshInstances>();
			for (int i = 0; i < c_tiles; i++)
			{
				tiles->positions.push_back({ static_cast<float>(i - c_tiles / 2), 0.0f, 0.0f });
				tiles->rotations.push_back({ 0.0f, 0.0f, 0.0f, 1.0f });
				tiles->scales.push_back({ 1.0f, 1.0f, 1.0f });
			}
			tiles->castShadows = false;
		}
		GameObject* const ball = AddObject(level, "Ball", { -2.0f, 0.5f, 0.0f });
		ball->AddComponent<Physics::SphereCollider>()->radius = 0.25f;
		ball->AddComponent<Physics::Rigidbody>()->linearVelocity = { 2.0f, 0.0f, 0.0f };
	}

	// A save holds the arrays and a body at each object, a load runs on as the world ran on, and bodies at objects that the
	// MeshInstances does not have are rejected.
	void TestMeshInstances()
	{
		TemporaryFolder assets;
		World world;
		AddModules(world, assets.path);
		BuildTiles(world);
		Run(world, c_framesBeforeSave / 2);
		Continuity continuity;
		continuity.atSave = WorldSnapshot::Save(world);
		continuity.afterFrames = RunFrames(world);
		const Json::Value snapshot = Parse(continuity.atSave);

		const Json::Value& properties = Member(Member(FindComponentValue(snapshot, "Tiles", "Scene::MeshInstances"), "properties"),
			"Scene::MeshInstances");
		Check(Elements(Member(properties, "positions")).size() == c_tiles && Elements(Member(properties, "scales")).size() == c_tiles &&
			*Member(properties, "castShadows").AsBool() == false, "the save holds the arrays of the MeshInstances");
		std::vector<int> places;
		for (const Json::Value& body : Elements(Member(ModuleState(snapshot, "physics"), "bodies")))
		{
			const Json::Value* const place = body.Find("place");
			places.push_back(place != nullptr ? Number<int>(*place) : -1);
		}
		Check(places == std::vector<int>{ 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, -1 }, "the save holds a body at each object, and the ball without a place");
		Check(FindObject(world, "Ball")->transform.position.x > 0.0f, "the ball rolled over the tiles");

		World loaded;
		AddModules(loaded, assets.path);
		WorldSnapshot::Load(loaded, continuity.atSave);
		Check(Same(WorldSnapshot::Save(loaded), continuity.atSave, "tiles saved after a load"), "a loaded snapshot with tiles saves to the same bytes");
		Check(SameFrames(RunFrames(loaded), continuity.afterFrames, "tiles loaded in another world"),
			"a world with tiles runs on from the save as the world ran on");

		World target;
		AddModules(target, assets.path);
		BuildTiles(target);
		Run(target, 1);
		const Bytes before = WorldSnapshot::Save(target);
		const auto editBodies = [&](const std::function<Json::Value(const Json::Array&)>& edit)
			{
				return ToBytes(WithMember(snapshot, "modules", [&](const Json::Value& modules)
					{
						return WithMember(modules, "physics", [&](const Json::Value& physics)
							{
								return WithMember(physics, "bodies", [&](const Json::Value& bodies) { return edit(Elements(bodies)); });
							});
					}));
			};
		const auto checkRejected = [&](const Bytes& data, const std::string& expectation, const std::source_location& location = std::source_location::current())
			{
				CheckThrows<std::runtime_error>([&] { WorldSnapshot::Load(target, data); }, expectation, { "physics" }, location);
				Check(Same(WorldSnapshot::Save(target), before, "after a rejected load"), expectation + ": the world stays as it was", location);
			};
		checkRejected(editBodies([](const Json::Array& bodies)
			{
				Json::Array edited = bodies;
				edited[2] = WithoutMember(edited[2], "place");
				return edited;
			}), "a body of a collider at objects without a place is rejected");
		checkRejected(editBodies([](const Json::Array& bodies)
			{
				Json::Array edited = bodies;
				edited[10] = WithMember(edited[10], "place", Set(0));
				return edited;
			}), "a place of a game object without a MeshInstances is rejected");
		checkRejected(editBodies([](const Json::Array& bodies)
			{
				Json::Array edited = bodies;
				edited[4] = WithMember(edited[4], "place", Set(c_tiles));
				return edited;
			}), "a place past the objects is rejected");
		checkRejected(editBodies([](const Json::Array& bodies)
			{
				// One body more for the first collider and one less for the second one, each in order.
				Json::Array edited = bodies;
				edited[c_tiles] = WithMember(WithMember(edited[c_tiles], "collider", Set(Member(edited[0], "collider"))), "place", Set(c_tiles));
				for (int i = 1; i < c_tiles; i++)
				{
					edited[c_tiles + i] = WithMember(edited[c_tiles + i], "place", Set(i - 1));
				}
				return edited;
			}), "a place past the objects of its collider is rejected");
		checkRejected(editBodies([](const Json::Array& bodies)
			{
				Json::Array edited = bodies;
				edited[1] = WithMember(edited[1], "place", Set(2));
				edited[2] = WithMember(edited[2], "place", Set(1));
				return edited;
			}), "places out of order are rejected");
		checkRejected(editBodies([](const Json::Array& bodies)
			{
				Json::Array edited = bodies;
				edited.erase(edited.begin() + 3);
				return edited;
			}), "a missing object is rejected");
		// Without the bodies of the first tiles and the pairs, some of which name them.
		const Json::Value noTileBodies = WithMember(snapshot, "modules", [](const Json::Value& modules)
			{
				return WithMember(modules, "physics", [](const Json::Value& physics)
					{
						const Json::Array& bodies = Elements(Member(physics, "bodies"));
						return WithMember(WithMember(physics, "bodies", Set(Json::Array(bodies.begin() + c_tiles, bodies.end()))), "pairs",
							Set(Json::Array()));
					});
			});
		const Bytes noTiles = ToBytes(EditComponent(noTileBodies, "Tiles", "Scene::MeshInstances", [](const Json::Value& component)
			{
				return WithMember(component, "properties", [](const Json::Value& properties)
					{
						return WithMember(properties, "Scene::MeshInstances", [](const Json::Value& values)
							{
								Json::Value emptied = values;
								for (const char* const name : { "positions", "rotations", "scales" })
								{
									emptied = WithMember(emptied, name, Set(Json::Array()));
								}
								return emptied;
							});
					});
			}));
		CheckThrows<std::runtime_error>([&] { WorldSnapshot::Load(target, noTiles); }, "a collider started at a MeshInstances without objects is rejected",
			{ "\"Tiles\"", "which has none" });
		Check(Same(WorldSnapshot::Save(target), before, "after a rejected load without objects"),
			"a collider started at a MeshInstances without objects is rejected: the world stays as it was");
		Run(target, 1);
	}

	// A world without a MeshInstances saves its bodies without places.
	void TestSceneSnapshotPlaces()
	{
		TemporaryFolder assets;
		WriteAssets(assets.path);
		World world;
		const Bytes saved = RunScene(assets.path, world).atSave;
		Check(std::ranges::none_of(Elements(Member(ModuleState(Parse(saved), "physics"), "bodies")),
			[](const Json::Value& body) { return body.Find("place") != nullptr; }), "no body of the scene has a place");
	}

	// ------------------------------------------------------------------------------------------------------------- Audio

	constexpr uint32_t c_sampleRate = 48000;
	constexpr uint32_t c_mono = 1;
	constexpr size_t c_mixFrames = 4800;

	// A mono 16-bit WAV file of a second of a tone.
	std::string ToneWave()
	{
		constexpr uint32_t c_bytesPerSample = 2;
		constexpr uint32_t c_headerBytes = 36;
		constexpr float c_amplitude = 8000.0f;
		constexpr float c_hertz = 440.0f;
		std::string bytes;
		const auto append = [&](uint32_t value, int size)
			{
				for (int i = 0; i < size; i++)
				{
					bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
				}
			};
		const uint32_t dataBytes = c_sampleRate * c_bytesPerSample;
		bytes += "RIFF";
		append(c_headerBytes + dataBytes, 4);
		bytes += "WAVEfmt ";
		append(16, 4);
		append(1, 2);
		append(c_mono, 2);
		append(c_sampleRate, 4);
		append(c_sampleRate * c_bytesPerSample, 4);
		append(c_bytesPerSample, 2);
		append(16, 2);
		bytes += "data";
		append(dataBytes, 4);
		for (uint32_t i = 0; i < c_sampleRate; i++)
		{
			const float sample = c_amplitude * std::sin(2.0f * std::numbers::pi_v<float> * c_hertz * static_cast<float>(i) / c_sampleRate);
			append(static_cast<uint16_t>(static_cast<int16_t>(sample)), 2);
		}
		return bytes;
	}

	void TestAudio()
	{
		TemporaryFolder assets;
		WriteFile(assets.path / "Sounds/Tone.wav", ToneWave());
		const auto makeWorld = [&](World& world, bool offline)
			{
				world.AddModule(offline ? Audio::CreateOfflineMiniaudioModule(assets.path, c_sampleRate, c_mono) : Audio::CreateNullAudioModule(assets.path));
			};
		World world;
		makeWorld(world, true);
		Level& level = world.AddLevel();
		Audio::AudioSource* const playing = level.CreateGameObject("Playing")->AddComponent<Audio::AudioSource>();
		playing->clip = "Sounds/Tone.wav";
		playing->loop = true;
		playing->playOnStart = true;
		Audio::AudioSource* const silent = level.CreateGameObject("Silent")->AddComponent<Audio::AudioSource>();
		silent->clip = "Sounds/Tone.wav";
		Run(world, 1);
		std::vector<float> mix(c_mixFrames * c_mono);
		Audio::MixOffline(world.GetModule<Audio::AudioModule>(), mix);
		world.GetModule<Audio::AudioModule>().SetGroupVolume(Audio::AudioGroup::Music, 0.25f);
		silent->Play();
		const Bytes saved = WorldSnapshot::Save(world);

		const Json::Value snapshot = Parse(saved);
		const Json::Value& audio = ModuleState(snapshot, "audio");
		const Json::Array& sources = Elements(Member(audio, "sources"));
		Check(sources.size() == 2, "the module saves both sources");
		bool movedOn = false;
		for (const Json::Value& source : sources)
		{
			movedOn = movedOn || Number<uint64_t>(Member(source, "cursor")) > 0;
			Check(*Member(source, "playing").AsBool(), "a source that plays or is about to play saves that it plays");
		}
		Check(movedOn, "the playing source saves where it is");

		World loaded;
		makeWorld(loaded, true);
		WorldSnapshot::Load(loaded, saved);
		Check(Same(WorldSnapshot::Save(loaded), saved, "audio after a load"), "the sources go on from where they were, and the groups as they were");
		Check(loaded.GetModule<Audio::AudioModule>().GetGroupVolume(Audio::AudioGroup::Music) == 0.25f, "the group volume loads");
		Run(loaded, 1);
		Check(FindObject(loaded, "Playing")->GetComponent<Audio::AudioSource>()->IsPlaying(), "the playing source plays on after the load");
		Audio::MixOffline(loaded.GetModule<Audio::AudioModule>(), mix);

		World null;
		makeWorld(null, false);
		WorldSnapshot::Load(null, saved);
		const Bytes nullSaved = WorldSnapshot::Save(null);
		Check(null.GetModule<Audio::AudioModule>().GetGroupVolume(Audio::AudioGroup::Music) == 0.25f, "the null module loads the group volumes");
		World fromNull;
		makeWorld(fromNull, true);
		WorldSnapshot::Load(fromNull, nullSaved);
		Run(fromNull, 1);
		Check(!FindObject(fromNull, "Playing")->GetComponent<Audio::AudioSource>()->IsPlaying(),
			"sources of a snapshot of the null module start silent");
	}

	// ------------------------------------------------------------------------------------------------------------- Floats

	void TestFloats()
	{
		std::vector<float> values = { 0.0f, -0.0f, 0.1f, 1.0f / 3.0f, std::numbers::pi_v<float>, 16777217.0f, std::numeric_limits<float>::min(),
			std::numeric_limits<float>::denorm_min(), std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest(),
			std::numeric_limits<float>::epsilon(), std::nextafter(1.0f, 2.0f), std::nextafter(0.1f, 0.0f) };
		constexpr int c_randomFloats = 100000;
		std::mt19937 random(1);
		while (values.size() < c_randomFloats)
		{
			const float value = std::bit_cast<float>(static_cast<uint32_t>(random()));
			if (std::isfinite(value))
			{
				values.push_back(value);
			}
		}
		const Json::Value written = Json::Array(values.begin(), values.end());
		const Json::Value read = Json::Parse(Json::Write(written), "floats");
		const Json::Array& numbers = Elements(read);
		size_t different = 0;
		for (size_t i = 0; i < values.size(); i++)
		{
			const std::optional<float> number = numbers[i].AsNumber<float>();
			different += !number || std::bit_cast<uint32_t>(*number) != std::bit_cast<uint32_t>(values[i]);
		}
		Check(different == 0, std::format("every float comes back to the bit ({} of {} did not)", different, values.size()));

		World world;
		Level& level = world.AddLevel();
		Physics::Rigidbody* const body = level.CreateGameObject("Body")->AddComponent<Physics::Rigidbody>();
		body->linearVelocity = { std::numeric_limits<float>::denorm_min(), -0.0f, std::nextafter(0.1f, 1.0f) };
		World loaded;
		WorldSnapshot::Load(loaded, WorldSnapshot::Save(world));
		const Vector3 velocity = FindObject(loaded, "Body")->GetComponent<Physics::Rigidbody>()->linearVelocity;
		Check(std::bit_cast<uint32_t>(velocity.x) == std::bit_cast<uint32_t>(body->linearVelocity.x) &&
			std::bit_cast<uint32_t>(velocity.y) == std::bit_cast<uint32_t>(body->linearVelocity.y) &&
			std::bit_cast<uint32_t>(velocity.z) == std::bit_cast<uint32_t>(body->linearVelocity.z), "STATE() floats come back to the bit");
		body->linearVelocity.x = std::numeric_limits<float>::infinity();
		CheckThrows<std::runtime_error>([&] { WorldSnapshot::Save(world); }, "a float that is not finite cannot be saved");
	}

	// ------------------------------------------------------------------------------------------------------------- Slots

	std::vector<std::string> FolderFiles(const std::filesystem::path& folder)
	{
		std::vector<std::string> files;
		for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder))
		{
			files.push_back(entry.path().filename().string());
		}
		std::ranges::sort(files);
		return files;
	}

	bool IsUtcTime(std::string_view text)
	{
		constexpr std::string_view c_pattern = "0000-00-00T00:00:00Z";
		if (text.size() != c_pattern.size())
		{
			return false;
		}
		for (size_t i = 0; i < text.size(); i++)
		{
			if (c_pattern[i] == '0' ? (text[i] < '0' || text[i] > '9') : text[i] != c_pattern[i])
			{
				return false;
			}
		}
		return true;
	}

	struct SlotWorld
	{
		explicit SlotWorld(const std::filesystem::path& folder) : level(world.AddLevel())
		{
			world.AddModule(Scene::CreateSaveModule(folder));
			level.CreateGameObject("Counter")->AddComponent<Testing::StartCounter>();
		}

		Scene::SaveModule& Saves() const { return world.GetModule<Scene::SaveModule>(); }
		uint32_t Frames() const { return FindObject(world, "Counter")->GetComponent<Testing::StartCounter>()->frames; }

		World world;
		Level& level;
	};

	void TestBase64()
	{
		const auto bytes = [](std::string_view text) { const auto span = std::as_bytes(std::span(text)); return Bytes(span.begin(), span.end()); };
		// RFC 4648, section 10.
		const std::pair<std::string_view, std::string_view> vectors[] = { { "", "" }, { "f", "Zg==" }, { "fo", "Zm8=" }, { "foo", "Zm9v" },
			{ "foob", "Zm9vYg==" }, { "fooba", "Zm9vYmE=" }, { "foobar", "Zm9vYmFy" } };
		for (const auto& [plain, encoded] : vectors)
		{
			Check(Common::EncodeBase64(bytes(plain)) == encoded, std::format("\"{}\" encodes to \"{}\"", plain, encoded));
			Check(Common::DecodeBase64(encoded) == bytes(plain), std::format("\"{}\" decodes to \"{}\"", encoded, plain));
		}
		Bytes all(256);
		for (size_t i = 0; i < all.size(); i++)
		{
			all[i] = static_cast<std::byte>(i);
		}
		Check(Common::DecodeBase64(Common::EncodeBase64(all)) == all, "every byte value goes through base64");
		for (const std::string_view wrong : { "Zg=", "Zg", "Z===", "Zm9v=", "Zg==Zg==", "Zm 8", "Zm8=Zm8=", "Zh==", "Zm9=", "=AAA", "Zm\x80v" })
		{
			Check(!Common::DecodeBase64(wrong), std::format("\"{}\" is not base64", wrong));
		}
	}

	void TestSlots()
	{
		TemporaryFolder temporary;
		const std::filesystem::path folder = temporary.path / "Saves";
		SlotWorld slots(folder);
		Scene::SaveModule& saves = slots.Saves();
		Check(saves.ListSlots().empty(), "a folder that does not exist lists no slots");
		Check(!saves.GetLastResult(), "there is no result before the first request");

		Run(slots.world, 3);
		saves.RequestSave("Slot_1", "Chapter 1", "1.0.0");
		Check(!std::filesystem::exists(folder), "a save waits for the end of the frame");
		CheckThrows<std::logic_error>([&] { saves.RequestLoad("Slot_1"); }, "a request while another waits is an error", { "Slot_1" });
		Run(slots.world, 1);
		const std::optional<Scene::SaveResult>& result = saves.GetLastResult();
		Check(result && result->request == Scene::SaveRequest::Save && result->slot == "Slot_1" && result->succeeded && result->error.empty(),
			"the save succeeds");
		Check(FolderFiles(folder) == std::vector<std::string>{ "Slot_1.json" }, "a save to a new slot leaves only its file");
		const std::string first = ReadFile(folder / "Slot_1.json");
		const Json::Value firstFile = Json::Parse(first, "slot");
		Check(Same(ToBytes(Member(firstFile, "world")), WorldSnapshot::Save(slots.world), "slot world"), "the slot holds the world at the end of the frame");
		Check(*Member(firstFile, "format").AsString() == "CustomEngine.SaveSlot" && Member(firstFile, "thumbnail").IsNull(), "the slot file has its format");

		std::vector<Scene::SlotInfo> listed = saves.ListSlots();
		Check(listed.size() == 1 && listed[0].name == "Slot_1" && listed[0].summary == "Chapter 1" && listed[0].gameVersion == "1.0.0" &&
			IsUtcTime(listed[0].savedAt) && listed[0].error.empty(), std::format("the slot lists with its data (saved at {})",
				listed.empty() ? "" : listed[0].savedAt));

		// Over a slot file that exists.
		Run(slots.world, 2);
		saves.RequestSave("Slot_1", "Chapter 2", "1.0.1");
		Run(slots.world, 1);
		Check(saves.GetLastResult()->succeeded, "a save over a slot succeeds");
		Check(FolderFiles(folder) == std::vector<std::string>{ "Slot_1.json" }, "a save over a slot leaves only its file");
		const std::string second = ReadFile(folder / "Slot_1.json");
		Check(second != first && Number<uint32_t>(Member(Member(Member(FindComponentValue(Member(Json::Parse(second, "slot"), "world"), "Counter",
			"Testing::StartCounter"), "state"), "Testing::StartCounter"), "frames")) == slots.Frames(), "the save replaces the slot");
		Check(saves.ListSlots()[0].summary == "Chapter 2", "the slot lists with its new data");

		// Loading.
		const uint32_t savedFrames = slots.Frames();
		Run(slots.world, 5);
		saves.RequestLoad("Slot_1");
		Run(slots.world, 1);
		Check(saves.GetLastResult()->request == Scene::SaveRequest::Load && saves.GetLastResult()->succeeded, "the load succeeds");
		Check(slots.Frames() == savedFrames, "the load puts the world back at the end of the frame");
		Run(slots.world, 1);
		Check(slots.Frames() == savedFrames + 1, "the loaded world runs on");

		// Names.
		const std::string longest(Scene::c_maxSlotNameLength, 'a');
		for (const std::string& name : { std::string(".."), std::string("a/b"), std::string("a\\b"), std::string(), longest + "a",
			std::string("\xEC\xA0\x80\xEC\x9E\xA5"), std::string("a b"), std::string("a.json"), std::string("C:"), std::string("NUL"),
			std::string("con"), std::string("Com1"), std::string("lpt9"), std::string("aux"), std::string("Prn") })
		{
			CheckThrows<std::invalid_argument>([&] { saves.RequestSave(name, "", ""); }, std::format("saving to \"{}\" is rejected", name));
			CheckThrows<std::invalid_argument>([&] { saves.RequestLoad(name); }, std::format("loading \"{}\" is rejected", name));
			CheckThrows<std::invalid_argument>([&] { saves.DeleteSlot(name); }, std::format("deleting \"{}\" is rejected", name));
		}
		saves.RequestSave(longest, "longest", "1");
		Run(slots.world, 1);
		Check(saves.GetLastResult()->succeeded && std::filesystem::exists(folder / (longest + ".json")), "a name of the longest length saves");
		for (const std::string_view name : { "COM0", "CONSOLE", "NUL_1", "LPT10", "Nul-" })
		{
			saves.RequestSave(name, "", "");
			Run(slots.world, 1);
			Check(saves.GetLastResult()->succeeded && std::filesystem::is_regular_file(folder / (std::string(name) + ".json")),
				std::format("a name like that of a device, \"{}\", saves to a file", name));
			saves.DeleteSlot(name);
		}
		Scene::CheckSlotName("TechDemo", "game folder");
		CheckThrows<std::invalid_argument>([] { Scene::CheckSlotName("Tech Demo", "game folder"); }, "a game folder name with a space is rejected",
			{ "game folder", "Tech Demo" });
		CheckThrows<std::invalid_argument>([] { Scene::CheckSlotName("Nul", "game folder"); }, "a game folder named after a device is rejected",
			{ "game folder", "Windows device" });

		// Failed loads end only the request and leave the world as it was.
		const uint32_t framesBeforeMissing = slots.Frames();
		saves.RequestLoad("Missing");
		Run(slots.world, 1);
		Check(!saves.GetLastResult()->succeeded && saves.GetLastResult()->error.find("Missing.json") != std::string::npos,
			"loading a slot without a file fails");
		Check(slots.Frames() == framesBeforeMissing + 1, "a failed load leaves the world");
		WriteFile(folder / "Broken.json", "{ \"format\": ");
		saves.RequestLoad("Broken");
		const uint32_t framesBeforeBroken = slots.Frames();
		Run(slots.world, 1);
		Check(!saves.GetLastResult()->succeeded && saves.GetLastResult()->error.find("Broken.json") != std::string::npos,
			"loading a broken slot fails");
		Check(slots.Frames() == framesBeforeBroken + 1, "a broken slot leaves the world");
		WriteFile(folder / "Other.json", R"({ "format": "CustomEngine.Level", "version": 1 })");
		saves.RequestLoad("Other");
		Run(slots.world, 1);
		Check(!saves.GetLastResult()->succeeded && saves.GetLastResult()->error.find("format") != std::string::npos,
			"loading a file of another format fails");
		WriteFile(folder / "Newer.json", Json::WriteBinary(WithMember(Json::Parse(ReadFile(folder / "Slot_1.json"), "slot"), "version", Set(2))));
		saves.RequestLoad("Newer");
		Run(slots.world, 1);
		Check(!saves.GetLastResult()->succeeded, "loading a slot of another version fails");

		WriteFile(folder / "notes.txt", "not a slot");
		WriteFile(folder / "a.b.json", "{}");
		listed = saves.ListSlots();
		std::vector<std::string> names;
		for (const Scene::SlotInfo& slot : listed)
		{
			names.push_back(slot.name);
		}
		Check(names == std::vector<std::string>{ "Broken", "Newer", "Other", "Slot_1", longest }, "the list holds the slot files by name, and nothing else");
		Check(!listed[0].error.empty() && listed[0].savedAt.empty() && !listed[1].error.empty() && !listed[2].error.empty() && listed[3].error.empty(),
			"slots that cannot be read list with their errors");

		// A write that fails keeps the slot file as it was.
		const std::string kept = ReadFile(folder / "Slot_1.json");
		{
			const Microsoft::WRL::Wrappers::FileHandle locked(CreateFileW((folder / "Slot_1.json").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL, nullptr));
			Check(locked.IsValid(), "the test opens the slot file without sharing");
			saves.RequestSave("Slot_1", "Chapter 3", "1.0.2");
			Run(slots.world, 1);
			Check(!saves.GetLastResult()->succeeded && saves.GetLastResult()->error.find("Slot_1.json") != std::string::npos,
				std::format("a save that cannot replace the slot file fails ({})", saves.GetLastResult()->error));
		}
		Check(ReadFile(folder / "Slot_1.json") == kept, "a failed save keeps the slot file");
		const std::vector<std::string> files = FolderFiles(folder);
		Check(std::ranges::none_of(files, [](const std::string& file) { return file.ends_with(".tmp") || file.ends_with(".bak"); }),
			"a failed save leaves no other file");

		// Thumbnails: only for the frame of the save.
		const Sprites::Image image = { 2, 1, { std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 255 }, std::byte{ 40 },
			std::byte{ 50 }, std::byte{ 60 }, std::byte{ 255 } } };
		const Bytes png = Sprites::EncodeOpaquePng(image);
		Check(!saves.IsSavePending(), "no save waits");
		saves.SetThumbnail(image);
		Run(slots.world, 1);
		saves.RequestSave("Pictured", "", "");
		Check(saves.IsSavePending(), "a save waits for the end of the frame");
		Run(slots.world, 1);
		Check(Member(Json::Parse(ReadFile(folder / "Pictured.json"), "slot"), "thumbnail").IsNull(),
			"a thumbnail of an earlier frame is dropped at its end");
		saves.RequestSave("Pictured", "", "");
		saves.SetThumbnail(image);
		Run(slots.world, 1);
		Check(!saves.IsSavePending(), "the save ended");
		Check(*Member(Json::Parse(ReadFile(folder / "Pictured.json"), "slot"), "thumbnail").AsString() == Common::EncodeBase64(png),
			"the slot holds a PNG of the frame of the save in base64");
		const auto pictured = [&]
			{
				for (Scene::SlotInfo& slot : saves.ListSlots())
				{
					if (slot.name == "Pictured")
					{
						return slot;
					}
				}
				throw std::logic_error("The slot Pictured is not listed.");
			};
		Check(pictured().thumbnail == png && pictured().error.empty(), "the slot lists with its thumbnail");
		saves.RequestLoad("Pictured");
		Check(!saves.IsSavePending(), "a load is not a save");
		Run(slots.world, 1);
		WriteFile(folder / "Pictured.json", Json::WriteBinary(WithMember(Json::Parse(ReadFile(folder / "Pictured.json"), "slot"), "thumbnail",
			Set("not base64!"))));
		Check(pictured().thumbnail.empty() && pictured().error.empty(), "a thumbnail that is not base64 is left out");
		saves.DeleteSlot("Pictured");

		// Deleting.
		saves.DeleteSlot("Slot_1");
		Check(!std::filesystem::exists(folder / "Slot_1.json"), "deleting removes the slot file");
		CheckThrows<std::runtime_error>([&] { saves.DeleteSlot("Slot_1"); }, "deleting a slot without a file is an error", { "Slot_1.json" });
	}

	// Slots are binary data whose list does not read the world; slots in JSON text list and load the same.
	void TestSlotData()
	{
		TemporaryFolder temporary;
		const std::filesystem::path& folder = temporary.path;
		SlotWorld slots(folder);
		Scene::SaveModule& saves = slots.Saves();
		const auto load = [&](std::string_view slot)
			{
				saves.RequestLoad(slot);
				Run(slots.world, 1);
				return *saves.GetLastResult();
			};
		const auto listed = [&](std::string_view slot)
			{
				const std::vector<Scene::SlotInfo> infos = saves.ListSlots();
				const auto found = std::ranges::find(infos, slot, &Scene::SlotInfo::name);
				Check(found != infos.end(), std::format("the slot {} is listed", slot));
				return found != infos.end() ? *found : Scene::SlotInfo();
			};

		Run(slots.world, 3);
		const Sprites::Image image = { 1, 1, { std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 255 } } };
		saves.RequestSave("Binary", "Chapter 1 \xED\x95\x9C", "1.0.0");
		saves.SetThumbnail(image);
		Run(slots.world, 1);
		const uint32_t savedFrames = slots.Frames();
		const std::string data = ReadFile(folder / "Binary.json");
		const Json::Value slot = Json::Parse(data, "slot");
		Check(data == Json::WriteBinary(slot) && data != Json::Write(slot), "a slot file is binary data");

		// The same slot in text.
		WriteFile(folder / "Text.json", Json::Write(slot));
		const Scene::SlotInfo binaryInfo = listed("Binary");
		const Scene::SlotInfo textInfo = listed("Text");
		Check(binaryInfo.error.empty() && textInfo.error.empty() && IsUtcTime(textInfo.savedAt) && textInfo.savedAt == binaryInfo.savedAt &&
			textInfo.summary == "Chapter 1 \xED\x95\x9C" && textInfo.summary == binaryInfo.summary && textInfo.gameVersion == "1.0.0" &&
			textInfo.gameVersion == binaryInfo.gameVersion && textInfo.thumbnail == Sprites::EncodeOpaquePng(image) &&
			textInfo.thumbnail == binaryInfo.thumbnail, "a slot in text lists as the one in binary data");
		const Bytes saved = ToBytes(Member(slot, "world"));
		for (const std::string_view name : { "Text", "Binary" })
		{
			Run(slots.world, 2);
			Check(load(name).succeeded && slots.Frames() == savedFrames && Same(WorldSnapshot::Save(slots.world), saved, name),
				std::format("the slot {} loads the world of the save", name));
		}

		// Cut files, also right before the world and inside the header.
		const size_t worldStart = data.find("world") + std::string_view("world").size();
		for (const size_t size : { data.size() - 1, worldStart, size_t{ 11 }, size_t{ 1 }, size_t{ 0 } })
		{
			WriteFile(folder / "Cut.json", data.substr(0, size));
			const Scene::SlotInfo info = listed("Cut");
			Check(info.error.find("Cut.json") != std::string::npos && info.savedAt.empty() && info.thumbnail.empty(),
				std::format("a slot cut to {} bytes lists with an error ({})", size, info.error));
			const uint32_t frames = slots.Frames();
			Check(!load("Cut").succeeded && slots.Frames() == frames + 1, std::format("a slot cut to {} bytes does not load", size));
		}

		// Damage in the world, as bytes of no value and as a snapshot that is none.
		std::string damaged = data;
		damaged[worldStart] = 'x';
		const std::string otherWorld = Json::WriteBinary(WithMember(slot, "world", Set(Json::Object{ { "format", "other" } })));
		for (const std::string& file : { damaged, otherWorld })
		{
			WriteFile(folder / "Damaged.json", file);
			const Scene::SlotInfo info = listed("Damaged");
			Check(info.error.empty() && info.savedAt == binaryInfo.savedAt && info.thumbnail == binaryInfo.thumbnail, "a slot with a damaged world lists");
			const Bytes before = WorldSnapshot::Save(slots.world);
			saves.RequestLoad("Damaged");
			saves.EndFrame(slots.world);
			const Scene::SaveResult& result = *saves.GetLastResult();
			Check(!result.succeeded && result.error.find("Damaged.json") != std::string::npos, std::format("but does not load ({})", result.error));
			Check(Same(WorldSnapshot::Save(slots.world), before, "after a failed load"), "a load that fails leaves the world as it was");
		}
	}
}

namespace
{
	// ------------------------------------------------------------------------------------------------------------- Save check

	void TestSnapshotDifference()
	{
		const auto snapshot = [](std::string_view x, std::string_view cursor, std::string_view extra, bool playing = true)
			{
				return Json::Parse(std::format(R"({{ "levels": [{{ "gameObjects": [
					{{ "properties": {{ "Scene::GameObject": {{ "name": "Box" }} }}, "components": [{{ "type": "Mover", "cursor": {} }}] }}{}] }}],
					"modules": {{ "audio": {{ "muted": [false], "sources": [{{ "source": 3, "playing": {}, "cursor": {} }}] }} }} }})", x, extra,
					playing, cursor), "snapshot");
			};
		const Json::Value base = snapshot("0.1", "0", "");
		Check(!Scene::FindSnapshotDifference(base, base), "a snapshot does not differ from itself");
		Check(!Scene::FindSnapshotDifference(base, snapshot("0.1", "512", "")), "where a sound is in its clip does not count");
		const std::optional<std::string> ended = Scene::FindSnapshotDifference(base, snapshot("0.1", "0", "", false));
		Check(ended && ended->starts_with("modules.audio.sources[0].playing,"), "whether a sound plays counts");

		const std::optional<std::string> value = Scene::FindSnapshotDifference(base, snapshot("0.100000009", "0", ""));
		Check(value && value->starts_with("levels[0].gameObjects[0 \"Box\"].components[0 \"Mover\"].cursor, from byte 3 of its JSON:"),
			std::format("a float that differs in its last bits is found where it is ({})", value.value_or("no difference")));
		const std::optional<std::string> size = Scene::FindSnapshotDifference(base, snapshot("0.1", "0", ", {}"));
		Check(size && *size == "levels[0].gameObjects has 1 and 2 elements", "an array with another element differs");
		const std::optional<std::string> kind = Scene::FindSnapshotDifference(Json::Parse("[1, [2]]", "first"), Json::Parse("[1, 2]", "second"));
		Check(kind && kind->starts_with("[1]"), "values of two kinds differ");
		const std::optional<std::string> name = Scene::FindSnapshotDifference(Json::Parse(R"({ "a": 1 })", "first"), Json::Parse(R"({ "b": 1 })", "second"));
		Check(name && name->starts_with("a,"), "members of two names differ");
	}

	// Runs the check on the world until it is over, which has to be after the frame framesBefore + 2 * framesAfter.
	std::optional<std::string> RunSaveCheck(World& world, uint32_t framesBefore, uint32_t framesAfter)
	{
		Scene::SaveCheck check(framesBefore, framesAfter);
		uint32_t frames = 0;
		bool over = false;
		while (!over && frames < framesBefore + 2 * framesAfter)
		{
			world.Update(c_frameSeconds);
			over = check.FinishFrame(world);
			frames++;
		}
		Check(over && frames == framesBefore + 2 * framesAfter, "the check is over after the frames of both runs");
		return check.GetDifference();
	}

	void TestSaveCheck()
	{
		TemporaryFolder assets;
		WriteAssets(assets.path);
		World world;
		AddModules(world, assets.path);
		BuildScene(world);
		const std::optional<std::string> none = RunSaveCheck(world, 60, 45);
		Check(!none, std::format("the scene goes on after the load as after the save ({})", none.value_or("")));

		AddObject(world.AddLevel(), "Leaky", {})->AddComponent<Testing::Forgetful>();
		const std::optional<std::string> found = RunSaveCheck(world, 3, 1);
		Check(found && found->find("\"Leaky\"].transform") != std::string::npos,
			std::format("the check finds what a component did not save ({})", found.value_or("no difference")));

		CheckThrows<std::invalid_argument>([] { Scene::SaveCheck(0, 1); }, "a check without frames before the save is rejected");
		CheckThrows<std::invalid_argument>([] { Scene::SaveCheck(1, 0); }, "a check without frames after the save is rejected");
	}
	// ------------------------------------------------------------------------------------------------------------- IK

	// A quad skinned to a skeleton of Hips 1 m up, with Thigh, Knee and Foot below it, the foot at the origin.
	Meshes::MeshData LegMesh()
	{
		Meshes::MeshData mesh;
		const Vector3 normal = { 0.0f, 0.0f, 1.0f };
		const Math::Vector4 tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
		mesh.vertices = { { { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f }, normal, tangent }, { { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f }, normal, tangent },
			{ { 1.0f, 1.0f, 0.0f }, { 1.0f, 0.0f }, normal, tangent }, { { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f }, normal, tangent } };
		mesh.meshletVertices = { 0, 1, 2, 3 };
		mesh.triangles = { Meshes::PackTriangle(0, 2, 1), Meshes::PackTriangle(0, 3, 2) };
		mesh.meshlets = { { 0, 4, 0, 2 } };
		mesh.meshletBounds = { Meshes::EncloseMeshlet(mesh, mesh.meshlets[0]) };
		mesh.submeshes = { { 0, 1, { 1.0f, 1.0f, 1.0f, 1.0f }, "" } };
		const std::array<Vector3, 4> offsets = { Vector3{ 0.0f, 1.0f, 0.0f }, Vector3{ 0.0f, 0.0f, 0.0f }, Vector3{ 0.0f, -0.5f, 0.05f },
			Vector3{ 0.0f, -0.5f, -0.05f } };
		const std::array<std::string_view, 4> names = { "Hips", "Thigh", "Knee", "Foot" };
		Vector3 position = { 0.0f, 0.0f, 0.0f };
		for (uint32_t i = 0; i < offsets.size(); i++)
		{
			position = position + offsets[i];
			mesh.skeleton.joints.push_back({ std::string(names[i]), i == 0 ? Meshes::c_noParent : i - 1,
				{ offsets[i], { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } }, Math::Translation(position * -1.0f) });
		}
		mesh.skin.assign(mesh.vertices.size(), { Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
		return mesh;
	}

	// A body whose foot follows a step up over a few frames.
	void BuildLegScene(World& world)
	{
		Level& level = world.AddLevel();
		AddBox(level, "Step", { 0.0f, 0.1f - c_boxSize, 0.0f }, { c_boxSize, 2.0f * c_boxSize, c_boxSize });
		GameObject* const body = level.CreateGameObject("Body");
		body->AddComponent<Scene::SkinnedMeshRenderer>()->mesh = "Leg.mesh";
		body->AddComponent<Animation::Animator>();
		Animation::FootPlacement* const feet = body->AddComponent<Animation::FootPlacement>();
		feet->hips = "Hips";
		feet->legRoots = { "Thigh" };
		feet->feet = { "Foot" };
		feet->smoothTime = 0.5f;
	}

	// What a FootPlacement follows goes into the snapshot, so that the foot goes on rising after a load as it would have.
	void TestFootPlacementState()
	{
		TemporaryFolder assets;
		const std::vector<std::byte> mesh = Meshes::SaveMesh(LegMesh());
		WriteFile(assets.path / "Leg.mesh", std::string_view(reinterpret_cast<const char*>(mesh.data()), mesh.size()));
		World world;
		AddModules(world, assets.path);
		BuildLegScene(world);
		constexpr int c_framesBeforeStep = 3;
		Run(world, c_framesBeforeStep);
		const Bytes atSave = WorldSnapshot::Save(world);
		const Json::Value saved = Parse(atSave);
		const Json::Value& legs = Member(Member(FindComponentValue(saved, "Body", "Animation::FootPlacement"), "saveState"), "legs");
		const float height = Number<float>(Member(Elements(legs).at(0), "height"));
		Check(Elements(legs).size() == 1 && height > 0.0f && height < 0.1f, "the snapshot has the height of the foot on its way up the step");
		const std::vector<Bytes> after = RunFrames(world);

		World loaded;
		AddModules(loaded, assets.path);
		WorldSnapshot::Load(loaded, atSave);
		Check(SameFrames(RunFrames(loaded), after, "IK"), "a foot of a loaded world goes on rising as it did after the save");

		// Without the state the foot starts again from the height 0, as it does for a count of legs other than that of the feet.
		for (const Json::Value& legsValue : { Json::Value(), Json::Value(Json::Array{}) })
		{
			const Json::Value edited = EditComponent(Parse(atSave), "Body", "Animation::FootPlacement", [&](const Json::Value& component)
				{
					return WithMember(component, "saveState", [&](const Json::Value& state)
						{
							return legsValue.IsNull() ? WithoutMember(state, "legs") : WithMember(state, "legs", Set(legsValue));
						});
				});
			World restarted;
			AddModules(restarted, assets.path);
			WorldSnapshot::Load(restarted, ToBytes(edited));
			restarted.Update(c_frameSeconds);
			const float restartedHeight = Number<float>(Member(Elements(Member(Member(FindComponentValue(Parse(WorldSnapshot::Save(restarted)),
				"Body", "Animation::FootPlacement"), "saveState"), "legs")).at(0), "height"));
			Check(restartedHeight < height, std::format("a snapshot {} starts the foot again lower", legsValue.IsNull() ? "without legs" :
				"with fewer legs than feet"));
		}

		const Json::Value broken = EditComponent(Parse(atSave), "Body", "Animation::FootPlacement", [](const Json::Value& component)
			{
				return WithMember(component, "saveState", [](const Json::Value& state)
					{
						return WithMember(state, "legs", Set(Json::Array{ Json::Object{ { "height", std::string("high") }, { "normal", Json::Array{ 0, 1, 0 } } } }));
					});
			});
		World rejecting;
		AddModules(rejecting, assets.path);
		CheckThrows<std::runtime_error>([&] { WorldSnapshot::Load(rejecting, ToBytes(broken)); }, "a height that is not a number is rejected",
			{ "height" });
	}

	// ------------------------------------------------------------------------------------------------------------- Input

	class ContextInput final : public Input::InputModule
	{
	public:
		explicit ContextInput(Input::ActionMap actions) : InputModule(std::move(actions)) {}

		Input::CameraControls GetCameraControls(float) override { return {}; }
		bool WasKeyPressed(int) const override { return false; }
		std::optional<Input::Pointer> GetPointer() const override { return std::nullopt; }
		void SetCursorLocked(bool) override {}
		bool IsCursorLocked() const override { return false; }
	};

	// Which contexts are active, and with which priorities, goes into the snapshot.
	void TestInputContexts()
	{
		const auto addInput = [](World& world) -> Input::InputActions&
			{
				constexpr std::string_view c_actions = R"({ "format": "CustomEngine.InputActions", "version": 1, "actions": [], "contexts": [
					{ "name": "Walking", "mappings": [] }, { "name": "Driving", "mappings": [] }, { "name": "Menu", "mappings": [] }] })";
				world.AddModule(std::make_unique<ContextInput>(Input::LoadActionMap(std::as_bytes(std::span(c_actions)), "the test actions")));
				return world.GetModule<Input::InputModule>().GetActions();
			};
		using Active = Input::InputActions::ActiveContexts;

		World world;
		Input::InputActions& actions = addInput(world);
		const Bytes none = WorldSnapshot::Save(world);
		Check(Member(Parse(none), "modules").Find("input") == nullptr, "input without an active context has no state");
		actions.AddContext("Driving", -1);
		actions.AddContext("Menu", 2);
		const Bytes saved = WorldSnapshot::Save(world);

		World loaded;
		Input::InputActions& loadedActions = addInput(loaded);
		loadedActions.AddContext("Walking", 0);
		WorldSnapshot::Load(loaded, saved);
		Check(loadedActions.GetActiveContexts() == Active{ std::nullopt, -1, 2 }, "a load turns the contexts on and off as they were at the save");
		Check(Same(WorldSnapshot::Save(loaded), saved, "contexts after a load"), "loaded contexts save to the same bytes");

		const auto withContext = [&](Json::Value context)
			{
				return ToBytes(WithMember(Parse(saved), "modules", [&](const Json::Value& modules)
					{
						return WithMember(modules, "input", Set(Json::Object{ { "contexts", Json::Array{ context } } }));
					}));
			};
		CheckThrows<std::runtime_error>([&] { WorldSnapshot::Load(loaded, withContext(Json::Object{ { "name", "Flying" }, { "priority", 0 } })); },
			"a context that the action file does not have is rejected", { "input", "\"Flying\"" });
		CheckThrows<std::runtime_error>([&] { WorldSnapshot::Load(loaded, withContext(Json::Object{ { "name", "Menu" }, { "priority", 0.5f } })); },
			"a priority that is not an integer is rejected", { "priority" });
		Check(Same(WorldSnapshot::Save(loaded), saved, "contexts after rejected loads"), "rejected loads leave the contexts as they were");

		WorldSnapshot::Load(loaded, none);
		Check(loadedActions.GetActiveContexts() == Active(3), "a snapshot without contexts turns them all off");
	}

	// ------------------------------------------------------------------------------------------------------------- Frame times

	// The times are sums of powers of two, so that every expected value is exact.
	void TestFrameTimes()
	{
		using Interval = CustomEngine::FrameTimes::Interval;
		const auto is = [](const std::optional<Interval>& interval, uint32_t frames, double average, double max, double gpu)
			{
				return interval && interval->frames == frames && interval->averageSeconds == average && interval->maxSeconds == max &&
					interval->averageGpuSeconds == gpu;
			};

		CustomEngine::FrameTimes times;
		Check(!times.Add(0.25, 0.0) && !times.Add(0.5, 0.125), "frames of less than a second end no interval");
		Check(is(times.Add(0.25, 0.375), 3, 1.0 / 3.0, 0.5, 0.25),
			"the frame that completes a second ends the interval, with the longest frame and the GPU times of the frames that have one");

		Check(!times.Add(0.75, 0.0), "the next interval starts empty");
		Check(is(times.Add(0.75, 0.0), 2, 0.75, 0.75, 0.0), "a frame across the end of the second counts whole, and without GPU times their average is 0");
		Check(!times.Add(0.5, 0.0), "what the last interval had beyond a second is not in the next");
		Check(is(times.Add(0.5, 0.5), 2, 0.5, 0.5, 0.5), "the interval after it has only its own frames");

		Check(is(times.Add(2.5, 0.25), 1, 2.5, 2.5, 0.25), "a frame longer than a second is an interval of its own");
		Check(!times.Add(0.5, 0.0), "a frame of several seconds ends one interval");
	}

	// The times are sums of powers of two and the frames of an interval are a power of two, so that every expected value is exact.
	void TestPhaseTimes()
	{
		using Phase = Common::PhaseTimes::Phase;
		const auto is = [](const Phase& phase, std::string_view name, std::string_view owner, double average, double max)
			{
				return phase.name == name && phase.owner == owner && phase.averageSeconds == average && phase.maxSeconds == max;
			};

		Common::PhaseTimes times;
		Check(times.Take().empty(), "no frames have no phases");

		// Four frames, of which the last two have no phase. The names of the second are other pointers to the same text.
		const std::string update = "Update";
		const std::string owner = "A";
		times.Add("Update", "A", 0.25);
		times.Add("Render", "A", 1.0);
		times.Add("Update", "B", 1.5);
		times.Add("Update", "A", 0.25);
		times.EndFrame();
		times.Add(update.c_str(), owner.c_str(), 0.25);
		times.EndFrame();
		times.EndFrame();
		times.EndFrame();
		const std::vector<Phase> phases = times.Take();
		Check(phases.size() == 3, "a phase and an owner of the same text are one entry, whatever their pointers");
		if (phases.size() == 3)
		{
			Check(is(phases[0], "Update", "B", 0.375, 1.5), "the phase with the largest average comes first");
			Check(is(phases[1], "Render", "A", 0.25, 1.0), "the average is of all frames, also those without the phase");
			Check(is(phases[2], "Update", "A", 0.1875, 0.5), "the times of a frame add up, and the max is the largest sum of a frame");
		}

		Check(times.Take().empty(), "Take leaves nothing");
		times.Add("Update", "A", 0.125);
		times.EndFrame();
		const std::vector<Phase> next = times.Take();
		Check(next.size() == 1 && is(next[0], "Update", "A", 0.125, 0.125), "the frames and times before Take do not count after it");

		times.Add("Update", "A", 0.5);
		times.EndFrame();
		times.Add("Update", "A", 4.0);
		times.DiscardFrame();
		times.Add("Update", "A", 0.25);
		times.EndFrame();
		const std::vector<Phase> kept = times.Take();
		Check(kept.size() == 1 && is(kept[0], "Update", "A", 0.375, 0.5), "a discarded frame counts neither as a frame nor with its times");
	}
}

int main()
{
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		std::printf("FAILED: COM cannot be initialized for WIC.\n");
		return 1;
	}
	try
	{
		TestFloats();
		TestStart();
		TestEnabled();
		TestBetweenFrames();
		TestRoundTrip();
		TestContinuity();
		TestBinaryAssets();
		TestLenient();
		TestRestartedParticles();
		TestRejected();
		TestMeshInstances();
		TestSceneSnapshotPlaces();
		TestAudio();
		TestBase64();
		TestSlots();
		TestSlotData();
		TestSnapshotDifference();
		TestSaveCheck();
		TestFootPlacementState();
		TestInputContexts();
		TestFrameTimes();
		TestPhaseTimes();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
