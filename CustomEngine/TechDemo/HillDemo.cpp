#include "pch.h"
#include "HillDemo.h"

#include "AIDemo.h"
#include "CharacterDemo.h"

#include "..\Plugins\AI\BehaviorTreeComponent.h"
#include "..\Plugins\AI\NavAgent.h"
#include "..\Plugins\Animation\Animator.h"
#include "..\Physics\Collider.h"
#include "..\Physics\Rigidbody.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\PrefabModule.h"
#include "..\Scene\SkinnedMeshRenderer.h"

namespace CustomEngine
{
	namespace
	{
		constexpr char c_hillMesh[] = "Meshes/Hill/Hill.mesh";
		constexpr char c_rockMesh[] = "Meshes/Hill/Rock.mesh";
		constexpr char c_ballMesh[] = "Meshes/Hill/Ball.mesh";
		constexpr char c_ringMesh[] = "Meshes/Hill/Ring.mesh";
		constexpr char c_fallingBoxPrefab[] = "Prefabs/FallingBox.json";
		constexpr char c_foxMesh[] = "Meshes/Fox/Fox.mesh";
		constexpr char c_foxController[] = "Animations/FoxController.json";
		constexpr char c_foxTree[] = "AI/HillFoxTree.json";

		// The ground of 12 m lies on the right of the floor of the character course (x from -6 to 6, z from 6 to 18, its top at
		// y = -0.51): its edge at -x, at the height of its origin, meets the right edge of that floor. Positions below are from here.
		constexpr Math::Vector3 c_origin = { 12.0f, -0.51f, 12.0f };

		// The crest of the round hill and the ground at its foot on its -x and +x sides (Assets\Meshes\Hill\README.md).
		constexpr Math::Vector3 c_waypoints[] = {
			{ -3.5f, 0.05f, 1.5f },
			{ -0.5f, 1.0f, 1.5f },
			{ 3.5f, 0.0f, 1.5f },
		};

		// Above the slopes of the hill toward +z and -z. The box slides on them, as its prefab grips too much to slide.
		constexpr Math::Vector3 c_boxPosition = { 0.0f, 2.5f, 3.0f };
		constexpr Math::Vector3 c_boxSize = { 0.4f, 0.4f, 0.4f };
		constexpr Math::Vector3 c_boxAxis = { 1.0f, 0.0f, 1.0f };
		constexpr float c_boxAngle = 0.6f;	// Radians.
		constexpr float c_boxFriction = 0.3f;
		constexpr Math::Vector3 c_rockPosition = { -0.5f, 2.8f, -0.5f };
		// Dropped about 1 m onto the hill where it is 0.25 m high, the ball keeps too little speed to roll over the rim or the bank
		// and rolls around the hill.
		constexpr Math::Vector3 c_ballPosition = { 1.15f, 1.5f, 3.15f };
		constexpr float c_ballRadius = 0.25f;	// Of Ball.mesh.

		// On flat ground at the front left, its tube half in the ground.
		constexpr Math::Vector3 c_ringPosition = { -2.0f, 0.0f, -3.0f };

		// As the fox of the AI demo (MeshDemo.cpp, AIDemo.cpp).
		constexpr float c_foxScale = 0.0035f;
		constexpr float c_foxAcceleration = 1.5f;

		Scene::GameObject& AddMeshObject(Scene::Level& level, std::string name, const char* mesh, const Math::Vector3& position)
		{
			Scene::GameObject& gameObject = *level.CreateGameObject(std::move(name));
			gameObject.transform.position = c_origin + position;
			gameObject.AddComponent<Scene::MeshRenderer>()->mesh = mesh;
			return gameObject;
		}

		Physics::MeshCollider& AddMeshCollider(Scene::GameObject& gameObject, const char* mesh)
		{
			Physics::MeshCollider& collider = *gameObject.AddComponent<Physics::MeshCollider>();
			collider.mesh = mesh;
			return collider;
		}
	}

	void CreateHillDemo(Scene::World& world)
	{
		Scene::Level& level = world.AddLevel();
		// Before the NavAgent, so that its collision mesh is loaded when the nav mesh of the level is built.
		AddMeshCollider(AddMeshObject(level, "Hill", c_hillMesh, {}), c_hillMesh);

		Scene::GameObject& ring = AddMeshObject(level, "Ring", c_ringMesh, c_ringPosition);
		AddMeshCollider(ring, c_ringMesh).trigger = true;
		ring.AddComponent<TriggerLog>();

		Scene::GameObject& box = world.GetModule<Scene::PrefabModule>().Instantiate(level, c_fallingBoxPrefab, nullptr);
		box.name = "Hill box";
		box.transform.position = c_origin + c_boxPosition;
		box.transform.rotation = Math::QuaternionFromAxisAngle(c_boxAxis, c_boxAngle);
		box.transform.scale = c_boxSize;
		box.GetComponent<Physics::BoxCollider>()->friction = c_boxFriction;

		Scene::GameObject& rock = AddMeshObject(level, "Rock", c_rockMesh, c_rockPosition);
		AddMeshCollider(rock, c_rockMesh).convex = true;
		rock.AddComponent<Physics::Rigidbody>()->continuous = true;

		Scene::GameObject& ball = AddMeshObject(level, "Ball", c_ballMesh, c_ballPosition);
		ball.AddComponent<Physics::SphereCollider>()->radius = c_ballRadius;
		ball.AddComponent<Physics::Rigidbody>()->continuous = true;

		Scene::GameObject* previous = nullptr;
		Scene::GameObject* first = nullptr;
		for (size_t index = 0; index < std::size(c_waypoints); index++)
		{
			Scene::GameObject* const waypoint = level.CreateGameObject(std::format("Hill waypoint {}", index + 1));
			waypoint->transform.position = c_origin + c_waypoints[index];
			waypoint->AddComponent<AI::Waypoint>();
			if (previous != nullptr)
			{
				previous->GetComponent<AI::Waypoint>()->next = waypoint;
			}
			first = first != nullptr ? first : waypoint;
			previous = waypoint;
		}
		previous->GetComponent<AI::Waypoint>()->next = first;

		Scene::GameObject* const fox = level.CreateGameObject("Hill fox");
		fox->transform.position = c_origin + c_waypoints[0];
		fox->transform.scale = { c_foxScale, c_foxScale, c_foxScale };
		fox->AddComponent<Scene::SkinnedMeshRenderer>()->mesh = c_foxMesh;
		fox->AddComponent<Animation::Animator>()->controller = c_foxController;
		fox->AddComponent<AI::NavAgent>()->acceleration = c_foxAcceleration;
		fox->AddComponent<AI::BehaviorTreeComponent>()->tree = c_foxTree;
		fox->AddComponent<FoxDemoDriver>();
	}
}
