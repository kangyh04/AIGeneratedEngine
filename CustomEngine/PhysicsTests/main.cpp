// Tests the physics modules through worlds that use them: falling, resting, stacking, bouncing, friction, kinematic bodies, inactive
// game objects, the lifetime of the components, fixed steps, determinism, the null module, rays, triggers, contact events, saving
// and loading, and invalid setups. Prints every failed check and returns 1 if there is one.

#include "TestListener.h"

#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Physics\Rigidbody.h"
#include "..\Scene\LevelFile.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <format>
#include <limits>
#include <numbers>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
	using Math::Quaternion;
	using Math::Vector3;
	using Physics::BoxCollider;
	using Physics::Rigidbody;
	using Physics::SphereCollider;
	using Scene::GameObject;
	using Scene::Level;
	using Scene::World;
	using Testing::EventLog;
	using Testing::g_events;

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

	// Passes if actual is below the limit; written so that NaN fails.
	void CheckBelow(const std::string& name, double actual, double limit, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(actual < limit))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g, which is not below %.9g\n", location.line(), name.c_str(), actual, limit);
		}
	}

	void CheckAbove(const std::string& name, double actual, double limit, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(actual > limit))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g, which is not above %.9g\n", location.line(), name.c_str(), actual, limit);
		}
	}

	void CheckNear(const std::string& name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g, off by %.3g with %.3g allowed\n", location.line(), name.c_str(),
				actual, expected, std::abs(actual - expected), tolerance);
		}
	}

	// Passes if the function throws a TException whose message contains `part`.
	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, const std::string& part, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		std::string message = "nothing";
		try
		{
			function();
		}
		catch (const TException& exception)
		{
			message = exception.what();
		}
		catch (const std::exception& exception)
		{
			message = std::string("another exception: ") + exception.what();
		}
		Check(message.find(part) != std::string::npos, std::format("{}: the message has \"{}\", not \"{}\"", expectation, part, message),
			location);
	}

	constexpr float c_step = Physics::c_fixedStepSeconds;
	constexpr Quaternion c_noRotation = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr Vector3 c_unitSize = { 1.0f, 1.0f, 1.0f };

	// A world with a physics module and one level. Each Run frame takes exactly one step.
	struct TestWorld
	{
		World world;
		Level& level;

		explicit TestWorld(Physics::CreatePhysicsFunction createPhysics = Physics::CreateImpulsePhysicsModule) : level(world.AddLevel())
		{
			world.AddModule(createPhysics());
		}

		void Run(float seconds)
		{
			const long frames = std::lround(seconds / c_step);
			for (long frame = 0; frame < frames; frame++)
			{
				world.Update(c_step);
			}
		}
	};

	GameObject* AddBox(Level& level, const char* name, const Vector3& position, const Vector3& size, bool dynamic,
		const Quaternion& rotation = c_noRotation)
	{
		GameObject* const gameObject = level.CreateGameObject(name);
		gameObject->transform.position = position;
		gameObject->transform.rotation = rotation;
		gameObject->AddComponent<BoxCollider>()->size = size;
		if (dynamic)
		{
			gameObject->AddComponent<Rigidbody>();
		}
		return gameObject;
	}

	GameObject* AddBall(Level& level, const char* name, const Vector3& position, float radius)
	{
		GameObject* const gameObject = level.CreateGameObject(name);
		gameObject->transform.position = position;
		gameObject->AddComponent<SphereCollider>()->radius = radius;
		gameObject->AddComponent<Rigidbody>();
		return gameObject;
	}

	// A static box whose top is at y = 0.
	constexpr float c_floorWidth = 20.0f;
	GameObject* AddFloor(Level& level)
	{
		return AddBox(level, "Floor", { 0.0f, -0.5f, 0.0f }, { c_floorWidth, 1.0f, c_floorWidth }, false);
	}

	Rigidbody& RigidbodyOf(GameObject* gameObject)
	{
		return *gameObject->GetComponent<Rigidbody>();
	}

	// The lowest point of a box: below 0 it overlaps the floor.
	float Bottom(const GameObject* box, const Vector3& size)
	{
		const Quaternion& rotation = box->transform.rotation;
		return box->transform.position.y - 0.5f * (size.x * std::abs(Math::Rotate({ 1.0f, 0.0f, 0.0f }, rotation).y) +
			size.y * std::abs(Math::Rotate({ 0.0f, 1.0f, 0.0f }, rotation).y) + size.z * std::abs(Math::Rotate({ 0.0f, 0.0f, 1.0f }, rotation).y));
	}

	// The angle of a rotation, in radians.
	float Angle(const Quaternion& rotation)
	{
		return 2.0f * std::acos(std::min(std::abs(rotation.w), 1.0f));
	}

	// The bits of the position and the rotation of every game object of the level.
	std::vector<uint32_t> State(const Level& level)
	{
		std::vector<uint32_t> state;
		for (const std::unique_ptr<GameObject>& gameObject : level.GetGameObjects())
		{
			const Scene::Transform& transform = gameObject->transform;
			for (float value : { transform.position.x, transform.position.y, transform.position.z, transform.rotation.x, transform.rotation.y,
				transform.rotation.z, transform.rotation.w })
			{
				state.push_back(std::bit_cast<uint32_t>(value));
			}
		}
		return state;
	}

	bool SameBits(const Vector3& a, const Vector3& b)
	{
		return std::bit_cast<uint32_t>(a.x) == std::bit_cast<uint32_t>(b.x) && std::bit_cast<uint32_t>(a.y) == std::bit_cast<uint32_t>(b.y) &&
			std::bit_cast<uint32_t>(a.z) == std::bit_cast<uint32_t>(b.z);
	}

	// Boxes and balls that fall, tumble and hit each other, for the tests that compare runs.
	void FillTumbling(Level& level)
	{
		AddFloor(level);
		AddBox(level, "Tipped", { 0.0f, 2.0f, 0.0f }, c_unitSize, true, Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 1.0f }, 0.6f));
		AddBox(level, "Long", { 0.3f, 3.5f, 0.2f }, { 2.0f, 0.5f, 0.5f }, true, Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.2f }, 1.1f));
		AddBall(level, "Ball", { -0.2f, 5.0f, 0.1f }, 0.4f);
		AddBall(level, "Small ball", { 0.1f, 6.0f, -0.3f }, 0.25f);
		RigidbodyOf(AddBox(level, "Spinning", { 1.0f, 1.0f, 1.0f }, c_unitSize, true)).angularVelocity = { 0.0f, 3.0f, 1.0f };
	}

	// ------------------------------------------------------------------------------------------------------------- Simulation

	// The overlap that a resting contact keeps, with room for rounding: the module removes what is beyond 0.01 m.
	constexpr float c_restingOverlap = 0.02f;
	constexpr float c_restSpeed = 0.01f;		// Meters per second.
	constexpr float c_restAngularSpeed = 0.02f;	// Radians per second.

	void TestGravity()
	{
		TestWorld scene;
		GameObject* const falling = AddBox(scene.level, "Falling", { 0.0f, 10.0f, 0.0f }, c_unitSize, true);
		scene.world.Update(c_step);
		CheckNear("the velocity after one step", RigidbodyOf(falling).linearVelocity.y, Physics::c_defaultGravity.y * c_step, 1e-6);
		CheckNear("the height after one step", falling->transform.position.y, 10.0 + Physics::c_defaultGravity.y * c_step * c_step, 1e-5);

		constexpr Vector3 c_sideways = { 2.0f, 0.0f, 0.0f };
		scene.world.GetModule<Physics::PhysicsModule>().SetGravity(c_sideways);
		const Vector3 before = RigidbodyOf(falling).linearVelocity;
		scene.world.Update(c_step);
		const Vector3 after = RigidbodyOf(falling).linearVelocity;
		CheckNear("x velocity after a step with sideways gravity", after.x - before.x, c_sideways.x * c_step, 1e-6);
		CheckNear("y velocity after a step with sideways gravity", after.y - before.y, 0.0, 0.0);
	}

	void TestBoxComesToRest()
	{
		constexpr float c_settleSeconds = 4.0f;
		constexpr float c_restingSeconds = 1.0f;
		constexpr float c_maxRestingMove = 1e-3f;

		// Tipped over two axes, so that it lands on a corner and has to settle on a face.
		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true,
			Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 1.0f }, 0.6f));
		scene.Run(c_settleSeconds);

		const Rigidbody& rigidbody = RigidbodyOf(box);
		CheckBelow("the speed of a box after it settled", Math::Length(rigidbody.linearVelocity), c_restSpeed);
		CheckBelow("the angular speed of a box after it settled", Math::Length(rigidbody.angularVelocity), c_restAngularSpeed);
		CheckAbove("the bottom of a resting box", Bottom(box, c_unitSize), -c_restingOverlap);
		CheckNear("the height of a box resting on a face", box->transform.position.y, 0.5, c_restingOverlap);

		const Vector3 settled = box->transform.position;
		scene.Run(c_restingSeconds);
		CheckBelow("how far a resting box moves in a second", Math::Length(box->transform.position - settled), c_maxRestingMove);
	}

	void TestStack()
	{
		constexpr float c_stackSeconds = 10.0f;
		constexpr float c_maxDrift = 0.05f;	// Meters.
		constexpr float c_maxTilt = 0.05f;	// Radians.
		constexpr float c_offsets[] = { 0.0f, 0.15f, 0.3f };

		TestWorld scene;
		AddFloor(scene.level);
		std::vector<GameObject*> boxes;
		for (size_t i = 0; i < std::size(c_offsets); i++)
		{
			boxes.push_back(AddBox(scene.level, "Stacked", { c_offsets[i], 0.5f + static_cast<float>(i), 0.0f }, c_unitSize, true));
		}
		scene.Run(c_stackSeconds);

		for (size_t i = 0; i < boxes.size(); i++)
		{
			const Vector3 expected = { c_offsets[i], 0.5f + static_cast<float>(i), 0.0f };
			const std::string name = std::format("box {} of the stack", i);
			CheckBelow("how far " + name + " moved in 10 s", Math::Length(boxes[i]->transform.position - expected), c_maxDrift);
			CheckBelow("the angle " + name + " turned in 10 s", Angle(boxes[i]->transform.rotation), c_maxTilt);
		}
	}

	// The highest the bottom of a ball gets after it starts to rise again.
	float ReboundHeight(float dropHeight, float restitution)
	{
		constexpr float c_radius = 0.5f;
		constexpr float c_maxSeconds = 3.0f;

		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const ball = AddBall(scene.level, "Ball", { 0.0f, dropHeight + c_radius, 0.0f }, c_radius);
		ball->GetComponent<SphereCollider>()->restitution = restitution;
		bool rising = false;
		float highest = 0.0f;
		for (int frame = 0; frame < static_cast<int>(c_maxSeconds / c_step); frame++)
		{
			scene.world.Update(c_step);
			const float velocity = RigidbodyOf(ball).linearVelocity.y;
			if (rising && velocity < 0.0f)
			{
				break;
			}
			rising = rising || velocity > 0.0f;
			if (rising)
			{
				highest = std::max(highest, ball->transform.position.y - c_radius);
			}
		}
		return highest;
	}

	void TestRestitution()
	{
		constexpr float c_dropHeight = 2.0f;
		constexpr float c_maxDeadHeight = 0.02f;		// Meters.
		constexpr float c_minElasticShare = 0.9f;		// Of the drop height.
		constexpr float c_maxElasticShare = 1.05f;

		CheckBelow("the rebound of a ball without restitution", ReboundHeight(c_dropHeight, 0.0f), c_maxDeadHeight);
		const float elastic = ReboundHeight(c_dropHeight, 1.0f);
		CheckAbove("the rebound of a ball with restitution 1", elastic, c_minElasticShare * c_dropHeight);
		CheckBelow("the rebound of a ball with restitution 1", elastic, c_maxElasticShare * c_dropHeight);
	}

	// How far a box slides down a slope of 20 degrees in a second.
	float SlideDistance(float friction)
	{
		constexpr float c_slopeAngle = std::numbers::pi_v<float> / 9.0f;
		constexpr float c_gap = 0.001f;	// Above the slope, so that the box starts without overlap.

		TestWorld scene;
		const Quaternion tilt = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, c_slopeAngle);
		GameObject* const slope = AddBox(scene.level, "Slope", { 0.0f, 0.0f, 0.0f }, { c_floorWidth, 1.0f, 4.0f }, false, tilt);
		const Vector3 up = Math::Rotate({ 0.0f, 1.0f, 0.0f }, tilt);
		GameObject* const box = AddBox(scene.level, "Box", up * (1.0f + c_gap), c_unitSize, true, tilt);
		slope->GetComponent<BoxCollider>()->friction = friction;
		box->GetComponent<BoxCollider>()->friction = friction;

		const Vector3 start = box->transform.position;
		scene.Run(1.0f);
		return Math::Length(box->transform.position - start);
	}

	void TestFriction()
	{
		constexpr float c_maxStickingSlide = 0.02f;	// Meters.
		// Without friction the box slides g sin(20 degrees) / 2 = 1.68 m in a second.
		constexpr float c_minFreeSlide = 1.5f;

		CheckBelow("how far a box slides on a slope of 20 degrees with friction 1", SlideDistance(1.0f), c_maxStickingSlide);
		CheckAbove("how far a box slides on a slope of 20 degrees without friction", SlideDistance(0.0f), c_minFreeSlide);
	}

	void TestKinematic()
	{
		constexpr float c_pushSpeed = 1.0f;		// Meters per second.
		constexpr float c_pushSeconds = 2.0f;	// The pusher touches the box after half a second and then pushes it 1.5 m.
		constexpr float c_minPushed = 1.3f;

		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const pushed = AddBox(scene.level, "Pushed", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
		GameObject* const pusher = AddBox(scene.level, "Pusher", { -1.5f, 0.5f, 0.0f }, c_unitSize, true);
		RigidbodyOf(pusher).kinematic = true;
		Vector3 expected = pusher->transform.position;
		for (int frame = 0; frame < static_cast<int>(c_pushSeconds / c_step); frame++)
		{
			expected.x += c_pushSpeed * c_step;
			pusher->transform.position = expected;
			scene.world.Update(c_step);
		}
		CheckAbove("how far a kinematic box pushed a dynamic one", pushed->transform.position.x, c_minPushed);
		CheckAbove("the gap between the centers of the pushed and the pushing box", pushed->transform.position.x - pusher->transform.position.x,
			1.0f - c_restingOverlap);
		Check(SameBits(pusher->transform.position, expected) && Angle(pusher->transform.rotation) == 0.0f,
			"the physics module does not move a kinematic box");

		// Landing on a kinematic box does not move it.
		TestWorld landing;
		GameObject* const platform = AddBox(landing.level, "Platform", { 0.0f, 0.0f, 0.0f }, { 4.0f, 1.0f, 4.0f }, true);
		RigidbodyOf(platform).kinematic = true;
		GameObject* const falling = AddBox(landing.level, "Falling", { 0.0f, 3.0f, 0.0f }, c_unitSize, true);
		landing.Run(2.0f);
		Check(SameBits(platform->transform.position, { 0.0f, 0.0f, 0.0f }) && Angle(platform->transform.rotation) == 0.0f,
			"a dynamic box landing on a kinematic box does not move it");
		CheckNear("the height of a box resting on a kinematic box", falling->transform.position.y, 1.0, c_restingOverlap);
	}

	void TestInactive()
	{
		TestWorld scene;
		GameObject* const floor = AddFloor(scene.level);
		GameObject* const platform = AddBox(scene.level, "Platform", { 0.0f, 2.0f, 0.0f }, { 4.0f, 0.2f, 4.0f }, false);
		platform->active = false;
		GameObject* const falling = AddBox(scene.level, "Falling", { 0.0f, 4.0f, 0.0f }, c_unitSize, true);
		GameObject* const sleeping = AddBox(scene.level, "Sleeping", { 5.0f, 4.0f, 0.0f }, c_unitSize, true);
		sleeping->active = false;
		scene.Run(2.0f);
		CheckNear("the height of a box that fell through an inactive platform onto the floor", falling->transform.position.y, 0.5,
			c_restingOverlap);
		Check(SameBits(sleeping->transform.position, { 5.0f, 4.0f, 0.0f }), "a box that was never active does not fall");

		// A started body that becomes inactive keeps its place and its velocity, and goes on from them when it is active again.
		sleeping->active = true;
		scene.Run(0.25f);
		const Vector3 position = sleeping->transform.position;
		const Vector3 velocity = RigidbodyOf(sleeping).linearVelocity;
		CheckBelow("the vertical velocity of a falling box", velocity.y, 0.0);
		sleeping->active = false;
		scene.Run(0.5f);
		Check(SameBits(sleeping->transform.position, position) && SameBits(RigidbodyOf(sleeping).linearVelocity, velocity),
			"an inactive box keeps its place and its velocity");
		sleeping->active = true;
		scene.world.Update(c_step);
		CheckNear("the vertical velocity of a box one step after it is active again", RigidbodyOf(sleeping).linearVelocity.y,
			velocity.y + Physics::c_defaultGravity.y * c_step, 1e-6);
		CheckBelow("the height of a box one step after it is active again", sleeping->transform.position.y, position.y);

		// An inactive collider does not hold up what rests on it.
		floor->active = false;
		scene.Run(0.5f);
		CheckBelow("the height of a box whose floor became inactive", falling->transform.position.y, 0.0);
	}

	void TestWithoutCollider()
	{
		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const ghost = scene.level.CreateGameObject("Ghost");
		ghost->transform.position = { 0.0f, 2.0f, 0.0f };
		ghost->AddComponent<Rigidbody>()->angularVelocity = { 0.0f, 1.0f, 0.0f };
		scene.Run(1.0f);
		CheckBelow("the height of a body without a collider that fell through the floor", ghost->transform.position.y, -2.0);
		CheckNear("the angle that a body without a collider turned in a second", Angle(ghost->transform.rotation), 1.0, 1e-4);
	}

	void TestScale()
	{
		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const box = AddBox(scene.level, "Flat box", { 0.0f, 1.0f, 0.0f }, c_unitSize, true);
		box->transform.scale = { 2.0f, 0.5f, 1.0f };
		GameObject* const ball = AddBall(scene.level, "Ball", { 4.0f, 3.0f, 0.0f }, 0.5f);
		ball->transform.scale = { 1.0f, 3.0f, -2.0f };
		scene.Run(3.0f);
		CheckNear("the height of a box with the scale 0.5 along y", box->transform.position.y, 0.25, c_restingOverlap);
		CheckNear("the height of a ball whose largest scale factor is 3", ball->transform.position.y, 1.5, c_restingOverlap);
	}

	// ------------------------------------------------------------------------------------------------------------- Lifetime

	// Counts the components that the physics module holds, and how many it held when it was destroyed.
	class CountingPhysics : public Physics::PhysicsModule
	{
	public:
		CountingPhysics(int& count, int& countAtDestruction) : m_count(count), m_countAtDestruction(countAtDestruction) {}
		~CountingPhysics() override { m_countAtDestruction = m_count; }

		void SetGravity(const Vector3&) override {}
		std::optional<Physics::RaycastHit> Raycast(const Vector3&, const Vector3&, float) const override { return std::nullopt; }

	private:
		void AddRigidbody(Rigidbody&) override { m_count++; }
		void RemoveRigidbody(Rigidbody&) override { m_count--; }
		void AddCollider(Physics::Collider&) override { m_count++; }
		void RemoveCollider(Physics::Collider&) override { m_count--; }

		int& m_count;
		int& m_countAtDestruction;
	};

	void TestLifetime()
	{
		constexpr int c_notDestroyed = -1;
		int count = 0;
		int countAtDestruction = c_notDestroyed;
		{
			World world;
			world.AddModule(std::make_unique<CountingPhysics>(count, countAtDestruction));
			Level& level = world.AddLevel();
			GameObject* const first = AddBox(level, "First", { 0.0f, 0.0f, 0.0f }, c_unitSize, true);
			GameObject* const second = AddBox(level, "Second", { 0.0f, 0.0f, 0.0f }, c_unitSize, true);
			AddBox(level, "Inactive", { 0.0f, 0.0f, 0.0f }, c_unitSize, true)->active = false;
			Level& other = world.AddLevel();
			AddBox(other, "Other", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
			Check(count == 0, "components are added to the physics module when they start, not before");
			world.Update(c_step);
			Check(count == 5, std::format("Start adds the components of active game objects, {} of 5", count));

			first->GetComponent<BoxCollider>()->Destroy();
			Check(count == 5, "Destroy of a component waits for the end of the frame");
			world.Update(c_step);
			Check(count == 4, std::format("a destroyed collider is removed, {} of 4 left", count));
			second->Destroy();
			world.Update(c_step);
			Check(count == 2, std::format("a destroyed game object removes its components, {} of 2 left", count));
			world.RemoveLevel(other);
			world.Update(c_step);
			Check(count == 1, std::format("a removed level removes its components, {} of 1 left", count));
		}
		Check(countAtDestruction == 0, std::format("destroying the world removes every component before the module, {} were left",
			countAtDestruction));
	}

	void TestRemovalStopsSimulation()
	{
		// A body without its Rigidbody stays where it is, as a static collider.
		{
			TestWorld scene;
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 5.0f, 0.0f }, c_unitSize, true);
			scene.Run(0.25f);
			RigidbodyOf(box).Destroy();
			scene.world.Update(c_step);
			const Vector3 stopped = box->transform.position;
			scene.Run(0.5f);
			Check(SameBits(box->transform.position, stopped), "a box stops falling when its Rigidbody is destroyed");
		}

		// What a floor holds up falls when the floor loses its collider, is destroyed or leaves with its level.
		enum class Removal { Collider, GameObject, Level };
		for (const Removal removal : { Removal::Collider, Removal::GameObject, Removal::Level })
		{
			TestWorld scene;
			Level& floorLevel = scene.world.AddLevel();
			GameObject* const floor = AddFloor(floorLevel);
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			scene.Run(0.5f);
			CheckNear("the height of a box on the floor", box->transform.position.y, 0.5, c_restingOverlap);
			switch (removal)
			{
			case Removal::Collider:
				floor->GetComponent<BoxCollider>()->Destroy();
				break;
			case Removal::GameObject:
				floor->Destroy();
				break;
			case Removal::Level:
				scene.world.RemoveLevel(floorLevel);
				break;
			}
			scene.Run(0.5f);
			CheckBelow(std::format("the height of a box after the floor was removed in way {}", static_cast<int>(removal)),
				box->transform.position.y, 0.0);
		}

		// The real module outlives the components when the world is destroyed; a failed removal asserts in Debug.
		{
			TestWorld scene;
			FillTumbling(scene.level);
			scene.Run(0.5f);
		}
	}

	// ------------------------------------------------------------------------------------------------------------- Steps

	void TestAddOrder()
	{
		const auto run = [](bool rigidbodyFirst)
		{
			TestWorld scene;
			AddFloor(scene.level);
			for (int i = 0; i < 3; i++)
			{
				GameObject* const box = scene.level.CreateGameObject("Box");
				box->transform.position = { 0.2f * static_cast<float>(i), 1.0f + 1.5f * static_cast<float>(i), 0.0f };
				box->transform.rotation = Math::QuaternionFromAxisAngle({ 1.0f, 0.5f, 0.0f }, 0.4f * static_cast<float>(i));
				if (rigidbodyFirst)
				{
					box->AddComponent<Rigidbody>();
					box->AddComponent<BoxCollider>();
				}
				else
				{
					box->AddComponent<BoxCollider>();
					box->AddComponent<Rigidbody>();
				}
			}
			scene.Run(2.0f);
			return State(scene.level);
		};
		Check(run(true) == run(false), "adding the Rigidbody before or after the collider gives the same result");
	}

	void TestFixedSteps()
	{
		constexpr int c_frames = 60;

		TestWorld halves;
		TestWorld wholes;
		FillTumbling(halves.level);
		FillTumbling(wholes.level);
		for (int frame = 0; frame < c_frames; frame++)
		{
			wholes.world.Update(2.0f * c_step);
			halves.world.Update(c_step);
			halves.world.Update(c_step);
		}
		Check(State(halves.level) == State(wholes.level), "frames of two steps give the same result as twice as many frames of one step");

		TestWorld shortFrames;
		FillTumbling(shortFrames.level);
		const std::vector<uint32_t> start = State(shortFrames.level);
		shortFrames.world.Update(0.5f * c_step);
		Check(State(shortFrames.level) == start, "a frame shorter than a step does not step");
		shortFrames.world.Update(0.5f * c_step);
		TestWorld oneStep;
		FillTumbling(oneStep.level);
		oneStep.world.Update(c_step);
		Check(State(shortFrames.level) == State(oneStep.level), "two frames of half a step take one step");

		constexpr float c_longFrame = 10.0f;
		TestWorld capped;
		TestWorld counted;
		FillTumbling(capped.level);
		FillTumbling(counted.level);
		capped.world.Update(c_longFrame);
		for (int step = 0; step < Physics::c_maxStepsPerFrame; step++)
		{
			counted.world.Update(c_step);
		}
		Check(State(capped.level) == State(counted.level), "a long frame takes only the steps that one frame can take");
		capped.world.Update(c_step);
		counted.world.Update(c_step);
		Check(State(capped.level) == State(counted.level), "the time beyond the steps of a long frame is dropped");
	}

	void TestDeterminism()
	{
		const auto run = []
		{
			TestWorld scene;
			FillTumbling(scene.level);
			for (int i = 0; i < 3; i++)
			{
				AddBox(scene.level, "Stacked", { 3.0f, 0.5f + static_cast<float>(i), 0.0f }, c_unitSize, true);
			}
			scene.Run(3.0f);
			return State(scene.level);
		};
		Check(run() == run(), "the same scene gives the same positions and rotations to the bit");
	}

	void TestNullModule()
	{
		TestWorld scene(Physics::CreateNullPhysicsModule);
		AddFloor(scene.level);
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 3.0f, 0.0f }, c_unitSize, true);
		RigidbodyOf(box).linearVelocity = { 1.0f, 0.0f, 0.0f };
		scene.world.GetModule<Physics::PhysicsModule>().SetGravity({ 0.0f, -1.0f, 0.0f });
		const std::vector<uint32_t> start = State(scene.level);
		scene.Run(1.0f);
		Check(State(scene.level) == start, "the null physics module moves nothing");
		Check(SameBits(RigidbodyOf(box).linearVelocity, { 1.0f, 0.0f, 0.0f }), "the null physics module keeps the velocity");
	}

	// ------------------------------------------------------------------------------------------------------------- Rays

	GameObject* AddStaticBall(Level& level, const char* name, const Vector3& position, float radius)
	{
		GameObject* const gameObject = level.CreateGameObject(name);
		gameObject->transform.position = position;
		gameObject->AddComponent<SphereCollider>()->radius = radius;
		return gameObject;
	}

	Physics::Collider* ColliderOf(GameObject* gameObject)
	{
		return gameObject->GetComponent<Physics::Collider>();
	}

	// Checks every part of a hit with the tolerance.
	void CheckHit(const std::optional<Physics::RaycastHit>& hit, GameObject* expectedObject, const Vector3& point, const Vector3& normal,
		float distance, const std::string& ray, const std::source_location& location = std::source_location::current())
	{
		constexpr double c_tolerance = 1e-5;
		Check(hit.has_value(), ray + " hits something", location);
		if (!hit)
		{
			return;
		}
		Check(hit->collider == ColliderOf(expectedObject), std::format("{} hits {}, not {}", ray, expectedObject->name,
			hit->collider->GetGameObject().name), location);
		CheckNear(ray + ": x of the point", hit->point.x, point.x, c_tolerance, location);
		CheckNear(ray + ": y of the point", hit->point.y, point.y, c_tolerance, location);
		CheckNear(ray + ": z of the point", hit->point.z, point.z, c_tolerance, location);
		CheckNear(ray + ": x of the normal", hit->normal.x, normal.x, c_tolerance, location);
		CheckNear(ray + ": y of the normal", hit->normal.y, normal.y, c_tolerance, location);
		CheckNear(ray + ": z of the normal", hit->normal.z, normal.z, c_tolerance, location);
		CheckNear(ray + ": the distance", hit->distance, distance, c_tolerance, location);
	}

	void TestRaycast()
	{
		constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		constexpr Vector3 c_down = { 0.0f, -1.0f, 0.0f };
		constexpr float c_far = 100.0f;
		const float halfDiagonal = std::numbers::sqrt2_v<float> / 2.0f;

		TestWorld scene;
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		GameObject* const wide = AddBox(scene.level, "Wide box", { 0.0f, 0.0f, 0.0f }, { 2.0f, 1.0f, 1.0f }, false);
		GameObject* const ball = AddStaticBall(scene.level, "Ball", { 0.0f, 0.0f, -5.0f }, 0.5f);
		// A diamond in the xy plane: its +x face looks up and right.
		GameObject* const turned = AddBox(scene.level, "Turned box", { 10.0f, 0.0f, 0.0f }, c_unitSize, false,
			Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float> / 4.0f));
		// A row along x at z = 20, added far to near.
		GameObject* const farther = AddBox(scene.level, "Far", { 6.0f, 0.0f, 20.0f }, c_unitSize, false);
		GameObject* const nearer = AddBox(scene.level, "Near", { 3.0f, 0.0f, 20.0f }, c_unitSize, false);
		GameObject* const sensor = AddBox(scene.level, "Sensor", { 1.5f, 0.0f, 20.0f }, c_unitSize, false);
		sensor->GetComponent<BoxCollider>()->trigger = true;
		GameObject* const hidden = AddBox(scene.level, "Hidden", { 0.5f, 0.0f, 20.0f }, { 0.5f, 0.5f, 0.5f }, false);
		GameObject* const falling = AddBox(scene.level, "Falling", { -10.0f, 5.0f, 0.0f }, c_unitSize, true);

		Check(!physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, c_far), "a collider is not hit before it starts");
		scene.world.Update(c_step);

		CheckHit(physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, c_far), wide, { -1.0f, 0.2f, 0.1f }, { -1.0f, 0.0f, 0.0f }, 4.0f,
			"a ray along x to a box");
		CheckHit(physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, 4.0f), wide, { -1.0f, 0.2f, 0.1f }, { -1.0f, 0.0f, 0.0f }, 4.0f,
			"a ray as long as the distance to the box");
		Check(!physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, 3.9f), "a ray that ends before the box does not hit it");
		CheckHit(physics.Raycast({ 0.3f, 5.0f, -5.0f }, c_down, c_far), ball, { 0.3f, 0.4f, -5.0f }, { 0.6f, 0.8f, 0.0f }, 4.6f,
			"a ray down onto the side of a ball");
		CheckHit(physics.Raycast({ 10.2f, 5.0f, 0.0f }, c_down, c_far), turned, { 10.2f, halfDiagonal - 0.2f, 0.0f },
			{ halfDiagonal, halfDiagonal, 0.0f }, 5.0f - (halfDiagonal - 0.2f), "a ray down onto a turned box");
		Check(!physics.Raycast({ -5.0f, 3.0f, 0.0f }, c_right, c_far), "a ray above everything hits nothing");
		Check(!physics.Raycast({ -5.0f, 0.2f, 0.1f }, { -1.0f, 0.0f, 0.0f }, c_far), "a ray away from the box hits nothing");

		// The row: the trigger is skipped, and so is a game object while it is inactive.
		constexpr Vector3 c_rowStart = { -2.0f, 0.0f, 20.0f };
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far), hidden, { 0.25f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 2.25f,
			"a ray along the row");
		hidden->active = false;
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far), nearer, { 2.5f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 4.5f,
			"a ray along the row past an inactive box and a trigger to the nearer of two boxes");
		sensor->GetComponent<BoxCollider>()->trigger = false;
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far), sensor, { 1.0f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 3.0f,
			"a ray along the row to a collider that is no longer a trigger");
		sensor->GetComponent<BoxCollider>()->trigger = true;
		nearer->transform.position.z = 30.0f;
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far), farther, { 5.5f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 7.5f,
			"a ray along the row after the nearer box moved away, without a step between");

		// Inside and on the surface.
		Check(!physics.Raycast({ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, c_far), "a ray from inside a box does not hit it");
		Check(!physics.Raycast({ 0.0f, 0.0f, -5.0f }, { 0.0f, 1.0f, 0.0f }, c_far), "a ray from inside a ball does not hit it");
		CheckHit(physics.Raycast({ 0.0f, 0.0f, -5.0f }, { 0.0f, 0.0f, 1.0f }, c_far), wide, { 0.0f, 0.0f, -0.5f }, { 0.0f, 0.0f, -1.0f },
			4.5f, "a ray from inside a ball to a box beyond it");
		CheckHit(physics.Raycast({ -1.0f, 0.0f, 0.0f }, c_right, c_far), wide, { -1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, 0.0f,
			"a ray from the surface of a box into it");
		Check(!physics.Raycast({ -1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, c_far), "a ray from the surface of a box out of it");

		// Where the steps leave a falling body.
		scene.Run(0.5f);
		const float top = falling->transform.position.y + 0.5f;
		CheckBelow("the top of the falling box", top, 5.0f);
		CheckHit(physics.Raycast({ -10.0f, 10.0f, 0.0f }, c_down, c_far), falling, { -10.0f, top, 0.0f }, { 0.0f, 1.0f, 0.0f }, 10.0f - top,
			"a ray down onto a falling box after the steps");
		CheckHit(physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, std::numeric_limits<float>::infinity()), wide, { -1.0f, 0.2f, 0.1f },
			{ -1.0f, 0.0f, 0.0f }, 4.0f, "a ray of infinite length");

		const float nan = std::numeric_limits<float>::quiet_NaN();
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, c_far); },
			"direction (0, 0, 0), which is not of length 1", "a ray without a direction throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -2.0f, 0.0f }, c_far); },
			"direction (0, -2, 0)", "a direction of length 2 throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ nan, 5.0f, 0.0f }, c_down, c_far); },
			"starts at (nan, 5, 0), which is not finite", "an origin of NaN throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, c_down, -1.0f); },
			"distance -1 instead of 0 or more", "a negative distance throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, c_down, nan); },
			"distance nan", "a distance of NaN throws");
		turned->transform.SetParent(&wide->transform);
		CheckThrows<std::logic_error>([&] { physics.Raycast({ 10.2f, 5.0f, 0.0f }, c_down, c_far); }, "has a parent",
			"a ray throws for a collider with a parent, as a step does");

		TestWorld nullScene(Physics::CreateNullPhysicsModule);
		AddBox(nullScene.level, "Box", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
		nullScene.world.Update(c_step);
		Check(!nullScene.world.GetModule<Physics::PhysicsModule>().Raycast({ -5.0f, 0.0f, 0.0f }, c_right, c_far),
			"the null physics module hits nothing");
	}

	// ------------------------------------------------------------------------------------------------------------- Events

	// Passes if the listeners heard exactly these events since the last check, and forgets them.
	void CheckEvents(const std::vector<std::string>& expected, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		std::string actualText;
		for (const std::string& event : g_events)
		{
			actualText += "[" + event + "] ";
		}
		std::string expectedText;
		for (const std::string& event : expected)
		{
			expectedText += "[" + event + "] ";
		}
		Check(g_events == expected, std::format("{}: the events are {}instead of {}", expectation, actualText, expectedText), location);
		g_events.clear();
	}

	EventLog* Listen(GameObject* gameObject)
	{
		return gameObject->AddComponent<EventLog>();
	}

	void SetNoGravity(TestWorld& scene)
	{
		scene.world.GetModule<Physics::PhysicsModule>().SetGravity({ 0.0f, 0.0f, 0.0f });
	}

	void TestTriggers()
	{
		g_events.clear();

		// A ball passes through a trigger without slowing down.
		{
			constexpr Vector3 c_velocity = { 3.0f, 0.0f, 0.0f };
			TestWorld scene;
			SetNoGravity(scene);
			GameObject* const gate = AddBox(scene.level, "Gate", { 2.0f, 0.0f, 0.0f }, c_unitSize, false);
			gate->GetComponent<BoxCollider>()->trigger = true;
			Listen(gate);
			GameObject* const ball = AddBall(scene.level, "Ball", { 0.0f, 0.0f, 0.0f }, 0.25f);
			RigidbodyOf(ball).linearVelocity = c_velocity;
			Listen(ball);
			scene.Run(2.0f);
			CheckEvents({ "Gate TriggerEnter Ball", "Ball TriggerEnter Gate", "Gate TriggerExit Ball", "Ball TriggerExit Gate" },
				"a ball through a trigger");
			Check(SameBits(RigidbodyOf(ball).linearVelocity, c_velocity), "a trigger does not change the velocity of what passes through it");
			CheckNear("how far the ball went through the trigger", ball->transform.position.x, 6.0, 1e-3);
		}

		// Which pairs make trigger events: one of them needs a Rigidbody, kinematic or not.
		{
			TestWorld scene;
			const auto add = [&](const char* name, const Vector3& position, bool trigger, bool kinematic)
			{
				GameObject* const box = AddBox(scene.level, name, position, c_unitSize, kinematic);
				box->GetComponent<BoxCollider>()->trigger = trigger;
				if (kinematic)
				{
					RigidbodyOf(box).kinematic = true;
				}
				Listen(box);
			};
			add("Static trigger", { 0.0f, 0.0f, 0.0f }, true, false);
			add("Static box", { 0.5f, 0.0f, 0.0f }, false, false);
			add("Kinematic trigger", { 0.0f, 0.0f, 5.0f }, true, true);
			add("Static box 2", { 0.5f, 0.0f, 5.0f }, false, false);
			add("Kinematic trigger 2", { 0.0f, 0.0f, 10.0f }, true, true);
			add("Kinematic box", { 0.5f, 0.0f, 10.0f }, false, true);
			add("Kinematic box 2", { 0.0f, 0.0f, 15.0f }, false, true);
			add("Static box 3", { 0.5f, 0.0f, 15.0f }, false, false);
			scene.Run(0.5f);
			CheckEvents({ "Kinematic trigger TriggerEnter Static box 2", "Static box 2 TriggerEnter Kinematic trigger",
				"Kinematic trigger 2 TriggerEnter Kinematic box", "Kinematic box TriggerEnter Kinematic trigger 2" },
				"static-static pairs make no events, triggers with a kinematic body do, and touching kinematic and static boxes do not");
		}
	}

	void TestCollisionEvents()
	{
		g_events.clear();
		TestWorld scene;
		GameObject* const floor = AddFloor(scene.level);
		Listen(floor);
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 1.0f, 0.0f }, c_unitSize, true);
		Listen(box);
		scene.Run(2.0f);
		CheckEvents({ "Floor CollisionEnter Box", "Box CollisionEnter Floor" }, "a box that falls onto the floor and stays");

		box->transform.position.y = 3.0f;
		RigidbodyOf(box).linearVelocity = { 0.0f, 0.0f, 0.0f };
		scene.world.Update(c_step);
		CheckEvents({ "Floor CollisionExit Box", "Box CollisionExit Floor" }, "a box lifted off the floor");
		scene.Run(0.1f);
		CheckEvents({}, "a box in the air");

		// A pair that becomes a trigger exits as a collision and enters as a trigger in the same step.
		box->transform.position.y = 0.5f;
		RigidbodyOf(box).linearVelocity = { 0.0f, 0.0f, 0.0f };
		scene.Run(0.5f);
		CheckEvents({ "Floor CollisionEnter Box", "Box CollisionEnter Floor" }, "a box put back on the floor");
		floor->GetComponent<BoxCollider>()->trigger = true;
		scene.world.Update(c_step);
		CheckEvents({ "Floor CollisionExit Box", "Box CollisionExit Floor", "Floor TriggerEnter Box", "Box TriggerEnter Floor" },
			"a floor that becomes a trigger under a box");
	}

	void TestEventsAfterRemoval()
	{
		enum class Removal { FloorCollider, FloorInactive, BoxCollider, BoxGameObject, BoxInactive };
		for (const Removal removal : { Removal::FloorCollider, Removal::FloorInactive, Removal::BoxCollider, Removal::BoxGameObject,
			Removal::BoxInactive })
		{
			g_events.clear();
			TestWorld scene;
			GameObject* const floor = AddFloor(scene.level);
			Listen(floor);
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			Listen(box);
			scene.Run(0.5f);
			CheckEvents({ "Floor CollisionEnter Box", "Box CollisionEnter Floor" }, "a box on the floor");
			switch (removal)
			{
			case Removal::FloorCollider:
				floor->GetComponent<BoxCollider>()->Destroy();
				break;
			case Removal::FloorInactive:
				floor->active = false;
				break;
			case Removal::BoxCollider:
				box->GetComponent<BoxCollider>()->Destroy();	// The body stays, with its Rigidbody.
				break;
			case Removal::BoxGameObject:
				box->Destroy();
				break;
			case Removal::BoxInactive:
				box->active = false;
				break;
			}
			scene.Run(1.0f);
			CheckEvents({}, std::format("a pair that ended by removal {}", static_cast<int>(removal)));
		}

		// Active again while it still overlaps: a new pair.
		g_events.clear();
		TestWorld scene;
		GameObject* const floor = AddFloor(scene.level);
		Listen(floor);
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
		Listen(box);
		scene.Run(0.5f);
		box->active = false;
		scene.Run(0.5f);
		box->active = true;
		scene.Run(0.5f);
		CheckEvents({ "Floor CollisionEnter Box", "Box CollisionEnter Floor", "Floor CollisionEnter Box", "Box CollisionEnter Floor" },
			"a box that is inactive for a while on the floor enters again without exiting");
	}

	void TestChangesDuringEvents()
	{
		// When the floor hears the first box, it destroys that box and the collider of the second: neither box hears anything, the
		// second because its own collider is destroyed.
		{
			g_events.clear();
			TestWorld scene;
			GameObject* const floor = AddFloor(scene.level);
			GameObject* const first = AddBox(scene.level, "First", { -2.0f, 0.5f, 0.0f }, c_unitSize, true);
			GameObject* const second = AddBox(scene.level, "Second", { 2.0f, 0.5f, 0.0f }, c_unitSize, true);
			Listen(first);
			Listen(second);
			Listen(floor)->onEvent = [&](const std::string&, Physics::Collider&)
			{
				first->Destroy();
				second->GetComponent<BoxCollider>()->Destroy();
			};
			scene.Run(0.5f);
			CheckEvents({ "Floor CollisionEnter First" }, "events of game objects that a listener destroyed");
			Check(scene.level.GetGameObjects().size() == 2 && second->GetComponent<BoxCollider>() == nullptr,
				"the destroyed box and collider are deleted at the end of the frame");
		}

		// The box deactivates itself: the floor does not hear the event, and the pair ends without an exit.
		{
			g_events.clear();
			TestWorld scene;
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			EventLog* const boxListener = Listen(box);
			GameObject* const floor = AddFloor(scene.level);
			Listen(floor);
			boxListener->onEvent = [&](const std::string&, Physics::Collider&) { box->active = false; };
			scene.Run(0.5f);
			CheckEvents({ "Box CollisionEnter Floor" }, "a box that deactivates itself when it touches the floor");
			boxListener->onEvent = nullptr;
			box->active = true;
			scene.Run(0.5f);
			CheckEvents({ "Box CollisionEnter Floor", "Floor CollisionEnter Box" }, "the box activated again on the floor");
		}

		// The box lies across two floors and adds listeners to itself at the first event: they do not hear the second event of the
		// same frame, and hear the events after they start.
		{
			constexpr int c_added = 8;
			g_events.clear();
			TestWorld scene;
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			bool added = false;
			Listen(box)->onEvent = [&](const std::string&, Physics::Collider&)
			{
				for (int i = 0; i < c_added && !added; i++)
				{
					Listen(box);
				}
				added = true;
			};
			Listen(AddBox(scene.level, "Left", { -0.5f, -0.5f, 0.0f }, c_unitSize, false));
			Listen(AddBox(scene.level, "Right", { 0.5f, -0.5f, 0.0f }, c_unitSize, false));
			scene.world.Update(c_step);
			CheckEvents({ "Box CollisionEnter Left", "Left CollisionEnter Box", "Box CollisionEnter Right", "Right CollisionEnter Box" },
				"listeners added during an event do not hear the events of that frame");
			box->transform.position.y = 3.0f;
			scene.world.Update(c_step);
			std::vector<std::string> exits(c_added + 1, "Box CollisionExit Left");
			exits.push_back("Left CollisionExit Box");
			exits.insert(exits.end(), c_added + 1, "Box CollisionExit Right");
			exits.push_back("Right CollisionExit Box");
			CheckEvents(exits, "listeners added during an event hear the events after they start");
		}

		// The floor lifts the box and destroys its own listener: the box still hears the event, and exits in the next frame.
		{
			g_events.clear();
			TestWorld scene;
			GameObject* const floor = AddFloor(scene.level);
			EventLog* const floorListener = Listen(floor);
			floorListener->onEvent = [&](const std::string&, Physics::Collider& other)
			{
				other.GetGameObject().transform.position.y = 3.0f;
				floorListener->Destroy();
			};
			Listen(floor);
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			Listen(box);
			scene.world.Update(c_step);
			CheckEvents({ "Floor CollisionEnter Box", "Floor CollisionEnter Box", "Box CollisionEnter Floor" },
				"a listener that moves the other game object and destroys itself");
			scene.world.Update(c_step);
			CheckEvents({ "Floor CollisionExit Box", "Box CollisionExit Floor" }, "the moved box exits; the destroyed listener hears nothing");
		}
	}

	void TestEventsInOneFrame()
	{
		g_events.clear();
		TestWorld scene;
		SetNoGravity(scene);
		GameObject* const gate = AddBox(scene.level, "Gate", { 0.0f, 0.0f, 0.0f }, { 0.1f, 1.0f, 1.0f }, false);
		gate->GetComponent<BoxCollider>()->trigger = true;
		Listen(gate);
		// Overlaps the gate in the first step and is past it after.
		GameObject* const ball = AddBall(scene.level, "Ball", { -0.05f, 0.0f, 0.0f }, 0.1f);
		RigidbodyOf(ball).linearVelocity = { 15.0f, 0.0f, 0.0f };
		Listen(ball);

		scene.world.Update(0.5f * c_step);
		CheckEvents({}, "a frame without a step");
		scene.world.Update(2.0f * c_step);
		CheckEvents({ "Gate TriggerEnter Ball", "Ball TriggerEnter Gate", "Gate TriggerExit Ball", "Ball TriggerExit Gate" },
			"a frame of two steps whose first enters and second exits");
	}

	void TestEventDeterminism()
	{
		const auto run = []
		{
			constexpr int c_frames = 180;
			g_events.clear();
			TestWorld scene;
			FillTumbling(scene.level);
			AddBox(scene.level, "Sensor", { 0.0f, 0.5f, 0.0f }, { 3.0f, 1.0f, 3.0f }, false)->GetComponent<BoxCollider>()->trigger = true;
			for (const std::unique_ptr<GameObject>& gameObject : scene.level.GetGameObjects())
			{
				Listen(gameObject.get());
			}
			std::vector<std::string> log;
			for (int frame = 0; frame < c_frames; frame++)
			{
				scene.world.Update(c_step);
				for (const std::string& event : g_events)
				{
					log.push_back(std::format("{} {}", frame, event));
				}
				g_events.clear();
			}
			return log;
		};
		const std::vector<std::string> first = run();
		Check(first.size() > 10, std::format("the tumbling scene makes events, {} of them", first.size()));
		Check(first == run(), "the same scene makes the same events in the same frames and order");
	}

	// ------------------------------------------------------------------------------------------------------------- Level files

	void TestSaveAndLoad()
	{
		World world;
		Level& level = world.AddLevel();
		GameObject* const box = level.CreateGameObject("Box");
		Rigidbody* const rigidbody = box->AddComponent<Rigidbody>();
		rigidbody->mass = 2.5f;
		rigidbody->kinematic = true;
		rigidbody->linearVelocity = { 1.0f, 2.0f, 3.0f };
		BoxCollider* const boxCollider = box->AddComponent<BoxCollider>();
		boxCollider->size = { 1.0f, 2.0f, 3.0f };
		boxCollider->friction = 0.25f;
		boxCollider->restitution = 0.75f;
		SphereCollider* const sphereCollider = level.CreateGameObject("Ball")->AddComponent<SphereCollider>();
		sphereCollider->radius = 1.5f;
		sphereCollider->friction = 0.0f;
		sphereCollider->restitution = 1.0f;
		sphereCollider->trigger = true;

		const Level& loaded = Scene::LevelFile::Load(world, Scene::LevelFile::Save(level));
		Check(loaded.GetGameObjects().size() == 2, "the loaded level has both game objects");
		if (loaded.GetGameObjects().size() != 2)
		{
			return;
		}
		const Rigidbody* const loadedRigidbody = loaded.GetGameObjects()[0]->GetComponent<Rigidbody>();
		const BoxCollider* const loadedBox = loaded.GetGameObjects()[0]->GetComponent<BoxCollider>();
		const SphereCollider* const loadedSphere = loaded.GetGameObjects()[1]->GetComponent<SphereCollider>();
		Check(loadedRigidbody != nullptr && loadedBox != nullptr && loadedSphere != nullptr, "the physics components are loaded");
		if (loadedRigidbody == nullptr || loadedBox == nullptr || loadedSphere == nullptr)
		{
			return;
		}
		Check(loadedRigidbody->mass == 2.5f && loadedRigidbody->kinematic, "the settings of the Rigidbody");
		Check(SameBits(loadedRigidbody->linearVelocity, { 0.0f, 0.0f, 0.0f }), "the velocity is not saved");
		Check(SameBits(loadedBox->size, { 1.0f, 2.0f, 3.0f }) && loadedBox->friction == 0.25f && loadedBox->restitution == 0.75f,
			"the settings of the BoxCollider");
		Check(loadedSphere->radius == 1.5f && loadedSphere->friction == 0.0f && loadedSphere->restitution == 1.0f,
			"the settings of the SphereCollider");
		Check(!loadedBox->trigger && loadedSphere->trigger, "whether a collider is a trigger");
	}

	// ------------------------------------------------------------------------------------------------------------- Invalid setups

	// Runs a frame of a world with a floor and what `setUp` adds.
	template <typename TSetUp>
	void RunSetUp(TSetUp setUp)
	{
		TestWorld scene;
		AddFloor(scene.level);
		setUp(scene);
		scene.world.Update(c_step);
	}

	void TestInvalidSetups()
	{
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				GameObject* const child = AddBox(scene.level, "Child", { 0.0f, 2.0f, 0.0f }, c_unitSize, true);
				child->transform.SetParent(&scene.level.CreateGameObject("Parent")->transform);
			}); }, "has a parent", "a Rigidbody on a game object with a parent throws");
		CheckThrows<std::logic_error>([]
			{
				TestWorld scene;
				GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true);
				scene.world.Update(c_step);
				box->transform.SetParent(&scene.level.CreateGameObject("Parent")->transform);
				scene.world.Update(c_step);
			}, "has a parent", "giving a started physics body a parent throws at the next step");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true)->AddComponent<SphereCollider>();
			}); }, "second collider", "two colliders on a game object throw");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true)->AddComponent<Rigidbody>();
			}); }, "second Rigidbody", "two Rigidbodies on a game object throw");

		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				RigidbodyOf(AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true)).mass = 0.0f;
			}); }, "mass is 0", "a mass of 0 throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, { 1.0f, 0.0f, 1.0f }, true);
			}); }, "BoxCollider whose size (1, 0, 1)", "a box without height throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true)->transform.scale = { 1.0f, 1.0f, 0.0f };
			}); }, "times the scale", "a box scaled to no depth throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBall(scene.level, "Ball", { 0.0f, 2.0f, 0.0f }, -1.0f);
			}); }, "radius -1", "a negative radius throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true)->GetComponent<BoxCollider>()->friction = -0.5f;
			}); }, "friction is -0.5", "a negative friction throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true)->GetComponent<BoxCollider>()->restitution = 2.0f;
			}); }, "restitution is 2", "a restitution above 1 throws");

		// Near the floor, where a NaN would otherwise pass the separating axis test.
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true)->transform.position.x = std::numeric_limits<float>::quiet_NaN();
			}); }, "at the position (nan, 0.5, 0), which is not finite", "a position of NaN throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true)->transform.rotation = { 0.0f, 0.0f, 0.0f, 0.0f };
			}); }, "with the rotation (0, 0, 0, 0), which is not of length 1", "a rotation of length 0 throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				RigidbodyOf(AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true)).linearVelocity.y =
					std::numeric_limits<float>::quiet_NaN();
			}); }, "velocity (0, nan, 0)", "a velocity of NaN throws");
	}
}

int main()
{
	try
	{
		TestGravity();
		TestBoxComesToRest();
		TestStack();
		TestRestitution();
		TestFriction();
		TestKinematic();
		TestInactive();
		TestWithoutCollider();
		TestScale();
		TestLifetime();
		TestRemovalStopsSimulation();
		TestAddOrder();
		TestFixedSteps();
		TestDeterminism();
		TestNullModule();
		TestRaycast();
		TestTriggers();
		TestCollisionEvents();
		TestEventsAfterRemoval();
		TestChangesDuringEvents();
		TestEventsInOneFrame();
		TestEventDeterminism();
		TestSaveAndLoad();
		TestInvalidSetups();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
