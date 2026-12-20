#include "pch.h"
#include "CharacterDemo.h"

#include "PhysicsDemo.h"

#include "..\Common\Log.h"
#include "..\Input\FreeCameraController.h"
#include "..\Input\InputModule.h"
#include "..\Physics\CharacterController.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Physics\Rigidbody.h"
#include "..\Scene\CameraController.h"
#include "..\Scene\MeshRenderer.h"

namespace CustomEngine
{
	namespace
	{
		constexpr int c_controlKey = 'C';

		// Of Assets\Input\Actions.json.
		constexpr char c_characterContext[] = "Character";
		constexpr char c_mouseContext[] = "CharacterMouse";	// On while the cursor is locked.
		constexpr int32_t c_characterPriority = 0;

		constexpr Math::Vector3 c_up = { 0.0f, 1.0f, 0.0f };
		constexpr Math::Vector3 c_xAxis = { 1.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_zAxis = { 0.0f, 0.0f, 1.0f };
		constexpr float c_radiansPerDegree = std::numbers::pi_v<float> / 180.0f;
		constexpr float c_fullTurn = 2.0f * std::numbers::pi_v<float>;

		// Level with the floor of the other demos, behind the camera at its start (z = 1.5) and the car of the audio demo (z = 3.5).
		// The character starts at the back and looks along -z, over the course toward the other demos.
		constexpr float c_floorTop = -0.51f;
		constexpr Math::Vector3 c_floorCenter = { 0.0f, c_floorTop - 0.1f, 12.0f };
		constexpr Math::Vector3 c_floorSize = { 12.0f, 0.2f, 12.0f };
		// A floor of 40 by 12 m that repeats the textures of the beveled tiles every meter (Assets\Meshes\TileFloor.gltf), on the left
		// of the floor of the course and level with it. Around its origin, at the height of its surface.
		constexpr char c_tileFloorMesh[] = "Meshes/TileFloor.mesh";
		constexpr Math::Vector3 c_tileFloorPosition = { -26.0f, c_floorTop, 12.0f };
		// Static blocks reach this far into the floor, so that no seam shows where they meet it.
		constexpr float c_sinkDepth = 0.05f;
		constexpr float c_slabThickness = 0.1f;

		// CharacterController's default height 1.8 m and skin 0.04 m: standing on the floor.
		constexpr Math::Vector3 c_characterStart = { 0.0f, c_floorTop + 0.9f + 0.04f, 16.0f };
		constexpr char c_capsuleMesh[] = "Meshes/Capsule/Capsule.mesh";
		// A character that falls this far below where it started comes back.
		constexpr float c_respawnDepth = 10.0f;

		// On the left: a step lower than the step offset of 0.3 m, which the character climbs, and a ledge higher, which it does not.
		constexpr float c_stepHeight = 0.25f;
		constexpr float c_ledgeHeight = 0.6f;
		constexpr Math::Vector3 c_stepCenter = { -4.0f, 0.0f, 11.5f };
		constexpr Math::Vector3 c_ledgeCenter = { -4.0f, 0.0f, 8.0f };
		constexpr float c_blockWidth = 2.0f;

		// On the right: a block to fall off, with a slope of 30 degrees up to its back, which the character walks up, and one of 60
		// degrees against its left side, steeper than the slope limit of 45 degrees.
		constexpr float c_plateauHeight = 1.0f;
		constexpr float c_plateauLeft = 3.5f;
		constexpr float c_plateauRight = 5.5f;
		constexpr float c_plateauFront = 7.0f;
		constexpr float c_plateauBack = 12.0f;
		constexpr float c_walkableDegrees = 30.0f;
		constexpr float c_steepDegrees = 60.0f;
		constexpr float c_steepFront = 8.0f;
		constexpr float c_steepBack = 11.0f;

		// In the middle: a box in the way of the character at its start, and a platform low enough to step onto, which moves to the
		// sides and turns.
		constexpr Math::Vector3 c_boxSize = { 0.8f, 0.8f, 0.8f };
		constexpr Math::Vector3 c_boxPosition = { 0.0f, c_floorTop + 0.4f, 13.0f };
		constexpr Math::Vector3 c_platformSize = { 2.0f, 0.2f, 2.0f };
		constexpr Math::Vector3 c_platformPosition = { 0.0f, c_floorTop + 0.1f, 9.0f };
		constexpr float c_platformHalfPath = 1.5f;

		// Behind the step on the left, where the character walks through it; a thin plate on the floor shows where it is.
		constexpr Math::Vector3 c_triggerPosition = { -3.5f, c_floorTop + 1.0f, 15.0f };
		constexpr Math::Vector3 c_triggerSize = { 2.0f, 2.0f, 2.0f };
		constexpr float c_markerThickness = 0.01f;

		// Looks down at the character from behind and above, and no higher than a little above it, so that it stays above the floor.
		constexpr float c_minOrbitPitch = -75.0f * c_radiansPerDegree;
		constexpr float c_maxOrbitPitch = 10.0f * c_radiansPerDegree;

		// A box from the floor up to the height, sunk into the floor.
		void AddBlock(Scene::Level& level, std::string name, const Math::Vector3& center, float width, float depth, float height)
		{
			const float bottom = c_floorTop - c_sinkDepth;
			const float top = c_floorTop + height;
			AddBox(level, std::move(name), { center.x, (bottom + top) / 2.0f, center.z }, { width, top - bottom, depth });
		}

		// A slab whose top face has its middle at the point and is turned by the rotation.
		void AddSlab(Scene::Level& level, std::string name, const Math::Vector3& topMiddle, const Math::Vector3& size,
			const Math::Quaternion& rotation)
		{
			Scene::GameObject* const slab = AddBox(level, std::move(name), topMiddle - Math::Rotate(c_up, rotation) * (size.y / 2.0f), size);
			slab->transform.rotation = rotation;
		}

		void AddPlateau(Scene::Level& level)
		{
			const float width = c_plateauRight - c_plateauLeft;
			AddBlock(level, "Plateau", { (c_plateauLeft + c_plateauRight) / 2.0f, 0.0f, (c_plateauFront + c_plateauBack) / 2.0f },
				width, c_plateauBack - c_plateauFront, c_plateauHeight);

			// Rises along -z to the back edge: turned around x, its top faces up and toward +z.
			const float walkable = c_walkableDegrees * c_radiansPerDegree;
			const float walkableRun = c_plateauHeight / std::tan(walkable);
			AddSlab(level, "Walkable slope", { (c_plateauLeft + c_plateauRight) / 2.0f, c_floorTop + c_plateauHeight / 2.0f,
				c_plateauBack + walkableRun / 2.0f }, { width, c_slabThickness, c_plateauHeight / std::sin(walkable) },
				Math::QuaternionFromAxisAngle(c_xAxis, walkable));

			// Rises along +x to the left edge: turned around z, its top faces up and toward -x.
			const float steep = c_steepDegrees * c_radiansPerDegree;
			const float steepRun = c_plateauHeight / std::tan(steep);
			AddSlab(level, "Steep slope", { c_plateauLeft - steepRun / 2.0f, c_floorTop + c_plateauHeight / 2.0f,
				(c_steepFront + c_steepBack) / 2.0f }, { c_plateauHeight / std::sin(steep), c_slabThickness, c_steepBack - c_steepFront },
				Math::QuaternionFromAxisAngle(c_zAxis, steep));
		}
	}

	Scene::GameObject& CreateCharacterDemo(Scene::World& world, Scene::GameObject& camera)
	{
		Scene::Level& level = world.AddLevel();
		AddBox(level, "Course floor", c_floorCenter, c_floorSize);
		Scene::GameObject* const tileFloor = level.CreateGameObject("Tile floor");
		tileFloor->transform.position = c_tileFloorPosition;
		tileFloor->AddComponent<Scene::MeshRenderer>()->mesh = c_tileFloorMesh;
		tileFloor->AddComponent<Physics::MeshCollider>()->mesh = c_tileFloorMesh;

		AddBlock(level, "Step", c_stepCenter, c_blockWidth, c_blockWidth, c_stepHeight);
		AddBlock(level, "Ledge", c_ledgeCenter, c_blockWidth, c_blockWidth, c_ledgeHeight);
		AddPlateau(level);

		AddBox(level, "Pushed box", c_boxPosition, c_boxSize)->AddComponent<Physics::Rigidbody>();

		Scene::GameObject* const platform = AddBox(level, "Moving platform", c_platformPosition, c_platformSize);
		platform->AddComponent<Physics::Rigidbody>()->kinematic = true;
		platform->AddComponent<PlatformMover>()->halfPath = c_platformHalfPath;

		Scene::GameObject* const trigger = level.CreateGameObject("Trigger");
		trigger->transform.position = c_triggerPosition;
		Physics::BoxCollider* const triggerCollider = trigger->AddComponent<Physics::BoxCollider>();
		triggerCollider->size = c_triggerSize;
		triggerCollider->trigger = true;
		trigger->AddComponent<TriggerLog>();
		Scene::GameObject* const marker = level.CreateGameObject("Trigger marker");
		marker->transform.position = { c_triggerPosition.x, c_floorTop + c_markerThickness / 2.0f, c_triggerPosition.z };
		marker->transform.scale = { c_triggerSize.x, c_markerThickness, c_triggerSize.z };
		marker->AddComponent<Scene::MeshRenderer>();

		Scene::GameObject* const character = level.CreateGameObject("Character");
		character->transform.position = c_characterStart;
		character->AddComponent<Physics::CharacterController>()->layer = c_characterLayer;
		character->AddComponent<Scene::MeshRenderer>()->mesh = c_capsuleMesh;
		character->AddComponent<CharacterDriver>()->camera = &camera;
		return *character;
	}

	void CharacterDriver::Start()
	{
		if (camera == nullptr || camera->GetComponent<FreeCameraController>() == nullptr ||
			GetGameObject().GetComponent<Physics::CharacterController>() == nullptr)
		{
			throw std::logic_error(std::format("The CharacterDriver of the game object \"{}\" needs a camera with a FreeCameraController "
				"and a CharacterController.", GetGameObject().name));
		}
		m_start = GetGameObject().transform.position;
	}

	void CharacterDriver::Update(float deltaSeconds)
	{
		Input::InputModule& input = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>();
		if (input.WasKeyPressed(c_controlKey))
		{
			SwitchControl();
		}
		UpdateCursor();

		// Along the camera turned only around the world y axis. Both actions stay at rest while the character is not controlled.
		const Input::InputActions& actions = input.GetActions();
		const Math::Vector3 move = actions.Get("Move").value;
		const float yaw = Scene::CameraAnglesFromRotation(camera->transform.rotation).yaw;
		const Math::Vector3 walk = Math::Rotate({ move.x, 0.0f, -move.y }, Math::QuaternionFromAxisAngle(c_up, yaw)) * walkSpeed;

		Physics::CharacterController& controller = *GetGameObject().GetComponent<Physics::CharacterController>();
		if (controller.IsGrounded())
		{
			// Pressed down as fast as a slope at the limit falls away at the walking speed, so that it walks down such slopes.
			m_verticalSpeed = -walkSpeed * std::tan(controller.slopeLimit * c_radiansPerDegree);
			if (actions.Get("Jump").triggered)
			{
				m_verticalSpeed = jumpSpeed;
			}
		}
		else
		{
			m_verticalSpeed += Physics::c_defaultGravity.y * deltaSeconds;
		}
		const Physics::ControllerCollisions collisions = controller.Move(Math::Vector3{ walk.x, m_verticalSpeed, walk.z } * deltaSeconds);
		if (collisions.above && m_verticalSpeed > 0.0f)
		{
			m_verticalSpeed = 0.0f;
		}

		Scene::Transform& transform = GetGameObject().transform;
		if (transform.position.y < m_start.y - c_respawnDepth)
		{
			transform.position = m_start;
			m_verticalSpeed = 0.0f;
		}
	}

	void CharacterDriver::SwitchControl()
	{
		Input::InputModule& input = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>();
		Input::InputActions& actions = input.GetActions();
		m_controlled = !m_controlled;
		if (m_controlled)
		{
			actions.AddContext(c_characterContext, c_characterPriority);
			input.SetCursorLocked(true);
			camera->GetComponent<FreeCameraController>()->Destroy();
			camera->AddComponent<OrbitCamera>()->target = &GetGameObject();
			Log("캐릭터 조작: WASD·왼쪽 스틱으로 걷고 Space·게임패드 A로 뛴다. 마우스로 둘러보고 Esc로 커서를 푼다. C는 자유 카메라");
		}
		else
		{
			actions.RemoveContext(c_characterContext);
			camera->GetComponent<OrbitCamera>()->Destroy();
			camera->AddComponent<FreeCameraController>();
			Log("자유 카메라");
		}
	}

	// Every frame, because the cursor also goes free by itself, and a loaded save can change m_controlled.
	void CharacterDriver::UpdateCursor()
	{
		Input::InputModule& input = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>();
		const std::optional<Input::Pointer> pointer = input.GetPointer();
		if (!m_controlled || input.WasKeyPressed(VK_ESCAPE))
		{
			input.SetCursorLocked(false);
		}
		// When the click ends: the UI module has sent it to the button under the cursor, and no part of it is left for the character.
		else if (pointer && pointer->released)
		{
			input.SetCursorLocked(true);
		}

		if (input.IsCursorLocked())
		{
			input.GetActions().AddContext(c_mouseContext, c_characterPriority);
		}
		else
		{
			input.GetActions().RemoveContext(c_mouseContext);
		}
	}

	void OrbitCamera::Start()
	{
		if (target == nullptr)
		{
			throw std::logic_error(std::format("The OrbitCamera of the game object \"{}\" has no target.", GetGameObject().name));
		}
		const Scene::CameraAngles angles = Scene::CameraAnglesFromRotation(GetGameObject().transform.rotation);
		m_yaw = angles.yaw;
		m_pitch = std::clamp(angles.pitch, c_minOrbitPitch, c_maxOrbitPitch);
	}

	void OrbitCamera::Update(float)
	{
		const Math::Vector3 look = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>().GetActions().Get("Look").value;
		m_yaw = std::remainder(m_yaw - look.x, c_fullTurn);
		m_pitch = std::clamp(m_pitch + look.y, c_minOrbitPitch, c_maxOrbitPitch);

		Scene::Transform& transform = GetGameObject().transform;
		transform.rotation = Scene::CameraRotation({ m_yaw, m_pitch });
		const Math::Vector3 pivot = target->transform.position + c_up * pivotHeight;
		transform.position = pivot - Math::Rotate({ 0.0f, 0.0f, -1.0f }, transform.rotation) * distance;
	}

	void PlatformMover::Start()
	{
		m_start = GetGameObject().transform.position;
	}

	void PlatformMover::Update(float deltaSeconds)
	{
		// x = halfPath sin(phase) moves at `speed` at the middle when the phase turns at speed / halfPath.
		m_phase = std::remainder(m_phase + speed / halfPath * deltaSeconds, c_fullTurn);
		m_angle = std::remainder(m_angle + radiansPerSecond * deltaSeconds, c_fullTurn);
		Scene::Transform& transform = GetGameObject().transform;
		transform.position = { m_start.x + halfPath * std::sin(m_phase), m_start.y, m_start.z };
		transform.rotation = Math::QuaternionFromAxisAngle(c_up, m_angle);
	}

	void TriggerLog::OnTriggerEnter(Physics::Collider& other)
	{
		Log("트리거 \"{}\"에 \"{}\" 들어옴", GetGameObject().name, other.GetGameObject().name);
	}

	void TriggerLog::OnTriggerExit(Physics::Collider& other)
	{
		Log("트리거 \"{}\"에서 \"{}\" 나감", GetGameObject().name, other.GetGameObject().name);
	}
}
