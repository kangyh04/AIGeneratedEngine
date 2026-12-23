// Tests the physics modules through worlds that use them: falling, resting, stacking, bouncing, friction, kinematic bodies, inactive
// game objects, the lifetime of the components, fixed steps, determinism, the null module, rays, triggers, contact events, layers,
// continuous bodies, saving and loading, and invalid setups; the tests in which pairs start and end run with every broad phase.
// Also tests the distance and the time of impact of shapes, the broad phases themselves and that they give the same results, mesh
// colliders: convex hulls and their mass, triangle meshes and their tree, one-sided triangles, queries, controllers,
// continuous bodies and triggers on meshes, and loading mesh files, and overlap queries and that rays, sweeps and overlaps find
// what tests of each collider find.
// Prints every failed check and returns 1 if there is one.

#include "TestListener.h"

#include "..\Physics\BroadPhase.h"
#include "..\Physics\CharacterController.h"
#include "..\Physics\Collider.h"
#include "..\Physics\Collision.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Physics\Rigidbody.h"
#include "..\Meshes\MeshFile.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\MeshInstances.h"
#include "..\Spatial\Octree.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <bit>
#include <cfloat>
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
#include <optional>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
	using Math::Quaternion;
	using Math::Vector3;
	using Physics::BoxCollider;
	using Physics::CharacterController;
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

	void CheckNear(const std::string& name, const Math::Vector3& actual, const Math::Vector3& expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		CheckNear(name + ": x", actual.x, expected.x, tolerance, location);
		CheckNear(name + ": y", actual.y, expected.y, tolerance, location);
		CheckNear(name + ": z", actual.z, expected.z, tolerance, location);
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

	struct BroadPhaseName
	{
		Physics::BroadPhaseKind kind;
		const char* name;
	};

	// The first is the default of the app.
	constexpr BroadPhaseName c_broadPhases[] =
	{
		{ Physics::BroadPhaseKind::AabbTree, "tree" },
		{ Physics::BroadPhaseKind::SweepAndPrune, "sweep and prune" },
		{ Physics::BroadPhaseKind::AllPairs, "all pairs" },
		{ Physics::BroadPhaseKind::Octree, "octree" },
	};

	// Of the worlds that the tests make. Mesh tests write their mesh files under the asset root.
	Physics::BroadPhaseKind g_broadPhase = c_broadPhases[0].kind;
	std::filesystem::path g_assetRoot;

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
			world.AddModule(createPhysics(g_broadPhase, g_assetRoot));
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

	// A controller of the default size, whose bottom is half its height (0.9 m) below its position.
	GameObject* AddController(Level& level, const char* name, const Vector3& position)
	{
		GameObject* const gameObject = level.CreateGameObject(name);
		gameObject->transform.position = position;
		gameObject->AddComponent<CharacterController>();
		return gameObject;
	}

	CharacterController& ControllerOf(GameObject* gameObject)
	{
		return *gameObject->GetComponent<CharacterController>();
	}

	float ControllerBottom(GameObject* gameObject)
	{
		return gameObject->transform.position.y - 0.5f * ControllerOf(gameObject).height;
	}

	// Moves stop the skin away from what they meet, to within c_castTolerance beyond it.
	constexpr float c_defaultSkin = 0.04f;
	constexpr double c_skinTolerance = Physics::c_castTolerance + 1e-5;
	// The position of a controller of the default size that stands on the floor.
	constexpr float c_standingHeight = 0.9f + c_defaultSkin;

	// Walks the controller as game code would: after the step of each frame it moves the controller by the velocity and by a fall
	// that gravity speeds up while it is in the air and that keeps it pressed down while it is grounded. Runs `beforeStep` before
	// each step, as a PrePhysics component would.
	constexpr float c_groundedFallSpeed = 1.0f;	// Meters per second.
	Physics::ControllerCollisions Walk(TestWorld& scene, GameObject* character, const Vector3& velocity, float seconds,
		const std::function<void()>& beforeStep = {})
	{
		CharacterController& controller = ControllerOf(character);
		float fallSpeed = 0.0f;
		Physics::ControllerCollisions collisions = {};
		const long frames = std::lround(seconds / c_step);
		for (long frame = 0; frame < frames; frame++)
		{
			if (beforeStep)
			{
				beforeStep();
			}
			scene.world.Update(c_step);
			fallSpeed = controller.IsGrounded() ? c_groundedFallSpeed : fallSpeed - Physics::c_defaultGravity.y * c_step;
			collisions = controller.Move(Vector3{ velocity.x, -fallSpeed, velocity.z } * c_step);
		}
		return collisions;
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

	// A collider that is not enabled meets nothing, and a Rigidbody that is not enabled leaves a static collider.
	void TestEnabled()
	{
		constexpr float c_rayStart = 10.0f;
		TestWorld scene;
		Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		GameObject* const floor = AddFloor(scene.level);
		BoxCollider& floorCollider = *floor->GetComponent<BoxCollider>();
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 4.0f, 0.0f }, c_unitSize, true);
		BoxCollider& boxCollider = *box->GetComponent<BoxCollider>();
		Rigidbody& rigidbody = RigidbodyOf(box);
		const auto rayHits = [&]() -> const Physics::Collider*
		{
			const auto hit = physics.Raycast({ 0.0f, c_rayStart, 0.0f }, { 0.0f, -1.0f, 0.0f }, 2.0f * c_rayStart, Physics::c_allLayers);
			return hit ? hit->collider : nullptr;
		};
		const auto overlapped = [&]
		{
			std::vector<Physics::Collider*> found;
			physics.OverlapSphere(box->transform.position, 0.1f, Physics::c_allLayers, found);
			return std::ranges::find(found, &boxCollider) != found.end();
		};

		// Never enabled: it does not fall, but its collider is there.
		rigidbody.enabled = false;
		scene.Run(0.5f);
		Check(SameBits(box->transform.position, { 0.0f, 4.0f, 0.0f }), "a box whose Rigidbody was never enabled does not fall");
		Check(rayHits() == &boxCollider && overlapped(), "queries find the collider of a box whose Rigidbody is not enabled");
		GameObject* const upper = AddBox(scene.level, "Upper", { 0.0f, 5.5f, 0.0f }, c_unitSize, true);
		scene.Run(1.5f);
		CheckNear("the height of a box on one whose Rigidbody is not enabled", upper->transform.position.y, 5.0, c_restingOverlap);
		Check(SameBits(box->transform.position, { 0.0f, 4.0f, 0.0f }), "a box whose Rigidbody is not enabled is not pushed");
		upper->Destroy();

		rigidbody.enabled = true;
		scene.Run(0.25f);
		const Vector3 position = box->transform.position;
		const Vector3 velocity = rigidbody.linearVelocity;
		CheckBelow("the vertical velocity of a box whose Rigidbody is enabled", velocity.y, 0.0);
		rigidbody.enabled = false;
		scene.Run(0.5f);
		Check(SameBits(box->transform.position, position) && SameBits(rigidbody.linearVelocity, velocity),
			"a Rigidbody that is not enabled keeps its place and its velocity");
		rigidbody.enabled = true;
		scene.world.Update(c_step);
		CheckNear("the vertical velocity one step after the Rigidbody is enabled again", rigidbody.linearVelocity.y,
			velocity.y + Physics::c_defaultGravity.y * c_step, 1e-6);
		scene.Run(2.0f);
		CheckNear("the height of the box on the floor", box->transform.position.y, 0.5, c_restingOverlap);

		// Queries see the change at once, before a step.
		boxCollider.enabled = false;
		Check(rayHits() == &floorCollider && !overlapped(), "queries skip a collider that is not enabled");
		boxCollider.enabled = true;
		Check(rayHits() == &boxCollider && overlapped(), "queries find a collider that is enabled again");

		// The floor holds up nothing, while its game object stays active, and a box without its collider falls through the floor.
		floorCollider.enabled = false;
		scene.Run(0.5f);
		CheckBelow("the height of a box whose floor is not enabled", box->transform.position.y, 0.0);
		floorCollider.enabled = true;
		box->transform.position = { 0.0f, 2.0f, 0.0f };
		rigidbody.linearVelocity = { 0.0f, 0.0f, 0.0f };
		boxCollider.enabled = false;
		scene.Run(1.0f);
		CheckBelow("the height of a box whose collider is not enabled", box->transform.position.y, -1.0);
		box->transform.position = { 0.0f, 2.0f, 0.0f };
		rigidbody.linearVelocity = { 0.0f, 0.0f, 0.0f };
		boxCollider.enabled = true;
		scene.Run(2.0f);
		CheckNear("the height of a box whose collider is enabled again", box->transform.position.y, 0.5, c_restingOverlap);
	}

	// A controller that is not enabled does not block bodies, and one leaves a platform whose body or collider is not enabled.
	void TestControllerEnabled()
	{
		TestWorld blocking;
		AddFloor(blocking.level);
		GameObject* const blocker = AddController(blocking.level, "Blocker", { 0.0f, c_standingHeight, 0.0f });
		ControllerOf(blocker).enabled = false;
		GameObject* const ball = AddBall(blocking.level, "Ball", { 0.0f, 4.0f, 0.0f }, 0.25f);
		blocking.Run(2.0f);
		CheckNear("the height of a ball that fell through a controller that is not enabled", ball->transform.position.y, 0.25, c_restingOverlap);
		ball->transform.position = { 0.0f, 4.0f, 0.0f };
		RigidbodyOf(ball).linearVelocity = { 0.0f, 0.0f, 0.0f };
		ControllerOf(blocker).enabled = true;
		blocking.Run(0.75f);
		CheckAbove("the height of a ball on a controller that is enabled again", ball->transform.position.y, 1.5);

		for (const bool disableBody : { true, false })
		{
			TestWorld scene;
			GameObject* const platform = AddBox(scene.level, "Platform", { 0.0f, 1.0f, 0.0f }, { 3.0f, 0.2f, 3.0f }, true);
			RigidbodyOf(platform).kinematic = true;
			GameObject* const rider = AddController(scene.level, "Rider", { 0.0f, 1.1f + c_standingHeight + 0.1f, 0.0f });
			Walk(scene, rider, {}, 0.5f);
			Check(ControllerOf(rider).IsGrounded(), "a controller stands on the platform");
			const Vector3 before = rider->transform.position;
			Scene::Component* const disabled = disableBody ? static_cast<Scene::Component*>(&RigidbodyOf(platform)) : platform->GetComponent<BoxCollider>();
			disabled->enabled = false;
			platform->transform.position.x += 0.5f;
			scene.world.Update(c_step);
			ControllerOf(rider).Move({ 0.0f, 0.0f, 0.0f });
			CheckNear(disableBody ? "a rider of a platform whose Rigidbody is not enabled" : "a rider of a platform whose collider is not enabled",
				rider->transform.position, before, 0.0);
		}
	}

	// A ball that hits a box beside its middle and near its top turns it around the y axis, and tips it only if it is not upright.
	void TestUpright()
	{
		constexpr float c_ballSpeed = 10.0f;	// Meters per second.
		constexpr float c_minTipped = 0.05f;	// Radians.
		constexpr float c_minTurned = 0.05f;
		const auto tipped = [](const GameObject* box) { return std::acos(std::min(Math::Rotate({ 0.0f, 1.0f, 0.0f }, box->transform.rotation).y, 1.0f)); };
		for (const bool upright : { false, true })
		{
			TestWorld scene;
			AddFloor(scene.level);
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			RigidbodyOf(box).upright = upright;
			RigidbodyOf(AddBall(scene.level, "Ball", { -1.0f, 0.9f, 0.4f }, 0.2f)).linearVelocity = { c_ballSpeed, 0.0f, 0.0f };
			float mostTipped = 0.0f;
			for (int frame = 0; frame < 60; frame++)
			{
				scene.world.Update(c_step);
				mostTipped = std::max(mostTipped, tipped(box));
			}
			if (!upright)
			{
				CheckAbove("the angle by which a ball tipped a box", mostTipped, c_minTipped);
				continue;
			}
			Check(mostTipped == 0.0f, "a ball does not tip an upright box");
			CheckAbove("the angle by which a ball turned an upright box", Angle(box->transform.rotation), c_minTurned);
			CheckAbove("how far a ball pushed an upright box", box->transform.position.x, 0.1);
		}

		// Friction stops it as it stops a box that can tip, and does not turn it.
		const auto slide = [&](bool upright)
		{
			TestWorld scene;
			AddFloor(scene.level);
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			RigidbodyOf(box).upright = upright;
			RigidbodyOf(box).linearVelocity = { 2.0f, 0.0f, 1.0f };
			scene.Run(2.0f);
			CheckBelow(std::format("the angle by which friction turned a sliding box, upright {}", upright), Angle(box->transform.rotation), 0.02);
			CheckBelow(std::format("the speed of a box that slid for 2 s, upright {}", upright), Math::Length(RigidbodyOf(box).linearVelocity), c_restSpeed);
			return box->transform.position;
		};
		CheckNear("where an upright box stopped, as one that can tip", slide(true), slide(false), 0.05);

		TestWorld scene;
		GameObject* const spinning = AddBox(scene.level, "Spinning", { 0.0f, 0.0f, 0.0f }, { 1.0f, 2.0f, 3.0f }, true);
		RigidbodyOf(spinning).upright = true;
		RigidbodyOf(spinning).angularVelocity = { 3.0f, 1.0f, 2.0f };
		scene.Run(1.0f);
		Check(tipped(spinning) == 0.0f, "an upright box does not turn around other axes by the velocity that code gave it");
		CheckNear("the angle that it turned around the y axis in a second", Angle(spinning->transform.rotation), 1.0, 1e-4);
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

		Physics::PhysicsStats GetStats() const override { return {}; }

		void SetGravity(const Vector3&) override {}
		void SetLayersCollide(int32_t, int32_t, bool) override {}
		std::optional<Physics::RaycastHit> Raycast(const Vector3&, const Vector3&, float, uint32_t) const override { return std::nullopt; }
		std::optional<Physics::SweepHit> SweepSphere(const Vector3&, float, const Vector3&, float, uint32_t,
			const Physics::Collider*) const override
		{
			return std::nullopt;
		}
		std::optional<Physics::SweepHit> SweepCapsule(const Vector3&, const Vector3&, float, const Vector3&, float, uint32_t,
			const Physics::Collider*) const override
		{
			return std::nullopt;
		}
		std::optional<Physics::SweepHit> SweepBox(const Vector3&, const Vector3&, const Math::Quaternion&, const Vector3&, float, uint32_t,
			const Physics::Collider*) const override
		{
			return std::nullopt;
		}
		void OverlapSphere(const Vector3&, float, uint32_t, std::vector<Physics::Collider*>& colliders) const override { colliders.clear(); }
		void OverlapBox(const Vector3&, const Vector3&, const Math::Quaternion&, uint32_t, std::vector<Physics::Collider*>& colliders) const override
		{
			colliders.clear();
		}
		void OverlapCapsule(const Vector3&, const Vector3&, float, uint32_t, std::vector<Physics::Collider*>& colliders) const override
		{
			colliders.clear();
		}

	private:
		void AddRigidbody(Rigidbody&) override { m_count++; }
		void RemoveRigidbody(Rigidbody&) override { m_count--; }
		void AddCollider(Physics::Collider&) override { m_count++; }
		void RemoveCollider(Physics::Collider&) override { m_count--; }
		Physics::ControllerCollisions MoveController(Physics::CharacterController&, const Vector3&) override { return {}; }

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

	void TestStats()
	{
		for (const BroadPhaseName& broadPhase : c_broadPhases)
		{
			g_broadPhase = broadPhase.kind;
			TestWorld scene;
			AddFloor(scene.level);
			AddBox(scene.level, "Box", { 0.0f, 3.0f, 0.0f }, c_unitSize, true);
			const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
			Physics::PhysicsStats stats = physics.GetStats();
			Check(stats.broadPhase == broadPhase.kind && stats.steps == 0 && stats.stepMilliseconds == 0.0f,
				std::format("before the first frame the stats show the broad phase {} and no steps", broadPhase.name));
			scene.world.Update(2.0f * Physics::c_fixedStepSeconds);
			stats = physics.GetStats();
			Check(stats.broadPhase == broadPhase.kind && stats.steps == 2 && stats.stepMilliseconds >= 0.0f,
				std::format("a frame of two fixed steps shows two steps with {}", broadPhase.name));
			scene.world.Update(0.25f * Physics::c_fixedStepSeconds);
			Check(physics.GetStats().steps == 0, "a frame shorter than a step shows no steps");
			scene.world.GetModule<Physics::PhysicsModule>().SetStepsTimed(false);
			scene.world.Update(2.0f * Physics::c_fixedStepSeconds);
			Check(physics.GetStats().steps == 2 && physics.GetStats().stepMilliseconds == 0.0f, "steps that are not timed show no time");

			TestWorld null(Physics::CreateNullPhysicsModule);
			null.Run(1.0f);
			stats = null.world.GetModule<Physics::PhysicsModule>().GetStats();
			Check(stats.broadPhase == broadPhase.kind && stats.steps == 0 && stats.stepMilliseconds == 0.0f,
				std::format("the null module shows the broad phase {} and no steps", broadPhase.name));
		}
		g_broadPhase = c_broadPhases[0].kind;
	}

	void TestNullModule()
	{
		TestWorld scene(Physics::CreateNullPhysicsModule);
		AddFloor(scene.level);
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 3.0f, 0.0f }, c_unitSize, true);
		RigidbodyOf(box).linearVelocity = { 1.0f, 0.0f, 0.0f };
		scene.world.GetModule<Physics::PhysicsModule>().SetGravity({ 0.0f, -1.0f, 0.0f });
		scene.world.GetModule<Physics::PhysicsModule>().SetLayersCollide(0, 1, false);
		const std::vector<uint32_t> start = State(scene.level);
		scene.Run(1.0f);
		Check(State(scene.level) == start, "the null physics module moves nothing");
		Check(SameBits(RigidbodyOf(box).linearVelocity, { 1.0f, 0.0f, 0.0f }), "the null physics module keeps the velocity");

		GameObject* const character = AddController(scene.level, "Character", { 0.0f, 0.5f, 0.0f });
		scene.world.Update(c_step);
		const Physics::ControllerCollisions collisions = ControllerOf(character).Move({ 1.0f, -2.0f, 0.0f });
		Check(!collisions.below && !collisions.sides && !collisions.above && !ControllerOf(character).IsGrounded() &&
			SameBits(character->transform.position, { 0.0f, 0.5f, 0.0f }), "under the null physics module a controller neither moves nor touches");
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		constexpr Vector3 c_down = { 0.0f, -1.0f, 0.0f };
		Check(!physics.SweepSphere({ 0.0f, 5.0f, 0.0f }, 0.5f, c_down, 10.0f, Physics::c_allLayers, nullptr) &&
			!physics.SweepCapsule({ 0.0f, 5.0f, 0.0f }, { 0.0f, 6.0f, 0.0f }, 0.5f, c_down, 10.0f, Physics::c_allLayers, nullptr) &&
			!physics.SweepBox({ 0.0f, 5.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, c_noRotation, c_down, 10.0f, Physics::c_allLayers, nullptr),
			"the null physics module sweeps into nothing");
		std::vector<Physics::Collider*> sphere = { box->GetComponent<BoxCollider>() };
		std::vector<Physics::Collider*> boxes = { box->GetComponent<BoxCollider>() };
		std::vector<Physics::Collider*> capsule = { box->GetComponent<BoxCollider>() };
		physics.OverlapSphere(box->transform.position, 0.5f, Physics::c_allLayers, sphere);
		physics.OverlapBox(box->transform.position, { 0.5f, 0.5f, 0.5f }, c_noRotation, Physics::c_allLayers, boxes);
		physics.OverlapCapsule(box->transform.position, box->transform.position + Vector3{ 0.0f, 1.0f, 0.0f }, 0.5f, Physics::c_allLayers, capsule);
		Check(sphere.empty() && boxes.empty() && capsule.empty(), "the null physics module overlaps nothing");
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

		Check(!physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, c_far, Physics::c_allLayers), "a collider is not hit before it starts");
		scene.world.Update(c_step);

		CheckHit(physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, c_far, Physics::c_allLayers), wide, { -1.0f, 0.2f, 0.1f }, { -1.0f, 0.0f, 0.0f }, 4.0f,
			"a ray along x to a box");
		CheckHit(physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, 4.0f, Physics::c_allLayers), wide, { -1.0f, 0.2f, 0.1f }, { -1.0f, 0.0f, 0.0f }, 4.0f,
			"a ray as long as the distance to the box");
		Check(!physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, 3.9f, Physics::c_allLayers), "a ray that ends before the box does not hit it");
		CheckHit(physics.Raycast({ 0.3f, 5.0f, -5.0f }, c_down, c_far, Physics::c_allLayers), ball, { 0.3f, 0.4f, -5.0f }, { 0.6f, 0.8f, 0.0f }, 4.6f,
			"a ray down onto the side of a ball");
		CheckHit(physics.Raycast({ 10.2f, 5.0f, 0.0f }, c_down, c_far, Physics::c_allLayers), turned, { 10.2f, halfDiagonal - 0.2f, 0.0f },
			{ halfDiagonal, halfDiagonal, 0.0f }, 5.0f - (halfDiagonal - 0.2f), "a ray down onto a turned box");
		Check(!physics.Raycast({ -5.0f, 3.0f, 0.0f }, c_right, c_far, Physics::c_allLayers), "a ray above everything hits nothing");
		Check(!physics.Raycast({ -5.0f, 0.2f, 0.1f }, { -1.0f, 0.0f, 0.0f }, c_far, Physics::c_allLayers), "a ray away from the box hits nothing");

		// The row: the trigger is skipped, and so is a game object while it is inactive.
		constexpr Vector3 c_rowStart = { -2.0f, 0.0f, 20.0f };
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far, Physics::c_allLayers), hidden, { 0.25f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 2.25f,
			"a ray along the row");
		hidden->active = false;
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far, Physics::c_allLayers), nearer, { 2.5f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 4.5f,
			"a ray along the row past an inactive box and a trigger to the nearer of two boxes");
		sensor->GetComponent<BoxCollider>()->trigger = false;
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far, Physics::c_allLayers), sensor, { 1.0f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 3.0f,
			"a ray along the row to a collider that is no longer a trigger");
		sensor->GetComponent<BoxCollider>()->trigger = true;
		nearer->transform.position.z = 30.0f;
		CheckHit(physics.Raycast(c_rowStart, c_right, c_far, Physics::c_allLayers), farther, { 5.5f, 0.0f, 20.0f }, { -1.0f, 0.0f, 0.0f }, 7.5f,
			"a ray along the row after the nearer box moved away, without a step between");

		// Inside and on the surface.
		Check(!physics.Raycast({ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, c_far, Physics::c_allLayers), "a ray from inside a box does not hit it");
		Check(!physics.Raycast({ 0.0f, 0.0f, -5.0f }, { 0.0f, 1.0f, 0.0f }, c_far, Physics::c_allLayers), "a ray from inside a ball does not hit it");
		CheckHit(physics.Raycast({ 0.0f, 0.0f, -5.0f }, { 0.0f, 0.0f, 1.0f }, c_far, Physics::c_allLayers), wide, { 0.0f, 0.0f, -0.5f }, { 0.0f, 0.0f, -1.0f },
			4.5f, "a ray from inside a ball to a box beyond it");
		CheckHit(physics.Raycast({ -1.0f, 0.0f, 0.0f }, c_right, c_far, Physics::c_allLayers), wide, { -1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, 0.0f,
			"a ray from the surface of a box into it");
		Check(!physics.Raycast({ -1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, c_far, Physics::c_allLayers), "a ray from the surface of a box out of it");

		// Where the steps leave a falling body.
		scene.Run(0.5f);
		const float top = falling->transform.position.y + 0.5f;
		CheckBelow("the top of the falling box", top, 5.0f);
		CheckHit(physics.Raycast({ -10.0f, 10.0f, 0.0f }, c_down, c_far, Physics::c_allLayers), falling, { -10.0f, top, 0.0f }, { 0.0f, 1.0f, 0.0f }, 10.0f - top,
			"a ray down onto a falling box after the steps");
		CheckHit(physics.Raycast({ -5.0f, 0.2f, 0.1f }, c_right, std::numeric_limits<float>::infinity(), Physics::c_allLayers), wide, { -1.0f, 0.2f, 0.1f },
			{ -1.0f, 0.0f, 0.0f }, 4.0f, "a ray of infinite length");

		const float nan = std::numeric_limits<float>::quiet_NaN();
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, c_far, Physics::c_allLayers); },
			"direction (0, 0, 0), which is not of length 1", "a ray without a direction throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -2.0f, 0.0f }, c_far, Physics::c_allLayers); },
			"direction (0, -2, 0)", "a direction of length 2 throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ nan, 5.0f, 0.0f }, c_down, c_far, Physics::c_allLayers); },
			"starts at (nan, 5, 0), which is not finite", "an origin of NaN throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, c_down, -1.0f, Physics::c_allLayers); },
			"distance -1 instead of 0 or more", "a negative distance throws");
		CheckThrows<std::invalid_argument>([&] { physics.Raycast({ 0.0f, 5.0f, 0.0f }, c_down, nan, Physics::c_allLayers); },
			"distance nan", "a distance of NaN throws");
		turned->transform.SetParent(&wide->transform);
		CheckThrows<std::logic_error>([&] { physics.Raycast({ 10.2f, 5.0f, 0.0f }, c_down, c_far, Physics::c_allLayers); }, "has a parent",
			"a ray throws for a collider with a parent, as a step does");

		TestWorld nullScene(Physics::CreateNullPhysicsModule);
		AddBox(nullScene.level, "Box", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
		nullScene.world.Update(c_step);
		Check(!nullScene.world.GetModule<Physics::PhysicsModule>().Raycast({ -5.0f, 0.0f, 0.0f }, c_right, c_far, Physics::c_allLayers),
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

	// The physics module finds a listener with dynamic_cast, also in a component that has another interface first.
	void TestListenerWithAnotherInterface()
	{
		g_events.clear();
		TestWorld scene;
		Listen(AddFloor(scene.level));
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 1.0f, 0.0f }, c_unitSize, true);
		box->AddComponent<Testing::NamedEventLog>();
		scene.Run(2.0f);
		CheckEvents({ "Floor CollisionEnter Box", "Named Box CollisionEnter Floor" }, "a listener with another interface on a box that lands");

		box->transform.position.y = 3.0f;
		RigidbodyOf(box).linearVelocity = { 0.0f, 0.0f, 0.0f };
		scene.world.Update(c_step);
		CheckEvents({ "Floor CollisionExit Box", "Named Box CollisionExit Floor" }, "a listener with another interface on a box lifted off");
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

	void TestEventsEnabled()
	{
		const std::vector<std::string> entered = { "Floor CollisionEnter Box", "Box CollisionEnter Floor" };
		// The collider of the floor and of the box: the pair ends without an exit and enters again, as with an inactive game object.
		for (const bool disableFloor : { true, false })
		{
			g_events.clear();
			TestWorld scene;
			SetNoGravity(scene);
			GameObject* const floor = AddFloor(scene.level);
			Listen(floor);
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.499f, 0.0f }, c_unitSize, true);
			Listen(box);
			scene.Run(0.5f);
			CheckEvents(entered, "a box that touches the floor");
			BoxCollider& collider = *(disableFloor ? floor : box)->GetComponent<BoxCollider>();
			collider.enabled = false;
			scene.Run(0.5f);
			CheckEvents({}, "a pair of a collider that is not enabled any more");
			collider.enabled = true;
			scene.Run(0.5f);
			CheckEvents(entered, "a collider enabled again while it still touches");
		}

		// A listener that is not enabled hears nothing; the other of its game object does.
		{
			g_events.clear();
			TestWorld scene;
			GameObject* const floor = AddFloor(scene.level);
			Listen(floor)->enabled = false;
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			Listen(box);
			scene.Run(0.5f);
			CheckEvents({ "Box CollisionEnter Floor" }, "a listener that is not enabled");
		}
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

	// A ball that touches only the corner of a turned box, outside the box as it would be unturned.
	void TestTurnedBoxCorner()
	{
		g_events.clear();
		TestWorld scene;
		SetNoGravity(scene);
		Listen(AddBox(scene.level, "Diamond", { 0.0f, 0.0f, 0.0f }, c_unitSize, false,
			Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float> / 4.0f)));
		Listen(AddBall(scene.level, "Ball", { 0.65f, 0.0f, 0.0f }, 0.1f));
		scene.world.Update(c_step);
		CheckEvents({ "Diamond CollisionEnter Ball", "Ball CollisionEnter Diamond" }, "a ball at the corner of a turned box");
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


	// ------------------------------------------------------------------------------------------------------------- Layers

	// Moves the balls towards each other without gravity.
	void Approach(GameObject* left, GameObject* right)
	{
		constexpr float c_speed = 2.0f;
		RigidbodyOf(left).linearVelocity = { c_speed, 0.0f, 0.0f };
		RigidbodyOf(right).linearVelocity = { -c_speed, 0.0f, 0.0f };
	}

	bool HeardBy(const std::string& prefix)
	{
		return std::ranges::any_of(g_events, [&](const std::string& event) { return event.starts_with(prefix); });
	}

	void TestLayers()
	{
		// Balls on layers that do not collide pass through each other, also on the same layer, and make no events.
		{
			g_events.clear();
			TestWorld scene;
			SetNoGravity(scene);
			Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
			physics.SetLayersCollide(2, 1, false);
			physics.SetLayersCollide(4, 4, false);
			const auto addPair = [&](const char* leftName, const char* rightName, float z, int32_t leftLayer, int32_t rightLayer)
			{
				GameObject* const left = AddBall(scene.level, leftName, { -1.0f, 0.0f, z }, 0.25f);
				GameObject* const right = AddBall(scene.level, rightName, { 1.0f, 0.0f, z }, 0.25f);
				ColliderOf(left)->layer = leftLayer;
				ColliderOf(right)->layer = rightLayer;
				Approach(left, right);
				Listen(left);
				Listen(right);
				return std::pair(left, right);
			};
			const auto [passingLeft, passingRight] = addPair("Passing left", "Passing right", 0.0f, 1, 2);
			const auto [sameLeft, sameRight] = addPair("Same left", "Same right", 5.0f, 4, 4);
			const auto [hittingLeft, hittingRight] = addPair("Hitting left", "Hitting right", 10.0f, 1, 3);
			scene.Run(1.0f);
			CheckAbove("x of a ball after it passed through one on a layer it does not collide with", passingLeft->transform.position.x, 0.9);
			CheckBelow("x of the other ball", passingRight->transform.position.x, -0.9);
			CheckAbove("x of a ball after it passed through one on its own layer, which does not collide with itself",
				sameLeft->transform.position.x, 0.9);
			CheckBelow("x of the other ball on that layer", sameRight->transform.position.x, -0.9);
			CheckBelow("x of a ball that hit one on a layer it collides with", hittingLeft->transform.position.x, 0.0);
			CheckAbove("x of the ball that it hit", hittingRight->transform.position.x, 0.0);
			Check(!HeardBy("Passing") && !HeardBy("Same") && HeardBy("Hitting left CollisionEnter Hitting right"),
				"only the balls on layers that collide make events");
			g_events.clear();
		}

		// A trigger on a layer that does not collide with that of a ball makes no events and does not slow the ball.
		{
			g_events.clear();
			TestWorld scene;
			SetNoGravity(scene);
			scene.world.GetModule<Physics::PhysicsModule>().SetLayersCollide(5, 1, false);
			for (const auto& [gateName, ballName, z, ballLayer] : { std::tuple("Gate", "Ball", 0.0f, 0), std::tuple("Closed gate", "Ghost", 5.0f, 1) })
			{
				GameObject* const gate = AddBox(scene.level, gateName, { 0.0f, 0.0f, z }, c_unitSize, false);
				ColliderOf(gate)->trigger = true;
				ColliderOf(gate)->layer = 5;
				Listen(gate);
				GameObject* const ball = AddBall(scene.level, ballName, { -2.0f, 0.0f, z }, 0.25f);
				ColliderOf(ball)->layer = ballLayer;
				RigidbodyOf(ball).linearVelocity = { 3.0f, 0.0f, 0.0f };
				Listen(ball);
			}
			scene.Run(2.0f);
			CheckEvents({ "Gate TriggerEnter Ball", "Ball TriggerEnter Gate", "Gate TriggerExit Ball", "Ball TriggerExit Gate" },
				"of two balls through triggers, only the one on a layer that collides with that of the trigger");
		}

		// The table changes while a box rests on the floor: the pair exits in the next step, and the box falls through the floor.
		{
			g_events.clear();
			TestWorld scene;
			Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
			Listen(AddFloor(scene.level));
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true);
			ColliderOf(box)->layer = 1;
			Listen(box);
			scene.Run(0.5f);
			CheckEvents({ "Floor CollisionEnter Box", "Box CollisionEnter Floor" }, "a box on the floor");
			physics.SetLayersCollide(0, 1, false);
			CheckEvents({}, "a change of the table waits for the next step");
			scene.world.Update(c_step);
			CheckEvents({ "Floor CollisionExit Box", "Box CollisionExit Floor" }, "a pair whose layers stopped colliding exits");
			scene.Run(1.5f);
			CheckBelow("the top of the box after it fell through the floor", box->transform.position.y + 0.5f, -1.0f);
			physics.SetLayersCollide(1, 0, true);
			scene.Run(0.5f);
			CheckEvents({}, "a box that fell through the floor, after the layers collide again");
		}

		// A collider that moves to a layer that does not collide with that of a trigger exits it, and enters it when it moves back.
		{
			g_events.clear();
			TestWorld scene;
			scene.world.GetModule<Physics::PhysicsModule>().SetLayersCollide(0, 6, false);
			GameObject* const zone = AddBox(scene.level, "Zone", { 0.0f, 0.0f, 0.0f }, { 3.0f, 3.0f, 3.0f }, false);
			ColliderOf(zone)->trigger = true;
			Listen(zone);
			GameObject* const visitor = AddBox(scene.level, "Visitor", { 0.0f, 0.0f, 0.0f }, c_unitSize, true);
			RigidbodyOf(visitor).kinematic = true;
			Listen(visitor);
			scene.world.Update(c_step);
			CheckEvents({ "Zone TriggerEnter Visitor", "Visitor TriggerEnter Zone" }, "a kinematic box in a trigger");
			ColliderOf(visitor)->layer = 6;
			scene.world.Update(c_step);
			CheckEvents({ "Zone TriggerExit Visitor", "Visitor TriggerExit Zone" }, "a collider moved to a layer that does not collide");
			ColliderOf(visitor)->layer = 0;
			scene.world.Update(c_step);
			CheckEvents({ "Zone TriggerEnter Visitor", "Visitor TriggerEnter Zone" }, "a collider moved back");
		}

		// Rays skip the layers outside the mask; the table does not apply to them.
		{
			constexpr Vector3 c_start = { 0.0f, 0.0f, 0.0f };
			constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
			constexpr float c_far = 100.0f;
			TestWorld scene;
			Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
			physics.SetLayersCollide(1, 1, false);
			GameObject* const nearer = AddBox(scene.level, "Near", { 2.0f, 0.0f, 0.0f }, c_unitSize, false);
			ColliderOf(nearer)->layer = 1;
			GameObject* const farther = AddBox(scene.level, "Far", { 4.0f, 0.0f, 0.0f }, c_unitSize, false);
			ColliderOf(farther)->layer = 31;
			scene.world.Update(c_step);
			CheckHit(physics.Raycast(c_start, c_right, c_far, Physics::c_allLayers), nearer, { 1.5f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, 1.5f,
				"a ray with every layer, to a box on a layer that collides with nothing");
			CheckHit(physics.Raycast(c_start, c_right, c_far, Physics::c_allLayers & ~(1u << 1)), farther, { 3.5f, 0.0f, 0.0f },
				{ -1.0f, 0.0f, 0.0f }, 3.5f, "a ray without the layer of the nearer box");
			CheckHit(physics.Raycast(c_start, c_right, c_far, 1u << 31), farther, { 3.5f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, 3.5f,
				"a ray with only the last layer");
			Check(!physics.Raycast(c_start, c_right, c_far, 0), "a ray without layers hits nothing");
		}
	}

	// ------------------------------------------------------------------------------------------------------------- Continuous

	constexpr float c_slop = 0.01f;	// The overlap that resting contacts of the impulse module keep, for TimeOfImpact.

	Physics::Shape BoxShape(const Vector3& center, const Vector3& size, const Quaternion& rotation = c_noRotation)
	{
		Physics::Shape shape = { .type = Physics::ShapeType::Box, .center = center, .halfExtents = { 0.5f * size.x, 0.5f * size.y, 0.5f * size.z } };
		for (int axis = 0; axis < 3; axis++)
		{
			const Vector3 unit = { axis == 0 ? 1.0f : 0.0f, axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f };
			shape.axes[axis] = Math::Rotate(unit, rotation);
		}
		return shape;
	}

	Physics::Shape BallShape(const Vector3& center, float radius)
	{
		Physics::Shape shape = BoxShape(center, c_unitSize);
		shape.type = Physics::ShapeType::Sphere;
		shape.radius = radius;
		return shape;
	}

	// The distance from the point to the box, from the point clamped into the box.
	float PointBoxDistance(const Vector3& point, const Physics::Shape& box)
	{
		const Vector3 offset = point - box.center;
		float squared = 0.0f;
		for (int axis = 0; axis < 3; axis++)
		{
			const float along = Math::Dot(offset, box.axes[axis]);
			const float outside = std::max(std::abs(along) - box.halfExtents[axis], 0.0f);
			squared += outside * outside;
		}
		return std::sqrt(squared);
	}

	// The smallest distance from points on a grid over the faces of box a to box b, which is at most the spacing more than the
	// distance of the boxes.
	float SampledBoxDistance(const Physics::Shape& a, const Physics::Shape& b, int pointsPerEdge)
	{
		float nearest = FLT_MAX;
		for (int face = 0; face < 6; face++)
		{
			const int normal = face / 2;
			const int u = (normal + 1) % 3;
			const int v = (normal + 2) % 3;
			for (int i = 0; i < pointsPerEdge; i++)
			{
				for (int j = 0; j < pointsPerEdge; j++)
				{
					const float s = 2.0f * static_cast<float>(i) / static_cast<float>(pointsPerEdge - 1) - 1.0f;
					const float t = 2.0f * static_cast<float>(j) / static_cast<float>(pointsPerEdge - 1) - 1.0f;
					const Vector3 point = a.center + a.axes[normal] * (face % 2 == 0 ? a.halfExtents[normal] : -a.halfExtents[normal]) +
						a.axes[u] * (s * a.halfExtents[u]) + a.axes[v] * (t * a.halfExtents[v]);
					nearest = std::min(nearest, PointBoxDistance(point, b));
				}
			}
		}
		return nearest;
	}

	void TestDistance()
	{
		constexpr double c_tolerance = 1e-5;
		CheckNear("the distance of two balls", Physics::Distance(BallShape({ 0.0f, 0.0f, 0.0f }, 0.5f), BallShape({ 3.0f, 4.0f, 0.0f }, 1.0f)),
			3.5, c_tolerance);
		Check(Physics::Distance(BallShape({ 0.0f, 0.0f, 0.0f }, 0.5f), BallShape({ 0.8f, 0.0f, 0.0f }, 0.5f)) == 0.0f, "overlapping balls are 0 apart");

		// Balls around a turned box, against the distance of their centers clamped into the box.
		const Physics::Shape turned = BoxShape({ 1.0f, 2.0f, -1.0f }, { 2.0f, 1.0f, 3.0f }, Math::QuaternionFromAxisAngle({ 1.0f, 2.0f, 0.5f }, 0.7f));
		for (const Vector3& center : { Vector3{ 4.0f, 4.0f, 2.0f }, Vector3{ 1.0f, 5.0f, -1.0f }, Vector3{ -2.0f, 0.0f, -4.0f } })
		{
			CheckNear(std::format("the distance of a ball at ({}, {}, {}) and a turned box", center.x, center.y, center.z),
				Physics::Distance(BallShape(center, 0.25f), turned), PointBoxDistance(center, turned) - 0.25f, c_tolerance);
			CheckNear("the same with the shapes swapped", Physics::Distance(turned, BallShape(center, 0.25f)), PointBoxDistance(center, turned) - 0.25f,
				c_tolerance);
		}
		Check(Physics::Distance(BallShape({ 1.0f, 2.0f, -1.0f }, 0.1f), turned) == 0.0f, "a ball inside a box is 0 away from it");

		// A corner of a cube that stands on it above a face, and two edges across each other.
		constexpr float c_half = 0.5f;
		const Quaternion onCorner = Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, -1.0f }, std::acos(1.0f / std::sqrt(3.0f)));
		CheckNear("the distance of a corner from a face", Physics::Distance(BoxShape({ 0.0f, 0.0f, 0.0f }, c_unitSize),
			BoxShape({ 0.0f, 3.0f, 0.0f }, c_unitSize, onCorner)), 3.0 - c_half - c_half * std::sqrt(3.0), c_tolerance);
		constexpr float c_eighthTurn = 0.25f * std::numbers::pi_v<float>;
		const Physics::Shape edgeAlongZ = BoxShape({ 0.0f, 0.0f, 0.0f }, c_unitSize, Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, c_eighthTurn));
		const Physics::Shape edgeAlongY = BoxShape({ 3.0f, 0.0f, 0.0f }, c_unitSize, Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, c_eighthTurn));
		CheckNear("the distance of two edges across each other", Physics::Distance(edgeAlongZ, edgeAlongY), 3.0 - 2.0 * c_half * std::sqrt(2.0),
			c_tolerance);
		Check(Physics::Distance(edgeAlongZ, BoxShape({ 1.0f, 0.2f, 0.0f }, c_unitSize, onCorner)) == 0.0f, "overlapping boxes are 0 apart");

		// Turned boxes in a few places, against the distance of points sampled on one of them.
		constexpr int c_pointsPerEdge = 41;
		constexpr double c_spacing = 2.0 * 1.5 / (c_pointsPerEdge - 1);	// Of the grid on the longest edge.
		const Physics::Shape other = BoxShape({ 0.0f, 0.0f, 0.0f }, { 3.0f, 0.5f, 1.0f }, Math::QuaternionFromAxisAngle({ -0.3f, 1.0f, 0.8f }, 2.1f));
		// The last two take GJK through four corners that do not hold the origin.
		for (const Vector3& center : { Vector3{ 2.5f, 3.0f, -3.0f }, Vector3{ 4.0f, 1.0f, 1.5f }, Vector3{ 1.0f, 4.5f, 0.5f },
			Vector3{ -2.5f, -1.5f, -2.5f }, Vector3{ -2.5f, -0.5f, 0.0f } })
		{
			Physics::Shape moved = turned;
			moved.center = center;
			const float distance = Physics::Distance(other, moved);
			const float sampled = SampledBoxDistance(other, moved, c_pointsPerEdge);
			CheckBelow("the distance of turned boxes minus the one of sampled points", distance - sampled, c_tolerance);
			CheckBelow("the one of sampled points minus the distance of turned boxes", sampled - distance, c_spacing);
		}

		// Near a face of a box 200 m wide, where rounding can hide from the test of progress that GJK found a corner again.
		constexpr double c_bigTolerance = 1e-4;	// Coordinates near 100 m round to about 1e-5 m.
		const Quaternion tilt = Math::QuaternionFromAxisAngle({ 1.0f, 2.0f, 3.0f }, 0.4f);
		const Physics::Shape big = BoxShape({ 0.0f, 0.0f, 0.0f }, { 200.0f, 200.0f, 200.0f }, tilt);
		const Vector3 onFace = big.axes[0] * 100.0f + big.axes[1] * 30.0f;
		constexpr float c_smallRadius = 0.01f;
		for (const float gap : { 1e-3f, 1e-2f, 1e-1f })
		{
			CheckNear(std::format("the distance of a small ball {} m from a face of a box 200 m wide", gap),
				Physics::Distance(big, BallShape(onFace + big.axes[0] * (c_smallRadius + gap) + big.axes[2] * -20.0f, c_smallRadius)), gap,
				c_bigTolerance);
			CheckNear(std::format("the distance of a small box turned like it {} m from the face", gap),
				Physics::Distance(big, BoxShape(onFace + big.axes[0] * (0.5f + gap), c_unitSize, tilt)), gap, c_bigTolerance);
		}
	}

	Physics::Sweep Still(const Physics::Shape& shape)
	{
		return { shape, c_noRotation, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };
	}

	void TestTimeOfImpact()
	{
		constexpr float c_seconds = 1.0f;
		constexpr float c_speed = 10.0f;
		constexpr float c_depth = 3.0f * c_slop;
		constexpr double c_timeTolerance = 0.25 * c_slop / c_speed + 1e-6;

		// A ball straight at a face of a box 2.5 m away, at a resting box and at a box that comes the other way.
		Physics::Sweep ball = Still(BallShape({ 0.0f, 0.0f, 0.0f }, 0.5f));
		ball.linearVelocity = { c_speed, 0.0f, 0.0f };
		Physics::Sweep wall = Still(BoxShape({ 3.5f, 0.0f, 0.0f }, { 1.0f, 4.0f, 4.0f }));
		std::optional<float> time = Physics::TimeOfImpact(ball, wall, c_seconds, c_slop);
		CheckNear("the time of a ball moving straight into a box", time.value_or(-1.0f), (2.5f + c_depth) / c_speed, c_timeTolerance);
		wall.linearVelocity = { -c_speed, 0.0f, 0.0f };
		time = Physics::TimeOfImpact(wall, ball, c_seconds, c_slop);
		CheckNear("the time of a ball and a box moving into each other", time.value_or(-1.0f), (2.5f + c_depth) / (2.0f * c_speed), c_timeTolerance);
		wall.linearVelocity = { 0.0f, 0.0f, 0.0f };

		// A ball coming up at a resting one.
		Physics::Sweep other = Still(BallShape({ 0.0f, -4.0f, 0.0f }, 0.25f));
		other.linearVelocity = { 0.0f, c_speed, 0.0f };
		ball.linearVelocity = { 0.0f, 0.0f, 0.0f };
		time = Physics::TimeOfImpact(ball, other, c_seconds, c_slop);
		CheckNear("the time of a ball moving into another one", time.value_or(-1.0f), (4.0f - 0.75f + c_depth) / c_speed, c_timeTolerance);

		// What does not meet within the time.
		ball.linearVelocity = { c_speed, 0.0f, 0.0f };
		Check(!Physics::TimeOfImpact(ball, wall, 0.2f, c_slop), "a ball that does not get to a box within the time does not meet it");
		ball.linearVelocity = { -c_speed, 0.0f, 0.0f };
		Check(!Physics::TimeOfImpact(ball, wall, c_seconds, c_slop), "a ball moving away from a box does not meet it");
		ball.linearVelocity = { 0.0f, 0.0f, c_speed };
		Check(!Physics::TimeOfImpact(ball, wall, c_seconds, c_slop), "a ball moving past a box does not meet it");
		Physics::Sweep deep = ball;
		deep.shape.center = { 3.0f - 0.5f + 4.0f * c_slop, 0.0f, 0.0f };
		deep.linearVelocity = { c_speed, 0.0f, 0.0f };
		Check(!Physics::TimeOfImpact(deep, wall, c_seconds, c_slop), "a ball already in a box is left to the contact");
		Physics::Sweep resting = deep;
		resting.shape.center.x = 3.0f - 0.5f + c_slop;
		resting.linearVelocity = { 0.1f, 0.0f, 0.0f };
		Check(!Physics::TimeOfImpact(resting, wall, Physics::c_fixedStepSeconds, c_slop),
			"a ball resting on a box as deep as contacts keep it and pressing slowly does not meet it again");

		// A long thin box turning into a small ball: its side reaches the ball when the line along the box is the radius of the
		// ball plus half its thickness minus the depth away from the center of the ball.
		constexpr float c_angularSpeed = 40.0f;
		constexpr float c_ballAngle = 0.35f;
		constexpr float c_distance = 1.5f;
		constexpr float c_radius = 0.05f;
		constexpr float c_thickness = 0.1f;
		Physics::Sweep stick = Still(BoxShape({ 0.0f, 0.0f, 0.0f }, { 4.0f, c_thickness, c_thickness }));
		stick.angularVelocity = { 0.0f, c_angularSpeed, 0.0f };
		const Physics::Sweep small = Still(BallShape(Math::Rotate({ c_distance, 0.0f, 0.0f }, Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f },
			c_ballAngle)), c_radius));
		const float angle = c_ballAngle - std::asin((c_radius + 0.5f * c_thickness - c_depth) / c_distance);
		time = Physics::TimeOfImpact(stick, small, Physics::c_fixedStepSeconds, c_slop);
		CheckNear("the time of a turning box that meets a ball", time.value_or(-1.0f), angle / c_angularSpeed,
			0.25 * c_slop / (c_angularSpeed * c_distance * 0.9) + 1e-6);
		Check(!Physics::TimeOfImpact(stick, small, 0.5f * angle / c_angularSpeed, c_slop), "a turning box that does not get to the ball in time");
	}

	// A small body much faster than its size per step, and thin colliders, all without gravity: 300 m/s is 5 m per step.
	constexpr float c_bulletSpeed = 300.0f;
	constexpr float c_bulletRadius = 0.05f;
	constexpr float c_thinWall = 0.05f;
	constexpr float c_wallX = 7.3f;	// Between two steps of a body that starts at 0, which are at 5 and 10.

	Physics::Shape CapsuleShape(const Vector3& center, float halfHeight, float radius, const Quaternion& rotation = c_noRotation)
	{
		Physics::Shape shape = BoxShape(center, c_unitSize, rotation);
		shape.type = Physics::ShapeType::Capsule;
		shape.radius = radius;
		shape.halfHeight = halfHeight;
		return shape;
	}

	void CheckRay(const Physics::Shape& shape, const Vector3& origin, const Vector3& direction, float maxDistance, float distance,
		const Vector3& normal, const std::string& ray, const std::source_location& location = std::source_location::current())
	{
		constexpr double c_tolerance = 1e-5;
		Physics::RayHit hit = {};
		const bool hits = Physics::CastRay(shape, origin, direction, maxDistance, hit);
		Check(hits, ray + " hits", location);
		if (hits)
		{
			CheckNear(ray + ": the distance", hit.distance, distance, c_tolerance, location);
			CheckNear(ray + ": the normal", hit.normal, normal, c_tolerance, location);
		}
	}

	void TestCapsuleShapes()
	{
		constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		constexpr Vector3 c_down = { 0.0f, -1.0f, 0.0f };
		constexpr float c_far = 100.0f;
		constexpr double c_tolerance = 1e-5;
		const Quaternion lying = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float> / 2.0f);
		// Upright around the origin: its segment from y = -1 to 1, its surface from -1.5 to 1.5.
		const Physics::Shape capsule = CapsuleShape({ 0.0f, 0.0f, 0.0f }, 1.0f, 0.5f);

		CheckRay(capsule, { -5.0f, 0.5f, 0.0f }, c_right, c_far, 4.5f, { -1.0f, 0.0f, 0.0f }, "a ray across the round side of a capsule");
		CheckRay(capsule, { 0.0f, 5.0f, 0.0f }, c_down, c_far, 3.5f, { 0.0f, 1.0f, 0.0f }, "a ray down onto the top of a capsule");
		CheckRay(capsule, { -5.0f, 1.3f, 0.0f }, c_right, c_far, 4.6f, { -0.8f, 0.6f, 0.0f }, "a ray across the end of a capsule");
		CheckRay(CapsuleShape({ 0.0f, 0.0f, 0.0f }, 1.0f, 0.5f, lying), { 1.3f, 5.0f, 0.0f }, c_down, c_far, 4.6f, { 0.6f, 0.8f, 0.0f },
			"a ray down onto the end of a lying capsule");
		CheckRay(CapsuleShape({ 0.0f, 0.0f, 0.0f }, 1.0f, 0.5f, lying), { 0.8f, 5.0f, 0.0f }, c_down, c_far, 4.5f, { 0.0f, 1.0f, 0.0f },
			"a ray down onto the round side of a lying capsule");
		Physics::RayHit hit = {};
		Check(!Physics::CastRay(capsule, { 0.0f, 1.2f, 0.0f }, { 0.0f, 1.0f, 0.0f }, c_far, hit), "a ray from inside a capsule does not hit it");
		Check(!Physics::CastRay(capsule, { -5.0f, 1.6f, 0.0f }, c_right, c_far, hit), "a ray above a capsule misses it");
		Check(!Physics::CastRay(capsule, { -5.0f, 0.5f, 0.0f }, c_right, 4.4f, hit), "a ray that ends before a capsule does not hit it");

		// Its bottom 0.05 into a box whose top is at y = 0.
		const Physics::Shape floor = BoxShape({ 0.0f, -0.5f, 0.0f }, { 4.0f, 1.0f, 4.0f });
		Physics::ContactManifold contact = {};
		const bool onFloor = Physics::Collide(CapsuleShape({ 0.0f, 1.45f, 0.0f }, 1.0f, 0.5f), floor, contact);
		Check(onFloor && contact.pointCount == 1, "a capsule standing in a box touches it at one point");
		CheckNear("the normal from a capsule to a box under it", contact.normal, { 0.0f, -1.0f, 0.0f }, c_tolerance);
		CheckNear("how far a capsule stands in a box", contact.points[0].depth, 0.05, c_tolerance);
		CheckNear("where a capsule stands in a box", contact.points[0].position, { 0.0f, -0.025f, 0.0f }, c_tolerance);
		Check(Physics::Collide(floor, CapsuleShape({ 0.0f, 1.45f, 0.0f }, 1.0f, 0.5f), contact), "a box touches a capsule standing in it");
		CheckNear("the normal from a box to a capsule on it", contact.normal, { 0.0f, 1.0f, 0.0f }, c_tolerance);
		// Lying, all of its segment is as deep: the point is not at an end.
		Check(Physics::Collide(CapsuleShape({ 0.0f, 0.45f, 0.0f }, 1.0f, 0.5f, lying), floor, contact), "a lying capsule touches a box under it");
		CheckNear("how far a lying capsule lies in a box", contact.points[0].depth, 0.05, c_tolerance);
		CheckBelow("how far from the middle a lying capsule touches", std::abs(contact.points[0].position.x), 1.0f - 0.1f);
		Check(!Physics::Collide(CapsuleShape({ 0.0f, 3.0f, 0.0f }, 1.0f, 0.5f), floor, contact), "a capsule above a box does not touch it");

		const Physics::Shape ball = BallShape({ 0.9f, 0.5f, 0.0f }, 0.5f);
		Check(Physics::Collide(capsule, ball, contact), "a capsule touches a ball beside it");
		CheckNear("the normal from a capsule to a ball", contact.normal, { 1.0f, 0.0f, 0.0f }, c_tolerance);
		CheckNear("how far a ball is in a capsule", contact.points[0].depth, 0.1, c_tolerance);
		Check(Physics::Collide(ball, capsule, contact), "a ball touches a capsule beside it");
		CheckNear("the normal from a ball to a capsule", contact.normal, { -1.0f, 0.0f, 0.0f }, c_tolerance);
		// Searched along the segments, whose distance is too flat near its least for float to rank (SphereOfCapsule).
		constexpr double c_searchTolerance = 1e-3;
		Check(Physics::Collide(capsule, CapsuleShape({ 0.8f, 0.5f, 0.0f }, 1.0f, 0.5f), contact), "two capsules side by side touch");
		CheckNear("the normal between two capsules", contact.normal, { 1.0f, 0.0f, 0.0f }, c_searchTolerance);
		CheckNear("how far two capsules overlap", contact.points[0].depth, 0.2, c_searchTolerance);
		Check(!Physics::Collide(capsule, BallShape({ 2.0f, 0.0f, 0.0f }, 0.5f), contact), "a capsule and a ball apart do not touch");

		CheckNear("the distance from a capsule to a box below it", Physics::Distance(CapsuleShape({ 0.0f, 3.0f, 0.0f }, 1.0f, 0.5f), floor),
			1.5, c_tolerance);
		CheckNear("the distance from a capsule to a ball", Physics::Distance(capsule, BallShape({ 3.0f, 0.0f, 0.0f }, 0.5f)), 2.0, c_tolerance);
	}

	// Faces that meet face on touch along an area, so a cast between them leaves the point out.
	void CheckCast(const Physics::Shape& shape, const Physics::Shape& target, const Vector3& direction, float maxDistance, float skin,
		float distance, const std::optional<Vector3>& point, const Vector3& normal, const std::string& cast,
		const std::source_location& location = std::source_location::current())
	{
		// The stop is up to c_castTolerance short of where the surfaces come the skin apart, which an oblique approach lengthens.
		constexpr double c_tolerance = 2.0 * Physics::c_castTolerance;
		Physics::CastHit hit = {};
		const bool hits = Physics::CastShape(shape, target, direction, maxDistance, skin, hit);
		Check(hits, cast + " hits", location);
		if (hits)
		{
			CheckNear(cast + ": the distance", hit.distance, distance, c_tolerance, location);
			if (point)
			{
				CheckNear(cast + ": the point", hit.point, *point, c_tolerance, location);
			}
			CheckNear(cast + ": the normal", hit.normal, normal, c_tolerance, location);
		}
	}

	void TestCastShape()
	{
		constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		constexpr Vector3 c_left = { -1.0f, 0.0f, 0.0f };
		constexpr Vector3 c_down = { 0.0f, -1.0f, 0.0f };
		constexpr float c_far = 100.0f;
		constexpr float c_skin = 0.04f;
		const Physics::Shape box = BoxShape({ 0.0f, 0.0f, 0.0f }, c_unitSize);

		CheckCast(BallShape({ -5.0f, 0.0f, 0.0f }, 0.5f), box, c_right, c_far, 0.0f, 4.0f, Vector3{ -0.5f, 0.0f, 0.0f }, c_left,
			"a ball moved onto a box");
		CheckCast(BoxShape({ -5.0f, 0.0f, 0.0f }, c_unitSize), box, c_right, c_far, 0.0f, 4.0f, std::nullopt, c_left, "a box moved onto a box");
		CheckCast(CapsuleShape({ 0.0f, 3.0f, 0.0f }, 0.5f, 0.4f), BoxShape({ 0.0f, -0.5f, 0.0f }, { 4.0f, 1.0f, 4.0f }), c_down, c_far, c_skin,
			2.1f - c_skin, Vector3{ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, "a capsule moved down to the skin away from a box");
		// Past the top edge of the box at the height where it comes 0.5 from the edge 0.3 before it is above it.
		CheckCast(BallShape({ -3.0f, 0.9f, 0.0f }, 0.5f), box, c_right, c_far, 0.0f, 2.2f, Vector3{ -0.5f, 0.5f, 0.0f }, { -0.6f, 0.8f, 0.0f },
			"a ball moved onto the edge of a box");
		CheckCast(BallShape({ -1.02f, 0.0f, 0.0f }, 0.5f), box, c_right, c_far, c_skin, 0.0f, Vector3{ -0.5f, 0.0f, 0.0f }, c_left,
			"a ball that starts within the skin of a box and moves towards it");

		Physics::CastHit hit = {};
		Check(!Physics::CastShape(BallShape({ -1.02f, 0.0f, 0.0f }, 0.5f), box, { 0.0f, 0.0f, 1.0f }, c_far, c_skin, hit),
			"a ball that starts within the skin of a box and moves along it does not hit it");
		Check(!Physics::CastShape(BallShape({ -3.0f, 1.2f, 0.0f }, 0.5f), box, c_right, c_far, 0.0f, hit), "a ball that passes over a box misses it");
		Check(!Physics::CastShape(BallShape({ -5.0f, 0.0f, 0.0f }, 0.5f), box, c_left, c_far, 0.0f, hit), "a ball moved away from a box misses it");
		Check(!Physics::CastShape(BallShape({ -5.0f, 0.0f, 0.0f }, 0.5f), box, c_right, 3.9f, 0.0f, hit), "a ball that stops short of a box misses it");
		Check(!Physics::CastShape(BallShape({ -0.8f, 0.0f, 0.0f }, 0.5f), box, c_right, c_far, 0.0f, hit), "a ball that overlaps a box at the start "
			"does not hit it");
		Check(!Physics::CastShape(BoxShape({ -1.0f, 0.0f, 0.0f }, c_unitSize), box, c_right, c_far, 0.0f, hit), "a box that touches a box at the "
			"start does not hit it");
	}

	GameObject* AddBullet(Level& level, const char* name, const Vector3& position, float velocityX, bool continuous, bool box = false)
	{
		GameObject* const bullet = box ? AddBox(level, name, position, { 2.0f * c_bulletRadius, 2.0f * c_bulletRadius, 2.0f * c_bulletRadius }, true) :
			AddBall(level, name, position, c_bulletRadius);
		RigidbodyOf(bullet).linearVelocity = { velocityX, 0.0f, 0.0f };
		RigidbodyOf(bullet).continuous = continuous;
		return bullet;
	}

	GameObject* AddThinWall(Level& level, const char* name, float x, bool dynamic)
	{
		return AddBox(level, name, { x, 0.0f, 0.0f }, { c_thinWall, 2.0f, 2.0f }, dynamic);
	}

	// Both walls are in the second step of the bullet; it meets the first one earlier.
	void TestTunneling()
	{
		constexpr float c_restingSpeed = 0.1f;
		constexpr float c_secondWallX = c_wallX + 1.0f;
		// An impact is 3 slops deep, and pushes out 0.75 of the overlap beyond the slop in the rest of its step.
		constexpr float c_impactDepth = 3.0f * c_slop;
		constexpr float c_depthAfterImpact = c_impactDepth - 0.75f * (c_impactDepth - c_slop);
		for (const bool box : { false, true })
		{
			const std::string shape = box ? "box" : "ball";
			for (const bool continuous : { false, true })
			{
				TestWorld scene;
				SetNoGravity(scene);
				AddThinWall(scene.level, "Wall", c_wallX, false);
				AddThinWall(scene.level, "Second wall", c_secondWallX, false);
				GameObject* const bullet = AddBullet(scene.level, "Bullet", { 0.0f, 0.0f, 0.0f }, c_bulletSpeed, continuous, box);
				scene.Run(2.0f * c_step);
				const float x = bullet->transform.position.x;
				if (!continuous)
				{
					CheckAbove("the x of a fast " + shape + " that is not continuous, which passes through two thin walls", x, c_secondWallX);
					continue;
				}
				CheckNear("how deep a fast continuous " + shape + " is in the first of two thin walls after the step in which it hit it",
					x + c_bulletRadius - (c_wallX - 0.5f * c_thinWall), c_depthAfterImpact, 0.1f * c_slop);
				CheckBelow("the speed of the " + shape + " that the wall stopped", Math::Length(RigidbodyOf(bullet).linearVelocity), c_restingSpeed);
			}
		}
	}

	void TestImpactPushesDynamicBox()
	{
		TestWorld scene;
		SetNoGravity(scene);
		GameObject* const wall = AddThinWall(scene.level, "Wall", c_wallX, true);
		GameObject* const bullet = AddBullet(scene.level, "Bullet", { 0.0f, 0.0f, 0.0f }, c_bulletSpeed, true);
		scene.Run(2.0f * c_step);
		CheckAbove("the velocity of a thin dynamic box that a fast continuous ball hit", RigidbodyOf(wall).linearVelocity.x, 0.0);
		// Both have the mass 1.
		CheckNear("the momentum of the ball and the box", RigidbodyOf(bullet).linearVelocity.x + RigidbodyOf(wall).linearVelocity.x, c_bulletSpeed,
			1e-3 * c_bulletSpeed);
		scene.Run(3.0f * c_step);
		CheckBelow("the x of the ball minus the one of the box that it pushes", bullet->transform.position.x - wall->transform.position.x, 0.0);
	}

	void TestHeadOnImpact()
	{
		constexpr float c_restingSpeed = 0.1f;
		for (const bool continuous : { false, true })
		{
			TestWorld scene;
			SetNoGravity(scene);
			GameObject* const left = AddBullet(scene.level, "Left", { -c_wallX, 0.0f, 0.0f }, c_bulletSpeed, continuous);
			GameObject* const right = AddBullet(scene.level, "Right", { c_wallX, 0.0f, 0.0f }, -c_bulletSpeed, continuous);
			scene.Run(3.0f * c_step);
			const float order = left->transform.position.x - right->transform.position.x;
			if (!continuous)
			{
				CheckAbove("the x of a fast ball minus the one of a ball that it passed through", order, 0.0);
				continue;
			}
			CheckBelow("the x of a fast continuous ball minus the one of the ball that it hit head-on", order, 0.0);
			CheckBelow("the speed of a ball after a head-on hit of equal balls", Math::Length(RigidbodyOf(left).linearVelocity), c_restingSpeed);
			CheckBelow("the speed of the other ball", Math::Length(RigidbodyOf(right).linearVelocity), c_restingSpeed);
		}
	}

	// A long thin box turns 0.67 radians per step past a small ball, which no step of it touches.
	void TestTurningImpact()
	{
		constexpr float c_angularSpeed = 40.0f;
		constexpr float c_ballAngle = 0.35f;
		constexpr int c_frames = 8;	// Before the stick comes near the ball at the start of a step.
		constexpr float c_minHitSpeed = 10.0f;
		for (const bool continuous : { false, true })
		{
			TestWorld scene;
			SetNoGravity(scene);
			GameObject* const stick = AddBox(scene.level, "Stick", { 0.0f, 0.0f, 0.0f }, { 4.0f, 0.1f, 0.1f }, true);
			RigidbodyOf(stick).angularVelocity = { 0.0f, c_angularSpeed, 0.0f };
			RigidbodyOf(stick).continuous = continuous;
			GameObject* const ball = AddBall(scene.level, "Ball", Math::Rotate({ 1.5f, 0.0f, 0.0f },
				Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, c_ballAngle)), c_bulletRadius);
			scene.Run(c_frames * c_step);
			if (!continuous)
			{
				Check(SameBits(RigidbodyOf(ball).linearVelocity, { 0.0f, 0.0f, 0.0f }), "a fast turning box that is not continuous misses a small ball");
				continue;
			}
			CheckAbove("the speed of a small ball that a fast turning continuous box swept", Math::Length(RigidbodyOf(ball).linearVelocity),
				c_minHitSpeed);
		}
	}

	// A long thin box turns from -0.33 to 0.33 radians in one step past a small ball beyond where its end is at the start and at the
	// end of the step.
	void TestTurningImpactBetweenEnds()
	{
		constexpr float c_angularSpeed = 40.0f;
		constexpr float c_minHitSpeed = 10.0f;
		constexpr float c_halfLength = 2.0f;
		TestWorld scene;
		SetNoGravity(scene);
		GameObject* const stick = AddBox(scene.level, "Stick", { 0.0f, 0.0f, 0.0f }, { 2.0f * c_halfLength, 0.1f, 0.1f }, true,
			Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, -0.5f * c_angularSpeed * c_step));
		RigidbodyOf(stick).angularVelocity = { 0.0f, c_angularSpeed, 0.0f };
		RigidbodyOf(stick).continuous = true;
		GameObject* const ball = AddBall(scene.level, "Ball", { c_halfLength, 0.0f, 0.0f }, c_bulletRadius);
		scene.world.Update(c_step);
		CheckAbove("the speed of a small ball that a turning continuous box swept between where its end was at the start and at the end of the step",
			Math::Length(RigidbodyOf(ball).linearVelocity), c_minHitSpeed);
	}

	// Code moves a thin kinematic wall 1 m in each frame across a ball.
	void TestKinematicImpact()
	{
		constexpr float c_wallStep = 1.0f;
		constexpr float c_wallStart = -3.5f;
		constexpr int c_frames = 6;
		constexpr int c_framesBeforeBall = 3;	// The wall is at -0.5 then, and gets to the ball in the next step.
		for (const bool continuous : { false, true })
		{
			TestWorld scene;
			SetNoGravity(scene);
			GameObject* const wall = AddThinWall(scene.level, "Wall", c_wallStart, true);
			RigidbodyOf(wall).kinematic = true;
			GameObject* const ball = AddBullet(scene.level, "Ball", { 0.0f, 0.0f, 0.0f }, 0.0f, continuous);
			for (int frame = 1; frame <= c_frames; frame++)
			{
				wall->transform.position.x = c_wallStart + c_wallStep * static_cast<float>(frame);
				scene.world.Update(c_step);
				if (frame == c_framesBeforeBall)
				{
					Check(SameBits(RigidbodyOf(ball).linearVelocity, { 0.0f, 0.0f, 0.0f }), "a ball that a fast kinematic wall has not got to yet rests");
				}
			}
			const float order = ball->transform.position.x - wall->transform.position.x;
			if (!continuous)
			{
				CheckBelow("the x of a ball minus the one of a fast kinematic wall that passed through it", order, 0.0);
				continue;
			}
			CheckAbove("the x of a continuous ball minus the one of the fast kinematic wall that pushes it", order, 0.0);
			CheckNear("the velocity of the ball that the wall pushes", RigidbodyOf(ball).linearVelocity.x, c_wallStep / c_step, 1e-2);
		}
	}

	void TestImpactsSkipLayersAndTriggers()
	{
		for (const bool trigger : { false, true })
		{
			TestWorld scene;
			SetNoGravity(scene);
			GameObject* const wall = AddThinWall(scene.level, "Wall", c_wallX, false);
			GameObject* const bullet = AddBullet(scene.level, "Bullet", { 0.0f, 0.0f, 0.0f }, c_bulletSpeed, true);
			if (trigger)
			{
				ColliderOf(wall)->trigger = true;
			}
			else
			{
				ColliderOf(wall)->layer = 1;
				scene.world.GetModule<Physics::PhysicsModule>().SetLayersCollide(0, 1, false);
			}
			scene.Run(3.0f * c_step);
			const std::string wallKind = trigger ? "a thin trigger" : "a thin wall on a layer that it does not collide with";
			CheckAbove("the x of a fast continuous ball that passes through " + wallKind, bullet->transform.position.x, c_wallX);
			Check(SameBits(RigidbodyOf(bullet).linearVelocity, { c_bulletSpeed, 0.0f, 0.0f }), "the ball keeps its velocity through " + wallKind);
		}
	}

	// A bouncy fast ball hits a thin wall and leaves it again within one step.
	void TestImpactEvents()
	{
		g_events.clear();
		TestWorld scene;
		SetNoGravity(scene);
		Listen(AddThinWall(scene.level, "Wall", c_wallX, false));
		GameObject* const bullet = AddBullet(scene.level, "Bullet", { 0.0f, 0.0f, 0.0f }, c_bulletSpeed, true);
		ColliderOf(bullet)->restitution = 1.0f;
		Listen(bullet);
		scene.world.Update(c_step);
		CheckEvents({}, "a fast ball on its way to a wall");
		scene.world.Update(c_step);
		CheckEvents({ "Wall CollisionEnter Bullet", "Bullet CollisionEnter Wall" }, "a fast continuous ball that hits a wall and bounces off in one step");
		CheckNear("the velocity of the ball that bounced", RigidbodyOf(bullet).linearVelocity.x, -c_bulletSpeed, 1e-3 * c_bulletSpeed);
		CheckBelow("the x of the ball that bounced", bullet->transform.position.x, c_wallX - 1.0f);
		scene.world.Update(c_step);
		CheckEvents({ "Wall CollisionExit Bullet", "Bullet CollisionExit Wall" }, "the ball away from the wall in the next step");
	}

	void TestRestingContinuous()
	{
		constexpr float c_restSeconds = 2.0f;
		const auto rest = [](bool continuous)
		{
			TestWorld scene;
			AddFloor(scene.level);
			RigidbodyOf(AddBox(scene.level, "Box", { 0.0f, 0.5f, 0.0f }, c_unitSize, true)).continuous = continuous;
			RigidbodyOf(AddBall(scene.level, "Ball", { 2.0f, 0.5f, 0.0f }, 0.5f)).continuous = continuous;
			scene.Run(c_restSeconds);
			return State(scene.level);
		};
		Check(rest(true) == rest(false), "a continuous box and ball resting on the floor stay where they would without it, to the bit");

		// Fast enough when it lands to be more than an impact deep after the step.
		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true,
			Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 1.0f }, 0.6f));
		RigidbodyOf(box).continuous = true;
		scene.Run(4.0f);
		CheckBelow("the speed of a dropped continuous box after it settled", Math::Length(RigidbodyOf(box).linearVelocity), c_restSpeed);
		CheckBelow("the angular speed of the box", Math::Length(RigidbodyOf(box).angularVelocity), c_restAngularSpeed);
		CheckNear("the height of the box resting on a face", box->transform.position.y, 0.5, c_restingOverlap);
	}

	// A bouncy ball between two thin walls 0.6 m apart at 3000 m/s would bounce about eighty times in a step; after the impacts that its
	// pairs may solve, it passes through a wall.
	void TestManyImpactsInOneStep()
	{
		constexpr float c_speed = 3000.0f;
		constexpr float c_halfGap = 0.3f;
		TestWorld scene;
		SetNoGravity(scene);
		AddThinWall(scene.level, "Left", -c_halfGap, false);
		AddThinWall(scene.level, "Right", c_halfGap, false);
		GameObject* const ball = AddBullet(scene.level, "Ball", { 0.0f, 0.0f, 0.0f }, c_speed, true);
		ColliderOf(ball)->restitution = 1.0f;
		scene.Run(2.0f * c_step);
		Check(std::isfinite(ball->transform.position.x), "a step with more impacts than a pair may solve ends");
		// It meets the right wall first; after the impacts that each of its pairs may solve, it goes on through the right wall.
		CheckAbove("the x of the ball after the impacts that its pairs may solve", ball->transform.position.x, c_halfGap);
	}

	// ------------------------------------------------------------------------------------------------------------- Sweeps

	// A face that meets the swept shape face on touches it along an area, so a sweep between them leaves the point out.
	void CheckSweepHit(const std::optional<Physics::SweepHit>& hit, GameObject* expectedObject, const std::optional<Vector3>& point,
		const Vector3& normal, float distance, const std::string& sweep, const std::source_location& location = std::source_location::current())
	{
		constexpr double c_tolerance = 2.0 * Physics::c_castTolerance;
		Check(hit.has_value(), sweep + " hits something", location);
		if (!hit)
		{
			return;
		}
		Check(hit->collider == ColliderOf(expectedObject), std::format("{} hits {}, not {}", sweep, expectedObject->name,
			hit->collider->GetGameObject().name), location);
		if (point)
		{
			CheckNear(sweep + ": the point", hit->point, *point, c_tolerance, location);
		}
		CheckNear(sweep + ": the normal", hit->normal, normal, c_tolerance, location);
		CheckNear(sweep + ": the distance", hit->distance, distance, c_tolerance, location);
	}

	void TestSweeps()
	{
		constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		constexpr Vector3 c_left = { -1.0f, 0.0f, 0.0f };
		constexpr float c_far = 100.0f;
		constexpr float c_halfDiagonal = 0.25f * std::numbers::sqrt2_v<float>;

		TestWorld scene;
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		// A wall whose face is at x = 2.5 behind a trigger, a ball on a layer of its own, and a character.
		GameObject* const wall = AddBox(scene.level, "Wall", { 3.0f, 0.0f, 0.0f }, { 1.0f, 4.0f, 4.0f }, false);
		ColliderOf(AddBox(scene.level, "Sensor", { 1.0f, 0.0f, 0.0f }, c_unitSize, false))->trigger = true;
		GameObject* const ball = AddStaticBall(scene.level, "Ball", { 0.0f, 0.0f, 5.0f }, 0.5f);
		ColliderOf(ball)->layer = 1;
		GameObject* const character = AddController(scene.level, "Character", { 0.0f, 0.0f, -5.0f });
		const Physics::Collider* const wallCollider = ColliderOf(wall);

		Check(!physics.SweepSphere({ -2.0f, 0.5f, 0.0f }, 0.5f, c_right, c_far, Physics::c_allLayers, nullptr),
			"a collider is not hit before it starts");
		scene.world.Update(c_step);

		CheckSweepHit(physics.SweepSphere({ -2.0f, 0.5f, 0.0f }, 0.5f, c_right, c_far, Physics::c_allLayers, nullptr), wall, Vector3{ 2.5f, 0.5f, 0.0f },
			c_left, 4.0f, "a sphere swept through a trigger onto a wall");
		CheckSweepHit(physics.SweepCapsule({ -2.0f, 0.0f, 0.0f }, { -2.0f, 1.0f, 0.0f }, 0.25f, c_right, c_far, Physics::c_allLayers, nullptr), wall,
			std::nullopt, c_left, 4.25f, "an upright capsule swept onto a wall");
		CheckSweepHit(physics.SweepCapsule({ -2.5f, 0.5f, 0.0f }, { -1.5f, 0.5f, 0.0f }, 0.25f, c_right, c_far, Physics::c_allLayers, nullptr), wall,
			Vector3{ 2.5f, 0.5f, 0.0f }, c_left, 3.75f, "a capsule swept along its segment onto a wall");
		CheckSweepHit(physics.SweepBox({ -2.0f, 0.5f, 0.0f }, { 0.25f, 0.25f, 0.25f }, c_noRotation, c_right, c_far, Physics::c_allLayers, nullptr),
			wall, std::nullopt, c_left, 4.25f, "a box swept onto a wall");
		CheckSweepHit(physics.SweepBox({ -2.0f, 0.5f, 0.0f }, { 0.25f, 0.25f, 0.25f },
			Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float> / 4.0f), c_right, c_far, Physics::c_allLayers, nullptr),
			wall, std::nullopt, c_left, 4.5f - c_halfDiagonal, "a turned box swept onto a wall with an edge first");
		CheckSweepHit(physics.SweepSphere({ -2.0f, 0.5f, 0.0f }, 0.5f, c_right, std::numeric_limits<float>::infinity(), Physics::c_allLayers, nullptr),
			wall, Vector3{ 2.5f, 0.5f, 0.0f }, c_left, 4.0f, "a sphere swept without an end");
		Check(!physics.SweepSphere({ -2.0f, 0.5f, 0.0f }, 0.5f, c_right, 3.9f, Physics::c_allLayers, nullptr), "a sweep that ends before the wall "
			"does not hit it");
		Check(!physics.SweepSphere({ -2.0f, 0.5f, 0.0f }, 0.5f, c_right, c_far, Physics::c_allLayers, wallCollider), "a sweep that ignores the wall "
			"passes it");
		Check(!physics.SweepSphere({ 3.0f, 0.5f, 0.0f }, 0.5f, c_right, c_far, Physics::c_allLayers, nullptr), "a sphere that starts in the wall "
			"does not hit it");

		// The ball on layer 1 and the character, along z.
		CheckSweepHit(physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.25f, { 0.0f, 0.0f, 1.0f }, c_far, Physics::c_allLayers, nullptr), ball,
			Vector3{ 0.0f, 0.0f, 4.5f }, { 0.0f, 0.0f, -1.0f }, 4.25f, "a sphere swept onto a ball");
		Check(!physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.25f, { 0.0f, 0.0f, 1.0f }, c_far, 1u, nullptr), "a sweep whose mask leaves out the layer "
			"of the ball misses it");
		CheckSweepHit(physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.25f, { 0.0f, 0.0f, -1.0f }, c_far, Physics::c_allLayers, nullptr), character,
			Vector3{ 0.0f, 0.0f, -4.6f }, { 0.0f, 0.0f, 1.0f }, 4.35f, "a sphere swept onto a character");
		Check(!physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.25f, { 0.0f, 0.0f, -1.0f }, c_far, Physics::c_allLayers, ColliderOf(character)),
			"a sweep that ignores the character passes it");
		wall->active = false;
		Check(!physics.SweepSphere({ -2.0f, 0.5f, 0.0f }, 0.5f, c_right, c_far, Physics::c_allLayers, nullptr), "a sweep passes an inactive wall");
		wall->active = true;

		const float nan = std::numeric_limits<float>::quiet_NaN();
		CheckThrows<std::invalid_argument>([&] { physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.0f, c_right, c_far, Physics::c_allLayers, nullptr); },
			"The sweep has the radius 0 instead of more than 0.", "a sphere without a radius throws");
		CheckThrows<std::invalid_argument>([&] { physics.SweepSphere({ nan, 0.0f, 0.0f }, 0.5f, c_right, c_far, Physics::c_allLayers, nullptr); },
			"The sweep starts at (nan, 0, 0), which is not finite.", "a sphere at NaN throws");
		CheckThrows<std::invalid_argument>([&] { physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.5f, { 0.0f, 0.0f, 0.0f }, c_far, Physics::c_allLayers,
			nullptr); }, "The sweep has the direction (0, 0, 0), which is not of length 1.", "a sweep without a direction throws");
		CheckThrows<std::invalid_argument>([&] { physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.5f, c_right, -1.0f, Physics::c_allLayers, nullptr); },
			"The sweep has the distance -1 instead of 0 or more.", "a negative distance throws");
		CheckThrows<std::invalid_argument>([&] { physics.SweepCapsule({ 0.0f, 0.0f, 0.0f }, { 0.0f, nan, 0.0f }, 0.5f, c_right, c_far,
			Physics::c_allLayers, nullptr); }, "starts at (0, nan, 0)", "a capsule with an end at NaN throws");
		CheckThrows<std::invalid_argument>([&] { physics.SweepCapsule({ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, -1.0f, c_right, c_far,
			Physics::c_allLayers, nullptr); }, "radius -1", "a capsule with a negative radius throws");
		CheckThrows<std::invalid_argument>([&] { physics.SweepBox({ 0.0f, 0.0f, 0.0f }, { 0.5f, 0.0f, 0.5f }, c_noRotation, c_right, c_far,
			Physics::c_allLayers, nullptr); }, "half extents (0.5, 0, 0.5) instead of more than 0", "a flat box throws");
		CheckThrows<std::invalid_argument>([&] { physics.SweepBox({ 0.0f, 0.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, { 0.0f, 0.0f, 0.0f, 0.0f }, c_right,
			c_far, Physics::c_allLayers, nullptr); }, "rotation (0, 0, 0, 0), which is not of length 1", "a box with a rotation of length 0 throws");
		ball->transform.SetParent(&wall->transform);
		CheckThrows<std::logic_error>([&] { physics.SweepSphere({ 0.0f, 0.0f, 0.0f }, 0.25f, c_right, c_far, Physics::c_allLayers, nullptr); },
			"has a parent", "a sweep throws for a collider with a parent, as a step does");
	}

	// ------------------------------------------------------------------------------------------------------------- Character controllers

	// The hits that a listener heard from the collider of the game object.
	std::vector<Physics::ControllerColliderHit> HitsWith(const EventLog& log, GameObject* gameObject)
	{
		std::vector<Physics::ControllerColliderHit> hits;
		std::ranges::copy_if(log.hits, std::back_inserter(hits), [&](const Physics::ControllerColliderHit& hit)
			{
				return hit.collider == ColliderOf(gameObject);
			});
		return hits;
	}

	void TestControllerFallsStandsAndJumps()
	{
		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const character = AddController(scene.level, "Character", { 0.0f, 3.0f, 0.0f });
		CharacterController& controller = ControllerOf(character);
		EventLog* const log = Listen(character);
		const Physics::ControllerCollisions landed = Walk(scene, character, {}, 1.5f);
		Check(landed.below && !landed.sides && !landed.above && controller.IsGrounded(), "a falling controller lands on the floor");
		CheckNear("the bottom of a controller on the floor", ControllerBottom(character), c_defaultSkin, c_skinTolerance);
		const std::vector<Physics::ControllerColliderHit> floorHits = HitsWith(*log, scene.level.GetGameObjects()[0].get());
		Check(!floorHits.empty(), "a controller hears that it touches the floor");
		if (!floorHits.empty())
		{
			CheckNear("the normal of the floor", floorHits.back().normal, { 0.0f, 1.0f, 0.0f }, 2.0 * Physics::c_castTolerance);
			CheckNear("the point on the floor", floorHits.back().point, { 0.0f, 0.0f, 0.0f }, c_skinTolerance);
			CheckNear("the direction of the move onto the floor", floorHits.back().moveDirection, { 0.0f, -1.0f, 0.0f }, 1e-5);
		}

		const Physics::ControllerCollisions still = controller.Move({ 0.0f, 0.0f, 0.0f });
		Check(!still.below && !controller.IsGrounded(), "a move without a fall is not grounded: game code adds gravity");
		const float standing = character->transform.position.y;
		const Physics::ControllerCollisions jump = controller.Move({ 0.0f, 0.5f, 0.0f });
		Check(!jump.below && !jump.sides && !jump.above, "a jump touches nothing");
		CheckNear("the height after a jump", character->transform.position.y, standing + 0.5f, 1e-6);
	}

	void TestControllerSlidesAlongWalls()
	{
		TestWorld scene;
		AddFloor(scene.level);
		// Its face at x = 1.5.
		GameObject* const wall = AddBox(scene.level, "Wall", { 2.0f, 1.5f, 0.0f }, { 1.0f, 3.0f, c_floorWidth }, false);
		GameObject* const ceiling = AddBox(scene.level, "Ceiling", { -5.0f, 3.1f, 0.0f }, { 2.0f, 0.2f, 2.0f }, false);
		GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
		CharacterController& controller = ControllerOf(character);
		EventLog* const log = Listen(character);
		const Physics::ControllerCollisions walked = Walk(scene, character, { 2.0f, 0.0f, 1.0f }, 2.0f);
		Check(walked.sides && walked.below && !walked.above, "a controller walking into a wall touches it at its side and stands");
		CheckNear("x of a controller against a wall", character->transform.position.x, 1.5 - 0.4 - c_defaultSkin, c_skinTolerance);
		CheckNear("z of a controller that slid along a wall", character->transform.position.z, 2.0, 1e-4);
		CheckNear("the bottom of a controller that slid along a wall", ControllerBottom(character), c_defaultSkin, c_skinTolerance);
		const std::vector<Physics::ControllerColliderHit> wallHits = HitsWith(*log, wall);
		Check(!wallHits.empty(), "a controller hears that it touches a wall");
		if (!wallHits.empty())
		{
			CheckNear("the normal of the wall", wallHits.front().normal, { -1.0f, 0.0f, 0.0f }, 2.0 * Physics::c_castTolerance);
			CheckNear("x of the point on the wall", wallHits.front().point.x, 1.5, 2.0 * Physics::c_castTolerance);
			CheckNear("the direction of the move into the wall", wallHits.front().moveDirection, Math::Normalize(Vector3{ 2.0f, 0.0f, 1.0f }), 1e-5);
		}

		// Put 0.1 into the wall, it pushes itself out before it moves.
		character->transform.position.x = 1.5f - 0.4f + 0.1f;
		Walk(scene, character, {}, c_step);
		CheckNear("x of a controller pushed out of a wall", character->transform.position.x, 1.5 - 0.4 - c_defaultSkin, c_skinTolerance);

		// Under the ceiling, whose bottom is at y = 3, a jump stops the skin below it.
		character->transform.position = { -5.0f, c_standingHeight, 0.0f };
		const Physics::ControllerCollisions jump = controller.Move({ 0.0f, 2.0f, 0.0f });
		Check(jump.above && !jump.below && !jump.sides, "a jump into a ceiling touches it above");
		CheckNear("the top of a controller under a ceiling", character->transform.position.y + 0.9, 3.0 - c_defaultSkin, c_skinTolerance);
		const std::vector<Physics::ControllerColliderHit> ceilingHits = HitsWith(*log, ceiling);
		Check(ceilingHits.size() == 1 && ceilingHits[0].normal.y == -1.0f && ceilingHits[0].moveDirection.y == 1.0f,
			"a controller hears that it touched a ceiling");
	}

	// A slab 0.2 thick that rises along x at the angle from the floor at x = start.
	GameObject* AddRamp(Level& level, const char* name, float start, float angle, float length)
	{
		constexpr float c_thickness = 0.2f;
		const float cosine = std::cos(angle);
		const float sine = std::sin(angle);
		const Vector3 center = { start + 0.5f * (length * cosine + c_thickness * sine), 0.5f * (length * sine - c_thickness * cosine), 0.0f };
		return AddBox(level, name, center, { length, c_thickness, c_floorWidth }, false, Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, angle));
	}

	// A controller meets colliders where code moved them since the last step: a static wall stops it and pushes it out, and so does
	// a dynamic crate in its way.
	void TestControllerAfterCodeMoves()
	{
		TestWorld scene;
		AddFloor(scene.level);
		GameObject* const wall = AddBox(scene.level, "Wall", { 10.0f, 1.5f, 0.0f }, { 1.0f, 3.0f, 4.0f }, false);
		GameObject* const crate = AddBox(scene.level, "Crate", { -10.0f, 0.5f, 0.0f }, c_unitSize, true);
		GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
		CharacterController& controller = ControllerOf(character);
		scene.world.Update(c_step);

		// Its face at x = 1.5.
		wall->transform.position.x = 2.0f;
		controller.Move({ 3.0f, 0.0f, 0.0f });
		CheckNear("x of a controller stopped by a wall that code put in its way", character->transform.position.x, 1.5 - 0.4 - c_defaultSkin,
			c_skinTolerance);
		// Its face at x = 1.1, into the controller.
		wall->transform.position.x = 1.6f;
		controller.Move({ 0.0f, 0.0f, 0.0f });
		CheckNear("x of a controller pushed out of a wall that code moved into it", character->transform.position.x, 1.1 - 0.4 - c_defaultSkin,
			c_skinTolerance);
		// Its face at x = -1.
		crate->transform.position = { -1.5f, 0.5f, 0.0f };
		controller.Move({ -3.0f, 0.0f, 0.0f });
		CheckNear("x of a controller stopped by a crate that code put in its way", character->transform.position.x, -1.0 + 0.4 + c_defaultSkin,
			c_skinTolerance);
	}

	void TestControllerSlopes()
	{
		constexpr float c_start = 2.0f;
		constexpr float c_radians = std::numbers::pi_v<float> / 180.0f;
		constexpr Vector3 c_walk = { 1.5f, 0.0f, 0.0f };

		// 30 degrees, under the limit of 45: it walks up and stands on it.
		{
			TestWorld scene;
			AddFloor(scene.level);
			AddRamp(scene.level, "Slope", c_start, 30.0f * c_radians, 8.0f);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			const Physics::ControllerCollisions walked = Walk(scene, character, c_walk, 2.0f);
			const Vector3& position = character->transform.position;
			Check(walked.below && !walked.sides, "a controller on a slope under the limit stands on it");
			CheckNear("how far a controller walked up a slope under the limit", position.x, 3.0, 1e-4);
			// The center of its bottom sphere, 0.5 below its position, is its radius and the skin away from the slope.
			const float sine = std::sin(30.0f * c_radians);
			const float cosine = std::cos(30.0f * c_radians);
			const double sphereHeight = (0.4 + c_defaultSkin + sine * (position.x - c_start)) / cosine;
			CheckNear("the height of a controller on a slope under the limit", position.y - 0.5, sphereHeight, 2.0 * c_skinTolerance);
		}
		// 60 degrees: it stops at its foot and stays on the floor.
		{
			TestWorld scene;
			AddFloor(scene.level);
			AddRamp(scene.level, "Steep", c_start, 60.0f * c_radians, 8.0f);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			const Physics::ControllerCollisions walked = Walk(scene, character, c_walk, 2.0f);
			Check(walked.below, "a controller at the foot of a slope over the limit stands on the floor");
			// Where its bottom sphere is its radius and the skin away from the slope: 0.44 sin(60) / sin(60) - 0.44 cos(60) / sin(60).
			const double foot = c_start - 0.44 * (1.0 - std::cos(60.0f * c_radians)) / std::sin(60.0f * c_radians);
			CheckBelow("how far a controller walked into a slope over the limit", character->transform.position.x, foot + 0.01);
			CheckNear("the bottom of a controller at the foot of a slope over the limit", ControllerBottom(character), c_defaultSkin, 0.005);
		}
		// Dropped onto the steep slope, it slides down to the floor instead of standing on it.
		{
			TestWorld scene;
			AddFloor(scene.level);
			AddRamp(scene.level, "Steep", c_start, 60.0f * c_radians, 8.0f);
			GameObject* const character = AddController(scene.level, "Character", { c_start + 1.0f, 4.0f, 0.0f });
			const Physics::ControllerCollisions slid = Walk(scene, character, {}, 3.0f);
			Check(slid.below, "a controller that slid down a slope over the limit stands on the floor");
			CheckBelow("where a controller that slid down a slope over the limit stands", character->transform.position.x, c_start);
			CheckNear("the bottom of a controller that slid down a slope over the limit", ControllerBottom(character), c_defaultSkin, 0.005);
		}
	}

	void TestControllerSteps()
	{
		constexpr Vector3 c_walk = { 1.5f, 0.0f, 0.0f };
		TestWorld scene;
		AddFloor(scene.level);
		// From x = 2 to 4: a step lower than the step offset of 0.3 at z = 0, and a ledge higher than it at z = 5.
		AddBox(scene.level, "Step", { 3.0f, 0.125f, 0.0f }, { 2.0f, 0.25f, 2.0f }, false);
		AddBox(scene.level, "Ledge", { 3.0f, 0.3f, 5.0f }, { 2.0f, 0.6f, 2.0f }, false);
		GameObject* const climber = AddController(scene.level, "Climber", { 0.0f, c_standingHeight, 0.0f });
		GameObject* const blocked = AddController(scene.level, "Blocked", { 0.0f, c_standingHeight, 5.0f });

		const Physics::ControllerCollisions climbed = Walk(scene, climber, c_walk, 2.0f);
		Check(climbed.below, "a controller that climbed a step stands on it");
		CheckNear("how far a controller walked over a step", climber->transform.position.x, 3.0, 1e-4);
		CheckNear("the bottom of a controller on a step", ControllerBottom(climber), 0.25 + c_defaultSkin, c_skinTolerance);

		const Physics::ControllerCollisions stopped = Walk(scene, blocked, c_walk, 2.0f);
		Check(stopped.below && stopped.sides, "a controller at a ledge higher than its step offset stands on the floor against it");
		CheckBelow("how far a controller walked into a ledge", blocked->transform.position.x, 2.0f - 0.4f);
		CheckNear("the bottom of a controller at a ledge", ControllerBottom(blocked), c_defaultSkin, c_skinTolerance);

		// Off the far end of the step, it falls back to the floor.
		Walk(scene, climber, c_walk, 1.5f);
		CheckAbove("how far a controller walked off a step", climber->transform.position.x, 4.0f + 0.4f);
		Check(ControllerOf(climber).IsGrounded(), "a controller that fell off a step stands on the floor");
		CheckNear("the bottom of a controller that fell off a step", ControllerBottom(climber), c_defaultSkin, c_skinTolerance);
	}

	void TestControllerRidesPlatforms()
	{
		constexpr Vector3 c_platformVelocity = { 1.0f, 0.5f, -0.5f };	// Meters per second.
		constexpr float c_turnSpeed = 1.0f;	// Radians per second.
		constexpr Vector3 c_up = { 0.0f, 1.0f, 0.0f };
		constexpr Vector3 c_forward = { 1.0f, 0.0f, 0.0f };
		TestWorld scene;
		GameObject* const platform = AddBox(scene.level, "Platform", { 0.0f, 1.0f, 0.0f }, { 3.0f, 0.2f, 3.0f }, true);
		RigidbodyOf(platform).kinematic = true;
		GameObject* const character = AddController(scene.level, "Rider", { 0.5f, 1.1f + c_standingHeight + 0.1f, 0.0f });
		Walk(scene, character, {}, 0.5f);
		Check(ControllerOf(character).IsGrounded(), "a controller stands on a kinematic platform");
		const Vector3 offset = character->transform.position - platform->transform.position;

		Walk(scene, character, {}, 1.0f, [&] { platform->transform.position = platform->transform.position + c_platformVelocity * c_step; });
		Check(ControllerOf(character).IsGrounded(), "a controller on a moving platform stays on it");
		CheckNear("where a controller rides a moving platform", character->transform.position - platform->transform.position, offset,
			c_skinTolerance);

		Walk(scene, character, {}, 1.0f, [&]
			{
				platform->transform.rotation = Math::Normalize(platform->transform.rotation * Math::QuaternionFromAxisAngle(c_up, c_turnSpeed * c_step));
			});
		const Quaternion& turn = platform->transform.rotation;
		CheckNear("where a controller rides a turning platform", character->transform.position,
			platform->transform.position + Math::Rotate(offset, turn), 1e-3);
		CheckNear("where a controller on a turning platform faces", Math::Rotate(c_forward, character->transform.rotation),
			Math::Rotate(c_forward, turn), 1e-3);

		// After a jump, or after code put it elsewhere, it does not follow the platform any more.
		const auto movePlatform = [&]
			{
				platform->transform.position = platform->transform.position + c_platformVelocity * c_step;
				scene.world.Update(c_step);
			};
		ControllerOf(character).Move({ 0.0f, 0.5f, 0.0f });
		const Vector3 jumped = character->transform.position;
		movePlatform();
		ControllerOf(character).Move({ 0.0f, 0.0f, 0.0f });
		CheckNear("where a controller that jumped off a platform is", character->transform.position, jumped, 0.0);
		character->transform.position = platform->transform.position + offset;
		Walk(scene, character, {}, 0.5f);
		Check(ControllerOf(character).IsGrounded(), "a controller put back on a platform stands on it");
		character->transform.position = { 10.0f, 5.0f, 0.0f };
		movePlatform();
		ControllerOf(character).Move({ 0.0f, 0.0f, 0.0f });
		CheckNear("where a controller that code took off a platform is", character->transform.position, { 10.0f, 5.0f, 0.0f }, 0.0);
	}

	void TestControllerPushes()
	{
		constexpr Vector3 c_walk = { 1.5f, 0.0f, 0.0f };
		constexpr Vector3 c_boxSize = { 0.5f, 0.5f, 0.5f };
		constexpr float c_boxStart = 1.5f;

		// It pushes the box ahead without being pushed back.
		{
			TestWorld scene;
			AddFloor(scene.level);
			GameObject* const box = AddBox(scene.level, "Box", { c_boxStart, 0.25f, 0.0f }, c_boxSize, true);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			EventLog* const log = Listen(character);
			float lastX = 0.0f;
			bool pushedBack = false;
			Walk(scene, character, c_walk, 2.0f, [&]
				{
					pushedBack = pushedBack || character->transform.position.x < lastX;
					lastX = character->transform.position.x;
				});
			CheckAbove("how far a controller pushed a box", box->transform.position.x, c_boxStart + 1.0f);
			Check(!pushedBack, "a box does not push the controller that pushes it back");
			CheckBelow("where a controller that pushes a box is", character->transform.position.x, box->transform.position.x - 0.25f - 0.4f + 0.01f);
			const std::vector<Physics::ControllerColliderHit> boxHits = HitsWith(*log, box);
			Check(!boxHits.empty() && boxHits.front().normal.x < -0.99f && boxHits.front().moveDirection.x == 1.0f,
				"a controller hears that it touches the box it pushes");
		}
		// Without a push speed the box stays where it is.
		{
			TestWorld scene;
			AddFloor(scene.level);
			GameObject* const box = AddBox(scene.level, "Box", { c_boxStart, 0.25f, 0.0f }, c_boxSize, true);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			ControllerOf(character).pushSpeed = 0.0f;
			Walk(scene, character, c_walk, 2.0f);
			CheckNear("x of a box that a controller without a push speed walked into", box->transform.position.x, c_boxStart, 1e-3);
			CheckNear("x of a controller without a push speed against a box", character->transform.position.x,
				c_boxStart - 0.25 - 0.4 - c_defaultSkin, 1e-3);
		}
	}

	void TestControllerInSimulation()
	{
		g_events.clear();
		const auto heard = [](const std::string& event) { return std::ranges::find(g_events, event) != g_events.end(); };

		// A falling box lands on its head and stays there.
		{
			TestWorld scene;
			AddFloor(scene.level);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 3.0f, 0.0f }, { 1.0f, 0.2f, 1.0f }, true);
			Listen(character);
			Listen(box);
			Walk(scene, character, {}, 1.5f);
			CheckNear("the bottom of a box on the head of a controller", box->transform.position.y - 0.1f, character->transform.position.y + 0.9f,
				c_restingOverlap);
			CheckNear("the height of a controller with a box on its head", character->transform.position.y, c_standingHeight, c_skinTolerance);
			Check(heard("Box CollisionEnter Character") && heard("Character CollisionEnter Box"), "a box that lands on a controller collides with it");
			g_events.clear();
		}
		// It sets off triggers, and rays hit it.
		{
			TestWorld scene;
			AddFloor(scene.level);
			GameObject* const sensor = AddBox(scene.level, "Sensor", { 2.0f, 1.0f, 0.0f }, { 1.0f, 2.0f, 2.0f }, false);
			ColliderOf(sensor)->trigger = true;
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			Listen(sensor);
			Listen(character);
			Walk(scene, character, { 1.5f, 0.0f, 0.0f }, 2.0f);
			scene.world.Update(c_step);
			std::erase_if(g_events, [](const std::string& event) { return event.find("ControllerHit") != std::string::npos; });
			CheckEvents({ "Sensor TriggerEnter Character", "Character TriggerEnter Sensor", "Sensor TriggerExit Character",
				"Character TriggerExit Sensor" }, "a controller that walks through a trigger enters and leaves it");

			const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
			const Vector3 position = character->transform.position;
			CheckHit(physics.Raycast({ -5.0f, position.y, 0.0f }, { 1.0f, 0.0f, 0.0f }, 100.0f, Physics::c_allLayers), character,
				{ position.x - 0.4f, position.y, 0.0f }, { -1.0f, 0.0f, 0.0f }, position.x - 0.4f + 5.0f, "a ray through a trigger onto a controller");
			CheckHit(physics.Raycast({ position.x, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 100.0f, Physics::c_allLayers), character,
				{ position.x, position.y + 0.9f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 5.0f - position.y - 0.9f, "a ray down onto a controller");
		}
		// Controllers stop each other and are not pushed by each other.
		{
			TestWorld scene;
			AddFloor(scene.level);
			GameObject* const standing = AddController(scene.level, "Standing", { 0.0f, c_standingHeight, 0.0f });
			GameObject* const walking = AddController(scene.level, "Walking", { -2.0f, c_standingHeight, 0.0f });
			EventLog* const log = Listen(walking);
			Walk(scene, walking, { 1.5f, 0.0f, 0.0f }, 2.0f);
			CheckNear("x of a controller that walked into another", walking->transform.position.x, -0.8 - c_defaultSkin, c_skinTolerance);
			CheckNear("x of a controller that another walked into", standing->transform.position.x, 0.0, 0.0);
			Check(!HitsWith(*log, standing).empty(), "a controller hears that it touches another");
			g_events.clear();
		}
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
		rigidbody->continuous = true;
		rigidbody->upright = true;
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
		sphereCollider->layer = Physics::c_layerCount - 1;
		CharacterController* const controller = level.CreateGameObject("Character")->AddComponent<CharacterController>();
		controller->radius = 0.3f;
		controller->height = 1.5f;
		controller->slopeLimit = 30.0f;
		controller->stepOffset = 0.2f;
		controller->skinWidth = 0.02f;
		controller->pushSpeed = 2.0f;
		controller->friction = 0.1f;
		controller->layer = 2;

		const Level& loaded = Scene::LevelFile::Load(world, Scene::LevelFile::Save(level));
		Check(loaded.GetGameObjects().size() == 3, "the loaded level has every game object");
		if (loaded.GetGameObjects().size() != 3)
		{
			return;
		}
		const CharacterController* const loadedController = loaded.GetGameObjects()[2]->GetComponent<CharacterController>();
		Check(loadedController != nullptr && loadedController->radius == 0.3f && loadedController->height == 1.5f &&
			loadedController->slopeLimit == 30.0f && loadedController->stepOffset == 0.2f && loadedController->skinWidth == 0.02f &&
			loadedController->pushSpeed == 2.0f && loadedController->friction == 0.1f && loadedController->layer == 2,
			"the settings of the CharacterController");
		const Rigidbody* const loadedRigidbody = loaded.GetGameObjects()[0]->GetComponent<Rigidbody>();
		const BoxCollider* const loadedBox = loaded.GetGameObjects()[0]->GetComponent<BoxCollider>();
		const SphereCollider* const loadedSphere = loaded.GetGameObjects()[1]->GetComponent<SphereCollider>();
		Check(loadedRigidbody != nullptr && loadedBox != nullptr && loadedSphere != nullptr, "the physics components are loaded");
		if (loadedRigidbody == nullptr || loadedBox == nullptr || loadedSphere == nullptr)
		{
			return;
		}
		Check(loadedRigidbody->mass == 2.5f && loadedRigidbody->kinematic && loadedRigidbody->continuous && loadedRigidbody->upright,
			"the settings of the Rigidbody");
		Check(SameBits(loadedRigidbody->linearVelocity, { 0.0f, 0.0f, 0.0f }), "the velocity is not saved");
		Check(SameBits(loadedBox->size, { 1.0f, 2.0f, 3.0f }) && loadedBox->friction == 0.25f && loadedBox->restitution == 0.75f,
			"the settings of the BoxCollider");
		Check(loadedSphere->radius == 1.5f && loadedSphere->friction == 0.0f && loadedSphere->restitution == 1.0f,
			"the settings of the SphereCollider");
		Check(!loadedBox->trigger && loadedSphere->trigger, "whether a collider is a trigger");
		Check(loadedBox->layer == 0 && loadedSphere->layer == Physics::c_layerCount - 1, "the layers of the colliders");
	}

	// ------------------------------------------------------------------------------------------------------------- Broad phases

	struct TestProxy
	{
		uint32_t id;
		int32_t proxy;
		Spatial::Bounds bounds;
	};

	// The ids of the proxies whose bounds meet, ascending, found by testing each.
	template <typename TMeets>
	std::vector<uint32_t> ProxiesThatMeet(const std::vector<TestProxy>& proxies, const TMeets& meets)
	{
		std::vector<uint32_t> ids;
		for (const TestProxy& proxy : proxies)
		{
			if (meets(proxy.bounds))
			{
				ids.push_back(proxy.id);
			}
		}
		std::ranges::sort(ids);
		return ids;
	}

	// Checks that the queries of the broad phase find the proxies that the bounds of each proxy, rays along the axes and a diagonal
	// through the middle of the proxies, and a box moving along that diagonal reach, ascending, and no others.
	void CheckQueries(Physics::BroadPhase& broadPhase, const std::vector<TestProxy>& proxies, const std::string& when,
		const std::source_location& location)
	{
		std::vector<uint32_t> found;
		bool overlapping = true;
		for (const TestProxy& query : proxies)
		{
			broadPhase.FindOverlapping(query.bounds, found);
			overlapping = overlapping && found == ProxiesThatMeet(proxies, [&](const Spatial::Bounds& bounds) { return Spatial::Overlap(query.bounds, bounds); });
		}
		Check(overlapping, when + ": the proxies that the bounds of each proxy overlap", location);

		constexpr float c_halfBox = 0.3f;
		constexpr float c_distance = 20.0f;
		const Vector3 diagonal = Math::Normalize(Vector3{ 1.0f, 0.4f, -0.7f });
		const Vector3 start = { -9.9f, -3.8f, 7.3f };
		const Spatial::Bounds point = { start, start };
		const Spatial::Bounds box = { start - Vector3{ c_halfBox, c_halfBox, c_halfBox }, start + Vector3{ c_halfBox, c_halfBox, c_halfBox } };
		const std::tuple<Spatial::Bounds, Vector3, float> paths[] = {
			{ point, diagonal, std::numeric_limits<float>::infinity() },
			{ point, diagonal, c_distance },
			{ box, diagonal, c_distance },
			{ box, diagonal * -1.0f, c_distance },
			{ { Vector3{ 0.0f, 0.1f, 0.2f }, Vector3{ 0.0f, 0.1f, 0.2f } }, { 1.0f, 0.0f, 0.0f }, std::numeric_limits<float>::infinity() },
			{ { Vector3{ 0.1f, -50.0f, 0.2f }, Vector3{ 0.1f, -50.0f, 0.2f } }, { 0.0f, 1.0f, 0.0f }, std::numeric_limits<float>::infinity() },
			{ { Vector3{ 0.1f, 0.2f, 0.0f }, Vector3{ 0.1f, 0.2f, 0.0f } }, { 0.0f, 0.0f, -1.0f }, c_distance },
		};
		bool reached = proxies.empty();
		for (const auto& [from, direction, distance] : paths)
		{
			broadPhase.FindAlong(from, direction, distance, found);
			const std::vector<uint32_t> expected = ProxiesThatMeet(proxies, [&](const Spatial::Bounds& bounds)
				{
					return Spatial::OverlapAlong(from, direction, distance, bounds);
				});
			Check(found == expected, std::format("{}: the {} proxies found along a path are the {} that it reaches", when, found.size(),
				expected.size()), location);
			reached = reached || !expected.empty();
		}
		Check(reached, when + ": some path reaches a proxy", location);
	}

	// Checks that the broad phase finds the pairs of the proxies whose bounds overlap or touch, each once, and no others, and that
	// its queries find what they reach (CheckQueries).
	void CheckPairs(Physics::BroadPhase& broadPhase, const std::vector<TestProxy>& proxies, const std::string& when,
		const std::source_location& location = std::source_location::current())
	{
		CheckQueries(broadPhase, proxies, when, location);
		std::vector<uint64_t> expected;
		for (size_t i = 0; i < proxies.size(); i++)
		{
			for (size_t j = i + 1; j < proxies.size(); j++)
			{
				if (Spatial::Overlap(proxies[i].bounds, proxies[j].bounds))
				{
					expected.push_back(Physics::PairKey(proxies[i].id, proxies[j].id));
				}
			}
		}
		std::ranges::sort(expected);

		std::vector<uint64_t> found;
		broadPhase.FindPairs(found);
		std::ranges::sort(found);
		Check(found == expected, std::format("{}: the {} pairs found are the {} whose bounds overlap", when, found.size(), expected.size()),
			location);
	}

	Spatial::Bounds Moved(const Spatial::Bounds& bounds, const Vector3& offset)
	{
		return { bounds.min + offset, bounds.max + offset };
	}

	void TestBroadPhases()
	{
		constexpr int c_count = 60;
		constexpr float c_spread = 10.0f;		// The edge of the cube that the proxies start in.
		constexpr float c_minSize = 0.2f;
		constexpr float c_maxSize = 1.5f;
		constexpr float c_nudge = 0.05f;		// Less than the room of a leaf of the tree.
		constexpr float c_jump = 2.0f;			// More than that room.
		constexpr float c_far = 100.0f;
		constexpr float c_lineSpacing = 0.5f;
		constexpr int c_manyMoves = 500;
		constexpr uint32_t c_firstNewId = 1000;

		for (const BroadPhaseName& broadPhaseName : c_broadPhases)
		{
			const std::string name = broadPhaseName.name;
			const std::unique_ptr<Physics::BroadPhase> broadPhase = Physics::CreateBroadPhase(broadPhaseName.kind);
			std::minstd_rand random(1);
			const auto uniform = [&](float low, float high)
			{
				return low + (high - low) * static_cast<float>(random() - std::minstd_rand::min()) /
					static_cast<float>(std::minstd_rand::max() - std::minstd_rand::min());
			};
			const auto randomBounds = [&](const Vector3& center)
			{
				const Vector3 half = Vector3{ uniform(c_minSize, c_maxSize), uniform(c_minSize, c_maxSize), uniform(c_minSize, c_maxSize) } * 0.5f;
				return Spatial::Bounds{ center - half, center + half };
			};
			const auto randomOffset = [&](float length)
			{
				return Vector3{ uniform(-length, length), uniform(-length, length), uniform(-length, length) };
			};

			std::vector<TestProxy> proxies;
			int32_t peak = 0;
			const auto add = [&](uint32_t id, const Spatial::Bounds& bounds)
			{
				proxies.push_back({ id, broadPhase->Add(id, bounds), bounds });
				peak = std::max(peak, static_cast<int32_t>(proxies.size()));
			};
			const auto move = [&](TestProxy& proxy, const Spatial::Bounds& bounds)
			{
				proxy.bounds = bounds;
				broadPhase->Move(proxy.proxy, bounds);
			};

			// Ids that are not indices.
			for (uint32_t i = 0; i < c_count; i++)
			{
				add(3 * i + 7, randomBounds(randomOffset(0.5f * c_spread)));
			}
			// Two boxes that only touch.
			add(1, { { 50.0f, 0.0f, 0.0f }, { 51.0f, 1.0f, 1.0f } });
			add(2, { { 51.0f, 0.0f, 0.0f }, { 52.0f, 1.0f, 1.0f } });
			CheckPairs(*broadPhase, proxies, name + " after adding");

			for (TestProxy& proxy : proxies)
			{
				move(proxy, Moved(proxy.bounds, randomOffset(c_nudge)));
			}
			CheckPairs(*broadPhase, proxies, name + " after small moves");
			CheckPairs(*broadPhase, proxies, name + " again without changes");

			// Between two calls, one is added and removed, and another takes its place where the first proxy overlaps.
			constexpr uint32_t c_briefId = 900;
			add(c_briefId, proxies.front().bounds);
			broadPhase->Remove(proxies.back().proxy);
			proxies.pop_back();
			add(c_briefId + 1, proxies.front().bounds);
			CheckPairs(*broadPhase, proxies, name + " after adding, removing and adding again between two calls");

			for (size_t i = 0; i < proxies.size(); i += 2)
			{
				move(proxies[i], Moved(proxies[i].bounds, randomOffset(c_jump)));
			}
			CheckPairs(*broadPhase, proxies, name + " after moves out of the room of the tree");

			constexpr size_t c_teleported = 5;
			for (size_t i = 0; i < proxies.size(); i += c_teleported)
			{
				move(proxies[i], Moved(proxies[i].bounds, { 0.0f, c_far, 0.0f }));
			}
			CheckPairs(*broadPhase, proxies, name + " after moving some far away");
			for (size_t i = 0; i < proxies.size(); i += c_teleported)
			{
				move(proxies[i], Moved(proxies[i].bounds, { 0.0f, -c_far, 0.0f }));
			}
			CheckPairs(*broadPhase, proxies, name + " after moving them back");

			// In lines along y and then x, so that sweep and prune changes its axis.
			for (const Vector3& direction : { Vector3{ 0.0f, 1.0f, 0.0f }, Vector3{ 1.0f, 0.0f, 0.0f } })
			{
				for (size_t i = 0; i < proxies.size(); i++)
				{
					move(proxies[i], randomBounds(direction * (c_lineSpacing * static_cast<float>(i))));
				}
				CheckPairs(*broadPhase, proxies, name + " after lining them up");
			}

			constexpr size_t c_removed = 3;
			for (size_t i = proxies.size(); i-- > 0;)
			{
				if (i % c_removed == 0)
				{
					broadPhase->Remove(proxies[i].proxy);
					proxies.erase(proxies.begin() + static_cast<std::ptrdiff_t>(i));
				}
			}
			CheckPairs(*broadPhase, proxies, name + " after removing some");
			const TestProxy readded = proxies.front();
			broadPhase->Remove(readded.proxy);
			proxies.erase(proxies.begin());
			add(readded.id, Moved(readded.bounds, randomOffset(c_nudge)));
			CheckPairs(*broadPhase, proxies, name + " after removing one and adding it again with its id");
			for (uint32_t id = c_firstNewId; peak > static_cast<int32_t>(proxies.size()); id++)
			{
				add(id, randomBounds(randomOffset(0.5f * c_spread)));
			}
			CheckPairs(*broadPhase, proxies, name + " after adding others in their place");

			for (int i = 0; i < c_manyMoves; i++)
			{
				TestProxy& proxy = proxies[random() % proxies.size()];
				move(proxy, Moved(proxy.bounds, randomOffset(c_jump)));
			}
			CheckPairs(*broadPhase, proxies, name + " after many moves");
			// The tree holds a leaf for each proxy and one fewer branches.
			Check(std::ranges::all_of(proxies, [&](const TestProxy& proxy) { return proxy.proxy >= 0 && proxy.proxy < 2 * peak; }),
				name + ": removed and moved proxies leave their memory to new ones");

			for (const TestProxy& proxy : proxies)
			{
				broadPhase->Remove(proxy.proxy);
			}
			proxies.clear();
			CheckPairs(*broadPhase, proxies, name + " after removing every proxy");
			add(c_firstNewId, { { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } });
			CheckPairs(*broadPhase, proxies, name + " with one proxy");
		}
	}

	// ------------------------------------------------------------------------------------------------------------- Random values

	float Uniform(std::minstd_rand& random, float low, float high)
	{
		return low + (high - low) * static_cast<float>(random() - std::minstd_rand::min()) /
			static_cast<float>(std::minstd_rand::max() - std::minstd_rand::min());
	}

	Vector3 UniformVector(std::minstd_rand& random, float length)
	{
		return { Uniform(random, -length, length), Uniform(random, -length, length), Uniform(random, -length, length) };
	}

	// Bodies that tumble, stack, roll and pass through triggers on layers that partly collide, while one is deactivated, one moved
	// far, one loses its collider, one moves to another layer and the table changes. Continuous bodies fly through them into a thin
	// wall, and a continuous stick turns fast among them. Returns the state and the events by frame.
	std::pair<std::vector<uint32_t>, std::vector<std::string>> RunChangingScene(Physics::BroadPhaseKind broadPhase)
	{
		constexpr int c_frames = 90;
		constexpr int c_bodies = 24;
		constexpr int c_columns = 6;
		constexpr int c_heights = 4;
		constexpr int c_layers = 4;
		constexpr int c_stacked = 4;
		constexpr float c_sweeperSpeed = 0.05f;	// Meters per frame.
		enum Frame { Deactivate = 15, Activate = 30, Teleport = 40, CollideAgain = 50, RemoveCollider = 55, ChangeLayer = 60,
			StopFloor = 70 };

		g_broadPhase = broadPhase;
		g_events.clear();
		TestWorld scene;
		Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		physics.SetLayersCollide(1, 2, false);
		physics.SetLayersCollide(3, 3, false);
		AddFloor(scene.level);
		std::vector<GameObject*> bodies;
		for (int i = 0; i < c_bodies; i++)
		{
			const float column = static_cast<float>(i % c_columns);
			const Vector3 position = { -4.0f + 1.3f * column + 0.1f * static_cast<float>(i % 3), 1.0f + 0.9f * static_cast<float>(i % c_heights),
				-2.0f + 1.2f * static_cast<float>(i / c_columns) };
			const std::string name = std::format("Body {}", i);
			GameObject* const body = i % 2 == 0 ? AddBox(scene.level, name.c_str(), position, { 0.8f, 0.6f, 0.7f }, true,
				Math::QuaternionFromAxisAngle({ 1.0f, static_cast<float>(i), 0.5f }, 0.3f * static_cast<float>(i))) :
				AddBall(scene.level, name.c_str(), position, 0.35f);
			ColliderOf(body)->layer = i % c_layers;
			RigidbodyOf(body).linearVelocity = { 0.5f * column - 1.0f, 0.0f, 0.3f };
			bodies.push_back(body);
		}
		for (int i = 0; i < c_stacked; i++)
		{
			AddBox(scene.level, std::format("Stacked {}", i).c_str(), { 6.0f, 0.5f + static_cast<float>(i), 0.0f }, c_unitSize, true);
		}
		ColliderOf(AddBox(scene.level, "Sensor", { 0.0f, 0.5f, 0.0f }, { 4.0f, 1.0f, 4.0f }, false))->trigger = true;
		GameObject* const sweeper = AddBox(scene.level, "Sweeper", { -6.0f, 0.5f, 0.0f }, { 0.5f, 1.0f, 6.0f }, true);
		RigidbodyOf(sweeper).kinematic = true;
		ColliderOf(sweeper)->trigger = true;
		ColliderOf(sweeper)->layer = 3;
		AddBox(scene.level, "Thin wall", { 9.0f, 2.0f, 0.0f }, { c_thinWall, 4.0f, 6.0f }, false);
		const auto addContinuous = [&](GameObject* body, const Vector3& velocity, int32_t layer)
		{
			RigidbodyOf(body).linearVelocity = velocity;
			RigidbodyOf(body).continuous = true;
			ColliderOf(body)->layer = layer;
		};
		addContinuous(AddBall(scene.level, "Bullet", { -8.0f, 1.0f, -0.5f }, 0.1f), { 150.0f, 1.0f, 0.2f }, 1);
		addContinuous(AddBox(scene.level, "Brick", { -8.0f, 0.4f, 1.0f }, { 0.2f, 0.2f, 0.2f }, true), { 120.0f, 2.0f, -0.4f }, 0);
		addContinuous(AddBall(scene.level, "High bullet", { -8.0f, 3.0f, 0.0f }, 0.1f), { 200.0f, 0.0f, 0.0f }, 2);
		GameObject* const stick = AddBox(scene.level, "Stick", { 2.0f, 4.5f, 1.0f }, { 3.0f, 0.1f, 0.1f }, true);
		addContinuous(stick, { 0.0f, 0.0f, 0.0f }, 0);
		RigidbodyOf(stick).angularVelocity = { 0.5f, 30.0f, 0.0f };
		// A character beside the bodies that walks through the sweeper and pushes a box.
		GameObject* const character = AddController(scene.level, "Character", { -5.6f, c_standingHeight, 3.0f });
		AddBox(scene.level, "Pushed", { -4.0f, 0.25f, 3.0f }, { 0.5f, 0.5f, 0.5f }, true);
		constexpr Vector3 c_characterVelocity = { 1.5f, 0.0f, 0.0f };
		for (const std::unique_ptr<GameObject>& gameObject : scene.level.GetGameObjects())
		{
			Listen(gameObject.get());
		}

		std::vector<std::string> log;
		for (int frame = 0; frame < c_frames; frame++)
		{
			switch (frame)
			{
			case Deactivate:
				bodies[3]->active = false;
				break;
			case Activate:
				bodies[3]->active = true;
				break;
			case Teleport:
				bodies[5]->transform.position = { 0.0f, 8.0f, 0.0f };
				break;
			case CollideAgain:
				physics.SetLayersCollide(1, 2, true);
				break;
			case RemoveCollider:
				ColliderOf(bodies[7])->Destroy();
				break;
			case ChangeLayer:
				ColliderOf(bodies[8])->layer = 3;
				break;
			case StopFloor:
				physics.SetLayersCollide(0, 2, false);
				break;
			default:
				break;
			}
			sweeper->transform.position.x = -6.0f + c_sweeperSpeed * static_cast<float>(frame);
			scene.world.Update(c_step);
			ControllerOf(character).Move(Vector3{ c_characterVelocity.x, -c_groundedFallSpeed, c_characterVelocity.z } * c_step);
			for (const std::string& event : g_events)
			{
				log.push_back(std::format("{} {}", frame, event));
			}
			g_events.clear();
		}
		return { State(scene.level), log };
	}

	void TestSameResultsWithEachBroadPhase()
	{
		constexpr size_t c_minEvents = 50;
		const auto reference = RunChangingScene(c_broadPhases[0].kind);
		Check(reference.second.size() > c_minEvents, std::format("the changing scene makes many events, {} of them", reference.second.size()));
		for (const char* hit : { "Thin wall CollisionEnter Bullet", "Thin wall CollisionEnter High bullet" })
		{
			Check(std::ranges::any_of(reference.second, [&](const std::string& event) { return event.ends_with(hit); }),
				std::format("a continuous body of the changing scene hits the thin wall: {}", hit));
		}
		for (const char* event : { "Sweeper TriggerEnter Character", "Sweeper TriggerExit Character", "Character ControllerHit Pushed" })
		{
			Check(std::ranges::any_of(reference.second, [&](const std::string& logged) { return logged.ends_with(event); }),
				std::format("the character of the changing scene meets the sweeper and the box: {}", event));
		}
		Check(RunChangingScene(c_broadPhases[0].kind) == reference, "the changing scene gives the same positions, rotations and events again");
		for (size_t other = 1; other < std::size(c_broadPhases); other++)
		{
			const auto result = RunChangingScene(c_broadPhases[other].kind);
			Check(result.first == reference.first, std::format("{} gives the same positions and rotations to the bit as {}",
				c_broadPhases[other].name, c_broadPhases[0].name));
			Check(result.second == reference.second, std::format("{} gives the same events in the same frames and order as {}",
				c_broadPhases[other].name, c_broadPhases[0].name));
		}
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
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ColliderOf(AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true))->layer = Physics::c_layerCount;
			}); }, "on the layer 32 instead of 0 to 31", "a layer above the last throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ColliderOf(AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, false))->layer = -1;
			}); }, "on the layer -1 instead of 0 to 31", "a negative layer throws, also of a static collider");
		CheckThrows<std::invalid_argument>([]
			{
				TestWorld scene;
				GameObject* const box = AddBox(scene.level, "Box", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
				scene.world.Update(c_step);
				ColliderOf(box)->layer = Physics::c_layerCount;
				scene.world.GetModule<Physics::PhysicsModule>().Raycast({ -5.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 10.0f, 1u);
			}, "on the layer 32", "a ray throws for a collider on a layer that does not exist, also outside its mask");
		CheckThrows<std::invalid_argument>([]
			{
				TestWorld scene;
				scene.world.GetModule<Physics::PhysicsModule>().SetLayersCollide(-1, 0, false);
			}, "There is no layer -1. The layers are 0 to 31.", "a negative layer in the table throws");
		CheckThrows<std::invalid_argument>([]
			{
				TestWorld scene;
				scene.world.GetModule<Physics::PhysicsModule>().SetLayersCollide(0, Physics::c_layerCount, true);
			}, "There is no layer 32.", "a layer above the last in the table throws");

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

		// Character controllers.
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })->AddComponent<Rigidbody>();
			}); }, "has a CharacterController and a Rigidbody", "a Rigidbody on a game object with a controller throws");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				GameObject* const character = scene.level.CreateGameObject("Character");
				character->AddComponent<Rigidbody>();
				character->AddComponent<CharacterController>();
			}); }, "has a CharacterController and a Rigidbody", "a controller on a game object with a Rigidbody throws");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })->AddComponent<SphereCollider>();
			}); }, "second collider", "a controller and another collider on a game object throw");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })->transform.SetParent(&scene.level.CreateGameObject("Parent")->transform);
			}); }, "has a parent", "a controller on a game object with a parent throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).trigger = true;
			}); }, "a CharacterController that is a trigger", "a controller that is a trigger throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).radius = 0.0f;
			}); }, "radius 0 is not more than 0", "a controller without a radius throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).height = 0.5f;
			}); }, "height 0.5 is not finite and at least twice its radius 0.4", "a controller lower than its width throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).slopeLimit = 90.0f;
			}); }, "slope limit 90 is not more than 0 and less than 90 degrees", "a slope limit of 90 degrees throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).stepOffset = 2.0f;
			}); }, "step offset 2 is not from 0 to its height 1.8", "a step offset above the height throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).skinWidth = 0.0f;
			}); }, "skin width 0 is not more than 0", "a controller without a skin throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).pushSpeed = -1.0f;
			}); }, "push speed -1 is not 0 or more", "a negative push speed throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).height = std::numeric_limits<float>::infinity();
			}); }, "height inf", "a controller of infinite height throws");

		CheckThrows<std::logic_error>([]
			{
				TestWorld scene;
				ControllerOf(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f })).Move({ 0.0f, -1.0f, 0.0f });
			}, "The CharacterController of the game object \"Character\" moves before Start", "a move before Start throws");
		CheckThrows<std::invalid_argument>([]
			{
				TestWorld scene;
				GameObject* const character = AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f });
				scene.world.Update(c_step);
				ControllerOf(character).Move({ std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f });
			}, "moves by (nan, 0, 0), which is not finite", "a move by NaN throws");
		CheckThrows<std::logic_error>([]
			{
				TestWorld scene;
				GameObject* const character = AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f });
				scene.world.Update(c_step);
				character->transform.SetParent(&scene.level.CreateGameObject("Parent")->transform);
				ControllerOf(character).Move({ 0.0f, -1.0f, 0.0f });
			}, "has a parent", "a move of a controller that got a parent throws");
		CheckThrows<std::invalid_argument>([]
			{
				TestWorld scene;
				GameObject* const character = AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f });
				scene.world.Update(c_step);
				ControllerOf(character).slopeLimit = 0.0f;
				ControllerOf(character).Move({ 0.0f, -1.0f, 0.0f });
			}, "slope limit 0", "a move of a controller whose property changed to one that it cannot use throws");
	}

	// ------------------------------------------------------------------------------------------------------------- Meshes

	using Physics::MeshCollider;
	using Corners = std::array<uint32_t, 3>;

	constexpr std::array<Vector3, 3> c_unitAxes = { Vector3{ 1.0f, 0.0f, 0.0f }, Vector3{ 0.0f, 1.0f, 0.0f }, Vector3{ 0.0f, 0.0f, 1.0f } };
	constexpr Vector3 c_upward = { 0.0f, 1.0f, 0.0f };
	constexpr Vector3 c_downward = { 0.0f, -1.0f, 0.0f };

	// The triangles of a test mesh, each counterclockwise seen from its front: Cross(b - a, c - a) points out of its front.
	struct TestMesh
	{
		std::vector<Vector3> positions;
		std::vector<Corners> triangles;
	};

	Vector3 FrontNormal(const TestMesh& mesh, const Corners& triangle)
	{
		const Vector3& a = mesh.positions[triangle[0]];
		return Math::Normalize(Math::Cross(mesh.positions[triangle[1]] - a, mesh.positions[triangle[2]] - a));
	}

	// The mesh as the mesh converter writes it: each triangle with three vertices of its own, whose normal is that of its front, and
	// its corners clockwise seen from its front, in meshlets of at most c_maxMeshletVertices vertices.
	Meshes::MeshData ToMeshData(const TestMesh& mesh)
	{
		constexpr uint32_t c_trianglesPerMeshlet = Meshes::c_maxMeshletVertices / Meshes::c_cornersPerTriangle;
		static_assert(c_trianglesPerMeshlet <= Meshes::c_maxMeshletTriangles);
		Meshes::MeshData data;
		for (size_t first = 0; first < mesh.triangles.size(); first += c_trianglesPerMeshlet)
		{
			const uint32_t count = static_cast<uint32_t>(std::min<size_t>(c_trianglesPerMeshlet, mesh.triangles.size() - first));
			data.meshlets.push_back({ static_cast<uint32_t>(data.meshletVertices.size()), count * Meshes::c_cornersPerTriangle,
				static_cast<uint32_t>(data.triangles.size()), count });
			for (uint32_t i = 0; i < count; i++)
			{
				const Corners& triangle = mesh.triangles[first + i];
				const Vector3 normal = FrontNormal(mesh, triangle);
				for (const uint32_t corner : { triangle[0], triangle[2], triangle[1] })
				{
					data.meshletVertices.push_back(static_cast<uint32_t>(data.vertices.size()));
					data.vertices.push_back({ mesh.positions[corner], { 0.0f, 0.0f }, normal, { 1.0f, 0.0f, 0.0f, 1.0f } });
				}
				const uint32_t local = i * Meshes::c_cornersPerTriangle;
				data.triangles.push_back(Meshes::PackTriangle(local, local + 1, local + 2));
			}
			data.meshletBounds.push_back(Meshes::EncloseMeshlet(data, data.meshlets.back()));
		}
		data.submeshes.push_back({ .firstMeshlet = 0, .meshletCount = static_cast<uint32_t>(data.meshlets.size()),
			.baseColor = { 1.0f, 1.0f, 1.0f, 1.0f }, .metallic = 0.0f, .roughness = 1.0f, .normalScale = 1.0f, .occlusionStrength = 1.0f,
			.emissive = { 0.0f, 0.0f, 0.0f } });
		return data;
	}

	void WriteAsset(const std::string& assetPath, std::span<const std::byte> bytes)
	{
		const std::filesystem::path path = g_assetRoot / std::filesystem::path(assetPath);
		std::filesystem::create_directories(path.parent_path());
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test mesh file.");
		}
	}

	// Writes the mesh under the asset root and returns its asset path.
	std::string WriteMesh(const std::string& name, const TestMesh& mesh)
	{
		const std::string path = "Meshes/" + name + ".mesh";
		WriteAsset(path, Meshes::SaveMesh(ToMeshData(mesh)));
		return path;
	}

	// Sets the asset root of the worlds made while it lives.
	struct AssetRootFor
	{
		explicit AssetRootFor(const std::filesystem::path& root) : previous(g_assetRoot)
		{
			g_assetRoot = root;
		}

		~AssetRootFor()
		{
			g_assetRoot = previous;
		}

		const std::filesystem::path previous;
	};

	// The assets that the build converts, beside the test program in x64\<configuration>.
	std::filesystem::path BuiltAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path() / "Assets";
	}

	// Two triangles of the corners, which go around the quad, facing the side that `front` points to.
	void AddQuad(TestMesh& mesh, const std::array<Vector3, 4>& corners, const Vector3& front)
	{
		const uint32_t first = static_cast<uint32_t>(mesh.positions.size());
		mesh.positions.insert(mesh.positions.end(), corners.begin(), corners.end());
		for (Corners triangle : { Corners{ first, first + 1, first + 2 }, Corners{ first, first + 2, first + 3 } })
		{
			if (Math::Dot(FrontNormal(mesh, triangle), front) < 0.0f)
			{
				std::swap(triangle[1], triangle[2]);
			}
			mesh.triangles.push_back(triangle);
		}
	}

	// Turns each triangle to face away from the point inside the convex mesh.
	void FaceOut(TestMesh& mesh, const Vector3& inside)
	{
		for (Corners& triangle : mesh.triangles)
		{
			if (Math::Dot(FrontNormal(mesh, triangle), mesh.positions[triangle[0]] - inside) < 0.0f)
			{
				std::swap(triangle[1], triangle[2]);
			}
		}
	}

	// A closed box of the half extents around the origin, its faces split into two triangles each.
	TestMesh BoxMesh(const Vector3& half)
	{
		constexpr float c_around[4][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f } };
		const std::array<float, 3> extents = { half.x, half.y, half.z };
		TestMesh mesh;
		for (int axis = 0; axis < 3; axis++)
		{
			for (const float side : { -1.0f, 1.0f })
			{
				std::array<Vector3, 4> corners;
				for (int i = 0; i < 4; i++)
				{
					std::array<float, 3> coordinates;
					coordinates[axis] = side * extents[axis];
					coordinates[(axis + 1) % 3] = c_around[i][0] * extents[(axis + 1) % 3];
					coordinates[(axis + 2) % 3] = c_around[i][1] * extents[(axis + 2) % 3];
					corners[i] = { coordinates[0], coordinates[1], coordinates[2] };
				}
				AddQuad(mesh, corners, c_unitAxes[axis] * side);
			}
		}
		return mesh;
	}

	// The tetrahedron of the origin and the three unit points on the axes.
	TestMesh TetrahedronMesh()
	{
		TestMesh mesh = { { { 0.0f, 0.0f, 0.0f }, c_unitAxes[0], c_unitAxes[1], c_unitAxes[2] }, { { 0, 1, 2 }, { 0, 1, 3 }, { 0, 2, 3 }, { 1, 2, 3 } } };
		FaceOut(mesh, { 0.25f, 0.25f, 0.25f });
		return mesh;
	}

	// The regular icosahedron whose vertices are at the radius from the origin.
	TestMesh Icosahedron(float radius)
	{
		constexpr float c_golden = std::numbers::phi_v<float>;
		const float scale = radius / std::sqrt(1.0f + c_golden * c_golden);
		TestMesh mesh;
		for (const float a : { -1.0f, 1.0f })
		{
			for (const float b : { -1.0f, 1.0f })
			{
				mesh.positions.push_back(Vector3{ 0.0f, a, b * c_golden } * scale);
				mesh.positions.push_back(Vector3{ a, b * c_golden, 0.0f } * scale);
				mesh.positions.push_back(Vector3{ b * c_golden, 0.0f, a } * scale);
			}
		}
		// Its faces are the triples of vertices an edge apart from each other.
		const float edge = 2.0f * scale;
		const auto adjacent = [&](uint32_t i, uint32_t j) { return std::abs(Math::Length(mesh.positions[i] - mesh.positions[j]) - edge) < 1e-3f * edge; };
		const uint32_t count = static_cast<uint32_t>(mesh.positions.size());
		for (uint32_t i = 0; i < count; i++)
		{
			for (uint32_t j = i + 1; j < count; j++)
			{
				for (uint32_t k = j + 1; k < count; k++)
				{
					if (adjacent(i, j) && adjacent(j, k) && adjacent(i, k))
					{
						mesh.triangles.push_back({ i, j, k });
					}
				}
			}
		}
		FaceOut(mesh, { 0.0f, 0.0f, 0.0f });
		return mesh;
	}

	// Points spread evenly over the sphere of the radius around the origin (a Fibonacci lattice).
	std::vector<Vector3> SpherePoints(int count, float radius)
	{
		const float goldenAngle = std::numbers::pi_v<float> * (3.0f - std::sqrt(5.0f));
		std::vector<Vector3> points;
		for (int i = 0; i < count; i++)
		{
			const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
			const float ring = std::sqrt(1.0f - y * y);
			const float angle = goldenAngle * static_cast<float>(i);
			points.push_back(Vector3{ ring * std::cos(angle), y, ring * std::sin(angle) } * radius);
		}
		return points;
	}

	// A height field over x and z, with the cells along each split into two triangles that face up.
	TestMesh GridMesh(float minX, float maxX, float minZ, float maxZ, int cells, const std::function<float(float, float)>& height)
	{
		TestMesh mesh;
		const auto vertex = [&](int i, int j) { return static_cast<uint32_t>(i * (cells + 1) + j); };
		for (int i = 0; i <= cells; i++)
		{
			for (int j = 0; j <= cells; j++)
			{
				const float x = minX + (maxX - minX) * static_cast<float>(i) / static_cast<float>(cells);
				const float z = minZ + (maxZ - minZ) * static_cast<float>(j) / static_cast<float>(cells);
				mesh.positions.push_back({ x, height(x, z), z });
			}
		}
		for (int i = 0; i < cells; i++)
		{
			for (int j = 0; j < cells; j++)
			{
				mesh.triangles.push_back({ vertex(i, j), vertex(i, j + 1), vertex(i + 1, j) });
				mesh.triangles.push_back({ vertex(i + 1, j), vertex(i, j + 1), vertex(i + 1, j + 1) });
			}
		}
		return mesh;
	}

	float Flat(float, float)
	{
		return 0.0f;
	}

	// A square of the half width in the plane x = `x`, facing -x.
	TestMesh WallMesh(float x, float halfWidth)
	{
		TestMesh mesh;
		AddQuad(mesh, { Vector3{ x, -halfWidth, -halfWidth }, Vector3{ x, halfWidth, -halfWidth }, Vector3{ x, halfWidth, halfWidth },
			Vector3{ x, -halfWidth, halfWidth } }, { -1.0f, 0.0f, 0.0f });
		return mesh;
	}

	GameObject* AddMesh(Level& level, const char* name, const std::string& mesh, bool convex, const Vector3& position, bool dynamic,
		const Quaternion& rotation = c_noRotation)
	{
		GameObject* const gameObject = level.CreateGameObject(name);
		gameObject->transform.position = position;
		gameObject->transform.rotation = rotation;
		MeshCollider* const collider = gameObject->AddComponent<MeshCollider>();
		collider->mesh = mesh;
		collider->convex = convex;
		if (dynamic)
		{
			gameObject->AddComponent<Rigidbody>();
		}
		return gameObject;
	}

	MeshCollider& MeshOf(GameObject* gameObject)
	{
		return *gameObject->GetComponent<MeshCollider>();
	}

	// The lowest point of the vertices of the mesh where the game object has it.
	float LowestPoint(const GameObject* gameObject, const TestMesh& mesh)
	{
		const Scene::Transform& transform = gameObject->transform;
		float lowest = FLT_MAX;
		for (const Vector3& position : mesh.positions)
		{
			const Vector3 scaled = { position.x * transform.scale.x, position.y * transform.scale.y, position.z * transform.scale.z };
			lowest = std::min(lowest, (transform.position + Math::Rotate(scaled, transform.rotation)).y);
		}
		return lowest;
	}

	// Checks that every point is inside or on each face, that each face is flat and convex and turns counterclockwise seen from
	// outside, that the vertices are some of the points and that the faces, edges and vertices make a sphere (V - E + F = 2).
	void CheckHull(const Physics::ConvexHull& hull, std::span<const Vector3> points, const std::string& name)
	{
		constexpr float c_tolerance = 1e-4f;
		bool unit = true;
		bool inside = true;
		bool flat = true;
		bool convex = true;
		for (const Physics::ConvexHull::Face& face : hull.faces)
		{
			unit = unit && std::abs(Math::Length(face.normal) - 1.0f) < c_tolerance;
			for (const Vector3& point : points)
			{
				inside = inside && Math::Dot(face.normal, point) - face.offset <= c_tolerance;
			}
			for (uint32_t i = 0; i < face.vertexCount; i++)
			{
				const auto corner = [&](uint32_t k) { return hull.vertices[hull.faceVertices[face.firstVertex + (i + k) % face.vertexCount]]; };
				flat = flat && std::abs(Math::Dot(face.normal, corner(0)) - face.offset) <= c_tolerance;
				convex = convex && Math::Dot(Math::Cross(corner(1) - corner(0), corner(2) - corner(1)), face.normal) > 0.0f;
			}
		}
		const bool fromPoints = std::ranges::all_of(hull.vertices, [&](const Vector3& vertex)
			{
				return std::ranges::any_of(points, [&](const Vector3& point) { return SameBits(point, vertex); });
			});
		Check(unit, name + ": the normals of the faces have the length 1");
		Check(inside, name + ": every point is inside or on every face");
		Check(flat, name + ": the corners of each face are on its plane");
		Check(convex, name + ": each face is convex and counterclockwise seen from outside");
		Check(fromPoints, name + ": the vertices are some of the points");
		const int euler = static_cast<int>(hull.vertices.size()) - static_cast<int>(hull.edges.size()) + static_cast<int>(hull.faces.size());
		Check(euler == 2, std::format("{}: {} vertices - {} edges + {} faces is 2", name, hull.vertices.size(), hull.edges.size(),
			hull.faces.size()));
	}

	void TestQuickhull()
	{
		// A cube, each corner twice, with points inside.
		std::vector<Vector3> cube;
		for (int corner = 0; corner < 8; corner++)
		{
			const Vector3 point = { corner & 1 ? 1.0f : -1.0f, corner & 2 ? 1.0f : -1.0f, corner & 4 ? 1.0f : -1.0f };
			cube.push_back(point);
			cube.push_back(point);
		}
		cube.push_back({ 0.0f, 0.0f, 0.0f });
		cube.push_back({ 0.5f, -0.2f, 0.1f });
		const Physics::ConvexHull cubeHull = Physics::BuildConvexHull(cube);
		CheckHull(cubeHull, cube, "the hull of a cube");
		Check(cubeHull.vertices.size() == 8 && cubeHull.faces.size() == 6 && cubeHull.edges.size() == 12,
			std::format("the hull of a cube with each corner twice has 8 vertices ({}), 6 faces ({}) and 12 edges ({})", cubeHull.vertices.size(),
				cubeHull.faces.size(), cubeHull.edges.size()));
		CheckNear("the volume of the hull of a cube", cubeHull.volume, 8.0, 1e-5);
		CheckNear("the centroid of the hull of a cube", cubeHull.centroid, { 0.0f, 0.0f, 0.0f }, 1e-6);

		const TestMesh icosahedron = Icosahedron(1.0f);
		const Physics::ConvexHull icosahedronHull = Physics::BuildConvexHull(icosahedron.positions);
		CheckHull(icosahedronHull, icosahedron.positions, "the hull of an icosahedron");
		Check(icosahedronHull.vertices.size() == 12 && icosahedronHull.faces.size() == 20 && icosahedronHull.edges.size() == 30,
			"the hull of an icosahedron has 12 vertices, 20 faces and 30 edges");
		const double edge = 2.0 / std::sqrt(1.0 + std::numbers::phi * std::numbers::phi);
		CheckNear("the volume of the hull of an icosahedron", icosahedronHull.volume, 5.0 / 12.0 * (3.0 + std::sqrt(5.0)) * edge * edge * edge, 1e-5);

		std::mt19937 random(7);
		std::uniform_real_distribution<float> coordinate(-1.0f, 1.0f);
		std::vector<Vector3> cloud;
		for (int i = 0; i < 300; i++)
		{
			cloud.push_back({ coordinate(random), coordinate(random), coordinate(random) });
		}
		CheckHull(Physics::BuildConvexHull(cloud), cloud, "the hull of a random cloud");

		const auto throws = [](std::vector<Vector3> points, const char* part, const std::string& what)
		{
			CheckThrows<std::invalid_argument>([&] { Physics::BuildConvexHull(points); }, part, what);
		};
		throws({}, "0 different points, fewer than 4", "the hull of no points throws");
		throws({ { 1.0f, 2.0f, 3.0f } }, "1 different points, fewer than 4", "the hull of one point throws");
		throws(std::vector<Vector3>(10, { 1.0f, 2.0f, 3.0f }), "1 different points, fewer than 4", "the hull of one point ten times throws");
		throws({ { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } }, "3 different points, fewer than 4",
			"the hull of four points of which two are the same throws");
		throws({ { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 2.0f, 2.0f, 2.0f }, { 3.0f, 3.0f, 3.0f }, { -1.0f, -1.0f, -1.0f } }, "lie on one line",
			"the hull of points on a line throws");
		std::vector<Vector3> plane;
		for (int i = 0; i < 25; i++)
		{
			plane.push_back({ static_cast<float>(i % 5), static_cast<float>(i / 5), 2.0f });
		}
		throws(plane, "lie in one plane", "the hull of points in one plane throws");
		throws(SpherePoints(300, 1.0f), "has more than 255 vertices, more than the limit of 255 vertices and 255 faces. Make a simpler mesh for collision.",
			"the hull of 300 points on a sphere throws");
		throws(SpherePoints(200, 1.0f), "faces, more than the limit of 255 vertices and 255 faces. Make a simpler mesh for collision.",
			"the hull of 200 points on a sphere, which has more than 255 faces, throws");
		throws({ { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, std::numeric_limits<float>::infinity() } },
			"is not finite", "the hull of a point that is not finite throws");
	}

	// Checks that the mass frame is that of a box of the size around the origin, for the mass 1: each principal axis along an axis
	// of the box with the moment of inertia of the box around it.
	void CheckBoxMass(const Physics::MassFrame& frame, const Vector3& size, const std::string& name)
	{
		const std::array<float, 3> sizes = { size.x, size.y, size.z };
		CheckNear(name + ": the center of mass", frame.center, { 0.0f, 0.0f, 0.0f }, 1e-5);
		for (int i = 0; i < 3; i++)
		{
			const Vector3 axis = Math::Rotate(c_unitAxes[i], frame.rotation);
			const std::array<float, 3> components = { std::abs(axis.x), std::abs(axis.y), std::abs(axis.z) };
			const int along = static_cast<int>(std::ranges::max_element(components) - components.begin());
			CheckNear(std::format("{}: principal axis {} along an axis of the box", name, i), components[along], 1.0, 1e-5);
			const float a = sizes[(along + 1) % 3];
			const float b = sizes[(along + 2) % 3];
			CheckNear(std::format("{}: the moment of inertia around principal axis {}", name, i), frame.inertia[i], (a * a + b * b) / 12.0f, 1e-5);
		}
	}

	void TestHullMass()
	{
		const Physics::ConvexHull brick = Physics::BuildConvexHull(BoxMesh({ 1.0f, 0.5f, 0.25f }).positions);
		CheckBoxMass(Physics::ComputeMassFrame(brick, c_unitSize), { 2.0f, 1.0f, 0.5f }, "a box-shaped hull");
		const Physics::ConvexHull cube = Physics::BuildConvexHull(BoxMesh({ 0.5f, 0.5f, 0.5f }).positions);
		CheckBoxMass(Physics::ComputeMassFrame(cube, { 2.0f, 1.0f, 0.5f }), { 2.0f, 1.0f, 0.5f }, "a cube hull scaled to a box");
		CheckBoxMass(Physics::ComputeMassFrame(cube, { -2.0f, 1.0f, -0.5f }), { 2.0f, 1.0f, 0.5f }, "a cube hull scaled to a mirrored box");

		// The tetrahedron of the origin and the unit points has its center of mass at a quarter of each; around it, its moments of
		// inertia are 1/16 twice and 1/10 around (1, 1, 1).
		const Physics::ConvexHull tetrahedron = Physics::BuildConvexHull(TetrahedronMesh().positions);
		CheckNear("the volume of the tetrahedron hull", tetrahedron.volume, 1.0 / 6.0, 1e-6);
		for (const Vector3& scale : { Vector3{ 1.0f, 1.0f, 1.0f }, Vector3{ -1.0f, 1.0f, 1.0f }, Vector3{ 2.0f, 1.0f, 1.0f } })
		{
			const Physics::MassFrame frame = Physics::ComputeMassFrame(tetrahedron, scale);
			const std::string name = std::format("the tetrahedron hull scaled by ({}, {}, {})", scale.x, scale.y, scale.z);
			CheckNear(name + ": the center of mass", frame.center, scale * 0.25f, 1e-6);
			if (scale.x == 2.0f)
			{
				continue;
			}
			std::array<float, 3> moments = frame.inertia;
			std::ranges::sort(moments);
			CheckNear(name + ": the smallest moment", moments[0], 1.0 / 16.0, 1e-6);
			CheckNear(name + ": the middle moment", moments[1], 1.0 / 16.0, 1e-6);
			CheckNear(name + ": the largest moment", moments[2], 1.0 / 10.0, 1e-6);
			const int largest = static_cast<int>(std::ranges::max_element(frame.inertia) - frame.inertia.begin());
			const Vector3 axis = Math::Rotate(c_unitAxes[largest], frame.rotation);
			CheckNear(name + ": the axis of the largest moment along (1, 1, 1)", std::abs(Math::Dot(axis, scale * (1.0f / std::sqrt(3.0f)))), 1.0, 1e-5);
		}

		// A spinning box-shaped hull turns as a box of its size does.
		{
			TestWorld scene;
			SetNoGravity(scene);
			const std::string mesh = WriteMesh("Brick", BoxMesh({ 1.0f, 0.5f, 0.25f }));
			const Quaternion tilt = Math::QuaternionFromAxisAngle(Math::Normalize(Vector3{ 1.0f, 0.5f, 0.2f }), 0.7f);
			GameObject* const hull = AddMesh(scene.level, "Hull", mesh, true, { 0.0f, 0.0f, 0.0f }, true, tilt);
			GameObject* const box = AddBox(scene.level, "Box", { 10.0f, 0.0f, 0.0f }, { 2.0f, 1.0f, 0.5f }, true, tilt);
			const Vector3 spin = Math::Rotate({ 0.2f, 0.3f, 2.0f }, tilt);
			RigidbodyOf(hull).angularVelocity = spin;
			RigidbodyOf(box).angularVelocity = spin;
			scene.Run(1.0f);
			for (int axis = 0; axis < 3; axis++)
			{
				CheckNear(std::format("axis {} of a spinning box-shaped hull against a spinning box", axis),
					Math::Rotate(c_unitAxes[axis], hull->transform.rotation), Math::Rotate(c_unitAxes[axis], box->transform.rotation), 1e-3);
			}
			CheckNear("the angular velocity of a spinning box-shaped hull against a spinning box", RigidbodyOf(hull).angularVelocity,
				RigidbodyOf(box).angularVelocity, 1e-3);
			CheckNear("where a spinning box-shaped hull is", hull->transform.position, { 0.0f, 0.0f, 0.0f }, 1e-5);
		}

		// A tetrahedron turns around its center of mass, which moves at the linear velocity of the Rigidbody.
		{
			TestWorld scene;
			SetNoGravity(scene);
			const std::string mesh = WriteMesh("Tetrahedron", TetrahedronMesh());
			const Vector3 start = { 0.0f, 5.0f, 0.0f };
			const Vector3 centroid = { 0.25f, 0.25f, 0.25f };
			constexpr Vector3 c_velocity = { 1.0f, 0.0f, 0.0f };
			GameObject* const body = AddMesh(scene.level, "Tetrahedron", mesh, true, start, true);
			RigidbodyOf(body).linearVelocity = c_velocity;
			RigidbodyOf(body).angularVelocity = { 0.0f, 0.0f, 3.0f };
			scene.Run(1.0f);
			const Scene::Transform& transform = body->transform;
			CheckNear("the center of mass of a turning tetrahedron hull", transform.position + Math::Rotate(centroid, transform.rotation),
				start + centroid + c_velocity, 1e-4);
			CheckAbove("how far the origin of a turning tetrahedron hull left the path of its center of mass",
				Math::Length(transform.position - (start + c_velocity)), 0.1);
			CheckNear("the velocity of a turning tetrahedron hull", RigidbodyOf(body).linearVelocity, c_velocity, 1e-5);
		}

		// Dropped on a corner, a tetrahedron comes to rest on a face.
		{
			TestWorld scene;
			AddFloor(scene.level);
			const TestMesh tetrahedronMesh = TetrahedronMesh();
			const std::string mesh = WriteMesh("Tetrahedron", tetrahedronMesh);
			GameObject* const body = AddMesh(scene.level, "Tetrahedron", mesh, true, { 0.0f, 2.0f, 0.0f }, true,
				Math::QuaternionFromAxisAngle(Math::Normalize(Vector3{ 1.0f, 0.3f, -0.6f }), 2.0f));
			scene.Run(5.0f);
			CheckBelow("the speed of a tetrahedron hull after it settled", Math::Length(RigidbodyOf(body).linearVelocity), c_restSpeed);
			CheckBelow("the angular speed of a tetrahedron hull after it settled", Math::Length(RigidbodyOf(body).angularVelocity), c_restAngularSpeed);
			CheckAbove("the lowest point of a resting tetrahedron hull", LowestPoint(body, tetrahedronMesh), -c_restingOverlap);
			int down = 0;
			const float lowest = LowestPoint(body, tetrahedronMesh);
			for (const Vector3& position : tetrahedronMesh.positions)
			{
				down += (body->transform.position + Math::Rotate(position, body->transform.rotation)).y < lowest + c_restingOverlap ? 1 : 0;
			}
			Check(down == 3, std::format("a resting tetrahedron hull lies on a face: {} corners are at the bottom", down));
		}
	}

	void TestHullContacts()
	{
		const TestMesh cubeMesh = BoxMesh({ 0.5f, 0.5f, 0.5f });
		const std::string cube = WriteMesh("Cube", cubeMesh);
		const std::string slab = WriteMesh("Slab", BoxMesh({ 5.0f, 0.5f, 5.0f }));

		// A stack of hulls on a box floor, as TestStack.
		{
			constexpr float c_offsets[] = { 0.0f, 0.15f, 0.3f };
			TestWorld scene;
			AddFloor(scene.level);
			std::vector<GameObject*> hulls;
			for (size_t i = 0; i < std::size(c_offsets); i++)
			{
				hulls.push_back(AddMesh(scene.level, "Stacked", cube, true, { c_offsets[i], 0.5f + static_cast<float>(i), 0.0f }, true));
			}
			scene.Run(10.0f);
			for (size_t i = 0; i < hulls.size(); i++)
			{
				const Vector3 expected = { c_offsets[i], 0.5f + static_cast<float>(i), 0.0f };
				CheckBelow(std::format("how far hull {} of a stack moved in 10 s", i), Math::Length(hulls[i]->transform.position - expected), 0.05);
				CheckBelow(std::format("the angle hull {} of a stack turned in 10 s", i), Angle(hulls[i]->transform.rotation), 0.05);
			}
		}

		// Tipped hulls land on a box floor and on a hull slab and settle on a face; a box and a ball land on the slab.
		for (const bool onSlab : { false, true })
		{
			TestWorld scene;
			if (onSlab)
			{
				AddMesh(scene.level, "Slab", slab, true, { 0.0f, -0.5f, 0.0f }, false);
			}
			else
			{
				AddFloor(scene.level);
			}
			const std::string floor = onSlab ? "a hull slab" : "a box floor";
			GameObject* const hull = AddMesh(scene.level, "Hull", cube, true, { 0.0f, 2.0f, 0.0f }, true,
				Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 1.0f }, 0.6f));
			GameObject* const box = AddBox(scene.level, "Box", { 2.5f, 2.0f, 0.0f }, c_unitSize, true,
				Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 1.0f }, 0.5f));
			GameObject* const ball = AddBall(scene.level, "Ball", { -2.5f, 2.0f, 0.0f }, 0.5f);
			scene.Run(4.0f);
			for (GameObject* const body : { hull, box, ball })
			{
				const std::string name = std::format("{} on {}", body->name, floor);
				CheckBelow("the speed of a settled " + name, Math::Length(RigidbodyOf(body).linearVelocity), c_restSpeed);
				CheckBelow("the angular speed of a settled " + name, Math::Length(RigidbodyOf(body).angularVelocity), c_restAngularSpeed);
				CheckNear("the height of a resting " + name, body->transform.position.y, 0.5, c_restingOverlap);
			}
			CheckAbove("the lowest point of a resting hull on " + floor, LowestPoint(hull, cubeMesh), -c_restingOverlap);
			const Vector3 settled = hull->transform.position;
			scene.Run(1.0f);
			CheckBelow("how far a resting hull on " + floor + " moves in a second", Math::Length(hull->transform.position - settled), 1e-3);
		}
	}

	void TestTriangleMeshes()
	{
		// Edges: open around a grid, inner between its cells; a ridge is convex, a valley is inner; a box is closed.
		const TestMesh grid = GridMesh(-1.0f, 1.0f, -1.0f, 1.0f, 2, Flat);
		const Physics::TriangleMesh gridMesh = Physics::BuildTriangleMesh(grid.positions, grid.triangles);
		int open = 0;
		int inner = 0;
		for (const Physics::TriangleMesh::Triangle& triangle : gridMesh.triangles)
		{
			for (const Physics::EdgeKind kind : triangle.edges)
			{
				open += kind == Physics::EdgeKind::Open ? 1 : 0;
				inner += kind == Physics::EdgeKind::Inner ? 1 : 0;
			}
		}
		Check(gridMesh.triangles.size() == 8 && gridMesh.vertices.size() == 9 && open == 8 && inner == 16 && !gridMesh.closed,
			std::format("a grid of 2 x 2 cells has 8 triangles, 9 vertices, 8 open and 16 inner edges and is open: {}, {}, {}, {}",
				gridMesh.triangles.size(), gridMesh.vertices.size(), open, inner));
		for (const bool ridge : { true, false })
		{
			const TestMesh fold = GridMesh(-1.0f, 1.0f, -1.0f, 1.0f, 2, [&](float x, float) { return ridge ? -std::abs(x) : std::abs(x); });
			const Physics::TriangleMesh foldMesh = Physics::BuildTriangleMesh(fold.positions, fold.triangles);
			bool kinds = true;
			for (const Physics::TriangleMesh::Triangle& triangle : foldMesh.triangles)
			{
				for (int edge = 0; edge < 3; edge++)
				{
					const Vector3& a = foldMesh.vertices[triangle.vertices[edge]];
					const Vector3& b = foldMesh.vertices[triangle.vertices[(edge + 1) % 3]];
					if (a.x == 0.0f && b.x == 0.0f && triangle.edges[edge] != Physics::EdgeKind::Open)
					{
						kinds = kinds && triangle.edges[edge] == (ridge ? Physics::EdgeKind::Convex : Physics::EdgeKind::Inner);
					}
				}
			}
			Check(kinds, ridge ? "the fold of a ridge is a convex edge" : "the fold of a valley is an inner edge");
		}
		const TestMesh box = BoxMesh({ 0.5f, 1.0f, 2.0f });
		const Physics::TriangleMesh boxMesh = Physics::BuildTriangleMesh(box.positions, box.triangles);
		int convex = 0;
		for (const Physics::TriangleMesh::Triangle& triangle : boxMesh.triangles)
		{
			for (const Physics::EdgeKind kind : triangle.edges)
			{
				convex += kind == Physics::EdgeKind::Convex ? 1 : 0;
			}
		}
		Check(boxMesh.closed && boxMesh.vertices.size() == 8 && convex == 24, std::format("a box of triangles is closed, with 8 vertices and "
			"24 convex edges, 2 for each edge of the box: {}, {}", boxMesh.vertices.size(), convex));
		TestMesh openBox = box;
		openBox.triangles.pop_back();
		Check(!Physics::BuildTriangleMesh(openBox.positions, openBox.triangles).closed, "a box without one triangle is open");
		TestMesh flipped = box;
		std::swap(flipped.triangles[0][1], flipped.triangles[0][2]);
		Check(!Physics::BuildTriangleMesh(flipped.positions, flipped.triangles).closed, "a box with a triangle the wrong way round is open");
		CheckThrows<std::invalid_argument>([&] { Physics::BuildTriangleMesh(box.positions, std::vector<Corners>{ { 0, 1, 99 } }); },
			"The triangle 0 has the corner 99, outside the", "a triangle with a corner outside the positions throws");
		CheckThrows<std::invalid_argument>([&] { Physics::BuildTriangleMesh(box.positions, std::vector<Corners>{ { 0, 0, 1 } }); },
			"None of the 1 triangles has three corners at different positions", "a mesh with no triangle left throws");

		// The tree finds what checking every triangle finds.
		std::mt19937 random(11);
		std::uniform_real_distribution<float> unit(0.0f, 1.0f);
		std::vector<float> heights(17 * 17);
		for (float& height : heights)
		{
			height = unit(random);
		}
		const TestMesh terrain = GridMesh(-8.0f, 8.0f, -8.0f, 8.0f, 16, [&](float x, float z)
			{
				return heights[static_cast<size_t>(std::lround(x + 8.0f) * 17 + std::lround(z + 8.0f))];
			});
		const Physics::TriangleMesh mesh = Physics::BuildTriangleMesh(terrain.positions, terrain.triangles);
		std::vector<int> leaves(mesh.triangles.size(), 0);
		bool small = true;
		bool contained = true;
		for (const Physics::TriangleMesh::Node& node : mesh.nodes)
		{
			if (node.count == 0)
			{
				continue;
			}
			small = small && node.count <= Physics::c_maxLeafTriangles;
			for (uint32_t i = node.first; i < node.first + node.count; i++)
			{
				leaves[mesh.order[i]]++;
				const Spatial::Bounds grown = Spatial::Union(node.bounds, Physics::TriangleBounds(mesh, mesh.order[i]));
				contained = contained && SameBits(grown.min, node.bounds.min) && SameBits(grown.max, node.bounds.max);
			}
		}
		Check(std::ranges::all_of(leaves, [](int count) { return count == 1; }), "each triangle is in one leaf of the tree");
		Check(small, "each leaf of the tree has at most c_maxLeafTriangles triangles");
		Check(contained, "the bounds of each leaf hold its triangles");
		const Spatial::Bounds& root = mesh.nodes[0].bounds;
		Check(SameBits(root.min, { -8.0f, *std::ranges::min_element(heights), -8.0f }) &&
			SameBits(root.max, { 8.0f, *std::ranges::max_element(heights), 8.0f }), "the root of the tree holds the mesh");

		std::uniform_real_distribution<float> across(-9.0f, 9.0f);
		std::vector<uint32_t> found;
		bool sameBounds = true;
		for (int query = 0; query < 200; query++)
		{
			const Vector3 a = { across(random), unit(random) * 1.2f - 0.1f, across(random) };
			const Vector3 size = Vector3{ unit(random), unit(random), unit(random) } * 3.0f;
			const Spatial::Bounds bounds = { a, a + size };
			Physics::FindTriangles(mesh, bounds, found);
			std::vector<uint32_t> expected;
			for (uint32_t triangle = 0; triangle < mesh.triangles.size(); triangle++)
			{
				if (Spatial::Overlap(Physics::TriangleBounds(mesh, triangle), bounds))
				{
					expected.push_back(triangle);
				}
			}
			sameBounds = sameBounds && found == expected;
		}
		Check(sameBounds, "the tree finds the triangles whose bounds overlap 200 boxes, as checking each triangle does");

		Physics::Shape shape = {};
		shape.type = Physics::ShapeType::TriangleMesh;
		shape.axes = c_unitAxes;
		shape.triangleMesh = &mesh;
		shape.meshAxes = c_unitAxes;
		bool sameRays = true;
		bool superset = true;
		int hits = 0;
		for (int ray = 0; ray < 400; ray++)
		{
			const bool fromBelow = ray % 4 == 0;
			const Vector3 origin = { across(random), fromBelow ? -2.0f : 3.0f, across(random) };
			const Vector3 direction = Math::Normalize(Vector3{ unit(random) - 0.5f, fromBelow ? 1.0f : -1.0f, unit(random) - 0.5f });
			constexpr float c_length = 10.0f;
			Physics::FindTrianglesAlongRay(mesh, origin, direction, c_length, found);
			// Each triangle that the ray crosses, from either side, and the nearest that it meets from the front.
			float nearest = c_length;
			bool front = false;
			for (uint32_t triangle = 0; triangle < mesh.triangles.size(); triangle++)
			{
				const std::array<uint32_t, 3>& corners = mesh.triangles[triangle].vertices;
				const Vector3 a = mesh.vertices[corners[0]];
				const Vector3 edge1 = mesh.vertices[corners[1]] - a;
				const Vector3 edge2 = mesh.vertices[corners[2]] - a;
				const Vector3 normal = Math::Cross(edge1, edge2);
				const float speed = Math::Dot(direction, normal);
				if (speed == 0.0f)
				{
					continue;
				}
				const float distance = Math::Dot(a - origin, normal) / speed;
				const Vector3 point = origin + direction * distance - a;
				const float u = Math::Dot(Math::Cross(point, edge2), normal) / Math::Dot(normal, normal);
				const float v = Math::Dot(Math::Cross(edge1, point), normal) / Math::Dot(normal, normal);
				if (distance < 0.0f || distance > c_length || u < 0.0f || v < 0.0f || u + v > 1.0f)
				{
					continue;
				}
				superset = superset && std::ranges::binary_search(found, triangle);
				if (speed < 0.0f && distance < nearest)
				{
					nearest = distance;
					front = true;
				}
			}
			Physics::RayHit hit;
			const bool cast = Physics::CastRay(shape, origin, direction, c_length, hit);
			hits += cast ? 1 : 0;
			sameRays = sameRays && cast == front && (!cast || std::abs(hit.distance - nearest) < 1e-4f) && !(fromBelow && cast);
		}
		Check(superset, "the tree gives every triangle that 400 rays cross");
		Check(sameRays, "rays against the tree hit the nearest front face that checking each triangle finds, and rays from below none");
		CheckAbove("how many of 400 rays hit the terrain", hits, 200);
	}

	void TestOneSidedMeshes()
	{
		// The front of the triangles of a converted model is the side that its vertex normals point to: a ray from beside each
		// vertex along the normal hits it and one from behind it misses.
		const std::filesystem::path built = BuiltAssets();
		const std::string capsulePath = "Meshes/Capsule/Capsule.mesh";
		if (!std::filesystem::exists(built / capsulePath))
		{
			Check(false, std::format("the converted capsule is at {}", (built / capsulePath).string()));
		}
		else
		{
			constexpr float c_offset = 0.01f;
			const Meshes::MeshData data = Meshes::LoadMeshFile(built / capsulePath);
			const AssetRootFor root(built);
			TestWorld scene;
			AddMesh(scene.level, "Capsule", capsulePath, false, { 0.0f, 0.0f, 0.0f }, false);
			scene.world.Update(c_step);
			const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
			size_t fronts = 0;
			size_t backs = 0;
			for (const Meshes::MeshVertex& vertex : data.vertices)
			{
				const std::optional<Physics::RaycastHit> front = physics.Raycast(vertex.position + vertex.normal * c_offset, vertex.normal * -1.0f,
					2.0f * c_offset, Physics::c_allLayers);
				fronts += front && Math::Dot(front->normal, vertex.normal) > 0.5f ? 1 : 0;
				backs += physics.Raycast(vertex.position - vertex.normal * c_offset, vertex.normal, 2.0f * c_offset, Physics::c_allLayers) ? 1 : 0;
			}
			Check(fronts == data.vertices.size() && backs == 0, std::format("rays toward the {} vertices of the converted capsule from beside "
				"their normals hit {} times with the normal on their side, and from behind {} times", data.vertices.size(), fronts, backs));
		}

		// Through the back of a ground of triangles, shapes and rays pass; on its front they stop. Its mirror image faces the same way.
		const std::string ground = WriteMesh("OneSidedGround", GridMesh(-5.0f, 5.0f, -5.0f, 5.0f, 2, Flat));
		const std::string cube = WriteMesh("Cube", BoxMesh({ 0.25f, 0.25f, 0.25f }));
		for (const Vector3& scale : { Vector3{ 1.0f, 1.0f, 1.0f }, Vector3{ -1.0f, 1.0f, 1.0f }, Vector3{ 1.0f, 1.0f, -2.0f } })
		{
			const std::string name = std::format("a ground of triangles scaled by ({}, {}, {})", scale.x, scale.y, scale.z);
			TestWorld scene;
			GameObject* const floor = AddMesh(scene.level, "Ground", ground, false, { 0.0f, 0.0f, 0.0f }, false);
			floor->transform.scale = scale;
			GameObject* const resting = AddBall(scene.level, "Resting", { -3.0f, 1.0f, 0.0f }, 0.25f);
			std::vector<GameObject*> rising = { AddBall(scene.level, "Rising ball", { 0.0f, -1.0f, 0.0f }, 0.25f),
				AddBox(scene.level, "Rising box", { 1.0f, -1.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, true),
				AddMesh(scene.level, "Rising hull", cube, true, { 2.0f, -1.0f, 0.0f }, true) };
			for (GameObject* const body : rising)
			{
				RigidbodyOf(body).linearVelocity = { 0.0f, 10.0f, 0.0f };
			}
			// Their centers behind the ground, which they overlap.
			const std::vector<GameObject*> falling = { AddBall(scene.level, "Falling ball", { 0.0f, -0.1f, -2.0f }, 0.25f),
				AddBox(scene.level, "Falling box", { 1.0f, -0.2f, -2.0f }, { 0.5f, 0.5f, 0.5f }, true),
				AddMesh(scene.level, "Falling hull", cube, true, { 2.0f, -0.2f, -2.0f }, true) };
			scene.world.Update(c_step);
			const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
			CheckHit(physics.Raycast({ -2.0f, 5.0f, 1.5f }, c_downward, 10.0f, Physics::c_allLayers), floor, { -2.0f, 0.0f, 1.5f }, c_upward, 5.0f,
				"a ray down onto " + name);
			Check(!physics.Raycast({ -2.0f, -5.0f, 1.5f }, c_upward, 10.0f, Physics::c_allLayers), "a ray up into the back of " + name + " misses");
			Check(!physics.SweepSphere({ -2.0f, -5.0f, 1.5f }, 0.5f, c_upward, 10.0f, Physics::c_allLayers, nullptr),
				"a sphere swept up into the back of " + name + " misses");
			scene.Run(1.0f);
			for (GameObject* const body : rising)
			{
				CheckAbove(std::format("the height of the {} that rose through {}", body->name, name), body->transform.position.y, 1.0);
			}
			for (GameObject* const body : falling)
			{
				CheckBelow(std::format("the height of the {} that fell from behind {}", body->name, name), body->transform.position.y, -4.0);
			}
			CheckNear("the height of a ball resting on " + name, resting->transform.position.y, 0.25, c_restingOverlap);
		}
	}

	void TestConcaveGround()
	{
		const std::string ground = WriteMesh("Ground", GridMesh(-10.0f, 10.0f, -10.0f, 10.0f, 20, Flat));
		const TestMesh cubeMesh = BoxMesh({ 0.5f, 0.5f, 0.5f });
		const std::string cube = WriteMesh("Cube", cubeMesh);

		// Bodies land on a ground of many triangles and settle as on a box.
		{
			TestWorld scene;
			AddMesh(scene.level, "Ground", ground, false, { 0.0f, 0.0f, 0.0f }, false);
			GameObject* const box = AddBox(scene.level, "Box", { 0.3f, 2.0f, 0.2f }, c_unitSize, true,
				Math::QuaternionFromAxisAngle({ 1.0f, 0.0f, 1.0f }, 0.6f));
			GameObject* const hull = AddMesh(scene.level, "Hull", cube, true, { 3.3f, 2.0f, -2.6f }, true,
				Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 1.0f }, 0.8f));
			GameObject* const ball = AddBall(scene.level, "Ball", { -3.0f, 2.0f, 1.0f }, 0.5f);
			std::vector<GameObject*> stack;
			for (int i = 0; i < 3; i++)
			{
				const Vector3 position = { -5.0f + 0.15f * static_cast<float>(i), 0.5f + static_cast<float>(i), 5.0f };
				stack.push_back(AddBox(scene.level, "Stacked", position, c_unitSize, true));
			}
			scene.Run(4.0f);
			for (GameObject* const body : { box, hull, ball })
			{
				const std::string name = body->name + " on a ground of triangles";
				CheckBelow("the speed of a settled " + name, Math::Length(RigidbodyOf(body).linearVelocity), c_restSpeed);
				CheckBelow("the angular speed of a settled " + name, Math::Length(RigidbodyOf(body).angularVelocity), c_restAngularSpeed);
				CheckNear("the height of a resting " + name, body->transform.position.y, 0.5, c_restingOverlap);
			}
			scene.Run(6.0f);
			for (size_t i = 0; i < stack.size(); i++)
			{
				const Vector3 expected = { -5.0f + 0.15f * static_cast<float>(i), 0.5f + static_cast<float>(i), 5.0f };
				CheckBelow(std::format("how far box {} of a stack on a ground of triangles moved in 10 s", i),
					Math::Length(stack[i]->transform.position - expected), 0.05);
				CheckBelow(std::format("the angle box {} of a stack on a ground of triangles turned in 10 s", i), Angle(stack[i]->transform.rotation), 0.05);
			}
		}

		// Without friction, bodies slide across the edges between the triangles without bumps, as across a box floor, once they
		// settled in a quarter second.
		for (const bool triangles : { true, false })
		{
			const std::string floorName = triangles ? "a ground of triangles" : "a box floor";
			constexpr Vector3 c_velocity = { 4.0f, 0.0f, 1.5f };
			TestWorld scene;
			GameObject* const floor = triangles ? AddMesh(scene.level, "Ground", ground, false, { 0.0f, 0.0f, 0.0f }, false) : AddFloor(scene.level);
			ColliderOf(floor)->friction = 0.0f;
			const std::vector<GameObject*> sliders = { AddBox(scene.level, "Box", { -8.0f, 0.5f, -6.0f }, c_unitSize, true),
				AddMesh(scene.level, "Hull", cube, true, { -8.0f, 0.5f, -3.0f }, true), AddBall(scene.level, "Ball", { -8.0f, 0.5f, 0.0f }, 0.5f) };
			for (GameObject* const slider : sliders)
			{
				ColliderOf(slider)->friction = 0.0f;
				RigidbodyOf(slider).linearVelocity = c_velocity;
			}
			scene.Run(0.25f);
			float maxRise = 0.0f;
			float maxTurn = 0.0f;
			for (long frame = 0; frame < std::lround(3.0f / c_step); frame++)
			{
				scene.world.Update(c_step);
				for (GameObject* const slider : sliders)
				{
					maxRise = std::max(maxRise, std::abs(RigidbodyOf(slider).linearVelocity.y));
					maxTurn = std::max(maxTurn, Math::Length(RigidbodyOf(slider).angularVelocity));
				}
			}
			CheckBelow("the largest vertical speed of bodies sliding across " + floorName, maxRise, 0.05);
			CheckBelow("the largest angular speed of bodies sliding across " + floorName, maxTurn, 0.05);
			for (GameObject* const slider : sliders)
			{
				CheckNear(std::format("the velocity of the {} that slid across {}", slider->name, floorName), RigidbodyOf(slider).linearVelocity,
					c_velocity, 0.05);
			}
		}

		// On a slope of triangles, friction 1 holds a box and none lets it slide, as SlideDistance on a box.
		for (const float friction : { 1.0f, 0.0f })
		{
			constexpr float c_slopeAngle = std::numbers::pi_v<float> / 9.0f;
			const float slope = std::tan(c_slopeAngle);
			const std::string mesh = WriteMesh("Slope", GridMesh(-10.0f, 10.0f, -2.0f, 2.0f, 8, [&](float x, float) { return -x * slope; }));
			TestWorld scene;
			ColliderOf(AddMesh(scene.level, "Slope", mesh, false, { 0.0f, 0.0f, 0.0f }, false))->friction = friction;
			const Quaternion tilt = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -c_slopeAngle);
			GameObject* const box = AddBox(scene.level, "Box", Math::Rotate({ 0.0f, 0.501f, 0.0f }, tilt), c_unitSize, true, tilt);
			ColliderOf(box)->friction = friction;
			const Vector3 start = box->transform.position;
			scene.Run(1.0f);
			const float slid = Math::Length(box->transform.position - start);
			if (friction > 0.0f)
			{
				CheckBelow("how far a box slides on a slope of triangles of 20 degrees with friction 1", slid, 0.02);
			}
			else
			{
				CheckAbove("how far a box slides on a slope of triangles of 20 degrees without friction", slid, 1.5);
			}
		}
	}

	void TestConcaveRules()
	{
		const std::string plate = WriteMesh("Plate", GridMesh(-2.0f, 2.0f, -2.0f, 2.0f, 4, Flat));
		const std::string ground = WriteMesh("Ground", GridMesh(-10.0f, 10.0f, -10.0f, 10.0f, 4, Flat));

		// A kinematic plate of triangles carries a box: sideways by friction and up by its contact.
		{
			constexpr Vector3 c_sideways = { 1.0f, 0.0f, 0.0f };
			constexpr Vector3 c_rising = { 0.0f, 0.5f, 0.0f };
			TestWorld scene;
			GameObject* const platform = AddMesh(scene.level, "Platform", plate, false, { 0.0f, 1.0f, 0.0f }, true);
			RigidbodyOf(platform).kinematic = true;
			GameObject* const box = AddBox(scene.level, "Rider", { 0.0f, 1.6f, 0.0f }, c_unitSize, true);
			scene.Run(1.0f);
			CheckNear("the height of a box on a kinematic plate of triangles", box->transform.position.y, 1.5, c_restingOverlap);
			for (const Vector3& velocity : { c_sideways, c_rising })
			{
				for (long frame = 0; frame < std::lround(1.0f / c_step); frame++)
				{
					platform->transform.position = platform->transform.position + velocity * c_step;
					scene.world.Update(c_step);
				}
				const std::string name = velocity.y > 0.0f ? "rising" : "moving";
				CheckNear("the velocity of a box on a " + name + " kinematic plate of triangles", RigidbodyOf(box).linearVelocity, velocity, 0.05);
				CheckNear("the height of a box on a " + name + " kinematic plate of triangles", box->transform.position.y - platform->transform.position.y,
					0.5, c_restingOverlap);
			}
			CheckAbove("how far a box rode a kinematic plate of triangles", box->transform.position.x, 0.8);
		}

		// Two triangle meshes do not meet: a kinematic plate passes through a ground and a closed trigger of triangles, without
		// events.
		{
			g_events.clear();
			const std::string room = WriteMesh("Room", BoxMesh({ 1.0f, 1.0f, 1.0f }));
			TestWorld scene;
			Listen(AddMesh(scene.level, "Ground", ground, false, { 0.0f, 0.0f, 0.0f }, false));
			GameObject* const trigger = AddMesh(scene.level, "Room", room, false, { 0.0f, 0.0f, 0.0f }, false);
			MeshOf(trigger).trigger = true;
			Listen(trigger);
			GameObject* const platform = AddMesh(scene.level, "Platform", plate, false, { 0.0f, 2.0f, 0.0f }, true);
			RigidbodyOf(platform).kinematic = true;
			Listen(platform);
			for (long frame = 0; frame < std::lround(1.0f / c_step); frame++)
			{
				platform->transform.position.y -= 4.0f * c_step;
				scene.world.Update(c_step);
			}
			CheckEvents({}, "a kinematic plate of triangles through a ground and a trigger of triangles");
			CheckNear("where a kinematic plate of triangles went through a ground of triangles", platform->transform.position.y, -2.0, 1e-4);
		}

		// A controller rides a kinematic plate of triangles.
		{
			constexpr Vector3 c_platformVelocity = { 1.0f, 0.5f, -0.5f };
			TestWorld scene;
			GameObject* const platform = AddMesh(scene.level, "Platform", plate, false, { 0.0f, 1.0f, 0.0f }, true);
			RigidbodyOf(platform).kinematic = true;
			GameObject* const character = AddController(scene.level, "Rider", { 0.5f, 1.0f + c_standingHeight + 0.1f, 0.0f });
			Walk(scene, character, {}, 0.5f);
			Check(ControllerOf(character).IsGrounded(), "a controller stands on a kinematic plate of triangles");
			const Vector3 offset = character->transform.position - platform->transform.position;
			Walk(scene, character, {}, 1.0f, [&] { platform->transform.position = platform->transform.position + c_platformVelocity * c_step; });
			Check(ControllerOf(character).IsGrounded(), "a controller on a moving plate of triangles stays on it");
			CheckNear("where a controller rides a moving plate of triangles", character->transform.position - platform->transform.position, offset,
				c_skinTolerance);
		}
	}

	void TestMeshQueries()
	{
		const std::string ground = WriteMesh("QueryGround", GridMesh(-5.0f, 5.0f, -5.0f, 5.0f, 5, Flat));
		const std::string cube = WriteMesh("Cube", BoxMesh({ 0.5f, 0.5f, 0.5f }));
		TestWorld scene;
		GameObject* const floor = AddMesh(scene.level, "Ground", ground, false, { 0.0f, 0.0f, 0.0f }, false);
		GameObject* const block = AddMesh(scene.level, "Block", cube, true, { 3.0f, 0.5f, 0.0f }, false);
		scene.world.Update(c_step);
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		constexpr uint32_t c_all = Physics::c_allLayers;
		constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		const float diagonal = 0.5f * std::numbers::sqrt2_v<float>;

		CheckHit(physics.Raycast({ -2.0f, 5.0f, 0.3f }, c_downward, 10.0f, c_all), floor, { -2.0f, 0.0f, 0.3f }, c_upward, 5.0f, "a ray down onto triangles");
		CheckHit(physics.Raycast({ 3.2f, 5.0f, 0.1f }, c_downward, 10.0f, c_all), block, { 3.2f, 1.0f, 0.1f }, c_upward, 4.0f, "a ray down onto a hull");
		CheckHit(physics.Raycast({ 0.0f, 0.5f, 0.2f }, c_right, 10.0f, c_all), block, { 2.5f, 0.5f, 0.2f }, { -1.0f, 0.0f, 0.0f }, 2.5f,
			"a ray along the ground into the side of a hull");
		Check(!physics.Raycast({ -2.0f, -5.0f, 0.3f }, c_upward, 10.0f, c_all), "a ray up into the back of triangles misses");
		Check(!physics.Raycast({ -2.0f, 5.0f, 0.3f }, c_downward, 4.9f, c_all), "a ray that stops short of triangles misses");

		CheckSweepHit(physics.SweepSphere({ -2.0f, 3.0f, 0.3f }, 0.5f, c_downward, 10.0f, c_all, nullptr), floor, Vector3{ -2.0f, 0.0f, 0.3f }, c_upward,
			2.5f, "a sphere swept down onto triangles");
		CheckSweepHit(physics.SweepCapsule({ -2.0f, 3.0f, 0.3f }, { -2.0f, 4.0f, 0.3f }, 0.5f, c_downward, 10.0f, c_all, nullptr), floor,
			Vector3{ -2.0f, 0.0f, 0.3f }, c_upward, 2.5f, "a capsule swept down onto triangles");
		CheckSweepHit(physics.SweepBox({ -2.0f, 3.0f, 0.3f }, { 0.5f, 0.5f, 0.5f }, c_noRotation, c_downward, 10.0f, c_all, nullptr), floor,
			std::nullopt, c_upward, 2.5f, "a box swept down onto triangles");
		CheckSweepHit(physics.SweepBox({ -2.0f, 3.0f, 0.3f }, { 0.5f, 0.5f, 0.5f }, Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f },
			std::numbers::pi_v<float> / 4.0f), c_downward, 10.0f, c_all, nullptr), floor, std::nullopt, c_upward, 3.0f - diagonal,
			"a box on its edge swept down onto triangles");
		CheckSweepHit(physics.SweepSphere({ 3.0f, 3.0f, 0.0f }, 0.5f, c_downward, 10.0f, c_all, nullptr), block, Vector3{ 3.0f, 1.0f, 0.0f }, c_upward,
			1.5f, "a sphere swept down onto a hull");
		CheckSweepHit(physics.SweepCapsule({ 0.0f, 0.5f, 0.0f }, { 0.0f, 1.5f, 0.0f }, 0.4f, c_right, 10.0f, c_all, nullptr), block, std::nullopt,
			{ -1.0f, 0.0f, 0.0f }, 2.1f, "a capsule swept into the side of a hull");
		CheckSweepHit(physics.SweepBox({ 3.0f, 3.0f, 0.0f }, { 0.25f, 0.25f, 0.25f }, c_noRotation, c_downward, 10.0f, c_all, nullptr), block,
			std::nullopt, c_upward, 1.75f, "a box swept down onto a hull");
		Check(!physics.SweepSphere({ -2.0f, -3.0f, 0.3f }, 0.5f, c_upward, 10.0f, c_all, nullptr), "a sphere swept up into the back of triangles misses");
		Check(!physics.SweepSphere({ -2.0f, 3.0f, 0.3f }, 0.5f, c_downward, 2.4f, c_all, nullptr), "a sphere swept short of triangles misses");

		const Physics::Shape groundShape = Physics::GetWorldShape(*ColliderOf(floor));
		const Physics::Shape blockShape = Physics::GetWorldShape(*ColliderOf(block));
		CheckNear("the distance of a ball from triangles", Physics::Distance(BallShape({ -2.0f, 2.0f, 0.3f }, 0.5f), groundShape), 1.5, 1e-4);
		CheckNear("the distance of a box from a hull", Physics::Distance(BoxShape({ 3.0f, 3.0f, 0.0f }, c_unitSize), blockShape), 1.5, 1e-4);
		CheckNear("the distance of a hull from triangles", Physics::Distance(blockShape, groundShape), 0.0, 1e-4);
		Physics::CastHit cast;
		Check(Physics::CastShape(BallShape({ -2.0f, 3.0f, 0.3f }, 0.5f), groundShape, c_downward, 10.0f, 0.0f, cast) &&
			std::abs(cast.distance - 2.5f) < 1e-3f, "CastShape of a ball onto triangles");
		const std::optional<float> impact = Physics::TimeOfImpact({ BallShape({ -2.0f, 3.0f, 0.3f }, 0.5f), c_noRotation, { 0.0f, -10.0f, 0.0f },
			{ 0.0f, 0.0f, 0.0f } }, Still(groundShape), 1.0f, c_slop);
		// The impact of a ball and a triangle is 3 slops deep, as that of a ball and a box.
		Check(impact && std::abs(*impact - (2.5f + 3.0f * c_slop) / 10.0f) < 0.25f * c_slop / 10.0f,
			std::format("the time of impact of a ball onto triangles is {}", impact ? *impact : -1.0f));
	}

	void TestControllerOnMeshes()
	{
		constexpr float c_start = 2.0f;
		constexpr float c_radians = std::numbers::pi_v<float> / 180.0f;
		constexpr Vector3 c_walk = { 1.5f, 0.0f, 0.0f };
		const auto slopeMesh = [&](float degrees)
		{
			const float rise = std::tan(degrees * c_radians);
			return WriteMesh(std::format("Slope{}", degrees), GridMesh(c_start, c_start + 8.0f * std::cos(degrees * c_radians), -10.0f, 10.0f, 4,
				[&](float x, float) { return (x - c_start) * rise; }));
		};

		// 30 degrees of triangles: it walks up as on the box ramp of TestControllerSlopes.
		{
			TestWorld scene;
			AddFloor(scene.level);
			AddMesh(scene.level, "Slope", slopeMesh(30.0f), false, { 0.0f, 0.0f, 0.0f }, false);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			const Physics::ControllerCollisions walked = Walk(scene, character, c_walk, 2.0f);
			const Vector3& position = character->transform.position;
			Check(walked.below && !walked.sides, "a controller on a slope of triangles under the limit stands on it");
			CheckNear("how far a controller walked up a slope of triangles under the limit", position.x, 3.0, 1e-4);
			const double sphereHeight = (0.4 + c_defaultSkin + std::sin(30.0f * c_radians) * (position.x - c_start)) / std::cos(30.0f * c_radians);
			CheckNear("the height of a controller on a slope of triangles under the limit", position.y - 0.5, sphereHeight, 2.0 * c_skinTolerance);
		}
		// 60 degrees: it stops at its foot, and dropped onto it, it slides down.
		{
			TestWorld scene;
			AddFloor(scene.level);
			AddMesh(scene.level, "Steep", slopeMesh(60.0f), false, { 0.0f, 0.0f, 0.0f }, false);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.0f });
			GameObject* const dropped = AddController(scene.level, "Dropped", { c_start + 1.0f, 4.0f, 5.0f });
			const Physics::ControllerCollisions walked = Walk(scene, character, c_walk, 2.0f);
			Check(walked.below, "a controller at the foot of a slope of triangles over the limit stands on the floor");
			const double foot = c_start - 0.44 * (1.0 - std::cos(60.0f * c_radians)) / std::sin(60.0f * c_radians);
			CheckBelow("how far a controller walked into a slope of triangles over the limit", character->transform.position.x, foot + 0.01);
			CheckNear("the bottom of a controller at the foot of a slope of triangles over the limit", ControllerBottom(character), c_defaultSkin, 0.005);
			const Physics::ControllerCollisions slid = Walk(scene, dropped, {}, 3.0f);
			Check(slid.below, "a controller that slid down a slope of triangles over the limit stands on the floor");
			CheckBelow("where a controller that slid down a slope of triangles over the limit stands", dropped->transform.position.x, c_start);
		}
		// Steps of a convex mesh and of closed triangles: it climbs those lower than its step offset and stops at a higher ledge.
		for (const bool convex : { true, false })
		{
			const std::string kind = convex ? "a convex mesh" : "triangles";
			TestWorld scene;
			AddFloor(scene.level);
			AddMesh(scene.level, "Step", WriteMesh("Step", BoxMesh({ 1.0f, 0.125f, 1.0f })), convex, { 3.0f, 0.125f, 0.0f }, false);
			AddMesh(scene.level, "Ledge", WriteMesh("Ledge", BoxMesh({ 1.0f, 0.3f, 1.0f })), convex, { 3.0f, 0.3f, 5.0f }, false);
			GameObject* const climber = AddController(scene.level, "Climber", { 0.0f, c_standingHeight, 0.0f });
			GameObject* const blocked = AddController(scene.level, "Blocked", { 0.0f, c_standingHeight, 5.0f });
			const Physics::ControllerCollisions climbed = Walk(scene, climber, c_walk, 2.0f);
			Check(climbed.below, "a controller that climbed a step of " + kind + " stands on it");
			CheckNear("how far a controller walked over a step of " + kind, climber->transform.position.x, 3.0, 1e-4);
			CheckNear("the bottom of a controller on a step of " + kind, ControllerBottom(climber), 0.25 + c_defaultSkin, c_skinTolerance);
			const Physics::ControllerCollisions stopped = Walk(scene, blocked, c_walk, 2.0f);
			Check(stopped.below && stopped.sides, "a controller at a ledge of " + kind + " higher than its step offset stands on the floor against it");
			CheckBelow("how far a controller walked into a ledge of " + kind, blocked->transform.position.x, 2.0f - 0.4f);
			CheckNear("the bottom of a controller at a ledge of " + kind, ControllerBottom(blocked), c_defaultSkin, c_skinTolerance);
		}
		// On a ground of triangles alone it stands and walks.
		{
			TestWorld scene;
			AddMesh(scene.level, "Ground", WriteMesh("Ground", GridMesh(-10.0f, 10.0f, -10.0f, 10.0f, 20, Flat)), false, { 0.0f, 0.0f, 0.0f }, false);
			GameObject* const character = AddController(scene.level, "Character", { 0.0f, c_standingHeight, 0.3f });
			const Physics::ControllerCollisions walked = Walk(scene, character, c_walk, 2.0f);
			Check(walked.below && !walked.sides && ControllerOf(character).IsGrounded(), "a controller walks on a ground of triangles");
			CheckNear("how far a controller walked on a ground of triangles", character->transform.position.x, 3.0, 1e-4);
			CheckNear("the bottom of a controller on a ground of triangles", ControllerBottom(character), c_defaultSkin, c_skinTolerance);
		}
	}

	// Both walls are in the second step of the bullet, as in TestTunneling.
	void TestMeshTunneling()
	{
		const std::string wall = WriteMesh("ThinWall", WallMesh(c_wallX, 1.0f));
		const std::string slab = WriteMesh("ThinSlab", BoxMesh({ 0.5f * c_thinWall, 1.0f, 1.0f }));
		const std::string pellet = WriteMesh("Pellet", BoxMesh({ c_bulletRadius, c_bulletRadius, c_bulletRadius }));
		for (const bool triangles : { true, false })
		{
			const std::string wallName = triangles ? "a wall of triangles" : "a thin convex mesh";
			const float front = triangles ? c_wallX : c_wallX - 0.5f * c_thinWall;
			for (int shape = 0; shape < 3; shape++)
			{
				const std::string bulletName = shape == 0 ? "ball" : shape == 1 ? "box" : "hull";
				for (const bool continuous : { false, true })
				{
					TestWorld scene;
					SetNoGravity(scene);
					if (triangles)
					{
						AddMesh(scene.level, "Wall", wall, false, { 0.0f, 0.0f, 0.0f }, false);
					}
					else
					{
						AddMesh(scene.level, "Wall", slab, true, { c_wallX, 0.0f, 0.0f }, false);
					}
					GameObject* const bullet = shape == 2 ? AddMesh(scene.level, "Bullet", pellet, true, { 0.0f, 0.0f, 0.0f }, true) :
						AddBullet(scene.level, "Bullet", { 0.0f, 0.0f, 0.0f }, c_bulletSpeed, continuous, shape == 1);
					RigidbodyOf(bullet).linearVelocity = { c_bulletSpeed, 0.0f, 0.0f };
					RigidbodyOf(bullet).continuous = continuous;
					scene.Run(2.0f * c_step);
					const std::string name = std::format("a fast {}{} at {}", continuous ? "continuous " : "", bulletName, wallName);
					if (!continuous)
					{
						CheckAbove("the x of " + name + ", which passes through it", bullet->transform.position.x, c_wallX);
						continue;
					}
					CheckBelow("how deep " + name + " is after the step in which it hit it", bullet->transform.position.x + c_bulletRadius - front,
						3.0f * c_slop);
					scene.Run(3.0f * c_step);
					CheckBelow("how deep " + name + " is three steps later", bullet->transform.position.x + c_bulletRadius - front, 3.0f * c_slop);
					CheckBelow("the speed of " + name + " three steps later", Math::Length(RigidbodyOf(bullet).linearVelocity), 0.1);
				}
			}
		}

		// A fast continuous ball and hull dropped onto a thin ground of triangles stay on it.
		{
			const std::string ground = WriteMesh("Ground", GridMesh(-10.0f, 10.0f, -10.0f, 10.0f, 4, Flat));
			TestWorld scene;
			AddMesh(scene.level, "Ground", ground, false, { 0.0f, 0.0f, 0.0f }, false);
			GameObject* const ball = AddBall(scene.level, "Ball", { 0.0f, 3.0f, 0.0f }, c_bulletRadius);
			GameObject* const hull = AddMesh(scene.level, "Hull", pellet, true, { 1.0f, 3.0f, 0.0f }, true);
			for (GameObject* const body : { ball, hull })
			{
				RigidbodyOf(body).linearVelocity = { 0.0f, -c_bulletSpeed, 0.0f };
				RigidbodyOf(body).continuous = true;
			}
			scene.Run(0.5f);
			for (GameObject* const body : { ball, hull })
			{
				CheckNear(std::format("the height of a fast continuous {} that fell onto a ground of triangles", body->name), body->transform.position.y,
					c_bulletRadius, c_restingOverlap);
			}
		}
	}

	void TestMeshTriggers()
	{
		g_events.clear();
		const std::string cube = WriteMesh("TriggerCube", BoxMesh({ 0.5f, 0.5f, 0.5f }));
		const std::string room = WriteMesh("Room", BoxMesh({ 2.0f, 2.0f, 2.0f }));
		const std::string small = WriteMesh("SmallCube", BoxMesh({ 0.2f, 0.2f, 0.2f }));
		for (const bool convex : { true, false })
		{
			const std::string kind = convex ? "a convex trigger" : "a trigger of closed triangles";
			// A ball passes through it without slowing down.
			{
				constexpr Vector3 c_velocity = { 3.0f, 0.0f, 0.0f };
				TestWorld scene;
				SetNoGravity(scene);
				GameObject* const gate = AddMesh(scene.level, "Gate", cube, convex, { 2.0f, 0.0f, 0.0f }, false);
				MeshOf(gate).trigger = true;
				Listen(gate);
				GameObject* const ball = AddBall(scene.level, "Ball", { 0.0f, 0.0f, 0.0f }, 0.25f);
				RigidbodyOf(ball).linearVelocity = c_velocity;
				Listen(ball);
				scene.Run(2.0f);
				CheckEvents({ "Gate TriggerEnter Ball", "Ball TriggerEnter Gate", "Gate TriggerExit Ball", "Ball TriggerExit Gate" }, "a ball through " + kind);
				Check(SameBits(RigidbodyOf(ball).linearVelocity, c_velocity), kind + " does not change the velocity of what passes through it");
			}
			// A ball wholly inside it is in it until it leaves.
			{
				TestWorld scene;
				SetNoGravity(scene);
				GameObject* const trigger = AddMesh(scene.level, "Room", room, convex, { 0.0f, 0.0f, 0.0f }, false);
				MeshOf(trigger).trigger = true;
				Listen(trigger);
				GameObject* const ball = AddBall(scene.level, "Ball", { 0.0f, 0.3f, -0.4f }, 0.1f);
				RigidbodyOf(ball).linearVelocity = { 1.0f, 0.0f, 0.0f };
				Listen(ball);
				scene.Run(1.0f);
				CheckEvents({ "Room TriggerEnter Ball", "Ball TriggerEnter Room" }, "a ball wholly inside " + kind);
				scene.Run(1.5f);
				CheckEvents({ "Room TriggerExit Ball", "Ball TriggerExit Room" }, "a ball that left " + kind);
			}
			// It is in a ball that holds it wholly.
			{
				TestWorld scene;
				SetNoGravity(scene);
				GameObject* const trigger = AddMesh(scene.level, "Small", small, convex, { 0.0f, 0.0f, 0.0f }, false);
				MeshOf(trigger).trigger = true;
				Listen(trigger);
				Listen(AddBall(scene.level, "Big ball", { 0.3f, 0.0f, 0.1f }, 2.0f));
				scene.Run(0.5f);
				CheckEvents({ "Small TriggerEnter Big ball", "Big ball TriggerEnter Small" }, kind + " wholly inside a ball");
			}
		}
	}

	void TestMeshLoading()
	{
		const std::string shared = WriteMesh("Shared", BoxMesh({ 0.5f, 0.5f, 0.5f }));
		{
			TestWorld scene;
			GameObject* const a = AddMesh(scene.level, "A", shared, false, { 0.0f, 0.0f, 0.0f }, false);
			GameObject* const b = AddMesh(scene.level, "B", shared, false, { 5.0f, 0.0f, 0.0f }, false);
			GameObject* const c = AddMesh(scene.level, "C", shared, true, { 10.0f, 0.0f, 0.0f }, false);
			Check(MeshOf(a).GetCollisionMesh() == nullptr, "a MeshCollider has no mesh before it starts");
			CheckThrows<std::logic_error>([&] { Physics::GetWorldShape(MeshOf(a)); }, "The MeshCollider of the game object \"A\" has not started",
				"the shape of a MeshCollider before it starts throws");
			scene.world.Update(c_step);
			const Physics::CollisionMesh* const mesh = MeshOf(a).GetCollisionMesh();
			Check(mesh != nullptr && mesh == MeshOf(b).GetCollisionMesh() && !mesh->convex && mesh->path == shared,
				"colliders of the same mesh file and kind share the triangles that physics loaded");
			Check(MeshOf(c).GetCollisionMesh() != mesh && MeshOf(c).GetCollisionMesh()->convex, "a convex collider of the file has a hull of its own");
			// The file is read once: a collider that starts after it broke still gets the mesh.
			WriteAsset(shared, std::vector<std::byte>(16, std::byte{ 0x42 }));
			GameObject* const d = AddMesh(scene.level, "D", shared, false, { 15.0f, 0.0f, 0.0f }, false);
			scene.world.Update(c_step);
			Check(MeshOf(d).GetCollisionMesh() == mesh, "a physics module reads a mesh file once");
			MeshOf(d).mesh = "Meshes/Other.mesh";
			CheckThrows<std::logic_error>([&] { scene.world.Update(c_step); }, "The MeshCollider of the game object \"D\" changed its mesh from "
				"\"Meshes/Shared.mesh\" (triangles) to \"Meshes/Other.mesh\" (triangles) after it started", "changing the mesh after Start throws");
		}
		const auto throwsAtStart = [](auto addCollider, const std::string& part, const std::string& expectation, auto exception)
		{
			CheckThrows<decltype(exception)>([&] { RunSetUp(addCollider); }, part, expectation);
		};
		throwsAtStart([&](TestWorld& scene) { AddMesh(scene.level, "Broken", shared, false, { 0.0f, 2.0f, 0.0f }, false); },
			"The game object \"Broken\" has a MeshCollider whose mesh \"Meshes/Shared.mesh\" cannot be read: Mesh file", "a broken mesh file throws",
			std::runtime_error(""));
		throwsAtStart([&](TestWorld& scene) { AddMesh(scene.level, "Missing", "Meshes/Missing.mesh", false, { 0.0f, 2.0f, 0.0f }, false); },
			"The game object \"Missing\" has a MeshCollider whose mesh \"Meshes/Missing.mesh\" cannot be read", "a missing mesh file throws",
			std::runtime_error(""));
		throwsAtStart([&](TestWorld& scene) { AddMesh(scene.level, "Outside", "../Outside.mesh", false, { 0.0f, 2.0f, 0.0f }, false); },
			"The game object \"Outside\" has a MeshCollider whose mesh \"../Outside.mesh\" cannot be read", "a mesh path that leaves the asset root throws",
			std::runtime_error(""));
		const std::string rock = WriteMesh("Rock", [] {
			TestMesh mesh;
			mesh.positions = SpherePoints(300, 1.0f);
			for (uint32_t i = 0; i + 2 < mesh.positions.size(); i += 3)
			{
				mesh.triangles.push_back({ i, i + 1, i + 2 });
			}
			return mesh;
		}());
		throwsAtStart([&](TestWorld& scene) { AddMesh(scene.level, "Rock", rock, true, { 0.0f, 2.0f, 0.0f }, false); },
			"The game object \"Rock\" has a MeshCollider of the mesh \"Meshes/Rock.mesh\", which physics cannot use: The convex hull of the points "
			"has more than 255 vertices", "a convex mesh of too many vertices throws", std::invalid_argument(""));
		const std::string plate = WriteMesh("Plate", GridMesh(-1.0f, 1.0f, -1.0f, 1.0f, 1, Flat));
		throwsAtStart([&](TestWorld& scene) { AddMesh(scene.level, "Plate", plate, true, { 0.0f, 2.0f, 0.0f }, false); },
			"The game object \"Plate\" has a MeshCollider of the mesh \"Meshes/Plate.mesh\", which physics cannot use: The points have no volume",
			"a flat convex mesh throws", std::invalid_argument(""));
		throwsAtStart([&](TestWorld& scene) { AddMesh(scene.level, "Falling plate", plate, false, { 0.0f, 2.0f, 0.0f }, true); },
			"The game object \"Falling plate\" has a MeshCollider that is not convex and a Rigidbody that is not kinematic",
			"a dynamic body of triangles throws", std::invalid_argument(""));
		throwsAtStart([&](TestWorld& scene) { MeshOf(AddMesh(scene.level, "Open trigger", plate, false, { 0.0f, 2.0f, 0.0f }, false)).trigger = true; },
			"The game object \"Open trigger\" has a MeshCollider that is a trigger and not convex, whose mesh \"Meshes/Plate.mesh\" is not closed",
			"a trigger of open triangles throws", std::invalid_argument(""));
		throwsAtStart([&](TestWorld& scene)
			{
				AddMesh(scene.level, "Flat", plate, false, { 0.0f, 2.0f, 0.0f }, false)->transform.scale = { 1.0f, 0.0f, 1.0f };
			},
			"The game object \"Flat\" has a MeshCollider and the scale (1, 0, 1), which is not finite or 0 on an axis", "a mesh scaled by 0 throws",
			std::invalid_argument(""));
		const std::filesystem::path built = BuiltAssets();
		const std::string fox = "Meshes/Fox/Fox.mesh";
		if (!std::filesystem::exists(built / fox))
		{
			Check(false, std::format("the converted Fox is at {}", (built / fox).string()));
			return;
		}
		const AssetRootFor root(built);
		throwsAtStart([&](TestWorld& scene) { AddMesh(scene.level, "Fox", fox, false, { 0.0f, 2.0f, 0.0f }, false); },
			"The game object \"Fox\" has a MeshCollider of the skinned mesh \"Meshes/Fox/Fox.mesh\"", "a skinned mesh throws", std::invalid_argument(""));
	}

	// Meshes of each kind and the bodies that meet them, with a continuous hull, a kinematic plate, a trigger of triangles and a
	// walking character. Returns the state and the events by frame.
	std::pair<std::vector<uint32_t>, std::vector<std::string>> RunMeshScene(Physics::BroadPhaseKind broadPhase)
	{
		constexpr int c_frames = 120;
		g_broadPhase = broadPhase;
		g_events.clear();
		const std::string terrain = WriteMesh("Terrain", GridMesh(-8.0f, 8.0f, -8.0f, 8.0f, 16, [](float x, float z)
			{
				return 0.3f * std::sin(0.7f * x) * std::cos(0.5f * z);
			}));
		const std::string cube = WriteMesh("Cube", BoxMesh({ 0.4f, 0.3f, 0.5f }));
		const std::string icosahedron = WriteMesh("Icosahedron", Icosahedron(0.45f));
		const std::string room = WriteMesh("Room", BoxMesh({ 1.5f, 1.0f, 1.5f }));
		const std::string plate = WriteMesh("Plate", GridMesh(-1.0f, 1.0f, -1.0f, 1.0f, 2, Flat));
		const std::string wall = WriteMesh("ThinWall", WallMesh(6.0f, 2.5f));
		TestWorld scene;
		AddMesh(scene.level, "Terrain", terrain, false, { 0.0f, 0.0f, 0.0f }, false);
		AddMesh(scene.level, "Wall", wall, false, { 0.0f, 2.0f, 0.0f }, false);
		MeshOf(AddMesh(scene.level, "Room", room, false, { -3.0f, 1.0f, -3.0f }, false)).trigger = true;
		GameObject* const platform = AddMesh(scene.level, "Platform", plate, false, { 3.0f, 0.8f, -4.0f }, true);
		RigidbodyOf(platform).kinematic = true;
		for (int i = 0; i < 12; i++)
		{
			const float number = static_cast<float>(i);
			const Vector3 position = { -4.0f + 1.4f * static_cast<float>(i % 6), 1.5f + 0.8f * static_cast<float>(i % 3),
				-1.0f + 2.0f * static_cast<float>(i / 6) };
			const Quaternion rotation = Math::QuaternionFromAxisAngle(Math::Normalize(Vector3{ 1.0f, number, 0.5f }), 0.4f * number);
			const std::string name = std::format("Body {}", i);
			GameObject* const body = i % 4 == 0 ? AddMesh(scene.level, name.c_str(), cube, true, position, true, rotation) :
				i % 4 == 1 ? AddMesh(scene.level, name.c_str(), icosahedron, true, position, true, rotation) :
				i % 4 == 2 ? AddBox(scene.level, name.c_str(), position, { 0.6f, 0.5f, 0.7f }, true, rotation) :
				AddBall(scene.level, name.c_str(), position, 0.35f);
			RigidbodyOf(body).linearVelocity = { 0.4f * static_cast<float>(i % 3) - 0.4f, 0.0f, 0.3f };
		}
		// Above the bodies, into the wall.
		GameObject* const bullet = AddMesh(scene.level, "Bullet", cube, true, { -6.0f, 4.0f, 0.0f }, true);
		RigidbodyOf(bullet).linearVelocity = { 150.0f, 0.0f, 0.0f };
		RigidbodyOf(bullet).continuous = true;
		AddBox(scene.level, "Rider", { 3.0f, 1.5f, -4.0f }, { 0.5f, 0.5f, 0.5f }, true);
		GameObject* const character = AddController(scene.level, "Character", { -5.0f, 1.5f, -3.0f });
		for (const std::unique_ptr<GameObject>& gameObject : scene.level.GetGameObjects())
		{
			Listen(gameObject.get());
		}
		std::vector<std::string> log;
		for (int frame = 0; frame < c_frames; frame++)
		{
			platform->transform.position.x += 0.02f;
			scene.world.Update(c_step);
			const bool grounded = ControllerOf(character).IsGrounded();
			ControllerOf(character).Move(Vector3{ 1.5f, grounded ? -c_groundedFallSpeed : -5.0f, 0.5f } * c_step);
			for (const std::string& event : g_events)
			{
				log.push_back(std::format("{} {}", frame, event));
			}
			g_events.clear();
		}
		return { State(scene.level), log };
	}

	void TestMeshSameResultsWithEachBroadPhase()
	{
		const auto reference = RunMeshScene(c_broadPhases[0].kind);
		for (const char* event : { "Wall CollisionEnter Bullet", "Room TriggerEnter Character", "Terrain CollisionEnter Body 0",
			"Terrain CollisionEnter Body 1", "Platform CollisionEnter Rider" })
		{
			Check(std::ranges::any_of(reference.second, [&](const std::string& logged) { return logged.ends_with(event); }),
				std::format("the mesh scene has the event {}", event));
		}
		Check(RunMeshScene(c_broadPhases[0].kind) == reference, "the mesh scene gives the same positions, rotations and events again");
		for (size_t other = 1; other < std::size(c_broadPhases); other++)
		{
			const auto result = RunMeshScene(c_broadPhases[other].kind);
			Check(result.first == reference.first, std::format("{} gives the mesh scene the same positions and rotations to the bit as {}",
				c_broadPhases[other].name, c_broadPhases[0].name));
			Check(result.second == reference.second, std::format("{} gives the mesh scene the same events in the same frames and order as {}",
				c_broadPhases[other].name, c_broadPhases[0].name));
		}
		g_broadPhase = c_broadPhases[0].kind;
	}

	// What other modules get of the surface of a mesh collider: a convex collider gives the triangles of the faces of its hull, and
	// the world corners of each triangle, also of a mirrored collider, turn counterclockwise seen from the side that physics hits.
	void TestMeshSurfaceForOtherModules()
	{
		const std::string path = WriteMesh("SurfaceBox", BoxMesh({ 0.5f, 0.5f, 0.5f }));
		TestWorld scene;
		const Quaternion turned = Math::QuaternionFromAxisAngle(Math::Normalize(Vector3{ 1.0f, 2.0f, 0.5f }), 0.7f);
		GameObject* const hull = AddMesh(scene.level, "Hull", path, true, { -3.0f, 1.0f, 0.0f }, false, turned);
		hull->transform.scale = { 2.0f, 1.0f, -1.0f };
		GameObject* const triangles = AddMesh(scene.level, "Triangles", path, false, { 3.0f, 1.0f, 0.0f }, false, turned);
		triangles->transform.scale = { -1.0f, 2.0f, 0.5f };
		scene.Run(c_step);

		const Physics::CollisionMesh* const hullMesh = MeshOf(hull).GetCollisionMesh();
		const Physics::CollisionMesh* const triangleMesh = MeshOf(triangles).GetCollisionMesh();
		if (hullMesh == nullptr || triangleMesh == nullptr)
		{
			Check(false, "the mesh colliders loaded their meshes");
			return;
		}
		size_t faceTriangles = 0;
		for (const Physics::ConvexHull::Face& face : hullMesh->hull.faces)
		{
			faceTriangles += face.vertexCount - 2;
		}
		const Physics::TriangleMesh& hullTriangles = hullMesh->triangles;
		Check(hullTriangles.triangles.size() == faceTriangles && faceTriangles == 12 && hullTriangles.closed,
			std::format("a convex box gives the 12 triangles of the 6 faces of its hull, closed, not {}", hullTriangles.triangles.size()));
		int alongFaces = 0;
		for (const Physics::TriangleMesh::Triangle& triangle : hullTriangles.triangles)
		{
			const Vector3& a = hullTriangles.vertices[triangle.vertices[0]];
			const Vector3 normal = Math::Normalize(Math::Cross(hullTriangles.vertices[triangle.vertices[1]] - a,
				hullTriangles.vertices[triangle.vertices[2]] - a));
			alongFaces += std::ranges::any_of(hullMesh->hull.faces, [&](const Physics::ConvexHull::Face& face)
			{
				return Math::Dot(face.normal, normal) > 0.9999f && std::abs(Math::Dot(face.normal, a) - face.offset) < 1e-5f;
			}) ? 1 : 0;
		}
		Check(alongFaces == 12, "each triangle of the hull lies on a face and faces out of it as the face does");

		for (GameObject* const gameObject : { hull, triangles })
		{
			const MeshCollider& collider = MeshOf(gameObject);
			const Physics::Shape shape = Physics::GetWorldShape(collider);
			const Physics::MeshMap map = Physics::GetMeshMap(shape);
			const Physics::TriangleMesh& mesh = collider.GetCollisionMesh()->triangles;
			size_t outward = 0;
			size_t hits = 0;
			for (uint32_t index = 0; index < mesh.triangles.size(); index++)
			{
				const std::array<Vector3, 3> corners = Physics::GetWorldTriangle(map, mesh, index);
				const Vector3 normal = Math::Normalize(Math::Cross(corners[1] - corners[0], corners[2] - corners[0]));
				const Vector3 middle = (corners[0] + corners[1] + corners[2]) / 3.0f;
				outward += Math::Dot(normal, middle - gameObject->transform.position) > 0.0f ? 1 : 0;
				Physics::RayHit hit;
				hits += Physics::CastRay(shape, middle + normal, normal * -1.0f, 2.0f, hit) && std::abs(hit.distance - 1.0f) < 1e-4f &&
					Math::Dot(hit.normal, normal) > 0.9999f ? 1 : 0;
			}
			Check(outward == mesh.triangles.size() && hits == mesh.triangles.size(), std::format("the world triangles of \"{}\", mirrored "
				"by its scale, face out of the box, and a ray toward each from its front hits the collider there: {} and {} of {}",
				gameObject->name, outward, hits, mesh.triangles.size()));
		}
	}

	// ------------------------------------------------------------------------------------------------------------- Overlaps

	std::string NamesOf(const std::vector<Physics::Collider*>& colliders)
	{
		std::string names;
		for (const Physics::Collider* collider : colliders)
		{
			names += (names.empty() ? "\"" : ", \"") + collider->GetGameObject().name + "\"";
		}
		return names.empty() ? "none" : names;
	}

	void CheckColliders(const std::vector<Physics::Collider*>& actual, std::initializer_list<GameObject*> expected, const std::string& query,
		const std::source_location& location = std::source_location::current())
	{
		std::vector<Physics::Collider*> colliders;
		for (GameObject* gameObject : expected)
		{
			colliders.push_back(ColliderOf(gameObject));
		}
		Check(actual == colliders, std::format("{} finds {} instead of {}", query, NamesOf(actual), NamesOf(colliders)), location);
	}

	// A query shape of each kind, placed by the lowest point of its surface below the middle of its top.
	struct OverlapShape
	{
		const char* name;
		float below;	// From the lowest point to the middle.
		std::function<void(const Physics::PhysicsModule&, const Vector3&, std::vector<Physics::Collider*>&)> overlap;	// At the middle.
	};

	void TestOverlaps()
	{
		constexpr float c_sphereRadius = 0.3f;
		constexpr Vector3 c_boxHalf = { 0.3f, 0.2f, 0.25f };
		constexpr float c_capsuleRadius = 0.2f;
		constexpr float c_capsuleHalfLength = 0.2f;
		constexpr float c_holdingRadius = 3.0f;
		constexpr float c_gap = 0.05f;	// How far the shapes reach into the colliders or stay apart from them.
		const Quaternion aroundY = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 0.5f);
		const OverlapShape shapes[] = {
			{ "a sphere", c_sphereRadius, [&](const Physics::PhysicsModule& physics, const Vector3& at, std::vector<Physics::Collider*>& found)
				{
					physics.OverlapSphere(at, c_sphereRadius, Physics::c_allLayers, found);
				} },
			// Turned around y, which keeps its height.
			{ "a box", c_boxHalf.y, [&](const Physics::PhysicsModule& physics, const Vector3& at, std::vector<Physics::Collider*>& found)
				{
					physics.OverlapBox(at, c_boxHalf, aroundY, Physics::c_allLayers, found);
				} },
			{ "a capsule", c_capsuleHalfLength + c_capsuleRadius, [&](const Physics::PhysicsModule& physics, const Vector3& at,
				std::vector<Physics::Collider*>& found)
				{
					physics.OverlapCapsule(at - Vector3{ 0.0f, c_capsuleHalfLength, 0.0f }, at + Vector3{ 0.0f, c_capsuleHalfLength, 0.0f },
						c_capsuleRadius, Physics::c_allLayers, found);
				} },
		};

		const std::string cube = WriteMesh("OverlapCube", BoxMesh({ 0.5f, 0.5f, 0.5f }));
		const std::string ground = WriteMesh("OverlapGround", GridMesh(-2.0f, 2.0f, -2.0f, 2.0f, 2, Flat));
		const std::string room = WriteMesh("OverlapRoom", BoxMesh({ 1.0f, 1.0f, 1.0f }));
		TestWorld scene;
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		struct Target
		{
			GameObject* gameObject;
			float top;		// Of its middle.
			bool hasInside;	// Whether a small shape in its middle is inside it.
		};
		// Ten meters apart, so that each shape below reaches one at most.
		const Target targets[] = {
			{ AddBox(scene.level, "Box", { 0.0f, 0.0f, 0.0f }, { 2.0f, 1.0f, 1.0f }, false), 0.5f, true },
			{ AddStaticBall(scene.level, "Ball", { 10.0f, 0.0f, 0.0f }, 0.5f), 0.5f, true },
			{ AddController(scene.level, "Character", { 20.0f, 0.0f, 0.0f }), 0.9f, true },
			{ AddMesh(scene.level, "Hull", cube, true, { 30.0f, 0.0f, 0.0f }, false), 0.5f, true },
			{ AddMesh(scene.level, "Ground", ground, false, { 40.0f, 0.0f, 0.0f }, false), 0.0f, false },
			{ AddMesh(scene.level, "Room", room, false, { 50.0f, 0.0f, 0.0f }, false), 1.0f, true },
		};
		GameObject* const late = AddBox(scene.level, "Late", { 80.0f, 0.0f, 0.0f }, c_unitSize, false);
		std::vector<Physics::Collider*> found = { ColliderOf(late) };
		physics.OverlapSphere({ 80.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, {}, "a sphere in a collider that has not started");
		scene.world.Update(c_step);

		for (const OverlapShape& shape : shapes)
		{
			for (const Target& target : targets)
			{
				const Vector3 middle = target.gameObject->transform.position;
				const std::string name = std::format("{} at \"{}\"", shape.name, target.gameObject->name);
				shape.overlap(physics, { middle.x, target.top - c_gap + shape.below, middle.z }, found);
				CheckColliders(found, { target.gameObject }, name + " that reaches into its top");
				shape.overlap(physics, { middle.x, target.top + c_gap + shape.below, middle.z }, found);
				CheckColliders(found, {}, name + " just above it");
				if (target.hasInside)
				{
					shape.overlap(physics, middle, found);
					CheckColliders(found, { target.gameObject }, name + " inside it");
				}
				else
				{
					// Triangles count from either side.
					shape.overlap(physics, { middle.x, target.top + c_gap - shape.below, middle.z }, found);
					CheckColliders(found, { target.gameObject }, name + " that reaches into the triangles from below");
					shape.overlap(physics, { middle.x, target.top - c_gap - shape.below, middle.z }, found);
					CheckColliders(found, {}, name + " just below the triangles");
				}
			}
		}
		for (const Target& target : targets)
		{
			const Vector3 middle = target.gameObject->transform.position;
			const std::string name = std::format("\"{}\"", target.gameObject->name);
			physics.OverlapSphere(middle, c_holdingRadius, Physics::c_allLayers, found);
			CheckColliders(found, { target.gameObject }, "a sphere around " + name);
			physics.OverlapBox(middle, { c_holdingRadius, c_holdingRadius, c_holdingRadius }, aroundY, Physics::c_allLayers, found);
			CheckColliders(found, { target.gameObject }, "a box around " + name);
			physics.OverlapCapsule(middle, middle + Vector3{ 0.0f, 0.1f, 0.0f }, c_holdingRadius, Physics::c_allLayers, found);
			CheckColliders(found, { target.gameObject }, "a capsule around " + name);
		}

		// A cube turned onto its edge reaches 0.21 m lower than one that is not.
		GameObject* const box = targets[0].gameObject;
		const Vector3 aboveBox = { 0.0f, 0.5f + 0.65f, 0.0f };
		physics.OverlapBox(aboveBox, { 0.5f, 0.5f, 0.5f }, c_noRotation, Physics::c_allLayers, found);
		CheckColliders(found, {}, "a cube above the box");
		physics.OverlapBox(aboveBox, { 0.5f, 0.5f, 0.5f }, Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float> / 4.0f),
			Physics::c_allLayers, found);
		CheckColliders(found, { box }, "a cube on its edge above the box");

		// What a query skips.
		GameObject* const sensor = AddBox(scene.level, "Sensor", { 60.0f, 0.0f, 0.0f }, c_unitSize, false);
		sensor->GetComponent<BoxCollider>()->trigger = true;
		GameObject* const layered = AddBox(scene.level, "Layered", { 70.0f, 0.0f, 0.0f }, c_unitSize, false);
		constexpr int32_t c_layer = 3;
		ColliderOf(layered)->layer = c_layer;
		scene.world.Update(c_step);
		physics.OverlapSphere({ 60.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, {}, "a sphere in a trigger");
		physics.OverlapSphere({ 70.0f, 0.0f, 0.0f }, c_sphereRadius, ~(1u << c_layer), found);
		CheckColliders(found, {}, "a sphere in a collider on a layer outside the mask");
		physics.OverlapSphere({ 70.0f, 0.0f, 0.0f }, c_sphereRadius, 1u << c_layer, found);
		CheckColliders(found, { layered }, "a sphere in a collider on the layer of the mask");
		physics.OverlapSphere({ 80.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { late }, "a sphere in a collider that started");
		box->active = false;
		physics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, {}, "a sphere in the box while its game object is inactive");
		box->active = true;
		physics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { box }, "a sphere in the box after its game object is active again, without a step between");

		// Code that moves and resizes colliders between steps.
		GameObject* const ball = targets[1].gameObject;
		ball->transform.position = { 10.0f, 5.0f, 0.0f };
		physics.OverlapSphere({ 10.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, {}, "a sphere where the ball was before code moved it");
		physics.OverlapSphere({ 10.0f, 5.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { ball }, "a sphere where code moved the ball");
		box->GetComponent<BoxCollider>()->size = { 2.0f, 3.0f, 1.0f };
		physics.OverlapSphere({ 0.0f, 1.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { box }, "a sphere above the box where code made it taller");
		box->GetComponent<BoxCollider>()->size = { 2.0f, 1.0f, 1.0f };
		ball->transform.position = { 10.0f, 0.0f, 0.0f };

		// Several in one place go in the order in which the module took their game objects, which a game object keeps while it has a
		// Rigidbody or a collider.
		TestWorld stack;
		const Physics::PhysicsModule& stackPhysics = stack.world.GetModule<Physics::PhysicsModule>();
		SetNoGravity(stack);
		GameObject* const first = AddBox(stack.level, "First", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
		GameObject* const second = AddBox(stack.level, "Second", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
		GameObject* const third = AddBox(stack.level, "Third", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
		third->AddComponent<Rigidbody>()->kinematic = true;
		stack.world.Update(c_step);
		GameObject* const fourth = AddBox(stack.level, "Fourth", { 0.0f, 0.0f, 0.0f }, c_unitSize, false);
		stack.world.Update(c_step);
		stackPhysics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { first, second, third, fourth }, "a sphere in four colliders");
		second->GetComponent<BoxCollider>()->Destroy();
		third->GetComponent<BoxCollider>()->Destroy();
		stackPhysics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { first, second, third, fourth }, "a sphere in colliders destroyed in this frame");
		stack.world.Update(c_step);
		stackPhysics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { first, fourth }, "a sphere where two colliders were destroyed");
		second->AddComponent<BoxCollider>();
		third->AddComponent<BoxCollider>();
		stack.world.Update(c_step);
		stackPhysics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { first, third, fourth, second }, "a sphere in colliders added again, one to a game object with a Rigidbody");

		// Arguments.
		const float nan = std::numeric_limits<float>::quiet_NaN();
		const float infinity = std::numeric_limits<float>::infinity();
		CheckThrows<std::invalid_argument>([&] { physics.OverlapSphere({ nan, 0.0f, 0.0f }, 1.0f, Physics::c_allLayers, found); },
			"The overlap has the center (nan, 0, 0), which is not finite.", "a sphere at NaN throws");
		CheckThrows<std::invalid_argument>([&] { physics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, 0.0f, Physics::c_allLayers, found); },
			"The overlap has the radius 0 instead of more than 0.", "a sphere of radius 0 throws");
		CheckThrows<std::invalid_argument>([&] { physics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, nan, Physics::c_allLayers, found); },
			"radius nan", "a sphere of radius NaN throws");
		CheckThrows<std::invalid_argument>([&] { physics.OverlapBox({ 0.0f, infinity, 0.0f }, c_boxHalf, c_noRotation, Physics::c_allLayers, found); },
			"The overlap has the center (0, inf, 0), which is not finite.", "a box at infinity throws");
		CheckThrows<std::invalid_argument>([&] { physics.OverlapBox({ 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 1.0f }, c_noRotation, Physics::c_allLayers,
			found); }, "The overlap has the half extents (1, 0, 1) instead of more than 0 on each axis.", "a flat box throws");
		CheckThrows<std::invalid_argument>([&] { physics.OverlapBox({ 0.0f, 0.0f, 0.0f }, c_boxHalf, { 0.0f, 0.0f, 0.0f, 2.0f }, Physics::c_allLayers,
			found); }, "The overlap has the rotation (0, 0, 0, 2), which is not of length 1.", "a box with a rotation of length 2 throws");
		CheckThrows<std::invalid_argument>([&] { physics.OverlapCapsule({ 0.0f, 0.0f, 0.0f }, { 0.0f, nan, 0.0f }, 1.0f, Physics::c_allLayers, found); },
			"The overlap has the point (0, nan, 0), which is not finite.", "a capsule to NaN throws");
		CheckThrows<std::invalid_argument>([&] { physics.OverlapCapsule({ 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, -1.0f, Physics::c_allLayers, found); },
			"The overlap has the radius -1 instead of more than 0.", "a capsule of a negative radius throws");
		ball->transform.SetParent(&box->transform);
		CheckThrows<std::logic_error>([&] { physics.OverlapSphere({ 100.0f, 0.0f, 0.0f }, 1.0f, Physics::c_allLayers, found); }, "has a parent",
			"an overlap throws for a collider with a parent, as a step does");
		ball->transform.SetParent(nullptr);
		ball->transform.position = { 10.0f, 0.0f, 0.0f };
		box->GetComponent<BoxCollider>()->size = { 2.0f, -1.0f, 1.0f };
		CheckThrows<std::invalid_argument>([&] { physics.OverlapSphere({ 100.0f, 0.0f, 0.0f }, 1.0f, Physics::c_allLayers, found); },
			"size (2, -1, 1)", "an overlap throws for a collider that it cannot use, even far from it, as a step does");
		box->GetComponent<BoxCollider>()->size = { 2.0f, 1.0f, 1.0f };
		MeshOf(targets[3].gameObject).mesh = room;
		CheckThrows<std::logic_error>([&] { physics.OverlapSphere({ 100.0f, 0.0f, 0.0f }, 1.0f, Physics::c_allLayers, found); }, "changed its mesh",
			"an overlap throws for a MeshCollider whose mesh changed after it started, even far from it, as a step does");
		MeshOf(targets[3].gameObject).mesh = cube;
		physics.OverlapSphere({ 0.0f, 0.0f, 0.0f }, c_sphereRadius, Physics::c_allLayers, found);
		CheckColliders(found, { box }, "a sphere in the box after its size is valid again");
	}

	// ------------------------------------------------------------------------------------------------------------- Queries against tests of each collider

	// The queries of the module done by testing each collider, in the order in which the module took their game objects: here, the
	// order in which the game objects were made, all with one collider, none removed and each started by the frame after it.
	struct EachCollider
	{
		const std::vector<GameObject*>& gameObjects;
		size_t started;

		static bool Queried(const Physics::Collider* collider, uint32_t layerMask, const Physics::Collider* ignored)
		{
			return collider != ignored && !collider->trigger && collider->GetGameObject().IsActiveInHierarchy() &&
				(layerMask & (1u << collider->layer)) != 0;
		}

		std::optional<Physics::RaycastHit> Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, uint32_t layerMask) const
		{
			std::optional<Physics::RaycastHit> nearest;
			for (size_t i = 0; i < started; i++)
			{
				Physics::Collider* const collider = ColliderOf(gameObjects[i]);
				Physics::RayHit hit;
				if (Queried(collider, layerMask, nullptr) &&
					Physics::CastRay(Physics::GetWorldShape(*collider), origin, direction, nearest ? nearest->distance : maxDistance, hit))
				{
					nearest = Physics::RaycastHit{ collider, origin + direction * hit.distance, hit.normal, hit.distance };
				}
			}
			return nearest;
		}

		std::optional<Physics::SweepHit> Sweep(const Physics::Shape& shape, const Vector3& direction, float maxDistance, uint32_t layerMask,
			const Physics::Collider* ignored) const
		{
			std::optional<Physics::SweepHit> nearest;
			for (size_t i = 0; i < started; i++)
			{
				Physics::Collider* const collider = ColliderOf(gameObjects[i]);
				Physics::CastHit hit;
				if (Queried(collider, layerMask, ignored) &&
					Physics::CastShape(shape, Physics::GetWorldShape(*collider), direction, nearest ? nearest->distance : maxDistance, 0.0f, hit))
				{
					nearest = Physics::SweepHit{ collider, hit.point, hit.normal, hit.distance };
				}
			}
			return nearest;
		}

		std::vector<Physics::Collider*> Overlap(const Physics::Shape& shape, uint32_t layerMask) const
		{
			std::vector<Physics::Collider*> colliders;
			for (size_t i = 0; i < started; i++)
			{
				Physics::Collider* const collider = ColliderOf(gameObjects[i]);
				if (Queried(collider, layerMask, nullptr) && Physics::Overlap(shape, Physics::GetWorldShape(*collider)))
				{
					colliders.push_back(collider);
				}
			}
			return colliders;
		}
	};

	// The shapes of the queries as the module makes them.
	std::array<Vector3, 3> QueryAxes(const Quaternion& rotation)
	{
		const Math::Matrix4x4 matrix = Math::ToMatrix(rotation);
		return { Vector3{ matrix.m[0][0], matrix.m[0][1], matrix.m[0][2] }, Vector3{ matrix.m[1][0], matrix.m[1][1], matrix.m[1][2] },
			Vector3{ matrix.m[2][0], matrix.m[2][1], matrix.m[2][2] } };
	}

	Physics::Shape QuerySphere(const Vector3& center, float radius)
	{
		Physics::Shape shape = {};
		shape.type = Physics::ShapeType::Sphere;
		shape.center = center;
		shape.axes = QueryAxes(c_noRotation);
		shape.radius = radius;
		return shape;
	}

	Physics::Shape QueryBox(const Vector3& center, const Vector3& halfExtents, const Quaternion& rotation)
	{
		Physics::Shape shape = {};
		shape.type = Physics::ShapeType::Box;
		shape.center = center;
		shape.axes = QueryAxes(rotation);
		shape.halfExtents = { halfExtents.x, halfExtents.y, halfExtents.z };
		return shape;
	}

	Physics::Shape QueryCapsule(const Vector3& pointA, const Vector3& pointB, float radius)
	{
		Physics::Shape shape = {};
		shape.type = Physics::ShapeType::Capsule;
		shape.center = (pointA + pointB) * 0.5f;
		shape.axes = QueryAxes(c_noRotation);
		shape.radius = radius;
		const Vector3 segment = pointB - pointA;
		const float length = Math::Length(segment);
		if (length > 0.0f)
		{
			constexpr float c_minElement = 0.57735f;
			const Vector3 axis = segment / length;
			shape.axes[1] = axis;
			shape.axes[2] = Math::Normalize(std::abs(axis.x) >= c_minElement ? Vector3{ axis.y, -axis.x, 0.0f } : Vector3{ 0.0f, axis.z, -axis.y });
			shape.axes[0] = Math::Cross(axis, shape.axes[2]);
			shape.halfHeight = 0.5f * length;
		}
		return shape;
	}

	bool SameHit(const std::optional<Physics::RaycastHit>& a, const std::optional<Physics::RaycastHit>& b)
	{
		return a.has_value() == b.has_value() && (!a || (a->collider == b->collider && SameBits(a->point, b->point) &&
			SameBits(a->normal, b->normal) && std::bit_cast<uint32_t>(a->distance) == std::bit_cast<uint32_t>(b->distance)));
	}

	bool SameHit(const std::optional<Physics::SweepHit>& a, const std::optional<Physics::SweepHit>& b)
	{
		return a.has_value() == b.has_value() && (!a || (a->collider == b->collider && SameBits(a->point, b->point) &&
			SameBits(a->normal, b->normal) && std::bit_cast<uint32_t>(a->distance) == std::bit_cast<uint32_t>(b->distance)));
	}

	// Rays, sweeps and overlaps through a scene of every kind of collider, some moving, some triggers, on several layers, while code
	// moves, resizes, deactivates and adds colliders between the steps, give the same results to the bit as tests of each collider.
	void TestQueriesMatchEachCollider()
	{
		constexpr float c_half = 12.0f;		// Of the cube that the colliders start in.
		constexpr int c_colliders = 150;
		constexpr int c_frames = 4;
		constexpr int c_queries = 40;		// Of each kind, each time.
		constexpr int c_edits = 25;			// Each frame.
		constexpr int c_added = 5;			// Each frame.
		constexpr int c_layers = 4;
		constexpr float c_maxDistance = 60.0f;
		const std::string cube = WriteMesh("QueryCube", BoxMesh({ 0.5f, 0.7f, 0.4f }));
		const std::string room = WriteMesh("QueryRoom", BoxMesh({ 1.5f, 1.0f, 2.0f }));
		const std::string hills = WriteMesh("QueryHills", GridMesh(-6.0f, 6.0f, -6.0f, 6.0f, 6, [](float x, float z) { return std::sin(x) * std::cos(z); }));

		TestWorld scene;
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		std::minstd_rand random(11);
		const auto uniform = [&](float low, float high) { return Uniform(random, low, high); };
		const auto randomRotation = [&] { return Math::QuaternionFromAxisAngle(Math::Normalize(UniformVector(random, 1.0f)), uniform(0.0f, 3.0f)); };
		std::vector<GameObject*> gameObjects;
		const auto addCollider = [&]
		{
			const std::string name = std::format("Collider {}", gameObjects.size());
			const Vector3 position = UniformVector(random, c_half);
			GameObject* gameObject = nullptr;
			constexpr int c_kinds = 9;
			switch (random() % c_kinds)
			{
			case 0:
			case 1:
				gameObject = AddBox(scene.level, name.c_str(), position, { uniform(0.2f, 3.0f), uniform(0.2f, 3.0f), uniform(0.2f, 3.0f) }, random() % 2 == 0,
					randomRotation());
				break;
			case 2:
				gameObject = AddStaticBall(scene.level, name.c_str(), position, uniform(0.1f, 1.5f));
				break;
			case 3:
				gameObject = AddBall(scene.level, name.c_str(), position, uniform(0.1f, 1.5f));
				break;
			case 4:
				gameObject = AddController(scene.level, name.c_str(), position);
				break;
			case 5:
				gameObject = AddMesh(scene.level, name.c_str(), cube, true, position, random() % 2 == 0, randomRotation());
				break;
			case 6:
				gameObject = AddMesh(scene.level, name.c_str(), hills, false, position, false, randomRotation());
				break;
			case 7:
				gameObject = AddMesh(scene.level, name.c_str(), room, false, position, false, randomRotation());
				break;
			default:
				gameObject = AddBox(scene.level, name.c_str(), position, c_unitSize, false, randomRotation());
				ColliderOf(gameObject)->trigger = true;
				break;
			}
			ColliderOf(gameObject)->layer = static_cast<int32_t>(random() % c_layers);
			gameObjects.push_back(gameObject);
		};
		for (int i = 0; i < c_colliders; i++)
		{
			addCollider();
		}
		EachCollider each = { gameObjects, 0 };

		const auto randomMask = [&] { return random() % 3 == 0 ? Physics::c_allLayers : static_cast<uint32_t>(random() % (1u << c_layers)); };
		const auto randomDistance = [&] { return random() % 4 == 0 ? std::numeric_limits<float>::infinity() : uniform(0.0f, c_maxDistance); };
		int queries = 0;
		int differences = 0;
		int hits = 0;
		int overlaps = 0;
		const auto compare = [&](bool same, bool found)
		{
			queries++;
			differences += same ? 0 : 1;
			hits += found ? 1 : 0;
		};
		const auto query = [&]
		{
			std::vector<Physics::Collider*> found;
			for (int i = 0; i < c_queries; i++)
			{
				const Vector3 origin = UniformVector(random, c_half * 1.2f);
				const Vector3 direction = Math::Normalize(UniformVector(random, 1.0f));
				const float distance = randomDistance();
				const uint32_t mask = randomMask();
				const std::optional<Physics::RaycastHit> ray = physics.Raycast(origin, direction, distance, mask);
				compare(SameHit(ray, each.Raycast(origin, direction, distance, mask)), ray.has_value());

				const Physics::Collider* const ignored = random() % 2 == 0 ? nullptr : ColliderOf(gameObjects[random() % each.started]);
				const float radius = uniform(0.1f, 1.0f);
				const std::optional<Physics::SweepHit> sphere = physics.SweepSphere(origin, radius, direction, distance, mask, ignored);
				compare(SameHit(sphere, each.Sweep(QuerySphere(origin, radius), direction, distance, mask, ignored)), sphere.has_value());
				const Vector3 end = origin + Math::Normalize(UniformVector(random, 1.0f)) * uniform(0.0f, 2.0f);
				const std::optional<Physics::SweepHit> capsule = physics.SweepCapsule(origin, end, radius, direction, distance, mask, ignored);
				compare(SameHit(capsule, each.Sweep(QueryCapsule(origin, end, radius), direction, distance, mask, ignored)), capsule.has_value());
				const Vector3 half = { uniform(0.1f, 1.0f), uniform(0.1f, 1.0f), uniform(0.1f, 1.0f) };
				const Quaternion rotation = randomRotation();
				const std::optional<Physics::SweepHit> box = physics.SweepBox(origin, half, rotation, direction, distance, mask, ignored);
				compare(SameHit(box, each.Sweep(QueryBox(origin, half, rotation), direction, distance, mask, ignored)), box.has_value());

				const float overlapRadius = uniform(0.1f, 3.0f);
				physics.OverlapSphere(origin, overlapRadius, mask, found);
				compare(found == each.Overlap(QuerySphere(origin, overlapRadius), mask), !found.empty());
				overlaps += static_cast<int>(found.size());
				const Vector3 overlapHalf = half * 3.0f;
				physics.OverlapBox(origin, overlapHalf, rotation, mask, found);
				compare(found == each.Overlap(QueryBox(origin, overlapHalf, rotation), mask), !found.empty());
				overlaps += static_cast<int>(found.size());
				physics.OverlapCapsule(origin, end, overlapRadius, mask, found);
				compare(found == each.Overlap(QueryCapsule(origin, end, overlapRadius), mask), !found.empty());
				overlaps += static_cast<int>(found.size());
			}
		};

		for (int frame = 0; frame < c_frames; frame++)
		{
			scene.world.Update(c_step);
			each.started = gameObjects.size();
			query();
			for (int edit = 0; edit < c_edits; edit++)
			{
				GameObject* const gameObject = gameObjects[random() % gameObjects.size()];
				Physics::Collider* const collider = ColliderOf(gameObject);
				constexpr int c_kinds = 6;
				switch (random() % c_kinds)
				{
				case 0:
					gameObject->transform.position = gameObject->transform.position + UniformVector(random, 0.05f);
					break;
				case 1:
					gameObject->transform.position = UniformVector(random, c_half);
					break;
				case 2:
					if (BoxCollider* const boxCollider = gameObject->GetComponent<BoxCollider>())
					{
						boxCollider->size = { uniform(0.2f, 3.0f), uniform(0.2f, 3.0f), uniform(0.2f, 3.0f) };
					}
					else if (SphereCollider* const sphereCollider = gameObject->GetComponent<SphereCollider>())
					{
						sphereCollider->radius = uniform(0.1f, 1.5f);
					}
					else
					{
						gameObject->transform.rotation = randomRotation();
					}
					break;
				case 3:
					gameObject->active = !gameObject->active;
					break;
				case 4:
					collider->layer = static_cast<int32_t>(random() % c_layers);
					break;
				default:
					// Boxes and balls can be triggers, unlike controllers and open triangle meshes.
					if (gameObject->GetComponent<BoxCollider>() != nullptr || gameObject->GetComponent<SphereCollider>() != nullptr)
					{
						collider->trigger = !collider->trigger;
					}
					break;
				}
			}
			query();
			for (int i = 0; i < c_added; i++)
			{
				addCollider();
			}
			query();
		}
		Check(differences == 0, std::format("{} of {} queries differ from tests of each collider", differences, queries));
		CheckAbove("the queries that hit or overlap something", hits, queries / 4);
		CheckAbove("the colliders that overlaps find", overlaps, queries / 4);
	}

	void TestNullModuleWithMeshes()
	{
		TestWorld scene(Physics::CreateNullPhysicsModule);
		GameObject* const body = AddMesh(scene.level, "Hull", "Meshes/Missing.mesh", true, { 0.0f, 3.0f, 0.0f }, true);
		AddMesh(scene.level, "Ground", "Meshes/Missing.mesh", false, { 0.0f, 0.0f, 0.0f }, false);
		const std::vector<uint32_t> start = State(scene.level);
		scene.Run(1.0f);
		Check(State(scene.level) == start && MeshOf(body).GetCollisionMesh() == nullptr,
			"the null physics module takes mesh colliders, reads no mesh and moves nothing");
	}

	// ------------------------------------------------------------------------------------------------------------- MeshInstances

	// Gives the game object a MeshInstances of objects at the positions, without rotation and of scale 1 unless given.
	Scene::MeshInstances& AddObjects(GameObject* gameObject, const std::vector<Vector3>& positions, const std::vector<Quaternion>& rotations = {},
		const std::vector<Vector3>& scales = {})
	{
		Scene::MeshInstances* const instances = gameObject->AddComponent<Scene::MeshInstances>();
		instances->positions = positions;
		instances->rotations = rotations.empty() ? std::vector<Quaternion>(positions.size(), c_noRotation) : rotations;
		instances->scales = scales.empty() ? std::vector<Vector3>(positions.size(), c_unitSize) : scales;
		return *instances;
	}

	// A static box of the size at each of the positions from the game object at `position`.
	GameObject* AddBoxes(Level& level, const char* name, const Vector3& position, const Vector3& size, const std::vector<Vector3>& positions)
	{
		GameObject* const gameObject = AddBox(level, name, position, size, false);
		AddObjects(gameObject, positions);
		return gameObject;
	}

	// The shapes of the objects are where the graphics draws them: the matrix of the object times that of the game object, as for
	// a child game object.
	void TestInstancedPlacements()
	{
		constexpr Vector3 c_size = { 1.0f, 0.5f, 2.0f };
		World world;
		GameObject* const gameObject = world.AddLevel().CreateGameObject("Objects");
		gameObject->transform.position = { 1.0f, 2.0f, 3.0f };
		gameObject->transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float> / 2.0f);
		gameObject->transform.scale = { 2.0f, 2.0f, 2.0f };
		BoxCollider* const box = gameObject->AddComponent<BoxCollider>();
		box->size = c_size;
		const Scene::MeshInstances& instances = AddObjects(gameObject, { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, -2.0f } },
			{ c_noRotation, Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 0.7f) }, { c_unitSize, { 0.5f, 2.0f, 1.0f } });

		std::vector<Physics::Placement> placements;
		Physics::GetPlacements(*box, placements);
		Check(placements.size() == 2, "a placement for each object");
		const Math::Matrix4x4 gameObjectMatrix = gameObject->transform.GetWorldMatrix();
		for (uint32_t i = 0; i < placements.size() && i < 2; i++)
		{
			const Physics::Shape shape = Physics::GetWorldShape(*box, placements[i]);
			const Math::Matrix4x4 matrix = instances.GetLocalMatrix(i) * gameObjectMatrix;
			const std::string name = std::format("the box of object {}", i);
			CheckNear(name + ": the center", shape.center, Math::TransformPoint({ 0.0f, 0.0f, 0.0f }, matrix), 1e-5);
			const std::array<float, 3> size = { c_size.x, c_size.y, c_size.z };
			for (int axis = 0; axis < 3; axis++)
			{
				Vector3 local = {};
				(axis == 0 ? local.x : axis == 1 ? local.y : local.z) = 0.5f * size[axis];
				CheckNear(std::format("{}: the half extent along axis {}", name, axis), shape.axes[axis] * shape.halfExtents[axis],
					Math::TransformDirection(local, matrix), 1e-5);
			}
		}

		// The same shape as a root game object of the transform of the placement has, which is its one placement.
		GameObject* const same = world.GetLevels()[0]->CreateGameObject("Same");
		same->transform.position = placements[1].position;
		same->transform.rotation = placements[1].rotation;
		same->transform.scale = placements[1].scale;
		BoxCollider* const sameBox = same->AddComponent<BoxCollider>();
		sameBox->size = c_size;
		const Physics::Shape placed = Physics::GetWorldShape(*box, placements[1]);
		const Physics::Shape root = Physics::GetWorldShape(*sameBox);
		Check(SameBits(placed.center, root.center) && SameBits(placed.axes[0], root.axes[0]) && SameBits(placed.axes[1], root.axes[1]) &&
			SameBits(placed.axes[2], root.axes[2]) && placed.halfExtents == root.halfExtents,
			"the box at a placement is the box of a game object of that transform");
		std::vector<Physics::Placement> own;
		Physics::GetPlacements(*sameBox, own);
		Check(own.size() == 1 && SameBits(own[0].position, same->transform.position) && SameBits(own[0].scale, same->transform.scale) &&
			own[0].rotation.w == same->transform.rotation.w, "a game object without a MeshInstances has its own transform as its one placement");
		CheckThrows<std::logic_error>([&] { Physics::GetWorldShape(*box); }, "at the objects of its MeshInstances",
			"GetWorldShape without a placement throws for a collider at objects");

		// A sphere takes the largest scale of its object times that of the game object, as on a game object.
		GameObject* const balls = world.GetLevels()[0]->CreateGameObject("Balls");
		balls->transform.scale = { 2.0f, 2.0f, 2.0f };
		SphereCollider* const sphere = balls->AddComponent<SphereCollider>();
		sphere->radius = 0.5f;
		AddObjects(balls, { {} }, {}, { { 1.0f, -3.0f, 2.0f } });
		Physics::GetPlacements(*sphere, placements);
		Check(placements.size() == 1 && Physics::GetWorldShape(*sphere, placements[0]).radius == 3.0f,
			"a sphere at an object scales by the largest scale");
	}

	// Rays, sweeps and overlaps find the colliders at the objects and not at the game object, and name the game object.
	void TestInstancedQueries()
	{
		constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		constexpr Vector3 c_down = { 0.0f, -1.0f, 0.0f };
		constexpr Vector3 c_up = { 0.0f, 1.0f, 0.0f };
		constexpr float c_far = 100.0f;
		const std::string cube = WriteMesh("InstancedCube", BoxMesh({ 0.5f, 0.5f, 0.5f }));
		const std::string ground = WriteMesh("InstancedGround", GridMesh(-1.0f, 1.0f, -1.0f, 1.0f, 2, Flat));

		TestWorld scene;
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		GameObject* const before = AddStaticBall(scene.level, "Before", { -10.0f, 0.0f, 0.0f }, 0.5f);
		// Boxes of 1 m at x = 0, 3 and 6, from a game object at x = -3.
		GameObject* const row = AddBoxes(scene.level, "Row", { -3.0f, 0.0f, 0.0f }, c_unitSize,
			{ { 3.0f, 0.0f, 0.0f }, { 6.0f, 0.0f, 0.0f }, { 9.0f, 0.0f, 0.0f } });
		GameObject* const after = AddStaticBall(scene.level, "After", { 12.0f, 0.0f, 0.0f }, 0.5f);
		// Turned a quarter around y and twice as large: objects 2 m long at z = 18 and 16, the second half as high.
		GameObject* const turned = AddBox(scene.level, "Turned", { 0.0f, 0.0f, 20.0f }, c_unitSize, false,
			Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float> / 2.0f));
		turned->transform.scale = { 2.0f, 2.0f, 2.0f };
		AddObjects(turned, { { 1.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f } }, {}, { c_unitSize, { 1.0f, 0.5f, 1.0f } });
		// Convex and triangle meshes at x = 0 and 3, z = -10 and -20.
		GameObject* const hulls = AddMesh(scene.level, "Hulls", cube, true, { 0.0f, 0.0f, -10.0f }, false);
		AddObjects(hulls, { { 0.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f } });
		GameObject* const grounds = AddMesh(scene.level, "Grounds", ground, false, { 0.0f, 0.0f, -20.0f }, false);
		AddObjects(grounds, { { 0.0f, 1.0f, 0.0f }, { 3.0f, 2.0f, 0.0f } });
		scene.world.Update(c_step);

		for (int i = 0; i < 3; i++)
		{
			const float x = 3.0f * static_cast<float>(i);
			CheckHit(physics.Raycast({ x, 5.0f, 0.0f }, c_down, c_far, Physics::c_allLayers), row, { x, 0.5f, 0.0f }, c_up, 4.5f,
				std::format("a ray down onto box {}", i));
		}
		for (int i = 0; i < 2; i++)
		{
			const float x = 3.0f * static_cast<float>(i);
			CheckHit(physics.Raycast({ x, 5.0f, -10.0f }, c_down, c_far, Physics::c_allLayers), hulls, { x, 0.5f, -10.0f }, c_up, 4.5f,
				std::format("a ray down onto hull {}", i));
		}
		CheckHit(physics.Raycast({ 3.0f, 5.0f, -20.0f }, c_down, c_far, Physics::c_allLayers), grounds, { 3.0f, 2.0f, -20.0f }, c_up, 3.0f,
			"a ray down onto the second triangle mesh");
		CheckHit(physics.Raycast({ 0.0f, 5.0f, 18.0f }, c_down, c_far, Physics::c_allLayers), turned, { 0.0f, 1.0f, 18.0f }, c_up, 4.0f,
			"a ray down onto an object of a turned and scaled game object");
		CheckHit(physics.Raycast({ 0.0f, 5.0f, 16.0f }, c_down, c_far, Physics::c_allLayers), turned, { 0.0f, 0.5f, 16.0f }, c_up, 4.5f,
			"a ray down onto a scaled object of a turned and scaled game object");
		Check(!physics.Raycast({ -3.0f, 5.0f, 0.0f }, c_down, c_far, Physics::c_allLayers) &&
			!physics.Raycast({ 0.0f, 5.0f, 20.0f }, c_down, c_far, Physics::c_allLayers), "nothing collides at the game objects themselves");
		Check(!physics.Raycast({ 1.5f, 5.0f, 0.0f }, c_down, c_far, Physics::c_allLayers), "a ray between the objects hits nothing");
		CheckHit(physics.Raycast({ -5.0f, 0.0f, 0.0f }, c_right, c_far, Physics::c_allLayers), row, { -0.5f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
			4.5f, "a ray along the row hits the nearest object");

		const std::optional<Physics::SweepHit> swept = physics.SweepSphere({ 4.5f, 0.0f, 0.0f }, 0.25f, c_right, c_far, Physics::c_allLayers,
			nullptr);
		Check(swept && swept->collider == ColliderOf(row), "a sphere swept along the row hits it");
		if (swept)
		{
			CheckNear("the distance of the sweep to the third box", swept->distance, 0.75, c_skinTolerance);
		}

		std::vector<Physics::Collider*> found;
		physics.OverlapSphere({ 1.5f, 0.0f, 0.0f }, 1.1f, Physics::c_allLayers, found);
		Check(found == std::vector<Physics::Collider*>{ ColliderOf(row) }, "a sphere that touches two objects finds their collider once");
		physics.OverlapBox({ 1.0f, 0.0f, 0.0f }, { 11.6f, 0.2f, 0.2f }, c_noRotation, Physics::c_allLayers, found);
		Check(found == std::vector<Physics::Collider*>{ ColliderOf(before), ColliderOf(row), ColliderOf(after) },
			"a box along the row finds the balls and the collider of the objects once, in the order of their game objects");
		physics.OverlapSphere({ 3.0f, 0.0f, -10.0f }, 0.6f, Physics::c_allLayers, found);
		Check(found == std::vector<Physics::Collider*>{ ColliderOf(hulls) }, "a sphere finds the collider of a hull at an object");

		// The objects go with their game object, also between steps.
		row->transform.position = { -3.0f, 0.0f, 40.0f };
		CheckHit(physics.Raycast({ 3.0f, 5.0f, 40.0f }, c_down, c_far, Physics::c_allLayers), row, { 3.0f, 0.5f, 40.0f }, c_up, 4.5f,
			"a ray onto an object after its game object moved");
		Check(!physics.Raycast({ 3.0f, 5.0f, 0.0f }, c_down, c_far, Physics::c_allLayers), "nothing stays where the objects were");
		row->transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, std::numbers::pi_v<float>);
		CheckHit(physics.Raycast({ -9.0f, 5.0f, 40.0f }, c_down, c_far, Physics::c_allLayers), row, { -9.0f, 0.5f, 40.0f }, c_up, 4.5f,
			"a ray onto an object after its game object turned");
	}

	// Bodies rest on the objects, controllers stand on them and are stopped by them, and each object touches on its own.
	void TestInstancedBodies()
	{
		TestWorld scene;
		AddFloor(scene.level);
		// Steps 2 m wide whose tops are at 1 and 2 m, and a wall in front of the character.
		AddBoxes(scene.level, "Steps", {}, { 2.0f, 1.0f, 2.0f }, { { 0.0f, 0.5f, 5.0f }, { 5.0f, 1.5f, 5.0f } });
		GameObject* const walls = AddBoxes(scene.level, "Walls", { 0.0f, 1.0f, 0.0f }, { 1.0f, 2.0f, 4.0f }, { { 3.0f, 0.0f, -5.0f } });
		GameObject* const box = AddBox(scene.level, "Box", { 5.5f, 4.0f, 5.0f }, { 0.5f, 0.5f, 0.5f }, true);
		GameObject* const ball = AddBall(scene.level, "Ball", { 0.0f, 3.0f, 5.0f }, 0.25f);
		scene.Run(2.0f);
		CheckNear("the height of the box on the higher step", box->transform.position.y, 2.25, c_restingOverlap);
		CheckNear("the height of the ball on the lower step", ball->transform.position.y, 1.25, c_restingOverlap);

		GameObject* const character = AddController(scene.level, "Walker", { 0.0f, c_standingHeight, -5.0f });
		EventLog* const log = Listen(character);
		const Physics::ControllerCollisions blocked = Walk(scene, character, { 2.0f, 0.0f, 0.0f }, 2.0f);
		CheckNear("a controller stops at the wall of an object", character->transform.position.x,
			2.5 - ControllerOf(character).radius - c_defaultSkin, c_skinTolerance);
		Check(blocked.sides && !HitsWith(*log, walls).empty(), "a controller hears the collider of the object that stops it");

		GameObject* const climber = AddController(scene.level, "Climber", { 4.5f, 4.0f, 5.0f });
		Walk(scene, climber, {}, 1.5f);
		Check(ControllerOf(climber).IsGrounded(), "a controller lands on an object");
		CheckNear("the bottom of a controller on the higher step", ControllerBottom(climber), 2.0 + c_defaultSkin, c_skinTolerance);

		// A box that lies across two objects of one collider touches each of them.
		TestWorld events;
		g_events.clear();
		AddBoxes(events.level, "Pair", {}, c_unitSize, { { -0.6f, 0.0f, 0.0f }, { 0.6f, 0.0f, 0.0f } });
		GameObject* const across = AddBox(events.level, "Across", { 0.0f, 1.5f, 0.0f }, { 2.0f, 0.5f, 1.0f }, true);
		Listen(across);
		events.Run(1.0f);
		Check(std::ranges::count(g_events, std::string("Across CollisionEnter Pair")) == 2, "a body hears the collider of each object it touches");
		CheckNear("the height of the box across two objects", across->transform.position.y, 0.75, c_restingOverlap);
	}

	void TestInstancedErrors()
	{
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddObjects(AddBox(scene.level, "Box", { 0.0f, 2.0f, 0.0f }, c_unitSize, true), { { 1.0f, 0.0f, 0.0f } });
			}); }, "has a MeshInstances and a Rigidbody", "a MeshInstances with a Rigidbody and a collider throws");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				GameObject* const body = scene.level.CreateGameObject("Body");
				body->AddComponent<Rigidbody>();
				AddObjects(body, { { 1.0f, 0.0f, 0.0f } });
			}); }, "has a MeshInstances and a Rigidbody", "a MeshInstances with a Rigidbody throws");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddObjects(AddController(scene.level, "Character", { 0.0f, 2.0f, 0.0f }), { { 1.0f, 0.0f, 0.0f } });
			}); }, "has a MeshInstances and a CharacterController", "a MeshInstances with a CharacterController throws");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, { { 1.0f, 0.0f, 0.0f } })->AddComponent<SphereCollider>();
			}); }, "second collider", "two colliders at objects throw");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, { { 1.0f, 0.0f, 0.0f }, {} })->GetComponent<Scene::MeshInstances>()
					->rotations.pop_back();
			}); }, "has 2 positions, 1 rotations and 2 scales", "arrays of other lengths throw when the collider starts");
		CheckThrows<std::logic_error>([] { RunSetUp([](TestWorld& scene)
			{
				AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, {});
			}); }, "has no objects when its collider starts", "a collider that starts at no objects throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, { { 1.0f, 0.0f, 0.0f } })->transform.scale = { 1.0f, 2.0f, 1.0f };
			}); }, "the scale (1, 2, 1), which is not the same along each axis", "a game object whose scale differs along its axes throws");
		CheckThrows<std::invalid_argument>([] { RunSetUp([](TestWorld& scene)
			{
				AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, { { 1.0f, 0.0f, 0.0f } })->GetComponent<Scene::MeshInstances>()
					->rotations[0] = { 0.0f, 0.0f, 0.0f, 2.0f };
			}); }, "which is not of length 1", "an object turned by a rotation that is not of length 1 throws");

		CheckThrows<std::logic_error>([]
			{
				TestWorld scene;
				GameObject* const boxes = AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, { { 1.0f, 0.0f, 0.0f } });
				scene.world.Update(c_step);
				Scene::MeshInstances& instances = *boxes->GetComponent<Scene::MeshInstances>();
				instances.positions.push_back({});
				instances.rotations.push_back(c_noRotation);
				instances.scales.push_back(c_unitSize);
				scene.world.Update(c_step);
			}, "has 2 objects instead of the 1 that physics took", "another number of objects after the start throws");
		CheckThrows<std::logic_error>([]
			{
				TestWorld scene;
				GameObject* const boxes = AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, { { 1.0f, 0.0f, 0.0f } });
				scene.world.Update(c_step);
				boxes->GetComponent<Scene::MeshInstances>()->Destroy();
				scene.world.Update(c_step);
				scene.world.GetModule<Physics::PhysicsModule>().Raycast({ 1.0f, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f, Physics::c_allLayers);
			}, "has no MeshInstances, whose objects physics took", "a removed MeshInstances throws at the next step");
		CheckThrows<std::logic_error>([]
			{
				TestWorld scene;
				GameObject* const boxes = AddBoxes(scene.level, "Boxes", { 0.0f, 2.0f, 0.0f }, c_unitSize, { { 1.0f, 0.0f, 0.0f } });
				scene.world.Update(c_step);
				boxes->AddComponent<Rigidbody>();
				scene.world.Update(c_step);
			}, "has a MeshInstances and a Rigidbody", "a Rigidbody added after the collider started throws");
	}

	// Removing a collider at objects leaves the other bodies.
	void TestInstancedLifetime()
	{
		constexpr Vector3 c_down = { 0.0f, -1.0f, 0.0f };
		TestWorld scene;
		const Physics::PhysicsModule& physics = scene.world.GetModule<Physics::PhysicsModule>();
		GameObject* const before = AddStaticBall(scene.level, "Before", { -3.0f, 0.0f, 0.0f }, 0.5f);
		GameObject* const row = AddBoxes(scene.level, "Row", {}, c_unitSize, { { 0.0f, 0.0f, 3.0f }, { 0.0f, 0.0f, 6.0f } });
		GameObject* const after = AddStaticBall(scene.level, "After", { 3.0f, 0.0f, 0.0f }, 0.5f);
		scene.world.Update(c_step);
		Check(physics.Raycast({ 0.0f, 5.0f, 6.0f }, c_down, 10.0f, Physics::c_allLayers).has_value(), "the objects of the row collide");

		ColliderOf(row)->Destroy();
		scene.world.Update(c_step);
		Check(!physics.Raycast({ 0.0f, 5.0f, 3.0f }, c_down, 10.0f, Physics::c_allLayers) &&
			!physics.Raycast({ 0.0f, 5.0f, 6.0f }, c_down, 10.0f, Physics::c_allLayers), "a removed collider leaves none of its objects");
		const std::optional<Physics::RaycastHit> first = physics.Raycast({ -3.0f, 5.0f, 0.0f }, c_down, 10.0f, Physics::c_allLayers);
		const std::optional<Physics::RaycastHit> last = physics.Raycast({ 3.0f, 5.0f, 0.0f }, c_down, 10.0f, Physics::c_allLayers);
		Check(first && first->collider == ColliderOf(before) && last && last->collider == ColliderOf(after),
			"the colliders before and after it stay");
	}
}

int main()
{
	const char* broadPhaseName = c_broadPhases[0].name;
	// Mesh files that the tests write, removed when they end.
	g_assetRoot = std::filesystem::temp_directory_path() / std::format("PhysicsTests-{}", GetCurrentProcessId());
	struct RemoveAssets
	{
		~RemoveAssets()
		{
			std::error_code ignored;
			std::filesystem::remove_all(g_assetRoot, ignored);
		}
	} removeAssets;
	try
	{
		// With each broad phase, the tests in which colliders start, stop and leave, and pairs start and end.
		for (const BroadPhaseName& broadPhase : c_broadPhases)
		{
			g_broadPhase = broadPhase.kind;
			broadPhaseName = broadPhase.name;
			const int failures = g_failures;
			TestInactive();
			TestEnabled();
			TestControllerEnabled();
			TestRemovalStopsSimulation();
			TestRaycast();
			TestTriggers();
			TestCollisionEvents();
			TestListenerWithAnotherInterface();
			TestEventsAfterRemoval();
			TestEventsEnabled();
			TestChangesDuringEvents();
			TestTurnedBoxCorner();
			TestEventsInOneFrame();
			TestLayers();
			TestTunneling();
			TestImpactPushesDynamicBox();
			TestHeadOnImpact();
			TestTurningImpact();
			TestTurningImpactBetweenEnds();
			TestKinematicImpact();
			TestImpactsSkipLayersAndTriggers();
			TestImpactEvents();
			TestManyImpactsInOneStep();
			TestSweeps();
			TestControllerFallsStandsAndJumps();
			TestControllerSlidesAlongWalls();
			TestControllerAfterCodeMoves();
			TestControllerSlopes();
			TestControllerSteps();
			TestControllerRidesPlatforms();
			TestControllerPushes();
			TestControllerInSimulation();
			TestInvalidSetups();
			TestOneSidedMeshes();
			TestConcaveRules();
			TestMeshQueries();
			TestControllerOnMeshes();
			TestMeshTunneling();
			TestMeshTriggers();
			TestMeshLoading();
			TestOverlaps();
			TestQueriesMatchEachCollider();
			TestInstancedQueries();
			TestInstancedLifetime();
			if (g_failures != failures)
			{
				std::printf("The failures above are with the broad phase \"%s\".\n", broadPhaseName);
			}
		}

		// The others with the default broad phase; TestSameResultsWithEachBroadPhase compares the broad phases on a scene of every kind
		// of pair.
		g_broadPhase = c_broadPhases[0].kind;
		broadPhaseName = c_broadPhases[0].name;
		TestGravity();
		TestBoxComesToRest();
		TestStack();
		TestRestitution();
		TestFriction();
		TestKinematic();
		TestUpright();
		TestWithoutCollider();
		TestScale();
		TestLifetime();
		TestAddOrder();
		TestFixedSteps();
		TestDeterminism();
		TestNullModule();
		TestStats();
		TestEventDeterminism();
		TestRestingContinuous();
		TestSaveAndLoad();
		TestDistance();
		TestTimeOfImpact();
		TestCapsuleShapes();
		TestCastShape();
		TestQuickhull();
		TestHullMass();
		TestHullContacts();
		TestTriangleMeshes();
		TestConcaveGround();
		TestNullModuleWithMeshes();
		TestMeshSurfaceForOtherModules();
		TestInstancedPlacements();
		TestInstancedBodies();
		TestInstancedErrors();
		broadPhaseName = "of each test";
		TestBroadPhases();
		TestSameResultsWithEachBroadPhase();
		TestMeshSameResultsWithEachBroadPhase();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception with the broad phase \"%s\": %s\n", broadPhaseName, exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
