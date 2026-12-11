#include "pch.h"
#include "AIDemo.h"

#include "PhysicsDemo.h"

#include "..\Plugins\AI\AIModule.h"
#include "..\Plugins\AI\BehaviorTreeComponent.h"
#include "..\Plugins\AI\NavAgent.h"
#include "..\Plugins\AI\NavigationLeaves.h"
#include "..\Plugins\AI\Sight.h"
#include "..\Plugins\Animation\Animator.h"
#include "..\Physics\Collider.h"
#include "..\Physics\Rigidbody.h"

namespace CustomEngine
{
	namespace
	{
		// The top of the floor of the physics demo. Static boxes reach c_sinkDepth into it, so that no seam shows where they meet it.
		constexpr float c_floorTop = -0.51f;
		constexpr float c_sinkDepth = 0.05f;

		// Two steps down from the platform toward the front, each as high as the fox climbs at once and deeper than the fox is wide.
		constexpr int c_stepCount = 2;
		constexpr float c_stepHeight = 0.04f;
		constexpr float c_stepDepth = 0.13f;
		constexpr float c_stairsLeft = 1.2f;
		constexpr float c_stairsRight = 1.7f;

		// Clear of the corners of the cube (0.71 m from its axis), of the falling boxes and of the sign, and too high to climb.
		constexpr float c_platformHeight = (c_stepCount + 1) * c_stepHeight;
		constexpr float c_platformLeft = 1.1f;
		constexpr float c_platformRight = 1.8f;
		constexpr float c_platformBack = -1.1f;
		constexpr float c_platformFront = -0.6f;

		// From the floor at x = c_rampFoot up to the left edge of the platform, as wide as the platform is deep: 13.5 degrees.
		constexpr float c_rampFoot = 0.6f;
		constexpr float c_rampThickness = 0.1f;

		constexpr Math::Vector3 c_zAxis = { 0.0f, 0.0f, 1.0f };

		// A loop: on the floor where the fox starts, behind the cube before the foot of the ramp, on the platform, and on the floor in
		// front of the stairs, from where the way back passes the falling boxes and goes around the sign.
		constexpr Math::Vector3 c_waypoints[] = {
			{ 0.75f, c_floorTop, 0.6f },
			{ 0.35f, c_floorTop, -0.95f },
			{ 1.45f, c_floorTop + c_platformHeight, -0.85f },
			{ 1.45f, c_floorTop, -0.15f },
		};

		// The fox model (scaled by 0.0035, MeshDemo.cpp) is 25 units wide and 79 tall, from its tail at z = -88 to its nose at 67; a
		// box around its origin at its feet holds its body and head above the floor.
		constexpr Math::Vector3 c_foxColliderSize = { 26.0f, 160.0f, 120.0f };
		constexpr int32_t c_foxLayer = 1;

		// Up to the running speed in a third of a second.
		constexpr float c_foxAcceleration = 1.5f;
		// The floor around a place that the fox runs to: the floor in front reaches 0.8 m from the camera at its start.
		constexpr Math::Vector3 c_foxDestinationSearch = { 1.0f, 0.3f, 1.0f };

		// Its eyes, and what it sees from them: the camera at its start, about 1.55 m from the eyes at the front waypoint, is out of range.
		constexpr float c_foxEyeHeight = 0.2f;
		constexpr float c_foxSightRange = 1.5f;
		constexpr float c_foxFieldOfView = 2.0f * std::numbers::pi_v<float> / 3.0f;

		constexpr char c_foxTree[] = "AI/FoxTree.json";

		// The speeds at which the paws of the walk and of the run clip of the fox keep still on the ground, measured from the clips;
		// the tree walks and runs at them.
		constexpr float c_walkSpeed = 0.35f;
		constexpr float c_runSpeed = 0.5f;
		constexpr float c_walkBlend = 0.5f;
		constexpr float c_runBlend = 1.0f;

		// A box from the floor up to the height, sunk into the floor.
		void AddBlock(Scene::Level& level, std::string name, float left, float right, float back, float front, float height)
		{
			const float bottom = c_floorTop - c_sinkDepth;
			const float top = c_floorTop + height;
			AddBox(level, std::move(name), { (left + right) / 2.0f, (bottom + top) / 2.0f, (back + front) / 2.0f },
				{ right - left, top - bottom, front - back });
		}

		void AddRamp(Scene::Level& level)
		{
			const float run = c_platformLeft - c_rampFoot;
			const float angle = std::atan2(c_platformHeight, run);
			const Math::Vector3 topMiddle = { (c_rampFoot + c_platformLeft) / 2.0f, c_floorTop + c_platformHeight / 2.0f,
				(c_platformBack + c_platformFront) / 2.0f };
			const Math::Vector3 up = { -std::sin(angle), std::cos(angle), 0.0f };
			Scene::GameObject* const ramp = AddBox(level, "Ramp", topMiddle - up * (c_rampThickness / 2.0f),
				{ std::hypot(run, c_platformHeight), c_rampThickness, c_platformFront - c_platformBack });
			ramp->transform.rotation = Math::QuaternionFromAxisAngle(c_zAxis, angle);
		}
	}

	std::unique_ptr<Scene::Module> CreateFoxAIModule(Scene::World& world, const std::filesystem::path& assetRoot)
	{
		AI::GameObjectLeafTypes leafTypes;
		AI::RegisterNavigationLeaves(leafTypes);
		return AI::CreateAIModule(world, assetRoot, c_foxNavMeshSettings, std::move(leafTypes));
	}

	void CreateAIDemo(Scene::Level& level, Scene::GameObject& camera, Scene::GameObject& fox)
	{
		AddBlock(level, "Platform", c_platformLeft, c_platformRight, c_platformBack, c_platformFront, c_platformHeight);
		AddRamp(level);
		for (int step = 0; step < c_stepCount; step++)
		{
			const float back = c_platformFront + static_cast<float>(step) * c_stepDepth;
			AddBlock(level, std::format("Step {}", step + 1), c_stairsLeft, c_stairsRight, back, back + c_stepDepth,
				c_platformHeight - static_cast<float>(step + 1) * c_stepHeight);
		}

		Scene::GameObject* previous = nullptr;
		Scene::GameObject* first = nullptr;
		for (size_t index = 0; index < std::size(c_waypoints); index++)
		{
			Scene::GameObject* const waypoint = level.CreateGameObject(std::format("Waypoint {}", index + 1));
			waypoint->transform.position = c_waypoints[index];
			waypoint->AddComponent<AI::Waypoint>();
			if (previous != nullptr)
			{
				previous->GetComponent<AI::Waypoint>()->next = waypoint;
			}
			first = first != nullptr ? first : waypoint;
			previous = waypoint;
		}
		previous->GetComponent<AI::Waypoint>()->next = first;

		fox.AddComponent<Physics::Rigidbody>()->kinematic = true;
		Physics::BoxCollider* const collider = fox.AddComponent<Physics::BoxCollider>();
		collider->size = c_foxColliderSize;
		collider->layer = c_foxLayer;
		AI::NavAgent* const agent = fox.AddComponent<AI::NavAgent>();
		agent->acceleration = c_foxAcceleration;
		agent->destinationSearch = c_foxDestinationSearch;
		AI::Sight* const sight = fox.AddComponent<AI::Sight>();
		sight->target = &camera;
		sight->range = c_foxSightRange;
		sight->fieldOfView = c_foxFieldOfView;
		sight->eyeHeight = c_foxEyeHeight;
		sight->layerMask = Physics::c_allLayers & ~(1u << c_foxLayer);
		fox.AddComponent<AI::BehaviorTreeComponent>()->tree = c_foxTree;
		fox.AddComponent<FoxDemoDriver>();
	}

	void FoxDemoDriver::Update(float)
	{
		Scene::GameObject& gameObject = GetGameObject();
		const AI::NavAgent* const agent = gameObject.GetComponent<AI::NavAgent>();
		Animation::Animator* const animator = gameObject.GetComponent<Animation::Animator>();
		if (agent == nullptr || animator == nullptr)
		{
			throw std::logic_error(std::format("The FoxDemoDriver of the game object \"{}\" needs a NavAgent and an Animator.", gameObject.name));
		}
		const float speed = agent->GetSpeed();
		const float blend = speed <= c_walkSpeed ? c_walkBlend * speed / c_walkSpeed :
			std::min(c_runBlend, c_walkBlend + (c_runBlend - c_walkBlend) * (speed - c_walkSpeed) / (c_runSpeed - c_walkSpeed));
		animator->SetFloat("speed", blend);
	}
}
