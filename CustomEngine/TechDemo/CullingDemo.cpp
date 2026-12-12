#include "pch.h"
#include "CullingDemo.h"

#include "..\Common\Log.h"
#include "..\Input\FreeCameraController.h"
#include "..\Input\InputModule.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Physics\Rigidbody.h"
#include "..\Renderer\GraphicsModule.h"
#include "..\Scene\CameraController.h"
#include "..\Scene\MeshRenderer.h"

#include <random>

namespace CustomEngine
{
	namespace
	{
		constexpr char c_rockMesh[] = "Meshes/Hill/Rock.mesh";
		constexpr char c_ballMesh[] = "Meshes/Hill/Ball.mesh";

		// Beyond the far plane of the camera from the other demos, so that no view of one shows the other.
		constexpr Math::Vector3 c_origin = { 1000.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_up = { 0.0f, 1.0f, 0.0f };

		// A square grid of slots around the origin on a floor whose top is at its height, without the slots near the middle.
		constexpr int c_gridSide = 30;
		constexpr float c_spacing = 3.0f;		// Meters between slots.
		constexpr float c_fieldHalf = (c_gridSide - 1) * c_spacing / 2.0f;
		constexpr float c_clearRadius = 4.0f;
		constexpr float c_floorMargin = 6.0f;	// Beyond the outer slots.
		constexpr float c_floorThickness = 1.0f;

		// Kinds by a fixed random sequence, so that they mix without a pattern and are the same each run: of each c_kinds slots
		// about c_rockKinds hold a rock, c_boxKinds a box, one a falling ball or box and the rest a ball.
		constexpr uint32_t c_seed = 5;
		constexpr uint32_t c_kinds = 16;
		constexpr uint32_t c_rockKinds = 6;
		constexpr uint32_t c_boxKinds = 5;
		constexpr uint32_t c_fallingKind = c_kinds - 1;
		constexpr float c_rockScale = 3.0f;		// About 1.8 m wide.
		constexpr float c_rockHeight = 0.5f;		// Of its origin, which sinks it a little into the floor.
		constexpr float c_ballScale = 3.0f;
		constexpr float c_ballRadius = 0.25f;	// Of Ball.mesh, scaled with it.
		constexpr float c_minBoxSize = 0.8f;
		constexpr float c_maxBoxSize = 2.0f;
		constexpr float c_dropHeight = 4.0f;		// Of what falls, above the floor.
		constexpr float c_fullTurn = 2.0f * std::numbers::pi_v<float>;

		// From above the edge of the field at +z: looking at its middle, and looking away from it, a little down.
		constexpr Math::Vector3 c_viewPosition = { 0.0f, 4.0f, c_fieldHalf + c_floorMargin };
		constexpr Math::Vector3 c_viewTargets[] = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 3.0f, c_fieldHalf + 2.0f * c_floorMargin + 10.0f } };
		constexpr const char* c_viewNames[] = { "안쪽을 본다", "바깥쪽을 본다" };

		constexpr int c_viewKey = 'G';
		constexpr float c_logPeriodSeconds = 2.0f;

		float Uniform(std::minstd_rand& random, float low, float high)
		{
			return std::uniform_real_distribution<float>(low, high)(random);
		}

		Scene::GameObject& AddObject(Scene::Level& level, std::string name, const Math::Vector3& position, const Math::Vector3& scale,
			float angle, const char* mesh)
		{
			Scene::GameObject& gameObject = *level.CreateGameObject(std::move(name));
			gameObject.active = false;
			gameObject.transform.position = c_origin + position;
			gameObject.transform.rotation = Math::QuaternionFromAxisAngle(c_up, angle);
			gameObject.transform.scale = scale;
			gameObject.AddComponent<Scene::MeshRenderer>()->mesh = mesh;
			return gameObject;
		}

		// The names of -broadphase= (App.cpp).
		const char* BroadPhaseName(Physics::BroadPhaseKind kind)
		{
			switch (kind)
			{
			case Physics::BroadPhaseKind::AllPairs:
				return "allpairs";
			case Physics::BroadPhaseKind::SweepAndPrune:
				return "sap";
			case Physics::BroadPhaseKind::AabbTree:
				return "tree";
			case Physics::BroadPhaseKind::Octree:
				return "octree";
			}
			throw std::logic_error("Unknown broad phase.");
		}
	}

	void CreateCullingDemo(Scene::World& world, Scene::GameObject& camera)
	{
		Scene::Level& level = world.AddLevel();
		constexpr float c_floorSide = 2.0f * (c_fieldHalf + c_floorMargin);
		AddObject(level, "Culling floor", { 0.0f, -c_floorThickness / 2.0f, 0.0f }, { c_floorSide, c_floorThickness, c_floorSide }, 0.0f, "")
			.AddComponent<Physics::BoxCollider>();

		std::minstd_rand random(c_seed);
		bool fallingBall = true;
		for (int row = 0; row < c_gridSide; row++)
		{
			for (int column = 0; column < c_gridSide; column++)
			{
				const float x = column * c_spacing - c_fieldHalf;
				const float z = row * c_spacing - c_fieldHalf;
				const uint32_t kind = random() % c_kinds;
				const float angle = Uniform(random, 0.0f, c_fullTurn);
				if (x * x + z * z < c_clearRadius * c_clearRadius)
				{
					continue;
				}
				const std::string name = std::format("Culling {} {}", row, column);
				if (kind < c_rockKinds)
				{
					AddObject(level, name, { x, c_rockHeight, z }, { c_rockScale, c_rockScale, c_rockScale }, angle, c_rockMesh)
						.AddComponent<Physics::MeshCollider>()->mesh = c_rockMesh;
					continue;
				}
				const bool falling = kind == c_fallingKind;
				const bool box = kind < c_rockKinds + c_boxKinds || (falling && !fallingBall);
				Scene::GameObject* gameObject = nullptr;
				if (box)
				{
					const Math::Vector3 size = { Uniform(random, c_minBoxSize, c_maxBoxSize), Uniform(random, c_minBoxSize, c_maxBoxSize),
						Uniform(random, c_minBoxSize, c_maxBoxSize) };
					gameObject = &AddObject(level, name, { x, falling ? c_dropHeight : size.y / 2.0f, z }, size, angle, "");
					gameObject->AddComponent<Physics::BoxCollider>();
				}
				else
				{
					const float radius = c_ballRadius * c_ballScale;
					gameObject = &AddObject(level, name, { x, falling ? c_dropHeight : radius, z }, { c_ballScale, c_ballScale, c_ballScale },
						angle, c_ballMesh);
					gameObject->AddComponent<Physics::SphereCollider>()->radius = c_ballRadius;
				}
				if (falling)
				{
					gameObject->AddComponent<Physics::Rigidbody>();
					fallingBall = !fallingBall;
				}
			}
		}

		level.CreateGameObject("Culling views")->AddComponent<CullingDemoViews>()->camera = &camera;
	}

	void CullingDemoViews::Start()
	{
		if (camera == nullptr)
		{
			throw std::logic_error(std::format("The CullingDemoViews of the game object \"{}\" has no camera.", GetGameObject().name));
		}
	}

	void CullingDemoViews::Update(float deltaSeconds)
	{
		Scene::World& world = GetGameObject().GetLevel().GetWorld();
		if (world.GetModule<Input::InputModule>().WasKeyPressed(c_viewKey))
		{
			NextView();
		}
		if (m_view == 0)
		{
			return;
		}

		const Physics::PhysicsStats physics = world.GetModule<Physics::PhysicsModule>().GetStats();
		m_seconds += deltaSeconds;
		m_frames++;
		m_physicsMilliseconds += physics.stepMilliseconds;
		m_physicsSteps += physics.steps;
		if (m_seconds >= c_logPeriodSeconds)
		{
			const DrawStats draws = world.GetModule<GraphicsModule>().GetDrawStats();
			Log("컬링 장면: 그린 물체 {}/{}, 물리 {:.3f} ms/프레임({}프레임 {}단계), 넓은 단계 {}", draws.drawnGameObjects, draws.gameObjects,
				m_physicsMilliseconds / static_cast<float>(m_frames), m_frames, m_physicsSteps, BroadPhaseName(physics.broadPhase));
			m_seconds = 0.0f;
			m_frames = 0;
			m_physicsMilliseconds = 0.0f;
			m_physicsSteps = 0;
		}
	}

	void CullingDemoViews::NextView()
	{
		FreeCameraController* const controller = camera->GetComponent<FreeCameraController>();
		if (controller == nullptr)
		{
			Log("컬링 장면: 자유 카메라일 때만 G로 옮긴다");
			return;
		}
		Scene::Transform& transform = camera->transform;
		if (m_view == 0)
		{
			m_returnPosition = transform.position;
			m_returnRotation = transform.rotation;
		}
		m_view = (m_view + 1) % (static_cast<uint32_t>(std::size(c_viewTargets)) + 1);
		if (m_view == 0)
		{
			transform.position = m_returnPosition;
			transform.rotation = m_returnRotation;
			SetFieldActive(false);
			Log("컬링 장면에서 돌아왔다");
		}
		else
		{
			const Math::Vector3 position = c_origin + c_viewPosition;
			transform.position = position;
			transform.rotation = Scene::CameraRotation(Scene::LookAtAngles(position, c_origin + c_viewTargets[m_view - 1]));
			SetFieldActive(true);
			Log("컬링 장면: {}", c_viewNames[m_view - 1]);
		}
		controller->Destroy();
		camera->AddComponent<FreeCameraController>();
		m_seconds = 0.0f;
		m_frames = 0;
		m_physicsMilliseconds = 0.0f;
		m_physicsSteps = 0;
	}

	// One by one rather than below a parent, since physics takes no colliders of game objects with a parent.
	void CullingDemoViews::SetFieldActive(bool active)
	{
		for (const std::unique_ptr<Scene::GameObject>& gameObject : GetGameObject().GetLevel().GetGameObjects())
		{
			if (gameObject.get() != &GetGameObject())
			{
				gameObject->active = active;
			}
		}
	}
}
