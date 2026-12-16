#include "pch.h"
#include "HillDemo.h"

#include "AIDemo.h"
#include "CharacterDemo.h"

#include "..\Plugins\AI\BehaviorTreeComponent.h"
#include "..\Plugins\AI\NavAgent.h"
#include "..\Plugins\Animation\Animator.h"
#include "..\Plugins\Animation\InverseKinematics.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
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

		// The joints of the fox (Assets\Meshes\Fox\Fox.gltf) whose feet go on the ground: the front legs of three joints and the
		// back legs of four, all below the hips.
		constexpr char c_foxHips[] = "b_Hip_01";
		constexpr const char* c_foxLegRoots[] = { "b_LeftUpperArm_09", "b_RightUpperArm_06", "b_LeftLeg01_015", "b_RightLeg01_019" };
		constexpr const char* c_foxFeet[] = { "b_LeftHand_011", "b_RightHand_08", "b_LeftFoot02_018", "b_RightFoot02_022" };
		// Its legs are about 0.17 m long: the feet follow ground up to about half of that above or below the nav mesh under the fox,
		// and tilt by at most 30 degrees on a hill whose slopes reach 25.
		constexpr float c_footRayHeight = 0.1f;
		constexpr float c_footReach = 0.08f;
		constexpr float c_maxFootAngle = 30.0f * std::numbers::pi_v<float> / 180.0f;

		// The neck and the head look at the character. The head points its +x axis forward and +y up in the bind pose; the neck
		// takes the same directions in its own axes.
		constexpr char c_foxNeck[] = "b_Neck_04";
		constexpr char c_foxHead[] = "b_Head_05";
		constexpr Math::Vector3 c_neckAim = { 0.6795f, -0.7336f, 0.0f };
		constexpr Math::Vector3 c_neckUp = { 0.7336f, 0.6795f, 0.0f };
		constexpr Math::Vector3 c_headAim = { 1.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_headUp = { 0.0f, 1.0f, 0.0f };
		constexpr float c_maxLookAngle = 70.0f * std::numbers::pi_v<float> / 180.0f;

		// The fox of the AI demo sees 1.5 m ahead (AIDemo.cpp); this one starts to look from as far and looks fully from nearer.
		constexpr float c_lookDistance = 1.5f;
		constexpr float c_fullLookDistance = 0.8f;
		constexpr float c_neckShare = 0.5f;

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

	void CreateHillDemo(Scene::World& world, Scene::GameObject& character)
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

		Animation::FootPlacement& feet = *fox->AddComponent<Animation::FootPlacement>();
		feet.hips = c_foxHips;
		feet.legRoots.assign(std::begin(c_foxLegRoots), std::end(c_foxLegRoots));
		feet.feet.assign(std::begin(c_foxFeet), std::end(c_foxFeet));
		feet.layerMask = Physics::c_allLayers & ~(1u << c_characterLayer);
		feet.rayHeight = c_footRayHeight;
		feet.maxRaise = c_footReach;
		feet.maxDrop = c_footReach;
		feet.maxFootAngle = c_maxFootAngle;

		const auto addLook = [&](const char* bone, const Math::Vector3& aim, const Math::Vector3& up)
		{
			Animation::LookAtIK* const look = fox->AddComponent<Animation::LookAtIK>();
			look->bone = bone;
			look->target = &character;
			look->weight = 0.0f;
			look->aimAxis = aim;
			look->upAxis = up;
			look->maxAngle = c_maxLookAngle;
			return look;
		};
		// The neck first, so that the head turns what is left.
		FoxLookDriver& driver = *fox->AddComponent<FoxLookDriver>();
		driver.neck = addLook(c_foxNeck, c_neckAim, c_neckUp);
		driver.head = addLook(c_foxHead, c_headAim, c_headUp);
	}

	void FoxLookDriver::Start()
	{
		if (neck == nullptr || head == nullptr)
		{
			throw std::logic_error(std::format("The FoxLookDriver of the game object \"{}\" needs the LookAtIK of the neck and of the head.",
				GetGameObject().name));
		}
	}

	void FoxLookDriver::Update(float)
	{
		float weight = 0.0f;
		if (head->target != nullptr)
		{
			// Along the ground, as the target, like the character, can be centered far above its feet.
			const Math::Vector3 from = Math::TransformPoint({}, GetGameObject().transform.GetWorldMatrix());
			const Math::Vector3 to = Math::TransformPoint({}, head->target->transform.GetWorldMatrix());
			const float distance = Math::Length(Math::Vector2{ to.x - from.x, to.z - from.z });
			weight = std::clamp((c_lookDistance - distance) / (c_lookDistance - c_fullLookDistance), 0.0f, 1.0f);
		}
		neck->weight = c_neckShare * weight;
		head->weight = weight;
	}
}
