#pragma once

#include "Physics\ContactListener.h"
#include "Scene\GameObject.h"
#include "Scene\World.h"

#include <cstdint>
#include <numbers>

namespace CustomEngine
{
	// A course in a level of its own, behind the camera at its start: a floor with a walkable and a too steep slope up to a block
	// to fall off, a step that the character climbs and a ledge that it does not, a platform that moves and turns, a box to push and
	// a trigger that logs when something enters it; and on its left a long floor of repeating tiles, to watch mips and anisotropic
	// filtering on. A capsule character stands on the course. C switches the camera between the free camera and the character, which
	// then walks relative to the camera, jumps and has the camera orbit it with the actions of the contexts "Character" and
	// "CharacterMouse" of Assets\Input\Actions.json. Returns the character, whose CharacterController is on c_characterLayer.
	Scene::GameObject& CreateCharacterDemo(Scene::World& world, Scene::GameObject& camera);

	// A layer of its own for the character, which the feet of the fox of the hill demo do not stand on (HillDemo.h).
	constexpr int32_t c_characterLayer = 2;

	// Moves the CharacterController of its game object with gravity and, while the character is controlled, with the input. C
	// switches control: it replaces the FreeCameraController of `camera` with an OrbitCamera around the character, and back. Control
	// locks the cursor, so that the mouse looks around without a button; Escape frees it, and a click in the window locks it again.
	// A character that falls below the course comes back to where it started. Throws std::logic_error at the start without a camera
	// or without a CharacterController.
	CLASS()
	class CharacterDriver : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Update(float deltaSeconds) override;

		PROPERTY() Scene::GameObject* camera = nullptr;
		PROPERTY() float walkSpeed = 3.0f;	// Meters per second.
		PROPERTY() float jumpSpeed = 5.0f;	// Meters per second up, about 1.3 m high.

	private:
		void SwitchControl();
		void UpdateCursor();

		STATE() Math::Vector3 m_start = {};
		STATE() float m_verticalSpeed = 0.0f;
		STATE() bool m_controlled = false;
	};

	// Turns its game object around `target` with the input action "Look", looking at a point pivotHeight above the target from
	// `distance` away. After physics, so that it sees where the target moved in this frame.
	CLASS()
	class OrbitCamera : public Scene::Component
	{
		GENERATED_BODY()
	public:
		OrbitCamera() : Component(Scene::TickGroup::PostPhysics) {}

		void Start() override;
		void Update(float deltaSeconds) override;

		PROPERTY() Scene::GameObject* target = nullptr;
		PROPERTY() float distance = 5.0f;		// Meters.
		PROPERTY() float pivotHeight = 0.6f;	// Meters above the position of the target.

	private:
		// Scene::CameraAngles, apart so that a snapshot of the world saves them.
		STATE() float m_yaw = 0.0f;
		STATE() float m_pitch = 0.0f;
	};

	// Moves its game object back and forth along the world x axis, halfPath to each side of where it started, slowing down at the
	// ends, and turns it around the world y axis. Before physics, so that a character on it follows it in the same frame.
	CLASS()
	class PlatformMover : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PlatformMover() : Component(Scene::TickGroup::PrePhysics) {}

		void Start() override;
		void Update(float deltaSeconds) override;

		PROPERTY() float halfPath = 2.0f;	// Meters.
		PROPERTY() float speed = 1.0f;		// Meters per second at the middle.
		PROPERTY() float radiansPerSecond = std::numbers::pi_v<float> / 8.0f;

	private:
		STATE() Math::Vector3 m_start = {};
		STATE() float m_phase = 0.0f;	// Radians of the back and forth movement.
		STATE() float m_angle = 0.0f;	// Radians of the turn.
	};

	// Logs the name of what enters and what leaves the trigger collider of its game object.
	CLASS()
	class TriggerLog : public Scene::Component, public Physics::ContactListener
	{
		GENERATED_BODY()
	public:
		void OnTriggerEnter(Physics::Collider& other) override;
		void OnTriggerExit(Physics::Collider& other) override;
	};
}
