// Reflected components for the tests: what moves the scene of the continuity test from frame to frame, one that counts its Start
// and OnDestroy calls, one that forgets its state, one that saves during an update, and one with STATE() members, a pointer property and a SaveState list.
#pragma once

#include "..\Physics\CharacterController.h"
#include "..\Physics\ContactListener.h"
#include "..\Physics\Rigidbody.h"
#include "..\Plugins\Animation\Animator.h"
#include "..\Scene\GameObject.h"
#include "..\Scene\WorldSnapshot.h"

#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace Testing
{
	// Calls of Start and OnDestroy of every StartCounter.
	inline int g_starts = 0;
	inline int g_destroys = 0;

	// Moves a kinematic platform back and forth along x before physics.
	CLASS()
	class Mover : public Scene::Component
	{
		GENERATED_BODY()
	public:
		Mover() : Component(Scene::TickGroup::PrePhysics) {}

		void Start() override
		{
			m_start = GetGameObject().transform.position;
		}

		void Update(float deltaSeconds) override
		{
			m_phase += radiansPerSecond * deltaSeconds;
			GetGameObject().transform.position = { m_start.x + halfPath * std::sin(m_phase), m_start.y, m_start.z };
		}

		PROPERTY() float halfPath = 1.0f;			// Meters.
		PROPERTY() float radiansPerSecond = 1.0f;

	private:
		STATE() Math::Vector3 m_start = { 0.0f, 0.0f, 0.0f };
		STATE() float m_phase = 0.0f;
	};

	// Walks the character controller of its game object back and forth and lets it fall.
	CLASS()
	class Walker : public Scene::Component
	{
		GENERATED_BODY()
	public:
		Walker() : Component(Scene::TickGroup::PrePhysics) {}

		void Update(float deltaSeconds) override
		{
			Physics::CharacterController& controller = *GetGameObject().GetComponent<Physics::CharacterController>();
			m_fallSpeed = controller.IsGrounded() ? 0.0f : m_fallSpeed + gravity * deltaSeconds;
			m_time += deltaSeconds;
			controller.Move({ walkSpeed * std::sin(m_time) * deltaSeconds, -m_fallSpeed * deltaSeconds, 0.0f });
		}

		PROPERTY() float gravity = 9.81f;	// Meters per second squared.
		PROPERTY() float walkSpeed = 0.5f;	// Meters per second at most.

	private:
		STATE() float m_fallSpeed = 0.0f;
		STATE() float m_time = 0.0f;
	};

	// Sets the parameters of the controller of the Animator of its game object: a speed that rises and falls, and a trigger every
	// hopFrames frames.
	CLASS()
	class Driver : public Scene::Component
	{
		GENERATED_BODY()
	public:
		Driver() : Component(Scene::TickGroup::PrePhysics) {}

		void Update(float deltaSeconds) override
		{
			Animation::Animator& animator = *GetGameObject().GetComponent<Animation::Animator>();
			m_time += deltaSeconds;
			animator.SetFloat("speed", (1.0f + std::sin(m_time)) / 2.0f);
			if (++m_frames % hopFrames == 0)
			{
				animator.SetTrigger("hop");
			}
		}

		PROPERTY() uint32_t hopFrames = 50;

	private:
		STATE() float m_time = 0.0f;
		STATE() uint32_t m_frames = 0;
	};

	// Cross-fades the Animator of its game object, which plays without a controller, between two clips every fadeFrames frames.
	CLASS()
	class Dancer : public Scene::Component
	{
		GENERATED_BODY()
	public:
		Dancer() : Component(Scene::TickGroup::PrePhysics) {}

		void Update(float) override
		{
			if (m_frames++ % fadeFrames == 0)
			{
				m_wide = !m_wide;
				GetGameObject().GetComponent<Animation::Animator>()->CrossFade(m_wide ? wideClip : clip, fadeSeconds);
			}
		}

		PROPERTY() std::string clip;
		PROPERTY() std::string wideClip;
		PROPERTY() uint32_t fadeFrames = 40;
		PROPERTY() float fadeSeconds = 0.5f;

	private:
		STATE() uint32_t m_frames = 0;
		STATE() bool m_wide = false;
	};

	// Gives the Rigidbody of its game object the velocity in the frame launchFrame.
	CLASS()
	class Launcher : public Scene::Component
	{
		GENERATED_BODY()
	public:
		Launcher() : Component(Scene::TickGroup::PrePhysics) {}

		void Update(float) override
		{
			if (++m_frames == launchFrame)
			{
				GetGameObject().GetComponent<Physics::Rigidbody>()->linearVelocity = velocity;
			}
		}

		PROPERTY() uint32_t launchFrame = 1;
		PROPERTY() Math::Vector3 velocity = { 0.0f, 0.0f, 0.0f };

	private:
		STATE() uint32_t m_frames = 0;
	};

	// Counts its Start and OnDestroy calls in g_starts and g_destroys, and its frames.
	CLASS()
	class StartCounter : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override { g_starts++; }
		void OnDestroy() override { g_destroys++; }
		void Update(float) override { frames++; }

		STATE() uint32_t frames = 0;
	};

	// Moves its game object along x by a count of its frames that it does not save.
	CLASS()
	class Forgetful : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float) override { GetGameObject().transform.position.x = static_cast<float>(++m_frames); }

	private:
		uint32_t m_frames = 0;
	};

	// Saves the world in its Update, which is an error.
	CLASS()
	class Saver : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float) override
		{
			try
			{
				Scene::WorldSnapshot::Save(GetGameObject().GetLevel().GetWorld());
			}
			catch (const std::logic_error& error)
			{
				message = error.what();
			}
		}

		std::string message;	// Of the error.
	};

	// Writes down what physics tells it, as "<event> <name of the other game object>", which a list holds and SaveState saves, and
	// keeps the last of those game objects and the count of frames in STATE() members.
	CLASS()
	class Journal : public Scene::Component, public Physics::ContactListener
	{
		GENERATED_BODY()
	public:
		void Update(float) override
		{
			m_frames++;
		}

		void OnCollisionEnter(Physics::Collider& other) override { Write("collisionEnter", other); }
		void OnCollisionExit(Physics::Collider& other) override { Write("collisionExit", other); }
		void OnTriggerEnter(Physics::Collider& other) override { Write("triggerEnter", other); }
		void OnTriggerExit(Physics::Collider& other) override { Write("triggerExit", other); }

		void SaveState(Json::Object& state, const Scene::StateWriter&) const override
		{
			state.push_back({ "entries", Json::Array(entries.begin(), entries.end()) });
		}

		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override
		{
			if (const Json::Value* const value = Scene::StateReader::Find(state, "entries"))
			{
				const Json::Array& array = reader.Array(*value, "entries");
				entries.clear();
				for (const Json::Value& entry : array)
				{
					entries.push_back(reader.String(entry, "entries"));
				}
			}
		}

		const Scene::GameObject* GetLastOther() const { return m_lastOther; }
		uint32_t GetFrames() const { return m_frames; }

		std::vector<std::string> entries;
		PROPERTY() StartCounter* watched = nullptr;	// For pointers to components.

	private:
		void Write(const char* event, Physics::Collider& other)
		{
			m_lastOther = &other.GetGameObject();
			entries.push_back(std::string(event) + " " + m_lastOther->name);
		}

		STATE() Scene::GameObject* m_lastOther = nullptr;
		STATE() uint32_t m_frames = 0;
	};
}
