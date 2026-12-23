// Tests the animation layer: curves, clip data and files, asset paths, targets, playback and crossfades through Animator and the
// keyframe animation module, events, track kinds that code adds, levels with an Animator, animator controllers: their data and
// files, transitions, blend trees, layers, masks and events, the sprite track, skeleton clip files and skeleton tracks on skinned
// mesh renderers, and the IK constraints. Prints every failed check and returns 1 if there is one.

#include "TestComponents.h"

#include "..\Plugins\Animation\AnimationModule.h"
#include "..\Plugins\Animation\Animator.h"
#include "..\Plugins\Animation\Clip.h"
#include "..\Plugins\Animation\Controller.h"
#include "..\Plugins\Animation\InverseKinematics.h"
#include "..\Animation\Curve.h"
#include "..\Plugins\Animation\Pose.h"
#include "..\Animation\SkeletonClipFile.h"
#include "..\Plugins\Animation\Tracks.h"
#include "..\Meshes\MeshFile.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\Level.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Scene\World.h"
#include "..\Sprites\Sprite.h"
#include "..\Plugins\Animation\SpriteTrack.h"

#include <process.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
	using Animation::Animator;
	using Animation::Clip;
	using Animation::Controller;
	using Animation::ControllerLayer;
	using Animation::Curve;
	using Animation::EventKey;
	using Animation::Interpolation;
	using Animation::LoadedClip;
	using Animation::TimeRange;
	using Math::Quaternion;
	using Math::Vector2;
	using Math::Vector3;
	using Math::Vector4;
	using Scene::GameObject;
	using Scene::Level;
	using Scene::LevelFile;
	using Scene::World;
	using Testing::g_heard;
	using Testing::Lamp;
	using Testing::Listener;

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

	void CheckNear(const std::string& name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;

		// Written so that NaN fails.
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g, off by %.3g with %.3g allowed\n", location.line(), name.c_str(),
				actual, expected, std::abs(actual - expected), tolerance);
		}
	}

	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		try
		{
			function();
		}
		catch (const TException&)
		{
			thrown = true;
		}
		Check(thrown, expectation, location);
	}

	// The function throws TException with the fragment in its message.
	template <typename TException, typename TFunction>
	void CheckThrowsWith(TFunction function, std::string_view fragment, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		std::string message;
		try
		{
			function();
		}
		catch (const TException& exception)
		{
			thrown = true;
			message = exception.what();
		}
		Check(thrown && message.find(fragment) != std::string::npos, std::format("{}: the message is \"{}\" instead of one with \"{}\"",
			expectation, thrown ? message : "(nothing thrown)", fragment), location);
	}

	void CheckVector(const std::string& name, const Vector3& actual, const Vector3& expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		CheckNear(name + ".x", actual.x, expected.x, tolerance, location);
		CheckNear(name + ".y", actual.y, expected.y, tolerance, location);
		CheckNear(name + ".z", actual.z, expected.z, tolerance, location);
	}

	void CheckQuaternion(const std::string& name, const Quaternion& actual, const Quaternion& expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		CheckNear(name + ".x", actual.x, expected.x, tolerance, location);
		CheckNear(name + ".y", actual.y, expected.y, tolerance, location);
		CheckNear(name + ".z", actual.z, expected.z, tolerance, location);
		CheckNear(name + ".w", actual.w, expected.w, tolerance, location);
	}

	void CheckHeard(const std::vector<std::string>& expected, const std::source_location& location = std::source_location::current())
	{
		std::string actualText;
		for (const std::string& event : g_heard)
		{
			actualText += "[" + event + "] ";
		}
		std::string expectedText;
		for (const std::string& event : expected)
		{
			expectedText += "[" + event + "] ";
		}
		Check(g_heard == expected, std::format("the listeners heard {}instead of {}", actualText, expectedText), location);
		g_heard.clear();
	}

	constexpr float c_deltaSeconds = 0.25f;
	constexpr double c_tolerance = 1e-6;

	// The components of a quarter turn about z, sqrt(1/2) in float.
	constexpr float c_halfSqrt2 = 0.70710677f;
	constexpr Quaternion c_identity = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr Quaternion c_quarterTurn = { 0.0f, 0.0f, c_halfSqrt2, c_halfSqrt2 };
	constexpr Quaternion c_eighthTurn = { 0.0f, 0.0f, 0.38268343f, 0.92387953f };
	constexpr Quaternion c_sixteenthTurn = { 0.0f, 0.0f, 0.19509032f, 0.98078528f };

	std::span<const std::byte> Bytes(std::string_view text)
	{
		return std::as_bytes(std::span(text));
	}

	std::string Text(std::span<const std::byte> bytes)
	{
		return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	}

	std::string ClipText(float length, bool loop, std::string_view tracks)
	{
		return std::format(R"({{"format": "CustomEngine.AnimationClip", "version": 1, "length": {}, "loop": {}, "tracks": [{}]}})",
			length, loop, tracks);
	}

	std::string TransformText(std::string_view target, std::string_view channel, std::string_view interpolation, std::string_view times,
		std::string_view values)
	{
		return std::format(R"({{"kind": "transform", "target": "{}", "channel": "{}", "interpolation": "{}", "times": [{}], "values": [{}]}})",
			target, channel, interpolation, times, values);
	}

	std::string PropertyText(std::string_view target, std::string_view component, std::string_view declaringClass, std::string_view property,
		std::string_view interpolation, std::string_view times, std::string_view values)
	{
		return std::format(R"({{"kind": "property", "target": "{}", "component": "{}", "class": "{}", "property": "{}", "interpolation": "{}", )"
			R"("times": [{}], "values": [{}]}})", target, component, declaringClass, property, interpolation, times, values);
	}

	// A property of the Lamp of the root.
	std::string LampText(std::string_view property, std::string_view interpolation, std::string_view times, std::string_view values)
	{
		return PropertyText("", "Testing::Lamp", "Testing::Lamp", property, interpolation, times, values);
	}

	std::string EventsText(std::string_view events)
	{
		return std::format(R"({{"kind": "event", "events": [{}]}})", events);
	}

	// Moves the root along x from `from` at 0 s to `to` at the end.
	std::string MoveText(float length, bool loop, float from, float to)
	{
		return ClipText(length, loop, TransformText("", "position", "linear", std::format("0, {}", length), std::format("[{}, 0, 0], [{}, 0, 0]", from, to)));
	}

	// Holds the root at x, looping over 1 s.
	std::string HoldText(float x)
	{
		return ClipText(1.0f, true, TransformText("", "position", "step", "0", std::format("[{}, 0, 0]", x)));
	}

	// A clip as people write them, with every kind of track.
	constexpr std::string_view c_sampleClip = R"({
  "format": "CustomEngine.AnimationClip",
  "version": 1,
  "length": 2,
  "loop": true,
  "tracks": [
    {
      "kind": "transform",
      "target": "",
      "channel": "position",
      "interpolation": "linear",
      "times": [0, 1, 2],
      "values": [[0, 0, 0], [0, 1, 0], [0, 0, 0]]
    },
    {
      "kind": "transform",
      "target": "Arm/Hand",
      "channel": "rotation",
      "interpolation": "cubicspline",
      "times": [0, 2],
      "values": [[0, 0, 0, 0], [0, 0, 0, 1], [0, 0, 0, 0], [0, 0, 0, 0], [0, 0, 0.70710677, 0.70710677], [0, 0, 0, 0]]
    },
    {
      "kind": "property",
      "target": "Arm",
      "component": "Testing::Lamp",
      "class": "Testing::Lamp",
      "property": "color",
      "interpolation": "step",
      "times": [0, 0.5],
      "values": [[1, 0, 0, 1], [0, 1, 0, 1]]
    },
    {
      "kind": "event",
      "events": [
        { "time": 0.5, "name": "footstep", "string": "left" },
        { "time": 1.5, "name": "footstep", "string": "right" },
        { "time": 2, "name": "loop" }
      ]
    }
  ]
})";

	// A property track for every type, a parent and a child with properties of the same name, and the scale.
	std::string AllTypesText()
	{
		return ClipText(1.0f, false, LampText("on", "step", "0, 0.5", "true, false") + ", " +
			LampText("level", "step", "0, 1", "-3, 7") + ", " +
			LampText("count", "step", "0", "4000000000") + ", " +
			LampText("brightness", "cubicspline", "0, 1", "0, 0, 1, -1, 4, 0") + ", " +
			LampText("uv", "linear", "0, 1", "[0, 0], [1, 2]") + ", " +
			LampText("offset", "step", "0.25", "[1, 2, 3]") + ", " +
			LampText("color", "linear", "0, 1", "[0, 0, 0, 0], [1, 1, 1, 1]") + ", " +
			LampText("turn", "linear", "0, 1", "[0, 0, 0, 1], [0, 0, 0.70710677, 0.70710677]") + ", " +
			PropertyText("", "Testing::Child", "Testing::Parent", "shared", "step", "0", "5") + ", " +
			PropertyText("", "Testing::Child", "Testing::Child", "shared", "linear", "0, 1", "0, 6") + ", " +
			TransformText("", "scale", "step", "0", "[2, 2, 2]"));
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("AnimationTests-{}-{}", _getpid(), s_count++))
		{
			std::filesystem::create_directories(path);
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		inline static int s_count = 0;
		const std::filesystem::path path;
	};

	void WriteText(const std::filesystem::path& path, std::string_view text)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	// A world with the keyframe animation module, whose asset root is a temporary folder, and a level with the game object "Root".
	struct Stage
	{
		Stage()
		{
			std::unique_ptr<Animation::AnimationModule> module = Animation::CreateKeyframeAnimationModule(folder.path);
			animation = module.get();
			world.AddModule(std::move(module));
		}

		void Write(std::string_view path, std::string_view text) const
		{
			WriteText(folder.path / path, text);
		}

		GameObject* Create(std::string name, GameObject* parent)
		{
			GameObject* const gameObject = level.CreateGameObject(std::move(name));
			gameObject->transform.SetParent(&parent->transform);
			return gameObject;
		}

		void Frame(float deltaSeconds = c_deltaSeconds)
		{
			world.Update(deltaSeconds);
		}

		TemporaryFolder folder;
		World world;
		Animation::AnimationModule* animation = nullptr;
		Level& level = world.AddLevel();
		GameObject* const root = level.CreateGameObject("Root");
	};

	Listener* AddListener(GameObject* gameObject, std::string label)
	{
		Listener* const listener = gameObject->AddComponent<Listener>();
		listener->label = std::move(label);
		return listener;
	}

	// ---------------------------------------------------------------------------------------------------------------- Curves

	void TestStepAndLinear()
	{
		const Curve<float> step(Interpolation::Step, { 0.5f, 1.0f, 2.0f }, { 10.0f, 20.0f, 30.0f });
		CheckNear("step before the first key", step.Sample(0.0f), 10.0, 0.0);
		CheckNear("step at the first key", step.Sample(0.5f), 10.0, 0.0);
		CheckNear("step between keys", step.Sample(0.75f), 10.0, 0.0);
		CheckNear("step at a key", step.Sample(1.0f), 20.0, 0.0);
		CheckNear("step just before a key", step.Sample(1.999f), 20.0, 0.0);
		CheckNear("step at the last key", step.Sample(2.0f), 30.0, 0.0);
		CheckNear("step after the last key", step.Sample(3.0f), 30.0, 0.0);

		const Curve<float> line(Interpolation::Linear, { 0.5f, 2.5f }, { 0.0f, 10.0f });
		CheckNear("linear before the first key", line.Sample(0.0f), 0.0, 0.0);
		CheckNear("linear between", line.Sample(1.0f), 2.5, c_tolerance);
		CheckNear("linear in the middle", line.Sample(1.5f), 5.0, c_tolerance);
		CheckNear("linear at the last key", line.Sample(2.5f), 10.0, 0.0);
		CheckNear("linear after the last key", line.Sample(4.0f), 10.0, 0.0);

		const Curve<Vector2> plane(Interpolation::Linear, { 0.0f, 1.0f }, { { 1.0f, 1.0f }, { 3.0f, 5.0f } });
		const Vector2 uv = plane.Sample(0.25f);
		Check(uv.x == 1.5f && uv.y == 2.0f, "a Vector2 is linear in each component");
		const Curve<Vector3> space(Interpolation::Linear, { 0.0f, 2.0f }, { { 0.0f, 0.0f, 0.0f }, { 2.0f, 4.0f, -6.0f } });
		CheckVector("a linear Vector3", space.Sample(0.5f), { 0.5f, 1.0f, -1.5f }, c_tolerance);
		const Curve<Vector4> color(Interpolation::Linear, { 0.0f, 1.0f }, { { 0.0f, 0.0f, 0.0f, 0.0f }, { 4.0f, 8.0f, -4.0f, 1.0f } });
		const Vector4 mixed = color.Sample(0.75f);
		Check(mixed.x == 3.0f && mixed.y == 6.0f && mixed.z == -3.0f && mixed.w == 0.75f, "a Vector4 is linear in each component");

		const Curve<float> single(Interpolation::Linear, { 1.0f }, { 7.0f });
		Check(single.Sample(0.0f) == 7.0f && single.Sample(5.0f) == 7.0f, "one key holds at every time");

		const Curve<int32_t> integers(Interpolation::Step, { 0.0f, 1.0f }, { 5, -7 });
		Check(integers.Sample(0.99f) == 5 && integers.Sample(1.0f) == -7, "integers step");
		const Curve<bool> flags(Interpolation::Step, { 0.0f, 0.5f }, { true, false });
		Check(flags.Sample(0.25f) && !flags.Sample(0.5f), "bools step");
		const Curve<uint32_t> counts(Interpolation::Step, { 0.0f }, { 4000000000u });
		Check(counts.Sample(3.0f) == 4000000000u, "unsigned integers hold");
	}

	void TestCubicSpline()
	{
		// Hand-computed from glTF 2.0, appendix C, with the key interval 2 multiplying the tangents.
		const Curve<float> curve(Interpolation::CubicSpline, { 0.0f, 2.0f }, { 0.0f, 0.0f, 1.0f, -1.0f, 4.0f, 0.0f });
		CheckNear("cubic at a quarter", curve.Sample(0.5f), 1.0, c_tolerance);
		CheckNear("cubic in the middle", curve.Sample(1.0f), 2.5, c_tolerance);
		CheckNear("cubic at three quarters", curve.Sample(1.5f), 3.75, c_tolerance);
		Check(curve.Sample(0.0f) == 0.0f && curve.Sample(2.0f) == 4.0f, "the keys of a cubic spline take their values as they are");
		Check(curve.Sample(9.0f) == 4.0f, "a cubic spline holds after the last key");

		const Curve<float> overflowing(Interpolation::CubicSpline, { 0.0f, 1.0f }, { 0.0f, 3e38f, 3e38f, -3e38f, 3e38f, 0.0f });
		CheckThrowsWith<std::runtime_error>([&] { overflowing.Sample(0.5f); }, "not finite at 0.5 s", "a cubic spline that overflows throws");
	}

	void TestQuaternionCurves()
	{
		const Curve<Quaternion> slerp(Interpolation::Linear, { 0.0f, 1.0f }, { c_identity, c_quarterTurn });
		CheckQuaternion("slerp in the middle", slerp.Sample(0.5f), c_eighthTurn, c_tolerance);
		CheckQuaternion("slerp at a quarter, which a normalized line would miss", slerp.Sample(0.25f), c_sixteenthTurn, c_tolerance);

		const Quaternion negated = { 0.0f, 0.0f, -c_halfSqrt2, -c_halfSqrt2 };
		const Curve<Quaternion> shortPath(Interpolation::Linear, { 0.0f, 1.0f }, { c_identity, negated });
		CheckQuaternion("slerp takes the shorter arc", shortPath.Sample(0.5f), c_eighthTurn, c_tolerance);

		const Quaternion zero = { 0.0f, 0.0f, 0.0f, 0.0f };
		const Curve<Quaternion> cubic(Interpolation::CubicSpline, { 0.0f, 1.0f }, { zero, c_identity, zero, zero, c_quarterTurn, zero });
		CheckQuaternion("a cubic quaternion is normalized", cubic.Sample(0.5f), c_eighthTurn, c_tolerance);
		const Quaternion quarter = cubic.Sample(0.25f);
		CheckNear("the length of a cubic quaternion", std::sqrt(quarter.x * quarter.x + quarter.y * quarter.y + quarter.z * quarter.z + quarter.w * quarter.w),
			1.0, c_tolerance);

		const Quaternion flipped = { 0.0f, 0.0f, 0.0f, -1.0f };
		const Curve<Quaternion> throughZero(Interpolation::CubicSpline, { 0.0f, 1.0f }, { zero, c_identity, zero, zero, flipped, zero });
		CheckThrowsWith<std::runtime_error>([&] { throughZero.Sample(0.5f); }, "too close to 0", "a cubic quaternion through 0 throws");
	}

	void TestCurveChecks()
	{
		const float nan = std::numeric_limits<float>::quiet_NaN();
		const float infinity = std::numeric_limits<float>::infinity();
		Check(!Curve<float>::Check(Interpolation::Linear, { 0.0f, 1.0f }, { 1.0f, 2.0f }), "valid keys pass");
		Check(Curve<float>::Check(Interpolation::Linear, {}, {}).has_value(), "no keys");
		Check(Curve<float>::Check(Interpolation::CubicSpline, { 0.0f }, { 0.0f, 0.0f, 0.0f }).has_value(), "a cubic spline with one key");
		Check(Curve<float>::Check(Interpolation::Step, { 0.0f, 0.0f }, { 1.0f, 2.0f }).has_value(), "equal times");
		Check(Curve<float>::Check(Interpolation::Step, { 1.0f, 0.5f }, { 1.0f, 2.0f }).has_value(), "decreasing times");
		Check(Curve<float>::Check(Interpolation::Step, { -1.0f }, { 1.0f }).has_value(), "a negative time");
		Check(Curve<float>::Check(Interpolation::Step, { nan }, { 1.0f }).has_value(), "a time that is NaN");
		Check(Curve<float>::Check(Interpolation::Step, { infinity }, { 1.0f }).has_value(), "an infinite time");
		Check(Curve<float>::Check(Interpolation::Linear, { 0.0f, 1.0f }, { 1.0f }).has_value(), "fewer values than keys");
		Check(Curve<float>::Check(Interpolation::CubicSpline, { 0.0f, 1.0f }, { 1.0f, 2.0f }).has_value(), "a cubic spline without tangents");
		Check(Curve<float>::Check(Interpolation::Linear, { 0.0f }, { infinity }).has_value(), "an infinite value");
		Check(Curve<Vector3>::Check(Interpolation::Linear, { 0.0f }, { { 0.0f, nan, 0.0f } }).has_value(), "a vector with NaN");
		Check(Curve<bool>::Check(Interpolation::Linear, { 0.0f }, { true }).has_value(), "linear bools");
		Check(Curve<int32_t>::Check(Interpolation::CubicSpline, { 0.0f, 1.0f }, { 0, 0, 0, 0, 0, 0 }).has_value(), "cubic integers");
		Check(Curve<uint32_t>::Check(Interpolation::Linear, { 0.0f }, { 1u }).has_value(), "linear unsigned integers");
		Check(Curve<Quaternion>::Check(Interpolation::Step, { 0.0f }, { { 0.0f, 0.0f, 0.0f, 2.0f } }).has_value(), "a quaternion of length 2");
		const Quaternion tangent = { 5.0f, 5.0f, 5.0f, 5.0f };
		Check(!Curve<Quaternion>::Check(Interpolation::CubicSpline, { 0.0f, 1.0f }, { tangent, c_identity, tangent, tangent, c_quarterTurn, tangent }),
			"the tangents of quaternions have any length");
		CheckThrows<std::runtime_error>([] { Curve<float>(Interpolation::Linear, { 1.0f, 0.0f }, { 0.0f, 0.0f }); },
			"the constructor throws for keys that Check rejects");
	}

	// ---------------------------------------------------------------------------------------------------------------- Clip data

	void TestClipRoundTrip()
	{
		const Clip sample = Clip::Load(Bytes(c_sampleClip));
		Check(sample.GetLength() == 2.0f && sample.IsLooping() && sample.GetTracks().size() == 4, "the sample clip loads");
		const std::vector<std::byte> saved = sample.Save();
		Check(Clip::Load(saved).Save() == saved, "a saved clip loads and saves to the same text");
		Check(sample.Save() == saved, "saving twice gives the same text");

		const std::string allTypes = AllTypesText();
		const std::vector<std::byte> allSaved = Clip::Load(Bytes(allTypes)).Save();
		Check(Clip::Load(allSaved).Save() == allSaved, "a clip with every type saves and loads the same");

		Clip made(1.5f, false);
		made.AddTrack(std::make_unique<Animation::TransformTrack>("Arm", Animation::TransformChannel::Scale,
			Curve<Vector3>(Interpolation::Linear, { 0.0f, 1.5f }, { { 1.0f, 1.0f, 1.0f }, { 2.0f, 0.5f, 1.0f } })));
		made.AddTrack(std::make_unique<Animation::PropertyTrack>("", "Testing::Child", "Testing::Parent", "shared",
			Curve<float>(Interpolation::CubicSpline, { 0.0f, 1.0f }, { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f })));
		made.AddTrack(std::make_unique<Animation::EventTrack>(std::vector<EventKey>{ { 0.5f, "hit", int32_t{ 3 } }, { 1.0f, "swing", 1.5f },
			{ 1.0f, "say", std::string("hi") }, { 1.5f, "end", std::monostate() } }));
		const std::vector<std::byte> madeSaved = made.Save();
		const Clip reloaded = Clip::Load(madeSaved);
		Check(reloaded.Save() == madeSaved, "a clip made in code saves and loads the same");

		std::vector<const EventKey*> events;
		reloaded.GetTracks()[2]->FindEvents({ 0.0f, 1.5f, true }, events);
		Check(events.size() == 4 && std::get<int32_t>(events[0]->argument) == 3 && std::get<float>(events[1]->argument) == 1.5f &&
			std::get<std::string>(events[2]->argument) == "hi" && std::holds_alternative<std::monostate>(events[3]->argument),
			"the arguments of events keep their types");

		CheckThrows<std::runtime_error>([] { Clip(-1.0f, false); }, "a negative length");
		CheckThrows<std::runtime_error>([] { Clip(std::numeric_limits<float>::infinity(), false); }, "an infinite length");
		CheckThrows<std::runtime_error>([] { Clip(0.0f, true); }, "a looping clip of length 0");
		CheckThrows<std::runtime_error>([&] { made.AddTrack(std::make_unique<Animation::EventTrack>(std::vector<EventKey>{ { 2.0f, "late", {} } })); },
			"a track with a key after the end");
		CheckThrows<std::runtime_error>([] { Animation::TransformTrack("", Animation::TransformChannel::Rotation, Curve<Vector3>(Interpolation::Step, { 0.0f }, { Vector3{} })); },
			"a rotation with a curve of Vector3 values");
		CheckThrows<std::runtime_error>([] { Animation::TransformTrack("Arm//Hand", Animation::TransformChannel::Position, Curve<Vector3>(Interpolation::Step, { 0.0f }, { Vector3{} })); },
			"a target with an empty name");
		CheckThrows<std::runtime_error>([] { Animation::PropertyTrack("", "Testing::Parent", "Testing::Child", "shared", Curve<float>(Interpolation::Step, { 0.0f }, { 0.0f })); },
			"a class that is not a parent of the component");
		CheckThrows<std::runtime_error>([] { Animation::PropertyTrack("", "Testing::Lamp", "Testing::Lamp", "on", Curve<float>(Interpolation::Step, { 0.0f }, { 0.0f })); },
			"a curve of another type than the property");
		CheckThrows<std::runtime_error>([] { Animation::EventTrack({ { 1.0f, "b", {} }, { 0.5f, "a", {} } }); }, "events out of order");
		CheckThrows<std::runtime_error>([] { Animation::EventTrack({ { 0.0f, "a", std::numeric_limits<float>::infinity() } }); },
			"an infinite float argument");
	}

	void TestClipErrors()
	{
		struct LoadError
		{
			std::string text;
			std::string fragment;
		};
		const auto one = [](std::string_view track) { return ClipText(1.0f, false, track); };
		const auto position = [&](std::string_view interpolation, std::string_view times, std::string_view values)
		{
			return one(TransformText("", "position", interpolation, times, values));
		};
		const std::string onTrack = ClipText(1.0f, false, "");
		const std::vector<LoadError> errors = {
			{ "not JSON", "JSON line 1" },
			{ "[]", "Clip data, the root: it is not an object" },
			{ R"({"format": "Other", "version": 1, "length": 1, "loop": false, "tracks": []})", "the format is not \"CustomEngine.AnimationClip\"" },
			{ R"({"version": 1, "length": 1, "loop": false, "tracks": []})", "\"format\" is missing" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 2, "length": 1, "loop": false, "tracks": []})", "the version is 2 instead of 1" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": "1", "length": 1, "loop": false, "tracks": []})", "the version is not 1" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "loop": false, "tracks": []})", "\"length\" is missing" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": -1, "loop": false, "tracks": []})", "the length -1 s is not a finite time from 0" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": 1e39, "loop": false, "tracks": []})", "\"length\" is not a number that a float holds" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": 1, "loop": "yes", "tracks": []})", "\"loop\" is not a bool" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": 0, "loop": true, "tracks": []})", "a looping clip has the length 0" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": 1, "loop": false})", "\"tracks\" is missing" },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": 1, "loop": false, "tracks": {}})", "\"tracks\" is not an array" },
			{ one("1"), "Clip data, tracks[0]: it is not an object" },
			{ one(R"({"target": ""})"), "tracks[0]: \"kind\" is missing" },
			{ one(R"({"kind": "sprite"})"), "there is no track kind \"sprite\"" },
			{ ClipText(1.0f, false, TransformText("", "position", "step", "0", "[0, 0, 0]") + ", " + R"({"kind": "sprite"})"), "tracks[1]: there is no track kind" },
			{ position("step", "0, 2", "[0, 0, 0], [0, 0, 0]"), "a key is at 2 s, after the end of the clip at 1 s" },
			{ position("step", "1, 0.5", "[0, 0, 0], [0, 0, 0]"), "times[1] is 0.5, which is not after times[0]" },
			{ position("step", "0, 0", "[0, 0, 0], [0, 0, 0]"), "times[1] is 0, which is not after times[0]" },
			{ position("step", "-1", "[0, 0, 0]"), "times[0] is -1, which is not a finite time from 0" },
			{ position("step", "1e39", "[0, 0, 0]"), "times[0] is not a number that a float holds" },
			{ position("step", "\"0\"", "[0, 0, 0]"), "times[0] is not a number that a float holds" },
			{ position("step", "0", "[0, 1e39, 0]"), "values[0] is not an array of 3 numbers that floats hold" },
			{ position("step", "0", "[0, 0]"), "values[0] is not an array of 3 numbers that floats hold" },
			{ position("step", "0, 1", "[0, 0, 0]"), "there are 1 values for 2 keys instead of 2" },
			{ position("cubicspline", "0, 1", "[0, 0, 0], [0, 0, 0]"), "there are 2 values for 2 keys instead of 6" },
			{ position("cubicspline", "0", "[0, 0, 0], [0, 0, 0], [0, 0, 0]"), "there are 1 keys instead of at least 2" },
			{ position("step", "", ""), "there are 0 keys instead of at least 1" },
			{ position("smooth", "0", "[0, 0, 0]"), "the interpolation \"smooth\" is not step, linear or cubicspline" },
			{ one(TransformText("", "rotation", "step", "0", "[0, 0, 0]")), "values[0] is not an array of 4 numbers that floats hold" },
			{ one(TransformText("", "rotation", "step", "0", "[0, 0, 0, 2]")), "values[0] is a quaternion of the squared length 4 instead of 1" },
			{ one(TransformText("", "size", "step", "0", "[0, 0, 0]")), "the channel \"size\" is not position, rotation or scale" },
			{ one(TransformText("Arm//Hand", "position", "step", "0", "[0, 0, 0]")), "the target \"Arm//Hand\" has an empty name" },
			{ one(TransformText("/Arm", "position", "step", "0", "[0, 0, 0]")), "the target \"/Arm\" has an empty name" },
			{ one(TransformText("Arm/", "position", "step", "0", "[0, 0, 0]")), "the target \"Arm/\" has an empty name" },
			{ one(LampText("on", "linear", "0", "true")), "bools and integers take step interpolation only" },
			{ one(LampText("level", "cubicspline", "0, 1", "0, 0, 0, 0, 0, 0")), "bools and integers take step interpolation only" },
			{ one(LampText("on", "step", "0", "1")), "values[0] is not a bool" },
			{ one(LampText("level", "step", "0", "1.5")), "values[0] is not an integer from -2147483648 to 2147483647" },
			{ one(LampText("count", "step", "0", "-1")), "values[0] is not an integer from 0 to 4294967295" },
			{ one(LampText("brightness", "step", "0", "true")), "values[0] is not a number that a float holds" },
			{ one(LampText("label", "step", "0", "\"text\"")), "Testing::Lamp::label is a string, which tracks do not animate" },
			{ one(LampText("target", "step", "0", "null")), "Testing::Lamp::target is a pointer, which tracks do not animate" },
			{ one(LampText("missing", "step", "0", "0")), "Testing::Lamp declares no property missing" },
			{ one(PropertyText("", "Testing::Missing", "Testing::Missing", "x", "step", "0", "0")), "there is no component type Testing::Missing" },
			{ one(PropertyText("", "Scene::GameObject", "Scene::GameObject", "active", "step", "0", "true")), "there is no component type Scene::GameObject" },
			{ one(PropertyText("", "Testing::Parent", "Testing::Child", "shared", "step", "0", "0")), "Testing::Child is not Testing::Parent or one of its parents" },
			{ one(R"({"kind": "property", "target": "", "component": "Testing::Lamp", "property": "on"})"), "\"class\" is missing" },
			{ one(R"({"kind": "event", "events": {}})"), "\"events\" is not an array" },
			{ one(EventsText("1")), "tracks[0].events[0]: it is not an object" },
			{ one(EventsText(R"({"time": 0})")), "tracks[0].events[0]: \"name\" is missing" },
			{ one(EventsText(R"({"name": "a"})")), "tracks[0].events[0]: \"time\" is missing" },
			{ one(EventsText(R"({"time": 0, "name": "a"}, {"time": 0, "name": "b", "string": "x", "int": 1})")),
				"tracks[0].events[1]: there is more than one of \"string\", \"float\" and \"int\"" },
			{ one(EventsText(R"({"time": 0, "name": "a", "int": 3000000000})")), "\"int\" is not an integer from -2147483648 to 2147483647" },
			{ one(EventsText(R"({"time": 0, "name": "a", "float": 1e39})")), "\"float\" is not a number that a float holds" },
			{ one(EventsText(R"({"time": 0, "name": "a", "string": 5})")), "\"string\" is not a string" },
			{ one(EventsText(R"({"time": 0.5, "name": "a"}, {"time": 0.25, "name": "b"})")), "tracks[0]: events[1] is at 0.25 s, before events[0]" },
			{ one(EventsText(R"({"time": -1, "name": "a"})")), "events[0] is at -1 s, which is not a finite time from 0" },
			{ one(EventsText(R"({"time": 2, "name": "a"})")), "a key is at 2 s, after the end of the clip at 1 s" },
		};
		for (const LoadError& error : errors)
		{
			CheckThrowsWith<std::runtime_error>([&] { Clip::Load(Bytes(error.text)); }, error.fragment, "loading " + error.text);
		}
		Check(Clip::Load(Bytes(onTrack)).GetTracks().empty(), "a clip without tracks loads");
		Check(Clip::Load(Bytes(R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": 0, "loop": false, "tracks": [], "note": 1})")).GetLength() == 0.0f,
			"a clip of length 0 that does not loop loads, and members of other names are ignored");
	}

	void TestTruncatedClip()
	{
		const std::vector<std::byte> data = Clip::Load(Bytes(c_sampleClip)).Save();
		size_t wrong = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			bool thrown = false;
			try
			{
				Clip::Load(std::span(data).first(size));
			}
			catch (const std::runtime_error&)
			{
				thrown = true;
			}
			wrong += thrown ? 0 : 1;
		}
		Check(wrong == 0, std::format("{} of the {} shortened data load", wrong, data.size()));
	}

	void TestCorruptedClip()
	{
		constexpr int c_corruptions = 5000;
		constexpr int c_maxChangedBytes = 4;
		constexpr unsigned c_seed = 12345;

		// The game objects and the component that the sample clip animates.
		World world;
		Level& level = world.AddLevel();
		GameObject* const root = level.CreateGameObject("Root");
		GameObject* const arm = level.CreateGameObject("Arm");
		arm->transform.SetParent(&root->transform);
		arm->AddComponent<Lamp>();
		level.CreateGameObject("Hand")->transform.SetParent(&arm->transform);
		Animation::Pose pose;
		std::vector<const EventKey*> events;

		const std::vector<std::byte> data = Clip::Load(Bytes(c_sampleClip)).Save();
		std::mt19937 random(c_seed);
		std::uniform_int_distribution<size_t> position(0, data.size() - 1);
		std::uniform_int_distribution<int> byteValue(0, std::numeric_limits<uint8_t>::max());
		std::uniform_int_distribution<int> changedBytes(1, c_maxChangedBytes);
		int loaded = 0;
		int rejected = 0;
		int failedSamples = 0;
		std::string otherErrors;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			std::vector<std::byte> corrupted = data;
			for (int changed = changedBytes(random); changed > 0; changed--)
			{
				corrupted[position(random)] = static_cast<std::byte>(byteValue(random));
			}
			try
			{
				const Clip clip = Clip::Load(corrupted);
				loaded++;
				try
				{
					// What the module does with a clip: sample every track over the clip, write the pose and find the events.
					for (const float fraction : { 0.0f, 0.25f, 0.5f, 1.0f })
					{
						for (const std::unique_ptr<Animation::Track>& track : clip.GetTracks())
						{
							track->Sample(clip.GetLength() * fraction, 1.0f, *root, pose);
						}
						pose.Apply();
					}
					events.clear();
					for (const std::unique_ptr<Animation::Track>& track : clip.GetTracks())
					{
						track->FindEvents({ 0.0f, clip.GetLength(), true }, events);
					}
				}
				catch (const std::runtime_error&)
				{
					failedSamples++;
					pose.Clear();
				}
			}
			catch (const std::runtime_error&)
			{
				rejected++;
			}
			catch (const std::exception& exception)
			{
				otherErrors += std::string(exception.what()) + "; ";
			}
		}
		Check(otherErrors.empty(), "corrupted data throws only std::runtime_error, not " + otherErrors);
		Check(loaded > 0 && rejected > 0 && loaded + rejected == c_corruptions,
			std::format("of {} corrupted data, {} load and {} are rejected", c_corruptions, loaded, rejected));
		std::printf("corrupted clips: %d loaded, %d rejected, %d of the loaded failed to sample\n", loaded, rejected, failedSamples);
	}

	void TestClipFile()
	{
		const TemporaryFolder folder;
		WriteText(folder.path / "sample.json", c_sampleClip);
		Check(Clip::LoadFile(folder.path / "sample.json").Save() == Clip::Load(Bytes(c_sampleClip)).Save(), "a clip file loads like its data");
		CheckThrowsWith<std::runtime_error>([&] { Clip::LoadFile(folder.path / "missing.json"); }, "missing.json", "a missing file throws with its path");
		WriteText(folder.path / "broken.json", R"({"format": "CustomEngine.AnimationClip", "version": 1, "length": 1, "loop": false, "tracks": [{"kind": "sprite"}]})");
		CheckThrowsWith<std::runtime_error>([&] { Clip::LoadFile(folder.path / "broken.json"); }, "broken.json, tracks[0]: there is no track kind",
			"errors in a file name the file and the place");
		WriteText(folder.path / "large.json", std::string(Json::c_maxTextBytes + 1, ' '));
		CheckThrowsWith<std::runtime_error>([&] { Clip::LoadFile(folder.path / "large.json"); }, "more than the", "a file that JSON reading rejects for its size");
	}

	// ---------------------------------------------------------------------------------------------------------------- Asset paths

	void TestAssetPath()
	{
		const std::filesystem::path root = "Assets root";
		Check(Scene::AssetFilePath(root, "a.json") == root / "a.json", "a file at the root");
		Check(Scene::AssetFilePath(root, "Clips/Sub/Run.anim.json") == root / "Clips" / "Sub" / "Run.anim.json", "folders and dots in names");
		Check(Scene::AssetFilePath(root, "\xED\x95\x9C/a b.json") == root / std::filesystem::path(u8"\uD55C") / "a b.json", "UTF-8 and spaces inside names");
		for (const std::string_view allowed : { "COM10.json", "CONSOLE.json", "LPT.json", "a..b.json", " leading.json" })
		{
			Check(Scene::AssetFilePath(root, allowed) == root / allowed, std::format("\"{}\" is allowed", allowed));
		}

		const std::vector<std::string_view> rejected = { "", "/Clips/a.json", "\\Clips\\a.json", "Clips\\a.json", "C:/a.json", "C:a.json",
			"//server/share/a.json", "\\\\server\\share\\a.json", "\\\\?\\C:\\a.json", "\\\\.\\COM1", "../a.json", "Clips/../../a.json",
			"Clips/..", "./a.json", "Clips/./a.json", ".", "..", "Clips//a.json", "Clips/", "Clips/a.", "Clips/a ", "a.json:stream",
			"CON", "con.json", "Clips/NUL.txt", "aux", "PRN.anim.json", "COM1", "lpt9.json", "COM\xC2\xB9.json", "LPT\xC2\xB3",
			"a*.json", "a?.json", "a\".json", "a<b.json", "a>b.json", "a|b.json", "a\tb.json", "a\x1F.json", std::string_view("a\0.json", 7),
			"bad\xFF.json", "\xC0\xAF.json", "\xED\xA0\x80.json", "cut\xE2\x82" };
		for (const std::string_view path : rejected)
		{
			CheckThrows<std::runtime_error>([&] { Scene::AssetFilePath(root, path); }, std::format("\"{}\" is rejected", path));
		}
		CheckThrowsWith<std::runtime_error>([&] { Scene::AssetFilePath(root, "Clips/../a.json"); }, "\"Clips/../a.json\"", "the message has the path");
	}

	// ---------------------------------------------------------------------------------------------------------------- Targets

	void TestFindTarget()
	{
		World world;
		Level& level = world.AddLevel();
		GameObject* const root = level.CreateGameObject("Root");
		GameObject* const arm = level.CreateGameObject("Arm");
		arm->transform.SetParent(&root->transform);
		GameObject* const hand = level.CreateGameObject("Hand");
		hand->transform.SetParent(&arm->transform);
		GameObject* const otherArm = level.CreateGameObject("Arm");
		otherArm->transform.SetParent(&root->transform);
		level.CreateGameObject("Claw")->transform.SetParent(&otherArm->transform);

		Check(Animation::FindTarget(*root, "") == root, "\"\" is the root");
		Check(Animation::FindTarget(*root, "Arm") == arm, "a child, the first of two of the same name");
		Check(Animation::FindTarget(*root, "Arm/Hand") == hand, "a grandchild");
		Check(Animation::FindTarget(*root, "Arm/Claw") == nullptr, "only the first child of a name is followed");
		Check(Animation::FindTarget(*root, "Missing") == nullptr && Animation::FindTarget(*root, "Arm/Hand/Finger") == nullptr, "missing game objects");
		Check(Animation::FindTarget(*arm, "Hand") == hand, "relative to the game object it starts from");
	}

	void TestTargetsInPlayback()
	{
		Stage stage;
		GameObject* const arm = stage.Create("Arm", stage.root);
		GameObject* const hand = stage.Create("Hand", arm);
		Testing::Child* const child = stage.root->AddComponent<Testing::Child>();
		stage.Write("targets.json", ClipText(1.0f, true, TransformText("", "position", "step", "0", "[1, 0, 0]") + ", " +
			TransformText("Arm/Hand", "position", "step", "0", "[2, 0, 0]") + ", " +
			TransformText("Missing", "position", "step", "0", "[3, 0, 0]") + ", " +
			PropertyText("", "Testing::Child", "Testing::Parent", "shared", "step", "0", "5") + ", " +
			PropertyText("", "Testing::Child", "Testing::Child", "shared", "step", "0", "6") + ", " +
			PropertyText("Arm", "Testing::Child", "Testing::Child", "shared", "step", "0", "7")));
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("targets.json");
		stage.Frame();
		Check(stage.root->transform.position.x == 1.0f && hand->transform.position.x == 2.0f, "the root and a descendant are animated");
		Check(arm->transform.position.x == 0.0f, "a game object without a track is not");
		Check(static_cast<Testing::Parent&>(*child).shared == 5.0f && child->shared == 6.0f, "a property and the one of the same name in the parent");
	}

	// ---------------------------------------------------------------------------------------------------------------- Playback

	void TestAllTypesPlayback()
	{
		Stage stage;
		stage.Write("all.json", AllTypesText());
		Lamp* const lamp = stage.root->AddComponent<Lamp>();
		Testing::Child* const child = stage.root->AddComponent<Testing::Child>();
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("all.json");
		stage.Frame(0.5f);
		Check(!lamp->on && lamp->level == -3 && lamp->count == 4000000000u, "the bool and the integers");
		CheckNear("the cubic float", lamp->brightness, 2.25, c_tolerance);
		Check(lamp->uv.x == 0.5f && lamp->uv.y == 1.0f, "the Vector2");
		Check(lamp->offset.x == 1.0f && lamp->offset.y == 2.0f && lamp->offset.z == 3.0f, "the Vector3");
		Check(lamp->color.x == 0.5f && lamp->color.w == 0.5f, "the Vector4");
		CheckQuaternion("the quaternion", lamp->turn, c_eighthTurn, c_tolerance);
		Check(static_cast<Testing::Parent&>(*child).shared == 5.0f && child->shared == 3.0f, "the properties of the same name");
		Check(stage.root->transform.scale.x == 2.0f && stage.root->transform.scale.z == 2.0f, "the scale");
		Check(lamp->label.empty() && lamp->target == nullptr, "what no track animates stays");
	}

	void TestLoopAndOnce()
	{
		Stage stage;
		stage.Write("loop.json", MoveText(1.0f, true, 0.0f, 1.0f));
		stage.Write("once.json", MoveText(1.0f, false, 0.0f, 1.0f));
		Animator* const animator = stage.root->AddComponent<Animator>();
		Check(animator->GetClipPath().empty(), "no clip before Play");
		animator->Play("loop.json");
		Check(animator->GetClipPath() == "loop.json" && animator->GetTime() == 0.0f, "Play starts at 0");
		for (const float expected : { 0.25f, 0.5f, 0.75f, 0.0f, 0.25f })
		{
			stage.Frame();
			Check(animator->GetTime() == expected && stage.root->transform.position.x == expected,
				std::format("a looping clip at {} s instead of {} s", animator->GetTime(), expected));
		}

		animator->Play("once.json");
		for (const float expected : { 0.25f, 0.5f, 0.75f, 1.0f, 1.0f })
		{
			stage.Frame();
			Check(animator->GetTime() == expected && stage.root->transform.position.x == expected,
				std::format("a clip that does not loop at {} s instead of {} s", animator->GetTime(), expected));
		}

		animator->speed = -1.0f;
		animator->Play("loop.json");
		for (const float expected : { 0.75f, 0.5f, 0.25f, 0.0f, 0.75f })
		{
			stage.Frame();
			Check(animator->GetTime() == expected && stage.root->transform.position.x == expected,
				std::format("a looping clip backwards at {} s instead of {} s", animator->GetTime(), expected));
		}
		animator->Play("once.json");
		stage.Frame();
		Check(animator->GetTime() == 0.0f, "a clip that does not loop stops at 0 backwards");
		animator->SetTime(1.0f);
		stage.Frame();
		Check(animator->GetTime() == 0.75f, "and plays backwards from its end");

		animator->speed = 2.0f;
		animator->Play("loop.json");
		stage.Frame();
		Check(animator->GetTime() == 0.5f, "the speed scales the time");
		animator->speed = 0.0f;
		stage.Frame();
		Check(animator->GetTime() == 0.5f, "the speed 0 holds the time");
	}

	void TestCrossFade()
	{
		Stage stage;
		for (int x = 0; x <= 4; x++)
		{
			stage.Write(std::format("{}.json", x), HoldText(static_cast<float>(x)));
		}
		Animator* const animator = stage.root->AddComponent<Animator>();
		const auto x = [&] { return stage.root->transform.position.x; };

		animator->Play("0.json");
		stage.Frame();
		animator->CrossFade("1.json", 1.0f);
		Check(animator->GetClipPath() == "1.json" && animator->GetTime() == 0.0f, "CrossFade chooses the new clip at 0 s");
		for (const float expected : { 0.25f, 0.5f, 0.75f, 1.0f, 1.0f })
		{
			stage.Frame();
			CheckNear("the position over a crossfade", x(), expected, c_tolerance);
		}
		Check(animator->GetTime() == 0.25f, "the new clip moved from the start of the crossfade");

		animator->speed = 2.0f;
		animator->CrossFade("0.json", 1.0f);
		stage.Frame();
		CheckNear("a crossfade twice as fast", x(), 0.5, c_tolerance);
		animator->speed = -2.0f;
		stage.Frame();
		CheckNear("a crossfade backwards progresses with the absolute speed", x(), 0.0, c_tolerance);
		animator->speed = 1.0f;

		animator->Play("0.json");
		stage.Frame();
		animator->CrossFade("1.json", 1.0f);
		stage.Frame();
		stage.Frame();
		animator->CrossFade("2.json", 1.0f);
		stage.Frame();
		CheckNear("a crossfade during a crossfade starts from the weights of then", x(), 0.375 * 1.0 + 0.25 * 2.0, c_tolerance);
		stage.Frame();
		stage.Frame();
		stage.Frame();
		CheckNear("and ends with the last clip", x(), 2.0, c_tolerance);

		// The fifth clip stops the one with the smallest weight, 1.json; stopping the oldest would give 2.64.
		animator->Play("0.json");
		stage.Frame();
		for (const char* path : { "1.json", "2.json", "3.json", "4.json" })
		{
			animator->CrossFade(path, 1.0f);
			stage.Frame();
		}
		CheckNear("at most c_maxCrossFadeClips clips", x(), 109.0 / 55.0, 1e-5);

		animator->CrossFade("3.json", 0.0f);
		stage.Frame();
		CheckNear("a crossfade of 0 s is Play", x(), 3.0, 0.0);
		CheckThrows<std::invalid_argument>([&] { animator->CrossFade("1.json", -1.0f); }, "a negative crossfade");
		CheckThrows<std::invalid_argument>([&] { animator->CrossFade("1.json", std::numeric_limits<float>::quiet_NaN()); }, "a crossfade of NaN");
		CheckThrows<std::invalid_argument>([&] { animator->CrossFade("1.json", std::numeric_limits<float>::infinity()); }, "an endless crossfade");
		Check(animator->GetClipPath() == "3.json", "a crossfade that throws changes nothing");
	}

	void TestCrossFadeCoverage()
	{
		Stage stage;
		stage.Write("move.json", HoldText(0.0f));
		stage.Write("grow.json", ClipText(1.0f, true, TransformText("", "position", "step", "0", "[1, 0, 0]") + ", " +
			TransformText("", "scale", "step", "0", "[2, 2, 2]")));
		Lamp* const lamp = stage.root->AddComponent<Lamp>();
		lamp->brightness = 7.0f;
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("move.json");
		stage.Frame();
		Check(stage.root->transform.scale.x == 1.0f, "a target that no playing clip covers is not written");
		animator->CrossFade("grow.json", 1.0f);
		stage.Frame();
		CheckNear("a target that both clips cover blends", stage.root->transform.position.x, 0.25, c_tolerance);
		CheckVector("a target that one clip covers takes its value", stage.root->transform.scale, { 2.0f, 2.0f, 2.0f }, 0.0);
		Check(lamp->brightness == 7.0f, "a property that no clip covers stays");
	}

	void TestBlendTypes()
	{
		Stage stage;
		stage.Write("a.json", ClipText(1.0f, true, LampText("on", "step", "0", "true") + ", " + LampText("level", "step", "0", "3") + ", " +
			LampText("count", "step", "0", "10") + ", " + LampText("brightness", "step", "0", "0") + ", " + LampText("uv", "step", "0", "[0, 0]") + ", " +
			LampText("color", "step", "0", "[0, 0, 0, 0]") + ", " + LampText("turn", "step", "0", "[0, 0, 0, 1]")));
		// The turn of b is the quarter turn with the opposite sign, which blends like the quarter turn.
		stage.Write("b.json", ClipText(1.0f, true, LampText("on", "step", "0", "false") + ", " + LampText("level", "step", "0", "9") + ", " +
			LampText("count", "step", "0", "20") + ", " + LampText("brightness", "step", "0", "4") + ", " + LampText("uv", "step", "0", "[4, 8]") + ", " +
			LampText("color", "step", "0", "[4, 4, 4, 4]") + ", " + LampText("turn", "step", "0", "[0, 0, -0.70710677, -0.70710677]")));
		Lamp* const lamp = stage.root->AddComponent<Lamp>();
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("a.json");
		stage.Frame();
		animator->CrossFade("b.json", 1.0f);

		stage.Frame();
		Check(lamp->on && lamp->level == 3 && lamp->count == 10, "the larger weight chooses bools and integers");
		CheckNear("a float blends", lamp->brightness, 1.0, c_tolerance);
		Check(lamp->uv.x == 1.0f && lamp->uv.y == 2.0f && lamp->color.x == 1.0f && lamp->color.w == 1.0f, "vectors blend");
		const Vector4 expected = Math::Normalize(Vector4{ 0.0f, 0.0f, 0.25f * c_halfSqrt2, 0.75f + 0.25f * c_halfSqrt2 });
		CheckQuaternion("quaternions blend on the same hemisphere", lamp->turn, { expected.x, expected.y, expected.z, expected.w }, c_tolerance);

		stage.Frame();
		Check(lamp->on && lamp->level == 3 && lamp->count == 10, "equal weights choose the clip that played first");
		CheckQuaternion("the halfway turn", lamp->turn, c_eighthTurn, c_tolerance);

		stage.Frame();
		Check(!lamp->on && lamp->level == 9 && lamp->count == 20, "the new clip wins with the larger weight");
	}

	void TestInactiveAndDestroyed()
	{
		Stage stage;
		stage.Write("loop.json", MoveText(1.0f, true, 0.0f, 1.0f));
		GameObject* const arm = stage.Create("Arm", stage.root);
		Animator* const animator = arm->AddComponent<Animator>();
		animator->Play("loop.json");
		stage.Frame();
		Check(animator->GetTime() == 0.25f, "the animator plays");
		arm->active = false;
		stage.Frame();
		Check(animator->GetTime() == 0.25f, "an inactive game object stops the time");
		arm->active = true;
		stage.root->active = false;
		stage.Frame();
		Check(animator->GetTime() == 0.25f, "an inactive ancestor stops the time");
		stage.root->active = true;
		stage.Frame();
		Check(animator->GetTime() == 0.5f && arm->transform.position.x == 0.5f, "and it goes on once active again");

		arm->transform.position.x = 9.0f;
		animator->Destroy();
		stage.Frame();
		Check(arm->transform.position.x == 9.0f, "a destroyed animator does not write its pose");
		stage.Frame();
		Check(arm->GetComponent<Animator>() == nullptr, "the world deleted it and the module forgot it");
	}

	void TestBeforeStart()
	{
		Stage stage;
		stage.Write("loop.json", MoveText(1.0f, true, 0.0f, 1.0f));
		stage.root->transform.position.x = 5.0f;
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("loop.json");
		Check(animator->GetTime() == 0.0f && stage.root->transform.position.x == 5.0f, "Play before Start writes nothing");
		stage.Frame();
		Check(animator->GetTime() == 0.25f && stage.root->transform.position.x == 0.25f, "the frame that starts the animator plays it");

		World bare;
		GameObject* const alone = bare.AddLevel().CreateGameObject("Alone");
		Animator* const orphan = alone->AddComponent<Animator>();
		CheckThrows<std::logic_error>([&] { orphan->Play("loop.json"); }, "Play in a world without an animation module");
		CheckThrows<std::logic_error>([&] { bare.Update(c_deltaSeconds); }, "Start in a world without an animation module");
	}

	void TestSetTime()
	{
		Stage stage;
		stage.Write("loop.json", ClipText(1.0f, true, TransformText("", "position", "linear", "0, 1", "[0, 0, 0], [1, 0, 0]") + ", " +
			EventsText(R"({"time": 0.5, "name": "half"})")));
		stage.Write("once.json", MoveText(1.0f, false, 0.0f, 1.0f));
		AddListener(stage.root, "L");
		Animator* const animator = stage.root->AddComponent<Animator>();
		CheckThrows<std::logic_error>([&] { animator->GetTime(); }, "GetTime before Play");
		CheckThrows<std::logic_error>([&] { animator->SetTime(0.0f); }, "SetTime before Play");

		animator->Play("loop.json");
		animator->SetTime(0.75f);
		Check(animator->GetTime() == 0.75f, "SetTime moves the clip");
		stage.Frame();
		CheckHeard({});
		animator->SetTime(0.5f);
		stage.Frame();
		CheckHeard({ "L half - loop.json 1" });
		Check(stage.root->transform.position.x == 0.75f, "the frame after SetTime plays from there");
		animator->SetTime(1.0f);
		Check(animator->GetTime() == 0.0f, "the end of a looping clip is its start");
		CheckThrows<std::invalid_argument>([&] { animator->SetTime(1.5f); }, "a time after the end");
		CheckThrows<std::invalid_argument>([&] { animator->SetTime(-0.25f); }, "a negative time");
		CheckThrows<std::invalid_argument>([&] { animator->SetTime(std::numeric_limits<float>::quiet_NaN()); }, "a time that is NaN");
		animator->Play("once.json");
		animator->SetTime(1.0f);
		Check(animator->GetTime() == 1.0f, "the end of a clip that does not loop");
	}

	void TestPlayErrors()
	{
		{
			Stage stage;
			stage.Write("loop.json", MoveText(1.0f, true, 0.0f, 1.0f));
			stage.Write("broken.json", "{");
			Animator* const animator = stage.root->AddComponent<Animator>();
			animator->Play("loop.json");
			stage.Frame();
			CheckThrowsWith<std::runtime_error>([&] { animator->Play("missing.json"); }, "missing.json", "a missing clip");
			CheckThrowsWith<std::runtime_error>([&] { animator->Play("../loop.json"); }, "../loop.json", "a path out of the asset root");
			CheckThrowsWith<std::runtime_error>([&] { animator->Play("broken.json"); }, "JSON line", "a clip that is not JSON");
			CheckThrows<std::runtime_error>([&] { animator->CrossFade("missing.json", 1.0f); }, "a crossfade to a missing clip");
			Check(animator->GetClipPath() == "loop.json" && animator->GetTime() == 0.25f, "Play and CrossFade that throw change nothing");
		}
		{
			Stage stage;
			stage.Write("loop.json", MoveText(1.0f, true, 0.0f, 1.0f));
			Animator* const animator = stage.root->AddComponent<Animator>();
			animator->Play("loop.json");
			animator->speed = std::numeric_limits<float>::infinity();
			CheckThrowsWith<std::invalid_argument>([&] { stage.Frame(); }, "\"Root\"", "a speed that makes the time not finite");
		}
	}

	void TestClipCache()
	{
		Stage stage;
		stage.Write("loop.json", MoveText(1.0f, true, 0.0f, 1.0f));
		const Animation::LoadedClip first = stage.animation->LoadClip("loop.json");
		stage.Write("loop.json", MoveText(2.0f, true, 0.0f, 1.0f));
		const Animation::LoadedClip second = stage.animation->LoadClip("loop.json");
		Check(first.clip == second.clip && first.path.data() == second.path.data() && first.path == "loop.json", "a clip loads once and is shared");
		Check(second.clip->GetLength() == 1.0f, "the shared clip is the one loaded first");
		CheckThrows<std::runtime_error>([&] { stage.animation->LoadClip("./loop.json"); }, "another spelling of the path is rejected");
	}

	void TestZeroLengthAndSpeedZero()
	{
		Stage stage;
		stage.Write("pose.json", ClipText(0.0f, false, TransformText("", "position", "step", "0", "[3, 0, 0]") + ", " +
			EventsText(R"({"time": 0, "name": "pose"})")));
		stage.Write("loop.json", ClipText(1.0f, true, EventsText(R"({"time": 0, "name": "start"})")));
		AddListener(stage.root, "L");
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("pose.json");
		stage.Frame();
		CheckHeard({ "L pose - pose.json 1" });
		Check(stage.root->transform.position.x == 3.0f && animator->GetTime() == 0.0f, "a clip of length 0 is a pose");
		stage.Frame();
		CheckHeard({});

		animator->speed = 0.0f;
		animator->Play("loop.json");
		stage.Frame();
		CheckHeard({ "L start - loop.json 1" });
		stage.Frame();
		CheckHeard({});
	}

	// ---------------------------------------------------------------------------------------------------------------- Events

	// Loops over 1 s, moving the root along x from 0 to 1.
	std::string EventClipText()
	{
		return ClipText(1.0f, true, TransformText("", "position", "linear", "0, 1", "[0, 0, 0], [1, 0, 0]") + ", " +
			EventsText(R"({"time": 0, "name": "start"}, {"time": 0.25, "name": "quarter", "string": "q"}, )"
				R"({"time": 0.5, "name": "half", "float": 1.5}, {"time": 1, "name": "end", "int": -3})"));
	}

	std::string OtherClipText()
	{
		return ClipText(1.0f, true, EventsText(R"({"time": 0, "name": "b0"}, {"time": 0.25, "name": "b1"})"));
	}

	struct EventStage : Stage
	{
		EventStage()
		{
			Write("events.json", EventClipText());
			Write("other.json", OtherClipText());
			g_heard.clear();
		}
	};

	void TestEventsForward()
	{
		EventStage stage;
		Listener* const listener = AddListener(stage.root, "L");
		AddListener(stage.Create("Arm", stage.root), "Child");
		Animator* const animator = stage.root->AddComponent<Animator>();
		std::vector<float> positions;
		listener->onEvent = [&](const Animation::AnimationEvent&) { positions.push_back(stage.root->transform.position.x); };
		animator->Play("events.json");

		stage.Frame();
		CheckHeard({ "L start - events.json 1", "L quarter s:q events.json 1" });
		Check(positions == std::vector<float>{ 0.25f, 0.25f }, "events come after the pose of the frame is written");
		stage.Frame();
		CheckHeard({ "L half f:1.5 events.json 1" });
		stage.Frame();
		CheckHeard({});
		stage.Frame();
		CheckHeard({ "L end i:-3 events.json 1", "L start - events.json 1" });
		stage.Frame();
		CheckHeard({ "L quarter s:q events.json 1" });
	}

	void TestEventsBackward()
	{
		EventStage stage;
		AddListener(stage.root, "L");
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->speed = -1.0f;
		animator->Play("events.json");
		stage.Frame();
		CheckHeard({ "L start - events.json 1", "L end i:-3 events.json 1" });
		stage.Frame();
		CheckHeard({ "L half f:1.5 events.json 1" });
		stage.Frame();
		CheckHeard({ "L quarter s:q events.json 1" });
		stage.Frame();
		CheckHeard({ "L start - events.json 1", "L end i:-3 events.json 1" });
		stage.Frame();
		CheckHeard({});
		stage.Frame();
		CheckHeard({ "L half f:1.5 events.json 1" });
	}

	void TestEventOrder()
	{
		EventStage stage;
		stage.Write("line.json", ClipText(1.0f, false,
			EventsText(R"({"time": 0.25, "name": "a"}, {"time": 0.5, "name": "x1"}, {"time": 0.5, "name": "x2"})") + ", " +
			EventsText(R"({"time": 0.125, "name": "w"}, {"time": 0.5, "name": "y"}, {"time": 0.75, "name": "c"})")));
		AddListener(stage.root, "L");
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("line.json");
		stage.Frame(1.0f);
		CheckHeard({ "L w - line.json 1", "L a - line.json 1", "L x1 - line.json 1", "L x2 - line.json 1", "L y - line.json 1", "L c - line.json 1" });
		animator->SetTime(1.0f);
		animator->speed = -1.0f;
		stage.Frame(1.0f);
		CheckHeard({ "L c - line.json 1", "L y - line.json 1", "L x2 - line.json 1", "L x1 - line.json 1", "L a - line.json 1", "L w - line.json 1" });
	}

	void TestLapsAndEnds()
	{
		EventStage stage;
		stage.Write("fast.json", ClipText(0.125f, true, EventsText(R"({"time": 0.0625, "name": "tick"})")));
		stage.Write("once.json", ClipText(0.5f, false, EventsText(R"({"time": 0, "name": "a"}, {"time": 0.5, "name": "b"})")));
		AddListener(stage.root, "L");
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("fast.json");
		stage.Frame(1.0625f);
		CheckHeard(std::vector<std::string>(Animation::c_maxLapsPerFrame, "L tick - fast.json 1"));
		Check(animator->GetTime() == 0.0625f, "the time moves on fully past the laps that send events");

		animator->Play("once.json");
		stage.Frame();
		CheckHeard({ "L a - once.json 1" });
		stage.Frame();
		CheckHeard({ "L b - once.json 1" });
		stage.Frame();
		stage.Frame();
		CheckHeard({});
	}

	void TestCrossFadeEvents()
	{
		EventStage stage;
		AddListener(stage.root, "L");
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("events.json");
		stage.Frame();
		CheckHeard({ "L start - events.json 1", "L quarter s:q events.json 1" });
		animator->CrossFade("other.json", 1.0f);
		stage.Frame();
		CheckHeard({ "L half f:1.5 events.json 0.75", "L b0 - other.json 0.25", "L b1 - other.json 0.25" });
		stage.Frame();
		CheckHeard({});
		stage.Frame();
		CheckHeard({ "L end i:-3 events.json 0.25", "L start - events.json 0.25" });
		stage.Frame();
		CheckHeard({ "L b0 - other.json 1" });
	}

	void TestEventChanges()
	{
		{
			EventStage stage;
			Listener* const first = AddListener(stage.root, "L1");
			Listener* const second = AddListener(stage.root, "L2");
			first->onEvent = [&](const Animation::AnimationEvent&) { second->Destroy(); };
			stage.root->AddComponent<Animator>()->Play("events.json");
			stage.Frame();
			CheckHeard({ "L1 start - events.json 1", "L1 quarter s:q events.json 1" });
		}
		{
			EventStage stage;
			Listener* const first = AddListener(stage.root, "L1");
			AddListener(stage.root, "L2");
			int calls = 0;
			first->onEvent = [&](const Animation::AnimationEvent&)
			{
				if (calls++ == 0)
				{
					stage.root->active = false;
				}
			};
			stage.root->AddComponent<Animator>()->Play("events.json");
			stage.Frame();
			CheckHeard({ "L1 start - events.json 1" });
			stage.root->active = true;
			stage.Frame();
			CheckHeard({ "L1 half f:1.5 events.json 1", "L2 half f:1.5 events.json 1" });
		}
		{
			EventStage stage;
			Listener* const first = AddListener(stage.root, "L1");
			AddListener(stage.root, "L2");
			Animator* const animator = stage.root->AddComponent<Animator>();
			first->onEvent = [&](const Animation::AnimationEvent&) { animator->Destroy(); };
			animator->Play("events.json");
			stage.Frame();
			CheckHeard({ "L1 start - events.json 1" });
			stage.Frame();
			CheckHeard({});
		}
		{
			EventStage stage;
			Listener* const first = AddListener(stage.root, "L1");
			Animator* const animator = stage.root->AddComponent<Animator>();
			int calls = 0;
			first->onEvent = [&](const Animation::AnimationEvent&)
			{
				if (calls++ == 0)
				{
					AddListener(stage.root, "L3");
					animator->Play("other.json");
				}
			};
			animator->Play("events.json");
			stage.Frame();
			CheckHeard({ "L1 start - events.json 1", "L1 quarter s:q events.json 1" });
			stage.Frame();
			CheckHeard({ "L1 b0 - other.json 1", "L3 b0 - other.json 1", "L1 b1 - other.json 1", "L3 b1 - other.json 1" });
		}
	}

	// ---------------------------------------------------------------------------------------------------------------- Determinism

	std::vector<std::string> Run()
	{
		EventStage stage;
		stage.Write("move.json", MoveText(0.75f, true, -1.0f, 3.0f));
		AddListener(stage.root, "L");
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->speed = 1.3f;
		animator->Play("events.json");
		std::vector<std::string> results;
		const float frames[] = { 0.016f, 0.033f, 0.1f, 0.0071f, 0.25f, 0.4f, 0.016f, 0.9f, 0.05f, 0.016f };
		for (size_t frame = 0; frame < std::size(frames); frame++)
		{
			if (frame == 2)
			{
				animator->CrossFade("move.json", 0.3f);
			}
			if (frame == 6)
			{
				animator->speed = -0.7f;
				animator->CrossFade("other.json", 0.2f);
			}
			stage.Frame(frames[frame]);
			const Vector3& position = stage.root->transform.position;
			results.push_back(std::format("{} {} {} {}", position.x, position.y, position.z, animator->GetTime()));
			results.insert(results.end(), g_heard.begin(), g_heard.end());
			g_heard.clear();
		}
		return results;
	}

	void TestDeterminism()
	{
		const std::vector<std::string> first = Run();
		Check(first == Run(), "the same world with the same frame times gives the same results");
	}

	// ---------------------------------------------------------------------------------------------------------------- Levels

	void TestLevelRoundTrip()
	{
		Stage stage;
		stage.Write("loop.json", MoveText(1.0f, true, 0.0f, 1.0f));
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->speed = -1.5f;
		animator->Play("loop.json");
		const std::vector<std::byte> data = LevelFile::Save(stage.level);
		Check(Text(data).find("\"speed\"") != std::string::npos, "the level has the speed");
		const Level& loaded = LevelFile::Load(stage.world, data);
		Animator* const loadedAnimator = loaded.GetGameObjects()[0]->GetComponent<Animator>();
		Check(loadedAnimator != nullptr && loadedAnimator->speed == -1.5f && loadedAnimator->GetClipPath().empty(),
			"the speed loads and what played does not");
		Check(LevelFile::Save(loaded) == data, "a level with an Animator saves and loads the same");
		stage.Frame();
	}

	// ---------------------------------------------------------------------------------------------------------------- Track kinds

	// A track kind that a game adds: holds the brightness of the Lamp of the root.
	class BrightnessTrack final : public Animation::Track
	{
	public:
		static constexpr std::string_view c_kind = "test.brightness";

		explicit BrightnessTrack(float value) : m_value(value) {}

		static std::unique_ptr<Track> Read(const Animation::JsonNode& node)
		{
			return std::make_unique<BrightnessTrack>(node.GetFloat("value"));
		}

		std::string_view GetKind() const override { return c_kind; }
		float GetLastKeyTime() const override { return 0.0f; }

		void Sample(float, float weight, GameObject& root, Animation::Pose& pose) const override
		{
			if (Lamp* const lamp = root.GetComponent<Lamp>())
			{
				pose.Add(lamp->brightness, m_value, weight);
			}
		}

		void Write(Json::Object& members) const override
		{
			members.push_back({ "value", m_value });
		}

	private:
		float m_value;
	};

	void TestTrackKinds()
	{
		Animation::RegisterTrackKind(std::string(BrightnessTrack::c_kind), &BrightnessTrack::Read);
		CheckThrows<std::logic_error>([] { Animation::RegisterTrackKind(std::string(BrightnessTrack::c_kind), &BrightnessTrack::Read); },
			"a kind registers once");
		CheckThrows<std::logic_error>([] { Animation::RegisterTrackKind("transform", &BrightnessTrack::Read); }, "the kinds of the engine are taken");

		Stage stage;
		const std::string text = ClipText(1.0f, true, R"({"kind": "test.brightness", "value": 6})");
		const std::vector<std::byte> saved = Clip::Load(Bytes(text)).Save();
		Check(Clip::Load(saved).Save() == saved, "a clip with an added kind saves and loads the same");
		stage.Write("bright.json", text);
		Lamp* const lamp = stage.root->AddComponent<Lamp>();
		stage.root->AddComponent<Animator>()->Play("bright.json");
		stage.Frame();
		Check(lamp->brightness == 6.0f, "an added kind animates");
		CheckThrowsWith<std::runtime_error>([] { Clip::Load(Bytes(ClipText(1.0f, false, R"({"kind": "test.brightness"})"))); },
			"tracks[0]: \"value\" is missing", "an added kind reads with the errors of the engine");
	}

	// ---------------------------------------------------------------------------------------------------------------- Controllers

	// A controller as people write them, with every kind of parameter, condition, blend tree and layer, in the form Save writes.
	constexpr std::string_view c_sampleController = R"({
  "format": "CustomEngine.AnimatorController",
  "version": 1,
  "parameters": [
    {
      "name": "speed",
      "type": "float",
      "value": 0
    },
    {
      "name": "moveX",
      "type": "float",
      "value": 0
    },
    {
      "name": "moveY",
      "type": "float",
      "value": 1
    },
    {
      "name": "aiming",
      "type": "bool",
      "value": false
    },
    {
      "name": "combo",
      "type": "int",
      "value": 0
    },
    {
      "name": "jump",
      "type": "trigger",
      "value": false
    }
  ],
  "layers": [
    {
      "name": "Base",
      "blending": "override",
      "weight": 1,
      "mask": [],
      "defaultState": "Idle",
      "states": [
        {
          "name": "Idle",
          "speed": 1,
          "clip": "Idle.json",
          "transitions": [
            {
              "to": "Move",
              "duration": 0.25,
              "conditions": [
                {
                  "parameter": "speed",
                  "mode": "greater",
                  "threshold": 0.1
                }
              ]
            },
            {
              "to": "Strafe",
              "duration": 0.25,
              "conditions": [
                {
                  "parameter": "aiming",
                  "mode": "true"
                }
              ]
            }
          ]
        },
        {
          "name": "Move",
          "speed": 1,
          "blendTree": {
            "type": "1d",
            "parameter": "speed",
            "children": [
              {
                "clip": "Walk.json",
                "threshold": 0
              },
              {
                "clip": "Run.json",
                "threshold": 1
              }
            ]
          },
          "transitions": [
            {
              "to": "Idle",
              "duration": 0.25,
              "conditions": [
                {
                  "parameter": "speed",
                  "mode": "less",
                  "threshold": 0.1
                }
              ]
            }
          ]
        },
        {
          "name": "Strafe",
          "speed": 1.5,
          "blendTree": {
            "type": "2d",
            "parameters": ["moveX", "moveY"],
            "children": [
              {
                "clip": "StrafeLeft.json",
                "position": [-1, 0]
              },
              {
                "clip": "StrafeRight.json",
                "position": [1, 0]
              },
              {
                "clip": "Walk.json",
                "position": [0, 1]
              }
            ]
          },
          "transitions": [
            {
              "to": "Idle",
              "duration": 0.25,
              "conditions": [
                {
                  "parameter": "aiming",
                  "mode": "false"
                }
              ]
            }
          ]
        },
        {
          "name": "Jump",
          "speed": 1,
          "clip": "Jump.json",
          "transitions": [
            {
              "to": "Idle",
              "duration": 0.1,
              "exitTime": 1,
              "conditions": [
                {
                  "parameter": "combo",
                  "mode": "notEquals",
                  "threshold": 1
                }
              ]
            }
          ]
        },
        {
          "name": "Attack",
          "speed": 1,
          "clip": "Attack.json",
          "transitions": [
            {
              "to": "Attack",
              "duration": 0,
              "exitTime": 1,
              "conditions": [
                {
                  "parameter": "combo",
                  "mode": "greater",
                  "threshold": 1
                }
              ]
            },
            {
              "to": "Idle",
              "duration": 0.2,
              "exitTime": 1,
              "conditions": [
                {
                  "parameter": "combo",
                  "mode": "less",
                  "threshold": 2
                }
              ]
            }
          ]
        }
      ],
      "anyStateTransitions": [
        {
          "to": "Jump",
          "duration": 0.1,
          "canTransitionToSelf": false,
          "conditions": [
            {
              "parameter": "jump",
              "mode": "set"
            }
          ]
        },
        {
          "to": "Attack",
          "duration": 0.1,
          "canTransitionToSelf": false,
          "conditions": [
            {
              "parameter": "combo",
              "mode": "equals",
              "threshold": 1
            }
          ]
        }
      ]
    },
    {
      "name": "Breathing",
      "blending": "additive",
      "weight": 0.5,
      "mask": ["Body"],
      "defaultState": "Breathe",
      "states": [
        {
          "name": "Breathe",
          "speed": 1,
          "clip": "Breathe.json",
          "transitions": []
        }
      ],
      "anyStateTransitions": []
    }
  ]
})";

	// The clips of the sample controller.
	void WriteSampleClips(const Stage& stage)
	{
		for (const std::string_view path : { "Idle.json", "Walk.json", "Run.json", "StrafeLeft.json", "StrafeRight.json" })
		{
			stage.Write(path, MoveText(1.0f, true, 0.0f, 1.0f));
		}
		stage.Write("Jump.json", MoveText(0.5f, false, 0.0f, 2.0f));
		stage.Write("Attack.json", MoveText(1.0f, false, 1.0f, 0.0f));
		stage.Write("Breathe.json", ClipText(2.0f, true, TransformText("Body", "scale", "linear", "0, 1, 2", "[1, 1, 1], [1.1, 1.1, 1.1], [1, 1, 1]")));
	}

	std::string ControllerText(std::string_view parameters, std::string_view layers)
	{
		return std::format(R"({{"format": "CustomEngine.AnimatorController", "version": 1, "parameters": [{}], "layers": [{}]}})",
			parameters, layers);
	}

	std::string ParameterText(std::string_view name, std::string_view type, std::string_view value)
	{
		return std::format(R"({{"name": "{}", "type": "{}", "value": {}}})", name, type, value);
	}

	std::string LayerText(std::string_view name, std::string_view blending, float weight, std::string_view mask, std::string_view defaultState,
		std::string_view states, std::string_view anyState)
	{
		return std::format(R"({{"name": "{}", "blending": "{}", "weight": {}, "mask": [{}], "defaultState": "{}", "states": [{}], )"
			R"("anyStateTransitions": [{}]}})", name, blending, weight, mask, defaultState, states, anyState);
	}

	// motion: the "clip" or "blendTree" member.
	std::string StateText(std::string_view name, std::string_view motion, std::string_view transitions)
	{
		return std::format(R"({{"name": "{}", {}, "transitions": [{}]}})", name, motion, transitions);
	}

	std::string ClipMotion(std::string_view path)
	{
		return std::format(R"("clip": "{}")", path);
	}

	std::string Tree1D(std::string_view parameter, std::string_view children)
	{
		return std::format(R"("blendTree": {{"type": "1d", "parameter": "{}", "children": [{}]}})", parameter, children);
	}

	std::string Tree2D(std::string_view x, std::string_view y, std::string_view children)
	{
		return std::format(R"("blendTree": {{"type": "2d", "parameters": ["{}", "{}"], "children": [{}]}})", x, y, children);
	}

	// more: members after "duration", each with a comma after it.
	std::string TransitionText(std::string_view to, float duration, std::string_view more, std::string_view conditions)
	{
		return std::format(R"({{"to": "{}", "duration": {}, {}"conditions": [{}]}})", to, duration, more, conditions);
	}

	// threshold: "" for none.
	std::string ConditionText(std::string_view parameter, std::string_view mode, std::string_view threshold)
	{
		return threshold.empty() ? std::format(R"({{"parameter": "{}", "mode": "{}"}})", parameter, mode) :
			std::format(R"({{"parameter": "{}", "mode": "{}", "threshold": {}}})", parameter, mode, threshold);
	}

	// One override layer whose default state is "A".
	std::string OneLayerText(std::string_view parameters, std::string_view states, std::string_view anyState)
	{
		return ControllerText(parameters, LayerText("Base", "override", 1.0f, "", "A", states, anyState));
	}

	// A stage with the clips "x1.json" to "x4.json", which hold the root at that x, looping over 1 s.
	struct ControllerStage : Stage
	{
		ControllerStage()
		{
			for (int x = 1; x <= 4; x++)
			{
				Write(std::format("x{}.json", x), HoldText(static_cast<float>(x)));
			}
		}

		// An Animator on the root that plays the controller, written to "controller.json".
		Animator* Play(std::string_view controllerText)
		{
			Write("controller.json", controllerText);
			Animator* const animator = root->AddComponent<Animator>();
			animator->controller = "controller.json";
			return animator;
		}

		float X() const
		{
			return root->transform.position.x;
		}
	};

	// The function throws std::logic_error and not std::invalid_argument, which derives from it.
	template <typename TFunction>
	void CheckMisuse(TFunction function, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		try
		{
			function();
		}
		catch (const std::invalid_argument&)
		{
		}
		catch (const std::logic_error&)
		{
			thrown = true;
		}
		Check(thrown, expectation + " throws std::logic_error", location);
	}

	void TestControllerRoundTrip()
	{
		Stage stage;
		WriteSampleClips(stage);
		const Controller sample = Controller::Load(Bytes(c_sampleController), *stage.animation);
		Check(sample.GetParameters().size() == 6 && sample.GetLayers().size() == 2 && sample.GetLayers()[0].states.size() == 5,
			"the sample controller loads");
		const std::vector<std::byte> saved = sample.Save();
		Check(Text(saved) == c_sampleController, "the sample controller saves to its own text:\n" + Text(saved));
		Check(Controller::Load(saved, *stage.animation).Save() == saved, "a saved controller loads and saves to the same text");

		const ControllerLayer& base = sample.GetLayers()[0];
		Check(base.states[2].speed == 1.5f && std::holds_alternative<Animation::BlendTree>(base.states[2].motion) &&
			base.anyStateTransitions[0].destination == 3 && !base.anyStateTransitions[0].canTransitionToSelf &&
			base.states[3].transitions[0].exitTime == 1.0f && sample.GetLayers()[1].blending == Animation::LayerBlending::Additive &&
			sample.GetLayers()[1].mask == std::vector<std::string>{ "Body" }, "the parts load as written");
		Check(std::get<LoadedClip>(base.states[0].motion).clip == stage.animation->LoadClip("Idle.json").clip,
			"a controller takes its clips from the cache of the module");

		const std::string written = OneLayerText("", StateText("A", R"("clip": "Idle.json", "note": 1)",
			TransitionText("A", 0.5f, R"("exitTime": 2, "canTransitionToSelf": "ignored", )", "")), "");
		const Controller shortest = Controller::Load(Bytes(written), *stage.animation);
		Check(shortest.GetLayers()[0].states[0].speed == 1.0f && shortest.GetLayers()[0].states[0].transitions[0].destination == 0,
			"a missing speed is 1, members of other names are ignored, and a state can lead to itself");
	}

	void TestControllerErrors()
	{
		struct LoadError
		{
			std::string text;
			std::string fragment;
		};
		ControllerStage stage;
		stage.Write("once.json", MoveText(1.0f, false, 0.0f, 1.0f));
		const std::string parameters = ParameterText("f", "float", "0") + ", " + ParameterText("g", "float", "0") + ", " +
			ParameterText("b", "bool", "false") + ", " + ParameterText("i", "int", "0") + ", " + ParameterText("t", "trigger", "false");
		const std::string stateB = StateText("B", ClipMotion("x2.json"), "");
		const auto layer = [&](std::string_view blending, float weight, std::string_view mask, std::string_view defaultState)
		{
			return ControllerText(parameters, LayerText("Base", blending, weight, mask, defaultState, StateText("A", ClipMotion("x1.json"), "") + ", " + stateB, ""));
		};
		const auto states = [&](std::string_view text) { return OneLayerText(parameters, text, ""); };
		const auto stateA = [&](std::string_view motion, std::string_view transitions) { return states(StateText("A", motion, transitions) + ", " + stateB); };
		const auto transition = [&](std::string_view text) { return stateA(ClipMotion("x1.json"), text); };
		const auto condition = [&](std::string_view text) { return transition(TransitionText("B", 0.0f, "", text)); };
		const auto anyState = [&](std::string_view text) { return OneLayerText(parameters, StateText("A", ClipMotion("x1.json"), "") + ", " + stateB, text); };
		const auto tree = [&](std::string_view text) { return stateA(text, ""); };
		const auto withParameters = [&](std::string_view text) { return OneLayerText(text, StateText("A", ClipMotion("x1.json"), ""), ""); };
		const std::string transitions = "layers[0].states[0].transitions[0]";
		const std::vector<LoadError> errors = {
			{ "not JSON", "Controller data, JSON line 1" },
			{ "[]", "Controller data, the root: it is not an object" },
			{ R"({"format": "Other", "version": 1, "parameters": [], "layers": []})", "the format is not \"CustomEngine.AnimatorController\"" },
			{ R"({"format": "CustomEngine.AnimatorController", "version": 2, "parameters": [], "layers": []})", "the version is 2 instead of 1" },
			{ R"({"format": "CustomEngine.AnimatorController", "version": 1, "layers": []})", "the root: \"parameters\" is missing" },
			{ R"({"format": "CustomEngine.AnimatorController", "version": 1, "parameters": [], "layers": []})", "the root: there are no layers" },
			{ R"({"format": "CustomEngine.AnimatorController", "version": 1, "parameters": [], "layers": [1]})", "Controller data, layers[0]: it is not an object" },
			{ withParameters("1"), "Controller data, parameters[0]: it is not an object" },
			{ withParameters(ParameterText("f", "float", "0") + ", " + ParameterText("f", "bool", "true")), "parameters[1]: the parameter \"f\" is there before" },
			{ withParameters(ParameterText("f", "double", "0")), "parameters[0]: \"type\" is \"double\" instead of \"bool\", \"int\", \"float\" or \"trigger\"" },
			{ withParameters(ParameterText("b", "bool", "1")), "parameters[0]: \"value\" is not a bool" },
			{ withParameters(ParameterText("t", "trigger", "\"on\"")), "parameters[0]: \"value\" is not a bool" },
			{ withParameters(ParameterText("i", "int", "1.5")), "\"value\" is not an integer from -2147483648 to 2147483647" },
			{ withParameters(ParameterText("i", "int", "3000000000")), "\"value\" is not an integer from -2147483648 to 2147483647" },
			{ withParameters(ParameterText("f", "float", "1e39")), "\"value\" is not a number that a float holds" },
			{ layer("multiply", 1.0f, "", "A"), "layers[0]: \"blending\" is \"multiply\" instead of \"override\" or \"additive\"" },
			{ layer("override", 1.5f, "", "A"), "layers[0]: \"weight\" is 1.5, which is not from 0 to 1" },
			{ layer("override", -0.5f, "", "A"), "layers[0]: \"weight\" is -0.5, which is not from 0 to 1" },
			{ layer("override", 1.0f, "1", "A"), "layers[0]: mask[0] is not a string" },
			{ layer("override", 1.0f, R"("Arm//Hand")", "A"), "layers[0]: mask[0]: the target \"Arm//Hand\" has an empty name" },
			{ layer("override", 1.0f, "", "Z"), "layers[0]: \"defaultState\" is \"Z\", which is not a state of the layer" },
			{ ControllerText(parameters, R"({"name": "Base", "blending": "override", "weight": 1, "mask": [], "defaultState": "A", "anyStateTransitions": []})"),
				"layers[0]: \"states\" is missing" },
			{ states(StateText("A", ClipMotion("x1.json"), "") + ", " + StateText("A", ClipMotion("x2.json"), "")), "layers[0].states[1]: the state \"A\" is in the layer before" },
			{ stateA(ClipMotion("x1.json") + ", " + Tree1D("f", R"({"clip": "x1.json", "threshold": 0})"), ""), "layers[0].states[0]: there has to be one of \"clip\" and \"blendTree\"" },
			{ stateA(R"("speed": 2)", ""), "layers[0].states[0]: there has to be one of \"clip\" and \"blendTree\"" },
			{ stateA(R"("speed": "fast", "clip": "x1.json")", ""), "layers[0].states[0]: \"speed\" is not a number that a float holds" },
			{ stateA(ClipMotion("missing.json"), ""), "Cannot read the clip file" },
			{ transition(TransitionText("Z", 0.0f, "", ConditionText("b", "true", ""))), transitions + ": \"to\" is \"Z\", which is not a state of the layer" },
			{ transition(TransitionText("B", -1.0f, "", ConditionText("b", "true", ""))), transitions + ": \"duration\" is -1, which is less than 0" },
			{ transition(TransitionText("B", 0.0f, R"("exitTime": -0.5, )", "")), transitions + ": \"exitTime\" is -0.5, which is less than 0" },
			{ transition(TransitionText("B", 0.0f, "", "")), transitions + ": it has neither conditions nor an exit time" },
			{ transition(R"({"to": "B", "duration": 0})"), transitions + ": \"conditions\" is missing" },
			{ anyState(TransitionText("Z", 0.0f, "", ConditionText("b", "true", ""))), "layers[0].anyStateTransitions[0]: \"to\" is \"Z\"" },
			{ anyState(TransitionText("B", 0.0f, R"("canTransitionToSelf": "yes", )", ConditionText("b", "true", ""))),
				"layers[0].anyStateTransitions[0]: \"canTransitionToSelf\" is not a bool" },
			{ condition(ConditionText("z", "true", "")), transitions + ".conditions[0]: there is no parameter \"z\"" },
			{ condition(ConditionText("b", "between", "")),
				"\"mode\" is \"between\" instead of \"true\", \"false\", \"set\", \"greater\", \"less\", \"equals\" or \"notEquals\"" },
			{ condition(ConditionText("i", "true", "")), "the mode \"true\" does not test the int parameter \"i\"" },
			{ condition(ConditionText("b", "set", "")), "the mode \"set\" does not test the bool parameter \"b\"" },
			{ condition(ConditionText("f", "equals", "1")), "the mode \"equals\" does not test the float parameter \"f\"" },
			{ condition(ConditionText("t", "greater", "1")), "the mode \"greater\" does not test the trigger parameter \"t\"" },
			{ condition(ConditionText("i", "greater", "")), transitions + ".conditions[0]: \"threshold\" is missing" },
			{ condition(ConditionText("i", "less", "1.5")), "\"threshold\" is not an integer from -2147483648 to 2147483647" },
			{ condition(ConditionText("f", "less", "\"1\"")), "\"threshold\" is not a number that a float holds" },
			{ condition(ConditionText("b", "true", "") + ", " + ConditionText("z", "true", "")), transitions + ".conditions[1]: there is no parameter \"z\"" },
			{ tree(R"("blendTree": {"type": "3d", "children": []})"), "layers[0].states[0].blendTree: \"type\" is \"3d\" instead of \"1d\" or \"2d\"" },
			{ tree(Tree1D("b", R"({"clip": "x1.json", "threshold": 0})")), "blendTree: the parameter \"b\" is a bool, not a float" },
			{ tree(Tree1D("z", R"({"clip": "x1.json", "threshold": 0})")), "blendTree: there is no parameter \"z\"" },
			{ tree(Tree1D("f", "")), "blendTree: there are no children" },
			{ tree(Tree1D("f", R"({"clip": "x1.json", "threshold": 0}, {"clip": "x2.json", "threshold": 0})")),
				"blendTree.children[1]: the threshold 0 is not more than that of children[0]" },
			{ tree(Tree1D("f", R"({"clip": "x1.json", "threshold": 1}, {"clip": "x2.json", "threshold": 0.5})")),
				"blendTree.children[1]: the threshold 0.5 is not more than that of children[0]" },
			{ tree(Tree1D("f", R"({"clip": "x1.json"})")), "blendTree.children[0]: \"threshold\" is missing" },
			{ tree(Tree1D("f", R"({"clip": "x1.json", "threshold": 0}, {"clip": "once.json", "threshold": 1})")),
				"blendTree.children[1]: the clip \"once.json\" does not loop and that of children[0] does" },
			{ tree(R"("blendTree": {"type": "2d", "parameters": ["f"], "children": []})"), "blendTree: \"parameters\" is not an array of two names" },
			{ tree(R"("blendTree": {"type": "2d", "parameters": ["f", 1], "children": []})"), "blendTree: \"parameters\" is not an array of two names" },
			{ tree(Tree2D("f", "b", R"({"clip": "x1.json", "position": [0, 0]})")), "blendTree: the parameter \"b\" is a bool, not a float" },
			{ tree(Tree2D("f", "g", R"({"clip": "x1.json", "position": [0]})")), "blendTree.children[0]: \"position\" is not an array of two numbers" },
			{ tree(Tree2D("f", "g", R"({"clip": "x1.json", "position": [0, 1e39]})")), "blendTree.children[0]: \"position\" is not an array of two numbers" },
			{ tree(Tree2D("f", "g", R"({"clip": "x1.json", "position": [0, 0]}, {"clip": "x2.json", "position": [1, 0]}, {"clip": "x3.json", "position": [0, 0]})")),
				"blendTree.children[2]: the position [0, 0] is that of children[0]" },
			{ tree(Tree2D("f", "g", R"({"clip": "x1.json", "position": [0, 0]}, {"clip": "x2.json", "position": [-0, 0]})")),
				"blendTree.children[1]: the position [-0, 0] is that of children[0]" },
			{ tree(Tree2D("f", "g", R"({"clip": "once.json", "position": [0, 0]}, {"clip": "x2.json", "position": [1, 0]})")),
				"blendTree.children[1]: the clip \"x2.json\" loops and that of children[0] does not" },
		};
		for (const LoadError& error : errors)
		{
			CheckThrowsWith<std::runtime_error>([&] { Controller::Load(Bytes(error.text), *stage.animation); }, error.fragment, "loading " + error.text);
		}
		Check(Controller::Load(Bytes(layer("additive", 0.0f, R"("", "Arm/Hand")", "B")), *stage.animation).GetLayers()[0].defaultState == 1,
			"a layer with the weight 0, a mask with the root and a default state after the first loads");

		constexpr size_t c_rowLength = 8;	// Of the grid of 2D positions.
		const auto manyChildren = [&](size_t count, bool twoD)
		{
			std::string children;
			for (size_t i = 0; i < count; i++)
			{
				children += std::format("{}{{\"clip\": \"x1.json\", {}}}", i == 0 ? "" : ", ",
					twoD ? std::format("\"position\": [{}, {}]", i % c_rowLength, i / c_rowLength) : std::format("\"threshold\": {}", i));
			}
			return tree(twoD ? Tree2D("f", "g", children) : Tree1D("f", children));
		};
		for (const bool twoD : { false, true })
		{
			const Controller most = Controller::Load(Bytes(manyChildren(Animation::c_maxBlendChildren, twoD)), *stage.animation);
			Check(std::get<Animation::BlendTree>(most.GetLayers()[0].states[0].motion).children.size() == Animation::c_maxBlendChildren,
				std::format("a {} blend tree with c_maxBlendChildren children loads", twoD ? "2D" : "1D"));
			CheckThrowsWith<std::runtime_error>([&] { Controller::Load(Bytes(manyChildren(Animation::c_maxBlendChildren + 1, twoD)), *stage.animation); },
				std::format("layers[0].states[0].blendTree: there are {} children, more than {}", Animation::c_maxBlendChildren + 1,
					Animation::c_maxBlendChildren), std::format("loading a {} blend tree with one child more", twoD ? "2D" : "1D"));
		}
	}

	void TestTruncatedController()
	{
		Stage stage;
		WriteSampleClips(stage);
		const std::vector<std::byte> data = Controller::Load(Bytes(c_sampleController), *stage.animation).Save();
		size_t wrong = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			bool thrown = false;
			try
			{
				Controller::Load(std::span(data).first(size), *stage.animation);
			}
			catch (const std::runtime_error&)
			{
				thrown = true;
			}
			wrong += thrown ? 0 : 1;
		}
		Check(wrong == 0, std::format("{} of the {} shortened data load", wrong, data.size()));
	}

	void TestCorruptedController()
	{
		constexpr int c_corruptions = 5000;
		constexpr int c_maxChangedBytes = 4;
		constexpr unsigned c_seed = 54321;
		constexpr int c_framesPlayed = 4;
		constexpr float c_frameSeconds = 0.3f;

		Stage stage;
		WriteSampleClips(stage);
		const std::vector<std::byte> data = Controller::Load(Bytes(c_sampleController), *stage.animation).Save();
		std::mt19937 random(c_seed);
		std::uniform_int_distribution<size_t> position(0, data.size() - 1);
		std::uniform_int_distribution<int> byteValue(0, std::numeric_limits<uint8_t>::max());
		std::uniform_int_distribution<int> changedBytes(1, c_maxChangedBytes);
		int loaded = 0;
		int rejected = 0;
		std::string otherErrors;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			std::vector<std::byte> corrupted = data;
			for (int changed = changedBytes(random); changed > 0; changed--)
			{
				corrupted[position(random)] = static_cast<std::byte>(byteValue(random));
			}
			try
			{
				Controller::Load(corrupted, *stage.animation);
				loaded++;

				// What the module does with a controller: play it with parameters that move it through its states.
				const std::string path = std::format("corrupted{}.json", corruption);
				stage.Write(path, Text(corrupted));
				GameObject* const player = stage.Create("Player", stage.root);
				stage.Create("Body", player);
				Animator* const animator = player->AddComponent<Animator>();
				animator->controller = path;
				for (int frame = 0; frame < c_framesPlayed; frame++)
				{
					stage.Frame(c_frameSeconds);
				}
				player->Destroy();
				stage.Frame(c_frameSeconds);
			}
			catch (const std::runtime_error&)
			{
				rejected++;
			}
			catch (const std::exception& exception)
			{
				otherErrors += std::string(exception.what()) + "; ";
			}
		}
		Check(otherErrors.empty(), "corrupted data throws only std::runtime_error, not " + otherErrors);
		Check(loaded > 0 && rejected > 0 && loaded + rejected == c_corruptions,
			std::format("of {} corrupted data, {} load and {} are rejected", c_corruptions, loaded, rejected));
		std::printf("corrupted controllers: %d loaded and played, %d rejected\n", loaded, rejected);
	}

	void TestControllerFile()
	{
		ControllerStage stage;
		stage.Write("controller.json", OneLayerText("", StateText("A", ClipMotion("x1.json"), ""), ""));
		stage.Write("bad.json", "[1");
		stage.Write("notController.json", "[]");
		CheckThrowsWith<std::runtime_error>([&] { stage.animation->LoadController("bad.json"); }, "Controller file ",
			"the errors of a file name it");
		CheckThrowsWith<std::runtime_error>([&] { stage.animation->LoadController("bad.json"); }, "bad.json, JSON line 1, column 3: ",
			"a file that is not JSON");
		CheckThrowsWith<std::runtime_error>([&] { stage.animation->LoadController("notController.json"); }, "notController.json, the root: it is not an object",
			"a file that is not a controller");
		CheckThrowsWith<std::runtime_error>([&] { stage.animation->LoadController("missing.json"); }, "Cannot read the controller file",
			"a missing file");
		CheckThrows<std::runtime_error>([&] { stage.animation->LoadController("../controller.json"); }, "a path out of the asset root");
		const Controller& first = stage.animation->LoadController("controller.json");
		Check(&first == &stage.animation->LoadController("controller.json"), "the module loads a path once");

		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->controller = "missing.json";
		CheckThrows<std::runtime_error>([&] { animator->GetStateName(0); }, "a call that loads a missing controller");
	}

	void TestConditions()
	{
		struct Case
		{
			std::string parameter;
			std::string condition;
			std::function<void(Animator&)> fail;	// Sets a value with which the condition does not hold.
			std::function<void(Animator&)> pass;
		};
		const std::vector<Case> cases = {
			{ ParameterText("p", "bool", "false"), ConditionText("p", "true", ""), [](Animator& a) { a.SetBool("p", false); }, [](Animator& a) { a.SetBool("p", true); } },
			{ ParameterText("p", "bool", "true"), ConditionText("p", "false", ""), [](Animator& a) { a.SetBool("p", true); }, [](Animator& a) { a.SetBool("p", false); } },
			{ ParameterText("p", "int", "0"), ConditionText("p", "greater", "2"), [](Animator& a) { a.SetInteger("p", 2); }, [](Animator& a) { a.SetInteger("p", 3); } },
			{ ParameterText("p", "int", "5"), ConditionText("p", "less", "2"), [](Animator& a) { a.SetInteger("p", 2); }, [](Animator& a) { a.SetInteger("p", 1); } },
			{ ParameterText("p", "int", "0"), ConditionText("p", "equals", "-2"), [](Animator& a) { a.SetInteger("p", 2); }, [](Animator& a) { a.SetInteger("p", -2); } },
			{ ParameterText("p", "int", "2"), ConditionText("p", "notEquals", "2"), [](Animator& a) { a.SetInteger("p", 2); }, [](Animator& a) { a.SetInteger("p", 3); } },
			{ ParameterText("p", "float", "0"), ConditionText("p", "greater", "0.5"), [](Animator& a) { a.SetFloat("p", 0.5f); }, [](Animator& a) { a.SetFloat("p", 0.75f); } },
			{ ParameterText("p", "float", "1"), ConditionText("p", "less", "0.5"), [](Animator& a) { a.SetFloat("p", 0.5f); }, [](Animator& a) { a.SetFloat("p", 0.25f); } },
			{ ParameterText("p", "trigger", "false"), ConditionText("p", "set", ""), [](Animator& a) { a.ResetTrigger("p"); }, [](Animator& a) { a.SetTrigger("p"); } },
		};
		for (const Case& test : cases)
		{
			ControllerStage stage;
			Animator* const animator = stage.Play(OneLayerText(test.parameter,
				StateText("A", ClipMotion("x1.json"), TransitionText("B", 0.0f, "", test.condition)) + ", " + StateText("B", ClipMotion("x2.json"), ""), ""));
			test.fail(*animator);
			stage.Frame();
			Check(animator->GetStateName(0) == "A" && stage.X() == 1.0f, test.condition + " holds the state back");
			test.pass(*animator);
			stage.Frame();
			Check(animator->GetStateName(0) == "B" && stage.X() == 2.0f, test.condition + " lets the transition be taken");
		}

		ControllerStage stage;
		Animator* const animator = stage.Play(OneLayerText(ParameterText("i", "int", "1"),
			StateText("A", ClipMotion("x1.json"), TransitionText("B", 0.0f, "", ConditionText("i", "greater", "0") + ", " + ConditionText("i", "less", "2"))) + ", " +
			StateText("B", ClipMotion("x2.json"), ""), ""));
		animator->SetInteger("i", 2);
		stage.Frame();
		Check(animator->GetStateName(0) == "A", "a transition waits for all of its conditions");
		animator->SetInteger("i", 1);
		stage.Frame();
		Check(animator->GetStateName(0) == "B", "and is taken once they all hold");
	}

	void TestTriggers()
	{
		ControllerStage stage;
		const std::string parameters = ParameterText("t", "trigger", "false") + ", " + ParameterText("b", "bool", "false");
		Animator* const animator = stage.Play(OneLayerText(parameters,
			StateText("A", ClipMotion("x1.json"), TransitionText("B", 0.0f, "", ConditionText("b", "true", "")) + ", " +
				TransitionText("C", 0.0f, "", ConditionText("t", "set", ""))) + ", " +
			StateText("B", ClipMotion("x2.json"), TransitionText("C", 0.0f, "", ConditionText("t", "set", "") + ", " + ConditionText("b", "false", ""))) + ", " +
			StateText("C", ClipMotion("x3.json"), ""), ""));
		animator->SetTrigger("t");
		animator->SetBool("b", true);
		stage.Frame();
		Check(animator->GetStateName(0) == "B" && animator->GetTrigger("t"),
			"of two transitions that pass, the first in the data is taken, and a trigger that it does not test stays on");
		stage.Frame();
		Check(animator->GetStateName(0) == "B" && animator->GetTrigger("t"), "a trigger stays on while another condition of its transition fails");
		animator->SetBool("b", false);
		stage.Frame();
		Check(animator->GetStateName(0) == "C" && !animator->GetTrigger("t") && stage.X() == 3.0f, "the transition that tests a trigger turns it off");
		animator->SetTrigger("t");
		animator->ResetTrigger("t");
		Check(!animator->GetTrigger("t"), "ResetTrigger turns a trigger off");

		// Both layers test the same trigger; the lower layer takes its transition first.
		ControllerStage layered;
		const std::string states = StateText("A", ClipMotion("x1.json"), TransitionText("B", 0.0f, "", ConditionText("t", "set", ""))) + ", " +
			StateText("B", ClipMotion("x2.json"), "");
		Animator* const twoLayers = layered.Play(ControllerText(ParameterText("t", "trigger", "false"),
			LayerText("Lower", "override", 1.0f, "", "A", states, "") + ", " + LayerText("Upper", "override", 1.0f, "", "A", states, "")));
		twoLayers->SetTrigger("t");
		layered.Frame();
		Check(twoLayers->GetStateName(0) == "B" && twoLayers->GetStateName(1) == "A" && !twoLayers->GetTrigger("t"),
			"a trigger that a lower layer turns off does not reach the layers above it in the frame");
	}

	void TestExitTime()
	{
		ControllerStage stage;
		stage.Write("once.json", MoveText(1.0f, false, 0.0f, 1.0f));
		Animator* const animator = stage.Play(OneLayerText(ParameterText("b", "bool", "false"),
			StateText("A", ClipMotion("x1.json"), TransitionText("B", 0.0f, R"("exitTime": 1.5, )", "")) + ", " +
			StateText("B", ClipMotion("once.json"), TransitionText("C", 0.0f, R"("exitTime": 1, )", ConditionText("b", "true", ""))) + ", " +
			StateText("C", ClipMotion("x3.json"), ""), ""));
		for (int frame = 0; frame < 4; frame++)
		{
			stage.Frame();
		}
		CheckNear("the normalized time of a looping state that starts its second pass", animator->GetNormalizedTime(0), 1.0, c_tolerance);
		stage.Frame();
		stage.Frame();
		CheckNear("the normalized time in the second pass", animator->GetNormalizedTime(0), 1.5, c_tolerance);
		Check(animator->GetStateName(0) == "A", "the frame that reaches the exit time does not take the transition");
		stage.Frame();
		Check(animator->GetStateName(0) == "B" && animator->GetNormalizedTime(0) == 0.25f,
			"the next frame takes it at its start, and the destination plays the rest of the frame");
		for (int frame = 0; frame < 4; frame++)
		{
			stage.Frame();
		}
		Check(animator->GetStateName(0) == "B" && animator->GetNormalizedTime(0) == 1.25f && stage.X() == 1.0f,
			"a state that does not loop holds its end while its normalized time goes on, and its exit time waits for the conditions");
		animator->SetBool("b", true);
		stage.Frame();
		Check(animator->GetStateName(0) == "C" && stage.X() == 3.0f, "the exit time and the conditions together take the transition");

		ControllerStage late;
		late.Write("once.json", MoveText(1.0f, false, 0.0f, 1.0f));
		Animator* const lateAnimator = late.Play(OneLayerText("",
			StateText("A", ClipMotion("once.json"), TransitionText("B", 0.0f, R"("exitTime": 1.5, )", "")) + ", " +
			StateText("B", ClipMotion("x2.json"), ""), ""));
		for (int frame = 0; frame < 6; frame++)
		{
			late.Frame();
		}
		Check(lateAnimator->GetStateName(0) == "A" && lateAnimator->GetNormalizedTime(0) == 1.5f && late.X() == 1.0f,
			"a state that does not loop reaches an exit time past its end half a second after it");
		late.Frame();
		Check(lateAnimator->GetStateName(0) == "B" && late.X() == 2.0f, "and the next frame takes the transition");
	}

	void TestAnyState()
	{
		for (const bool toSelf : { false, true })
		{
			ControllerStage stage;
			Animator* const animator = stage.Play(OneLayerText(ParameterText("b", "bool", "false"),
				StateText("A", ClipMotion("x1.json"), TransitionText("C", 0.0f, "", ConditionText("b", "true", ""))) + ", " +
				StateText("B", ClipMotion("x2.json"), "") + ", " + StateText("C", ClipMotion("x3.json"), ""),
				TransitionText("B", 0.0f, std::format(R"("canTransitionToSelf": {}, )", toSelf), ConditionText("b", "true", ""))));
			animator->SetBool("b", true);
			stage.Frame();
			Check(animator->GetStateName(0) == "B" && stage.X() == 2.0f, "a transition from Any State goes before those of the state");
			stage.Frame();
			stage.Frame();
			if (toSelf)
			{
				Check(animator->GetNormalizedTime(0) == 0.25f, "with canTransitionToSelf, Any State starts its destination again each frame");
			}
			else
			{
				Check(animator->GetNormalizedTime(0) == 0.75f, "without canTransitionToSelf, Any State leaves its destination playing");
			}
		}
	}

	void TestTransitionCrossFade()
	{
		ControllerStage stage;
		Animator* const animator = stage.Play(OneLayerText(ParameterText("t", "trigger", "false") + ", " + ParameterText("b", "bool", "false"),
			StateText("A", ClipMotion("x1.json"), TransitionText("B", 1.0f, "", ConditionText("t", "set", ""))) + ", " +
			StateText("B", ClipMotion("x2.json"), TransitionText("C", 0.0f, "", ConditionText("b", "true", ""))) + ", " +
			StateText("C", ClipMotion("x3.json"), ""), ""));
		stage.Frame();
		animator->SetTrigger("t");
		animator->SetBool("b", true);
		for (const float expected : { 1.25f, 1.5f, 1.75f, 2.0f })
		{
			stage.Frame();
			CheckNear("x over the transition", stage.X(), expected, c_tolerance);
			Check(animator->GetStateName(0) == "B", "during a transition the state is its destination, whose transitions wait");
		}
		stage.Frame();
		Check(animator->GetStateName(0) == "C" && stage.X() == 3.0f, "the frame after the transition ends tests the transitions of the destination");

		animator->SetBool("b", false);
		animator->CrossFadeState("A", 1.0f, 0);
		stage.Frame();
		CheckNear("x over CrossFadeState", stage.X(), 2.5, c_tolerance);
		animator->PlayState("B", 0);
		Check(animator->GetStateName(0) == "B" && animator->GetNormalizedTime(0) == 0.0f, "PlayState ends a crossfade and starts at 0");
		stage.Frame();
		Check(stage.X() == 2.0f, "and plays the state alone");
	}

	void TestBlendWeights()
	{
		const auto children = [](std::initializer_list<Vector2> positions)
		{
			std::vector<Animation::BlendChild> result;
			for (const Vector2& position : positions)
			{
				result.push_back({ {}, position });
			}
			return result;
		};
		const auto check1D = [](const std::vector<Animation::BlendChild>& line, float value, std::vector<float> expected)
		{
			std::vector<float> weights(line.size());
			Animation::BlendWeights1D(line, value, weights);
			for (size_t i = 0; i < weights.size(); i++)
			{
				CheckNear(std::format("the 1D weight of child {} at {}", i, value), weights[i], expected[i], c_tolerance);
			}
		};
		const auto check2D = [](const std::vector<Animation::BlendChild>& plane, Vector2 point, std::vector<float> expected)
		{
			std::vector<float> weights(plane.size());
			Animation::BlendWeights2D(plane, point, weights);
			for (size_t i = 0; i < weights.size(); i++)
			{
				CheckNear(std::format("the 2D weight of child {} of {} at [{}, {}]", i, plane.size(), point.x, point.y), weights[i], expected[i], c_tolerance);
			}
		};

		const std::vector<Animation::BlendChild> line = children({ { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 3.0f, 0.0f } });
		check1D(line, -1.0f, { 1.0f, 0.0f, 0.0f });
		check1D(line, 0.0f, { 1.0f, 0.0f, 0.0f });
		check1D(line, 0.25f, { 0.75f, 0.25f, 0.0f });
		check1D(line, 1.0f, { 0.0f, 1.0f, 0.0f });
		check1D(line, 2.5f, { 0.0f, 0.25f, 0.75f });
		check1D(line, 3.0f, { 0.0f, 0.0f, 1.0f });
		check1D(line, 10.0f, { 0.0f, 0.0f, 1.0f });
		check1D(children({ { 2.0f, 0.0f } }), 0.0f, { 1.0f });
		check1D(children({ { -FLT_MAX, 0.0f }, { FLT_MAX, 0.0f } }), 0.0f, { 0.5f, 0.5f });

		// Worked by hand from the formula of BlendWeights2D.
		const std::vector<Animation::BlendChild> triangle = children({ { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } });
		check2D(triangle, { 0.25f, 0.25f }, { 0.6f, 0.2f, 0.2f });
		check2D(triangle, { 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
		const std::vector<Animation::BlendChild> square = children({ { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 1.0f } });
		check2D(square, { 0.25f, 0.5f }, { 1.0f / 3.0f, 1.0f / 6.0f, 1.0f / 3.0f, 1.0f / 6.0f });
		check2D(square, { 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 1.0f });
		check2D(square, { -5.0f, -5.0f }, { 1.0f, 0.0f, 0.0f, 0.0f });
		check2D(children({ { 3.0f, 4.0f } }), { 0.0f, 0.0f }, { 1.0f });
		check2D(children({ { -FLT_MAX, 0.0f }, { FLT_MAX, 0.0f } }), { 0.0f, 0.0f }, { 0.5f, 0.5f });
		check2D(children({ { 0.0f, 0.0f }, { std::numeric_limits<float>::denorm_min(), 0.0f } }), { 0.0f, 0.0f }, { 1.0f, 0.0f });
		check2D(children({ { 0.0f, 0.0f }, { 1.0f, 0.0f } }), { FLT_MAX, -FLT_MAX }, { 0.0f, 1.0f });
	}

	void TestBlendTrees()
	{
		ControllerStage stage;
		Animator* const animator = stage.Play(OneLayerText(ParameterText("f", "float", "0.5") + ", " + ParameterText("x", "float", "0.25") + ", " +
			ParameterText("y", "float", "0.25"),
			StateText("A", Tree1D("f", R"({"clip": "x1.json", "threshold": 0}, {"clip": "x2.json", "threshold": 1}, {"clip": "x3.json", "threshold": 3})"), "") + ", " +
			StateText("B", Tree2D("x", "y", R"({"clip": "x1.json", "position": [0, 0]}, {"clip": "x2.json", "position": [1, 0]}, )"
				R"({"clip": "x3.json", "position": [0, 1]})"), ""), ""));
		for (const auto& [value, expected] : { std::pair{ 0.5f, 1.5f }, std::pair{ 2.0f, 2.5f }, std::pair{ -5.0f, 1.0f }, std::pair{ 9.0f, 3.0f } })
		{
			animator->SetFloat("f", value);
			stage.Frame();
			CheckNear(std::format("x of the 1D tree at {}", value), stage.X(), expected, c_tolerance);
		}
		animator->PlayState("B", 0);
		stage.Frame();
		CheckNear("x of the 2D tree", stage.X(), 0.6 * 1.0 + 0.2 * 2.0 + 0.2 * 3.0, c_tolerance);

		// Children of 1 s and 2 s that share the normalized time: the state is 1.5 s long at the weights 0.5 each.
		ControllerStage timed;
		timed.Write("short.json", ClipText(1.0f, true, TransformText("", "position", "linear", "0, 1", "[0, 0, 0], [1, 0, 0]")));
		timed.Write("long.json", ClipText(2.0f, true, TransformText("", "position", "linear", "0, 2", "[0, 0, 0], [0, 2, 0]")));
		Animator* const shared = timed.Play(OneLayerText(ParameterText("f", "float", "0.5"),
			StateText("A", Tree1D("f", R"({"clip": "short.json", "threshold": 0}, {"clip": "long.json", "threshold": 1})"), "") + ", " +
			R"({"name": "Fast", "speed": 2, "clip": "short.json", "transitions": []})", ""));
		timed.Frame();
		CheckNear("the normalized time over the weighted length", shared->GetNormalizedTime(0), 0.25 / 1.5, c_tolerance);
		CheckVector("the children at the same normalized time", timed.root->transform.position, { 1.0f / 12.0f, 1.0f / 6.0f, 0.0f }, c_tolerance);
		shared->PlayState("Fast", 0);
		timed.Frame();
		Check(shared->GetNormalizedTime(0) == 0.5f, "the speed of a state scales its time");
	}

	// The root with Body/Head and Arm, each held at x = 10 by the first layer.
	struct LayerStage : ControllerStage
	{
		LayerStage()
		{
			body = Create("Body", root);
			head = Create("Head", body);
			arm = Create("Arm", root);
			lamp = root->AddComponent<Lamp>();
			std::string tracks;
			for (const std::string_view target : { "", "Body", "Body/Head", "Arm" })
			{
				tracks += TransformText(target, "position", "step", "0", "[10, 0, 0]") + ", ";
			}
			Write("base.json", ClipText(1.0f, true, tracks + TransformText("", "rotation", "step", "0", "[0, 0, 0.70710677, 0.70710677]") + ", " +
				LampText("level", "step", "0", "1") + ", " + LampText("on", "step", "0", "true")));
		}

		// The first layer plays base.json and the second the clip with the blending, the weight and the mask.
		Animator* PlayLayers(std::string_view clip, std::string_view blending, float weight, std::string_view mask)
		{
			return Play(ControllerText("", LayerText("Base", "override", 1.0f, "", "A", StateText("A", ClipMotion("base.json"), ""), "") + ", " +
				LayerText("Upper", blending, weight, mask, "A", StateText("A", ClipMotion(clip), ""), "")));
		}

		GameObject* body = nullptr;
		GameObject* head = nullptr;
		GameObject* arm = nullptr;
		Lamp* lamp = nullptr;
	};

	void TestOverrideLayer()
	{
		LayerStage stage;
		stage.Write("upper.json", ClipText(1.0f, true, TransformText("", "position", "step", "0", "[30, 0, 0]") + ", " + LampText("level", "step", "0", "7") + ", " +
			TransformText("Arm", "rotation", "step", "0", "[0, 0, 0.70710677, 0.70710677]")));
		Animator* const animator = stage.PlayLayers("upper.json", "override", 0.5f, "");
		stage.Frame();
		CheckNear("the root between the layers", stage.X(), 20.0, c_tolerance);
		Check(stage.arm->transform.position.x == 10.0f && stage.body->transform.position.x == 10.0f, "targets that the upper layer lacks keep the lower one");
		Check(stage.lamp->level == 7, "an integer takes the upper layer from the weight 0.5 on");
		CheckQuaternion("a target that only the upper layer animates takes its value", stage.arm->transform.rotation, c_quarterTurn, c_tolerance);
		stage.arm->transform.rotation = c_eighthTurn;
		stage.Frame();
		CheckQuaternion("whatever value the target had before the frame", stage.arm->transform.rotation, c_quarterTurn, c_tolerance);

		animator->SetLayerWeight(1, 0.25f);
		stage.Frame();
		CheckNear("the root at the weight 0.25", stage.X(), 15.0, c_tolerance);
		CheckQuaternion("and whatever the weight", stage.arm->transform.rotation, c_quarterTurn, c_tolerance);
		Check(stage.lamp->level == 1 && animator->GetLayerWeight(1) == 0.25f, "an integer keeps the lower layer below the weight 0.5");
		animator->SetLayerWeight(1, 1.0f);
		stage.Frame();
		Check(stage.X() == 30.0f, "the weight 1 gives the upper layer");
		animator->SetLayerWeight(1, 0.0f);
		animator->SetLayerWeight(0, 0.0f);
		stage.Frame();
		Check(stage.X() == 10.0f && stage.lamp->level == 1, "the weight 0 gives the lower layer, and the first layer counts with the weight 1");
		Check(animator->GetLayerWeight(0) == 0.0f, "the first layer keeps the weight it is given");
	}

	void TestAdditiveLayer()
	{
		const Quaternion quarterTurnX = { c_halfSqrt2, 0.0f, 0.0f, c_halfSqrt2 };
		{
			// The clip moves from its first key by 3 along x, turns a quarter about x from no turn and turns the Lamp off.
			LayerStage stage;
			stage.Write("add.json", ClipText(1.0f, true, TransformText("", "position", "step", "0, 0.25", "[2, 0, 0], [5, 0, 0]") + ", " +
				TransformText("", "rotation", "step", "0, 0.25", "[0, 0, 0, 1], [0.70710677, 0, 0, 0.70710677]") + ", " +
				LampText("on", "step", "0, 0.25", "true, false") + ", " + LampText("level", "step", "0, 0.25", "0, 5")));
			Animator* const animator = stage.PlayLayers("add.json", "additive", 1.0f, "");
			stage.Frame();
			CheckNear("a vector plus its difference", stage.X(), 13.0, c_tolerance);
			const Quaternion& rotation = stage.root->transform.rotation;
			CheckQuaternion("the difference turns before the rotation below", rotation, { 0.5f, 0.5f, 0.5f, 0.5f }, c_tolerance);
			CheckVector("so about the axes of the target", Math::Rotate(Vector3{ 0.0f, 1.0f, 0.0f }, rotation), { 0.0f, 0.0f, 1.0f }, c_tolerance);
			CheckVector("and not about those of its parent", Math::Rotate(Math::Rotate(Vector3{ 0.0f, 1.0f, 0.0f }, c_quarterTurn), quarterTurnX),
				{ -1.0f, 0.0f, 0.0f }, c_tolerance);
			Check(stage.lamp->on && stage.lamp->level == 1, "an additive layer does not write bools and integers");

			animator->SetLayerWeight(1, 0.5f);
			stage.Frame();
			CheckNear("a vector plus half its difference", stage.X(), 11.5, c_tolerance);
			const Quaternion eighthTurnX = { 0.38268343f, 0.0f, 0.0f, 0.92387953f };
			CheckQuaternion("half the turn", rotation, Math::Normalize(eighthTurnX * c_quarterTurn), c_tolerance);
			animator->SetLayerWeight(1, 0.0f);
			stage.Frame();
			CheckQuaternion("the weight 0 gives the rotation below", rotation, c_quarterTurn, c_tolerance);
		}
		{
			// The reference of the clip is the rotation below, so the clip gives its own value.
			LayerStage stage;
			stage.Write("add.json", ClipText(1.0f, true, TransformText("", "rotation", "step", "0, 0.25",
				"[0, 0, 0.70710677, 0.70710677], [0.70710677, 0, 0, 0.70710677]")));
			stage.PlayLayers("add.json", "additive", 1.0f, "");
			stage.Frame();
			CheckQuaternion("the rotation below at the reference gives the value of the clip", stage.root->transform.rotation, quarterTurnX, c_tolerance);
		}
	}

	void TestMasks()
	{
		Check(Animation::MaskCovers({}, std::nullopt) && Animation::MaskCovers({}, "Arm"), "no mask paths cover everything");
		const std::vector<std::string> mask = { "Body" };
		Check(Animation::MaskCovers(mask, "Body") && Animation::MaskCovers(mask, "Body/Head"), "a path covers its game object and those below");
		Check(!Animation::MaskCovers(mask, "") && !Animation::MaskCovers(mask, "Bodyguard") && !Animation::MaskCovers(mask, "Arm") &&
			!Animation::MaskCovers(mask, std::nullopt), "and nothing else, not a track without a target");
		const std::vector<std::string> rootMask = { "" };
		Check(Animation::MaskCovers(rootMask, "") && Animation::MaskCovers(rootMask, "Body/Head") && !Animation::MaskCovers(rootMask, std::nullopt),
			"the root path covers every game object");

		std::string tracks;
		for (const std::string_view target : { "", "Body", "Body/Head", "Arm" })
		{
			tracks += TransformText(target, "position", "step", "0, 0.25", "[0, 0, 0], [1, 0, 0]") + ", ";
		}
		const std::string wobble = ClipText(1.0f, true, tracks + LampText("brightness", "step", "0, 0.25", "0, 1"));
		struct Case
		{
			std::string mask;
			std::array<float, 4> x;	// Of the root, Body, Head and Arm.
		};
		for (const Case& test : { Case{ R"("Body")", { 10.0f, 11.0f, 11.0f, 10.0f } }, Case{ "", { 11.0f, 11.0f, 11.0f, 11.0f } },
			Case{ R"("Arm", "Body/Head")", { 10.0f, 10.0f, 11.0f, 11.0f } } })
		{
			LayerStage stage;
			stage.Write("wobble.json", wobble);
			stage.PlayLayers("wobble.json", "additive", 1.0f, test.mask);
			stage.Frame();
			const std::array<float, 4> x = { stage.X(), stage.body->transform.position.x, stage.head->transform.position.x, stage.arm->transform.position.x };
			Check(x == test.x, std::format("the mask [{}] animates x {} {} {} {}", test.mask, x[0], x[1], x[2], x[3]));
			Check(stage.lamp->brightness == (test.mask.empty() ? 1.0f : 0.0f), "a mask leaves out a property of the root");
		}

		// The lower layer does not move Head here, so the additive layer starts from the reference of the clip, not from its own value.
		LayerStage stage;
		stage.Write("plain.json", HoldText(10.0f));
		stage.Write("wobble.json", wobble);
		stage.head->transform.position = { 0.0f, 5.0f, 0.0f };
		stage.Play(ControllerText("", LayerText("Base", "override", 1.0f, "", "A", StateText("A", ClipMotion("plain.json"), ""), "") + ", " +
			LayerText("Shake", "additive", 0.5f, R"("Body/Head")", "A", StateText("A", ClipMotion("wobble.json"), ""), "")));
		stage.Frame();
		stage.Frame();
		CheckVector("a target that only a masked additive layer animates", stage.head->transform.position, { 0.5f, 0.0f, 0.0f }, c_tolerance);
	}

	void TestControllerEvents()
	{
		EventStage stage;
		stage.Write("other2.json", ClipText(1.0f, true, EventsText(R"({"time": 0.25, "name": "c1"})")));
		Listener* const listener = AddListener(stage.root, "L");
		std::vector<std::string> sources;
		listener->onEvent = [&](const Animation::AnimationEvent& event) { sources.push_back(std::format("{}/{}", event.layer, event.state)); };
		stage.Write("controller.json", ControllerText(ParameterText("f", "float", "0.25"),
			LayerText("Base", "override", 1.0f, "", "Walk", StateText("Walk", ClipMotion("events.json"), ""), "") + ", " +
			LayerText("Upper", "override", 0.5f, R"("Arm")", "Blend",
				StateText("Blend", Tree1D("f", R"({"clip": "other.json", "threshold": 0}, {"clip": "other2.json", "threshold": 1})"), ""), "")));
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->controller = "controller.json";
		stage.Frame();
		CheckHeard({ "L start - events.json 1", "L quarter s:q events.json 1", "L b0 - other.json 0.375", "L b1 - other.json 0.375",
			"L c1 - other2.json 0.125" });
		Check(sources == std::vector<std::string>{ "Base/Walk", "Base/Walk", "Upper/Blend", "Upper/Blend", "Upper/Blend" },
			"the events of every layer and child, the lower layers first, name their layer and state, and the mask leaves them all");
		animator->SetLayerWeight(1, 0.0f);
		stage.Frame();
		CheckHeard({ "L half f:1.5 events.json 1" });
	}

	void TestAnimatorModes()
	{
		ControllerStage stage;
		Animator* const plain = stage.Create("Plain", stage.root)->AddComponent<Animator>();
		CheckMisuse([&] { plain->SetBool("b", true); }, "a parameter without a controller");
		CheckMisuse([&] { plain->GetFloat("f"); }, "reading a parameter without a controller");
		CheckMisuse([&] { plain->SetTrigger("t"); }, "a trigger without a controller");
		CheckMisuse([&] { plain->PlayState("A", 0); }, "PlayState without a controller");
		CheckMisuse([&] { plain->CrossFadeState("A", 1.0f, 0); }, "CrossFadeState without a controller");
		CheckMisuse([&] { plain->SetLayerWeight(0, 1.0f); }, "a layer weight without a controller");
		CheckMisuse([&] { plain->GetStateName(0); }, "GetStateName without a controller");
		CheckMisuse([&] { plain->GetNormalizedTime(0); }, "GetNormalizedTime without a controller");

		Animator* const animator = stage.Play(OneLayerText(ParameterText("b", "bool", "false") + ", " + ParameterText("f", "float", "0"),
			StateText("A", ClipMotion("x1.json"), "") + ", " + StateText("B", ClipMotion("x2.json"), ""), ""));
		CheckMisuse([&] { animator->Play("x1.json"); }, "Play with a controller");
		CheckMisuse([&] { animator->CrossFade("x1.json", 1.0f); }, "CrossFade with a controller");
		CheckMisuse([&] { animator->GetClipPath(); }, "GetClipPath with a controller");
		CheckMisuse([&] { animator->GetTime(); }, "GetTime with a controller");
		CheckMisuse([&] { animator->SetTime(0.0f); }, "SetTime with a controller");

		CheckThrows<std::invalid_argument>([&] { animator->SetBool("missing", true); }, "a parameter that the controller lacks");
		CheckThrows<std::invalid_argument>([&] { animator->SetFloat("b", 1.0f); }, "a parameter of another type");
		CheckThrows<std::invalid_argument>([&] { animator->GetBool("f"); }, "reading a parameter as another type");
		CheckThrows<std::invalid_argument>([&] { animator->SetTrigger("b"); }, "a bool as a trigger");
		CheckThrows<std::invalid_argument>([&] { animator->SetFloat("f", std::numeric_limits<float>::quiet_NaN()); }, "a float that is NaN");
		CheckThrows<std::invalid_argument>([&] { animator->SetFloat("f", std::numeric_limits<float>::infinity()); }, "an infinite float");
		CheckThrows<std::invalid_argument>([&] { animator->PlayState("Z", 0); }, "a state that the layer lacks");
		CheckThrows<std::invalid_argument>([&] { animator->PlayState("A", 1); }, "a layer index past the layers");
		CheckThrows<std::invalid_argument>([&] { animator->CrossFadeState("B", -1.0f, 0); }, "a negative crossfade");
		CheckThrows<std::invalid_argument>([&] { animator->CrossFadeState("B", std::numeric_limits<float>::infinity(), 0); }, "an infinite crossfade");
		CheckThrows<std::invalid_argument>([&] { animator->SetLayerWeight(0, 1.5f); }, "a layer weight above 1");
		CheckThrows<std::invalid_argument>([&] { animator->SetLayerWeight(0, std::numeric_limits<float>::quiet_NaN()); }, "a layer weight that is NaN");
		CheckThrows<std::invalid_argument>([&] { animator->GetNormalizedTime(1); }, "a layer index past the layers for the time");
		Check(animator->GetFloat("f") == 0.0f && animator->GetStateName(0) == "A" && animator->GetLayerWeight(0) == 1.0f,
			"a call that throws changes nothing");

		animator->SetFloat("f", 2.0f);
		animator->PlayState("B", 0);
		stage.Frame();
		Check(animator->GetFloat("f") == 2.0f && animator->GetStateName(0) == "B" && stage.X() == 2.0f, "calls before Start take effect at Start");
	}

	void TestControllerLevelRoundTrip()
	{
		ControllerStage stage;
		Animator* const animator = stage.Play(OneLayerText(ParameterText("b", "bool", "false"),
			StateText("A", ClipMotion("x1.json"), TransitionText("B", 0.0f, "", ConditionText("b", "true", ""))) + ", " + StateText("B", ClipMotion("x2.json"), ""), ""));
		animator->SetBool("b", true);
		stage.Frame();
		const std::vector<std::byte> data = LevelFile::Save(stage.level);
		Check(Text(data).find(R"("controller": "controller.json")") != std::string::npos, "the level has the controller");
		const Level& loaded = LevelFile::Load(stage.world, data);
		Animator* const loadedAnimator = loaded.GetGameObjects()[0]->GetComponent<Animator>();
		Check(loadedAnimator != nullptr && loadedAnimator->controller == "controller.json" && !loadedAnimator->GetBool("b") &&
			loadedAnimator->GetStateName(0) == "A", "the controller loads, and the parameters and the states do not");
		Check(LevelFile::Save(loaded) == data, "a level with a controller saves and loads the same");
		stage.Frame();
	}

	std::vector<std::string> RunController()
	{
		ControllerStage stage;
		stage.Write("long.json", MoveText(2.0f, true, 0.0f, 4.0f));
		stage.Write("wobble.json", ClipText(0.5f, true, TransformText("", "position", "linear", "0, 0.25, 0.5", "[0, 0, 0], [0, 1, 0], [0, 0, 0]")));
		Animator* const animator = stage.Play(ControllerText(ParameterText("f", "float", "0") + ", " + ParameterText("t", "trigger", "false"),
			LayerText("Base", "override", 1.0f, "", "A",
				StateText("A", ClipMotion("x1.json"), TransitionText("B", 0.5f, "", ConditionText("t", "set", ""))) + ", " +
				StateText("B", Tree1D("f", R"({"clip": "x2.json", "threshold": 0}, {"clip": "long.json", "threshold": 1})"),
					TransitionText("A", 0.25f, R"("exitTime": 1.5, )", "")), "") + ", " +
			LayerText("Wobble", "additive", 0.7f, "", "A", StateText("A", ClipMotion("wobble.json"), ""), "")));
		animator->speed = 1.3f;
		std::vector<std::string> results;
		const float frames[] = { 0.016f, 0.033f, 0.1f, 0.0071f, 0.25f, 0.4f, 0.016f, 0.9f, 0.05f, 0.016f, 0.3f, 0.2f };
		for (size_t frame = 0; frame < std::size(frames); frame++)
		{
			animator->SetFloat("f", static_cast<float>(frame) * 0.13f);
			if (frame == 2 || frame == 9)
			{
				animator->SetTrigger("t");
			}
			stage.Frame(frames[frame]);
			const Vector3& position = stage.root->transform.position;
			results.push_back(std::format("{} {} {} {} {}", position.x, position.y, position.z, animator->GetStateName(0), animator->GetNormalizedTime(0)));
		}
		return results;
	}

	void TestControllerDeterminism()
	{
		const std::vector<std::string> first = RunController();
		Check(first == RunController(), "the same controller with the same frame times gives the same results");
		Check(first.back() != first.front(), "and moves");
	}

	// ---------------------------------------------------------------------------------------------------------------- Sprite track

	// keys: the objects of the "keys" array.
	std::string SpriteText(std::string_view target, std::string_view keys)
	{
		return std::format(R"({{"kind": "sprite", "target": "{}", "keys": [{}]}})", target, keys);
	}

	// One key at 0 s.
	std::string HoldFrame(std::string_view target, std::string_view frame)
	{
		return SpriteText(target, std::format(R"({{"time": 0, "frame": "{}"}})", frame));
	}

	// Runs first of the sprite tests: the clip tests before them need the kind "sprite" to be unknown.
	void TestSpriteTrack()
	{
		Animation::RegisterTrackKind(std::string(Sprites::SpriteTrack::c_kind), &Sprites::SpriteTrack::Read);

		Stage stage;
		GameObject* const hud = stage.Create("Hud", stage.root);
		GameObject* const plain = stage.Create("Plain", stage.root);
		Sprites::SpriteRenderer* const sprite = stage.root->AddComponent<Sprites::SpriteRenderer>();
		Sprites::ScreenSprite* const screen = hud->AddComponent<Sprites::ScreenSprite>();
		stage.Write("walk.json", ClipText(1.0f, true, SpriteText("", R"({"time": 0.25, "frame": "a"}, {"time": 0.5, "frame": "b"})") + ", " +
			SpriteText("Hud", R"({"time": 0, "frame": "x"}, {"time": 0.75, "frame": "y"})") + ", " + HoldFrame("Plain", "p") + ", " +
			HoldFrame("Missing", "m")));
		stage.root->AddComponent<Animator>()->Play("walk.json");
		stage.Frame(0.1f);
		Check(sprite->frame == "a" && screen->frame == "x", "the first key holds before it, for a world and a screen sprite");
		stage.Frame(0.2f);
		Check(sprite->frame == "a", "a key holds until the next one");
		stage.Frame(0.2f);
		Check(sprite->frame == "b" && screen->frame == "x", "the next key takes over at its time");
		stage.Frame(0.25f);
		Check(sprite->frame == "b" && screen->frame == "y", "the last key holds to the end");
		stage.Frame(0.3f);
		Check(sprite->frame == "a" && screen->frame == "x", "and the clip loops");
		Check(plain->GetComponents().empty(), "a target without a sprite gets nothing");
	}

	void TestSpriteClipData()
	{
		const std::string text = ClipText(1.0f, true, SpriteText("Arm/Hand", R"({"time": 0, "frame": "walk0"}, {"time": 0.5, "frame": "walk1"})"));
		const std::vector<std::byte> saved = Clip::Load(Bytes(text)).Save();
		Check(Clip::Load(saved).Save() == saved, "a clip with a sprite track saves and loads the same");
		Clip made(1.0f, false);
		made.AddTrack(std::make_unique<Sprites::SpriteTrack>("", std::vector<Sprites::SpriteTrack::Key>{ { 0.0f, "a" }, { 1.0f, "b" } }));
		Check(Clip::Load(made.Save()).Save() == made.Save(), "a sprite track made in code saves and loads the same");
		Check(made.GetTracks()[0]->GetLastKeyTime() == 1.0f && made.GetTracks()[0]->GetTarget() == "", "the last key and the target");

		struct LoadError
		{
			std::string text;
			std::string fragment;
		};
		const auto one = [](std::string_view track) { return ClipText(1.0f, false, track); };
		const std::vector<LoadError> errors = {
			{ one(R"({"kind": "sprite", "target": ""})"), "tracks[0]: \"keys\" is missing" },
			{ one(R"({"kind": "sprite", "keys": []})"), "tracks[0]: \"target\" is missing" },
			{ one(R"({"kind": "sprite", "target": "", "keys": {}})"), "tracks[0]: \"keys\" is not an array" },
			{ one(SpriteText("", "")), "tracks[0]: there are no keys" },
			{ one(SpriteText("", "3")), "tracks[0].keys[0]: it is not an object" },
			{ one(SpriteText("", R"({"frame": "a"})")), "tracks[0].keys[0]: \"time\" is missing" },
			{ one(SpriteText("", R"({"time": "0", "frame": "a"})")), "tracks[0].keys[0]: \"time\" is not a number" },
			{ one(SpriteText("", R"({"time": 0})")), "tracks[0].keys[0]: \"frame\" is missing" },
			{ one(SpriteText("", R"({"time": 0, "frame": 3})")), "tracks[0].keys[0]: \"frame\" is not a string" },
			{ one(SpriteText("", R"({"time": 0, "frame": ""})")), "tracks[0]: keys[0] has an empty frame name" },
			{ one(SpriteText("", R"({"time": -1, "frame": "a"})")), "tracks[0]: keys[0] is at -1 s, which is not a finite time from 0" },
			{ one(SpriteText("", R"({"time": 0.5, "frame": "a"}, {"time": 0.5, "frame": "b"})")), "tracks[0]: keys[1] is at 0.5 s, not after keys[0]" },
			{ one(SpriteText("", R"({"time": 0.5, "frame": "a"}, {"time": 0.25, "frame": "b"})")), "tracks[0]: keys[1] is at 0.25 s, not after keys[0]" },
			{ one(HoldFrame("Arm//Hand", "a")), "tracks[0]: the target \"Arm//Hand\" has an empty name" },
			{ ClipText(0.5f, false, SpriteText("", R"({"time": 1, "frame": "a"})")), "tracks[0]: a key is at 1 s, after the end of the clip" },
		};
		for (const LoadError& error : errors)
		{
			CheckThrowsWith<std::runtime_error>([&] { Clip::Load(Bytes(error.text)); }, "Clip data, " + error.fragment, "the sprite track " + error.text);
		}

		using Key = Sprites::SpriteTrack::Key;
		CheckThrowsWith<std::runtime_error>([] { Sprites::SpriteTrack("", {}); }, "Cannot make the sprite track: there are no keys", "a track without keys");
		CheckThrows<std::runtime_error>([] { Sprites::SpriteTrack("", { { std::numeric_limits<float>::quiet_NaN(), "a" } }); }, "a key at NaN");
		CheckThrows<std::runtime_error>([] { Sprites::SpriteTrack("", { { std::numeric_limits<float>::infinity(), "a" } }); }, "an endless time");
		CheckThrows<std::runtime_error>([] { Sprites::SpriteTrack("", { Key{ 0.0f, "" } }); }, "an empty frame name");
		CheckThrows<std::runtime_error>([] { Sprites::SpriteTrack("Arm/", { Key{ 0.0f, "a" } }); }, "a target with an empty name");

		size_t wrong = 0;
		for (size_t size = 0; size < saved.size(); size++)
		{
			try
			{
				Clip::Load(std::span(saved).first(size));
				wrong++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(wrong == 0, std::format("{} of the {} shortened clips with a sprite track load", wrong, saved.size()));
	}

	void TestSpriteCrossFade()
	{
		Stage stage;
		stage.Write("a.json", ClipText(1.0f, true, HoldFrame("", "a")));
		stage.Write("b.json", ClipText(1.0f, true, HoldFrame("", "b")));
		Sprites::SpriteRenderer* const sprite = stage.root->AddComponent<Sprites::SpriteRenderer>();
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("a.json");
		stage.Frame();
		animator->CrossFade("b.json", 1.0f);
		stage.Frame();
		Check(sprite->frame == "a", "the larger weight chooses the frame");
		stage.Frame();
		Check(sprite->frame == "a", "equal weights choose the clip that played first");
		stage.Frame();
		Check(sprite->frame == "b", "the new clip wins with the larger weight");
	}

	// The root and "Arm" have sprites; base.json gives them "low" and "armLow", upper.json "high" and "armHigh" and also "Extra",
	// which base.json does not animate, "extra".
	struct SpriteLayerStage : ControllerStage
	{
		SpriteLayerStage()
		{
			GameObject* const arm = Create("Arm", root);
			GameObject* const extra = Create("Extra", root);
			sprite = root->AddComponent<Sprites::SpriteRenderer>();
			armSprite = arm->AddComponent<Sprites::ScreenSprite>();
			extraSprite = extra->AddComponent<Sprites::SpriteRenderer>();
			Write("base.json", ClipText(1.0f, true, HoldFrame("", "low") + ", " + HoldFrame("Arm", "armLow")));
			Write("upper.json", ClipText(1.0f, true, HoldFrame("", "high") + ", " + HoldFrame("Arm", "armHigh") + ", " + HoldFrame("Extra", "extra")));
		}

		Animator* PlayLayers(std::string_view blending, float weight, std::string_view mask)
		{
			return Play(ControllerText("", LayerText("Base", "override", 1.0f, "", "A", StateText("A", ClipMotion("base.json"), ""), "") + ", " +
				LayerText("Upper", blending, weight, mask, "A", StateText("A", ClipMotion("upper.json"), ""), "")));
		}

		Sprites::SpriteRenderer* sprite = nullptr;
		Sprites::ScreenSprite* armSprite = nullptr;
		Sprites::SpriteRenderer* extraSprite = nullptr;
	};

	void TestSpriteLayers()
	{
		{
			SpriteLayerStage stage;
			Animator* const animator = stage.PlayLayers("override", 0.5f, "");
			stage.Frame();
			Check(stage.sprite->frame == "high" && stage.armSprite->frame == "armHigh", "an override layer gives its frame from the weight 0.5 on");
			animator->SetLayerWeight(1, 0.25f);
			stage.Frame();
			Check(stage.sprite->frame == "low" && stage.armSprite->frame == "armLow", "and keeps the lower frame below it");
			Check(stage.extraSprite->frame == "extra", "a frame that only the override layer gives takes it whatever the weight");
		}
		{
			SpriteLayerStage stage;
			stage.PlayLayers("additive", 1.0f, "");
			stage.Frame();
			Check(stage.sprite->frame == "low" && stage.armSprite->frame == "armLow" && stage.extraSprite->frame.empty(),
				"an additive layer does not write frames");
		}
		{
			SpriteLayerStage stage;
			stage.PlayLayers("override", 1.0f, R"("Arm")");
			stage.Frame();
			Check(stage.sprite->frame == "low" && stage.armSprite->frame == "armHigh" && stage.extraSprite->frame.empty(),
				"a mask keeps the frames of the layer to its paths");
		}
	}

	// ---------------------------------------------------------------------------------------------------------------- Skeletons

	using Animation::SkeletonClipData;
	using Animation::TransformChannel;

	// A clip of the joints Root and Tip with a curve of each interpolation.
	SkeletonClipData SampleSkeletonClip()
	{
		return { 1.0f, true, {
			{ "Root", TransformChannel::Position, Interpolation::Linear, { 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f } },
			{ "Tip", TransformChannel::Rotation, Interpolation::Step, { 0.0f, 0.5f }, { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, c_halfSqrt2, c_halfSqrt2 } },
			{ "Tip", TransformChannel::Scale, Interpolation::CubicSpline, { 0.0f, 1.0f },
				{ 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 3.0f, 3.0f, 0.0f, 0.0f, 0.0f } },
		} };
	}

	// SaveSkeletonClip rejects the sample clip that the change breaks.
	template <typename TChange>
	void CheckSkeletonClipRejected(TChange change, std::string_view fragment, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		SkeletonClipData clip = SampleSkeletonClip();
		change(clip);
		CheckThrowsWith<std::runtime_error>([&] { Animation::SaveSkeletonClip(clip); }, std::format("Skeleton clip to save{}", fragment), expectation,
			location);
	}

	void TestSkeletonClipFile()
	{
		const SkeletonClipData clip = SampleSkeletonClip();
		const std::vector<std::byte> data = Animation::SaveSkeletonClip(clip);
		const SkeletonClipData loaded = Animation::LoadSkeletonClip(data, "Sample");
		Check(Animation::SaveSkeletonClip(loaded) == data, "a skeleton clip saves and loads the same");
		Check(loaded.length == 1.0f && loaded.looping && loaded.curves.size() == 3 && loaded.curves[1].joint == "Tip" &&
			loaded.curves[1].channel == TransformChannel::Rotation && loaded.curves[1].interpolation == Interpolation::Step &&
			loaded.curves[2].times == clip.curves[2].times && loaded.curves[2].values == clip.curves[2].values, "every part of a skeleton clip loads");
		SkeletonClipData once = clip;
		once.looping = false;
		Check(!Animation::LoadSkeletonClip(Animation::SaveSkeletonClip(once), "Once").looping, "a clip that does not loop");
		Check(Animation::IsSkeletonClip(data) && !Animation::IsSkeletonClip(Bytes(c_sampleClip)) && !Animation::IsSkeletonClip(std::span(data).first(3)),
			"a skeleton clip is told apart from JSON text by its start");

		size_t wrong = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			try
			{
				Animation::LoadSkeletonClip(std::span(data).first(size), "Sample");
				wrong++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(wrong == 0, std::format("{} of the {} shortened skeleton clips load", wrong, data.size()));
		std::vector<std::byte> longer = data;
		longer.push_back(std::byte{ 0 });
		CheckThrowsWith<std::runtime_error>([&] { Animation::LoadSkeletonClip(longer, "Sample"); }, "Sample: 1 bytes follow the last curve",
			"a longer skeleton clip");

		// The fields of the header and of the first curve, whose joint name "Root" has 4 bytes.
		constexpr size_t c_versionOffset = 4;
		constexpr size_t c_lengthOffset = 8;
		constexpr size_t c_loopOffset = 12;
		constexpr size_t c_curveCountOffset = 16;
		constexpr size_t c_nameBytesOffset = 20;
		constexpr size_t c_channelOffset = 28;
		constexpr size_t c_keyCountOffset = 36;
		const auto changed = [&](size_t offset, auto value)
		{
			std::vector<std::byte> bytes = data;
			std::memcpy(bytes.data() + offset, &value, sizeof(value));
			return bytes;
		};
		struct LoadError
		{
			std::vector<std::byte> data;
			std::string fragment;
		};
		std::vector<std::byte> otherMagic = data;
		otherMagic[0] = std::byte{ 'X' };
		const std::vector<LoadError> errors = {
			{ otherMagic, "Sample: it does not start with \"CECL\", so it is not a skeleton clip file" },
			{ changed(c_versionOffset, uint32_t{ 2 }), "Sample: the version is 2 instead of 1" },
			{ changed(c_lengthOffset, std::numeric_limits<float>::quiet_NaN()), "Sample: the length nan s is not a finite time from 0" },
			{ changed(c_loopOffset, uint32_t{ 2 }), "Sample: the loop flag is 2 instead of 0 or 1" },
			{ changed(c_curveCountOffset, Animation::c_maxSkeletonCurves + 1),
				std::format("Sample: it has {} curves, more than the limit of {}", Animation::c_maxSkeletonCurves + 1, Animation::c_maxSkeletonCurves) },
			{ changed(c_nameBytesOffset, uint32_t{ 257 }), "Sample, curves[0]: the joint name has 257 bytes, more than the limit of 256" },
			{ changed(c_channelOffset, uint32_t{ 3 }), "Sample, curves[0]: the channel 3 or the interpolation 1 does not exist" },
			{ changed(c_keyCountOffset, Animation::c_maxSkeletonKeys + 1), "Sample, curves[0]: the curves have more keys than the limit of 1048576" },
		};
		for (const LoadError& error : errors)
		{
			CheckThrowsWith<std::runtime_error>([&] { Animation::LoadSkeletonClip(error.data, "Sample"); }, error.fragment, "the data " + error.fragment);
		}

		constexpr int c_corruptions = 5000;
		constexpr int c_maxChangedBytes = 4;
		constexpr unsigned c_seed = 12345;
		std::mt19937 random(c_seed);
		std::uniform_int_distribution<size_t> position(0, data.size() - 1);
		std::uniform_int_distribution<int> byteValue(0, std::numeric_limits<uint8_t>::max());
		std::uniform_int_distribution<int> changedBytes(1, c_maxChangedBytes);
		int loadedCount = 0;
		int rejected = 0;
		int invalid = 0;
		std::string otherErrors;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			std::vector<std::byte> corrupted = data;
			for (int count = changedBytes(random); count > 0; count--)
			{
				corrupted[position(random)] = static_cast<std::byte>(byteValue(random));
			}
			try
			{
				const SkeletonClipData corruptedClip = Animation::LoadSkeletonClip(corrupted, "Corrupted");
				loadedCount++;
				try
				{
					Animation::SaveSkeletonClip(corruptedClip);
				}
				catch (const std::runtime_error&)
				{
					invalid++;
				}
			}
			catch (const std::runtime_error&)
			{
				rejected++;
			}
			catch (const std::exception& exception)
			{
				otherErrors += std::string(exception.what()) + "; ";
			}
		}
		Check(otherErrors.empty(), "corrupted skeleton clips throw only std::runtime_error, not " + otherErrors);
		Check(loadedCount > 0 && rejected > 0 && loadedCount + rejected == c_corruptions,
			std::format("of {} corrupted skeleton clips, {} load and {} are rejected", c_corruptions, loadedCount, rejected));
		Check(invalid == 0, std::format("{} corrupted skeleton clips load that break a rule", invalid));
	}

	void TestSkeletonClipRules()
	{
		const float nan = std::numeric_limits<float>::quiet_NaN();
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.length = -1.0f; }, ": the length -1 s is not a finite time from 0", "a negative length");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.length = std::numeric_limits<float>::infinity(); }, ": the length inf s",
			"an endless length");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.length = 0.0f; }, ": a looping clip has the length 0", "a looping clip of no length");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves.resize(Animation::c_maxSkeletonCurves + 1, clip.curves[0]); },
			std::format(": it has {} curves, more than the limit of {}", Animation::c_maxSkeletonCurves + 1, Animation::c_maxSkeletonCurves),
			"more curves than the limit");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[1].joint.clear(); }, ", curves[1]: the joint name has 0 bytes instead of 1 to 256",
			"a curve without a joint name");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[1].joint = std::string(Meshes::c_maxJointNameBytes + 1, 'a'); },
			", curves[1]: the joint name has 257 bytes instead of 1 to 256", "a long joint name");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].channel = static_cast<TransformChannel>(3); },
			", curves[0]: the channel 3 or the interpolation 1 does not exist", "a channel that does not exist");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].interpolation = static_cast<Interpolation>(3); },
			", curves[0]: the channel 0 or the interpolation 3 does not exist", "an interpolation that does not exist");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[2].channel = TransformChannel::Rotation; },
			", curves[2]: curves[1] has the same channel of the joint \"Tip\"", "two curves of one channel of a joint");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].times.resize(Animation::c_maxSkeletonKeys + 1); },
			", curves[0]: the curves have more keys than the limit of 1048576", "more keys than the limit");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].times.clear(); }, ", curves[0]: there are 0 keys instead of at least 1",
			"a curve without keys");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[2].times = { 0.0f }; }, ", curves[2]: there are 1 keys instead of at least 2",
			"a cubic spline of one key");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].times = { 0.5f, 0.25f }; },
			", curves[0]: times[1] is 0.25, which is not after times[0]", "times that go back");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].times = { 0.0f, 2.0f }; },
			", curves[0]: times[1] is 2, which is not a time from 0 to the length 1 s", "a time after the length");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].times = { -1.0f, 1.0f }; }, ", curves[0]: times[0] is -1, which is not a time from 0",
			"a time below 0");
		CheckSkeletonClipRejected([=](SkeletonClipData& clip) { clip.curves[0].times = { 0.0f, nan }; }, ", curves[0]: times[1] is nan", "a time that is not a number");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[0].values.pop_back(); },
			", curves[0]: there are 5 floats of values for 2 keys instead of 6", "a value that is cut short");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[1].values.resize(12, 0.0f); },
			", curves[1]: there are 12 floats of values for 2 keys instead of 8", "too many values");
		CheckSkeletonClipRejected([=](SkeletonClipData& clip) { clip.curves[0].values[4] = nan; }, ", curves[0]: value 1 is not finite",
			"a value that is not a number");
		CheckSkeletonClipRejected([](SkeletonClipData& clip) { clip.curves[1].values[3] = 2.0f; },
			", curves[1]: value 0 has the squared length 4, which is not 1", "a rotation value that is not a rotation");

		SkeletonClipData tangents = SampleSkeletonClip();
		tangents.curves[1] = { "Tip", TransformChannel::Rotation, Interpolation::CubicSpline, { 0.0f, 1.0f },
			{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, c_halfSqrt2, c_halfSqrt2,
				0.0f, 0.0f, 0.0f, 0.0f } };
		Check(Animation::LoadSkeletonClip(Animation::SaveSkeletonClip(tangents), "Tangents").curves[1].values == tangents.curves[1].values,
			"the tangents of a rotation need not have the length 1");
	}

	std::string SkeletonText(std::string_view target, std::string_view joint, std::string_view channel, std::string_view interpolation,
		std::string_view times, std::string_view values)
	{
		return std::format(R"({{"kind": "skeleton", "target": "{}", "joint": "{}", "channel": "{}", "interpolation": "{}", "times": [{}], )"
			R"("values": [{}]}})", target, joint, channel, interpolation, times, values);
	}

	void TestSkeletonClips()
	{
		const std::vector<std::byte> data = Animation::SaveSkeletonClip(SampleSkeletonClip());
		const Clip clip = Clip::Load(data);
		Check(clip.GetLength() == 1.0f && clip.IsLooping() && clip.GetTracks().size() == 3, "a skeleton clip loads as a clip");
		bool skeletonTracks = clip.GetTracks().size() == 3;
		for (const std::unique_ptr<Animation::Track>& track : clip.GetTracks())
		{
			skeletonTracks = skeletonTracks && track->GetKind() == "skeleton" && track->GetTarget() == "" && track->GetLastKeyTime() > 0.0f;
		}
		Check(skeletonTracks, "of a skeleton track for each curve, whose target is the game object of the Animator");
		const std::vector<std::byte> text = clip.Save();
		Check(!Animation::IsSkeletonClip(text) && Clip::Load(text).Save() == text, "a clip of skeleton tracks saves as JSON and loads the same");
		Clip made(1.0f, false);
		made.AddTrack(std::make_unique<Animation::SkeletonTrack>("Body", "Tip", TransformChannel::Position,
			Curve<Vector3>(Interpolation::Linear, { 0.0f, 1.0f }, { { 0.0f, 1.0f, 0.0f }, { 0.0f, 3.0f, 0.0f } })));
		Check(Clip::Load(made.Save()).Save() == made.Save() && made.GetTracks()[0]->GetTarget() == "Body", "a skeleton track made in code saves and loads");
		CheckThrowsWith<std::runtime_error>([&] { Clip::Load(std::span(data).first(data.size() - 1)); }, "Clip data: it is cut short in the curves",
			"binary clip data names the data in errors");

		const TemporaryFolder folder;
		const std::vector<std::byte> cut(data.begin(), data.end() - 1);
		WriteText(folder.path / "cut.clip", Text(cut));
		const std::u8string path = (folder.path / "cut.clip").u8string();
		CheckThrowsWith<std::runtime_error>([&] { Clip::LoadFile(folder.path / "cut.clip"); },
			std::format("Clip file {}: it is cut short in the curves", std::string(path.begin(), path.end())), "a skeleton clip file names the file in errors");
		WriteText(folder.path / "sample.clip", Text(data));
		Check(Clip::LoadFile(folder.path / "sample.clip").Save() == text, "a skeleton clip file loads like its data");

		struct LoadError
		{
			std::string text;
			std::string fragment;
		};
		const auto one = [](std::string_view track) { return ClipText(1.0f, false, track); };
		const std::vector<LoadError> errors = {
			{ one(R"({"kind": "skeleton", "target": "", "channel": "position", "interpolation": "step", "times": [0], "values": [[0, 0, 0]]})"),
				"tracks[0]: \"joint\" is missing" },
			{ one(SkeletonText("", "", "position", "step", "0", "[0, 0, 0]")), "tracks[0]: the joint name has 0 bytes instead of 1 to 256" },
			{ one(SkeletonText("", std::string(Meshes::c_maxJointNameBytes + 1, 'a'), "position", "step", "0", "[0, 0, 0]")),
				"tracks[0]: the joint name has 257 bytes instead of 1 to 256" },
			{ one(SkeletonText("Body//Mesh", "Tip", "position", "step", "0", "[0, 0, 0]")), "tracks[0]: the target \"Body//Mesh\" has an empty name" },
			{ one(SkeletonText("", "Tip", "size", "step", "0", "[0, 0, 0]")), "tracks[0]: the channel \"size\" is not position, rotation or scale" },
			{ one(SkeletonText("", "Tip", "rotation", "step", "0", "[0, 0, 0]")), "tracks[0]: values[0] is not an array of 4 numbers that floats hold" },
			{ one(SkeletonText("", "Tip", "rotation", "step", "0", "[0, 0, 0, 2]")), "tracks[0]: values[0] is a quaternion of the squared length 4 instead of 1" },
			{ ClipText(0.5f, false, SkeletonText("", "Tip", "position", "step", "1", "[0, 0, 0]")), "tracks[0]: a key is at 1 s, after the end of the clip at 0.5 s" },
		};
		for (const LoadError& error : errors)
		{
			CheckThrowsWith<std::runtime_error>([&] { Clip::Load(Bytes(error.text)); }, "Clip data, " + error.fragment, "the skeleton track " + error.text);
		}

		const Curve<Vector3> line(Interpolation::Linear, { 0.0f }, { { 0.0f, 0.0f, 0.0f } });
		CheckThrowsWith<std::runtime_error>([&] { Animation::SkeletonTrack("", "", TransformChannel::Position, line); },
			"Cannot make the skeleton track: the joint name has 0 bytes", "a track without a joint name");
		CheckThrowsWith<std::runtime_error>([&] { Animation::SkeletonTrack("", "Tip", TransformChannel::Rotation, line); },
			"Cannot make the skeleton track: the rotation takes a curve of quaternions", "a rotation of Vector3 values");
		CheckThrows<std::runtime_error>([&] { Animation::SkeletonTrack("Arm/", "Tip", TransformChannel::Position, line); }, "a target with an empty name");
	}

	// A quad whose skeleton has the joint Root and below each joint the next one of Tip and End, at (0, 1, 0) from its parent, or
	// a static quad for no joints.
	Meshes::MeshData SkinnedQuad(uint32_t jointCount)
	{
		Meshes::MeshData mesh;
		const Math::Vector3 normal = { 0.0f, 0.0f, 1.0f };
		const Math::Vector4 tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
		mesh.vertices = { { { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f }, normal, tangent }, { { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f }, normal, tangent },
			{ { 1.0f, 1.0f, 0.0f }, { 1.0f, 0.0f }, normal, tangent }, { { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f }, normal, tangent } };
		mesh.meshletVertices = { 0, 1, 2, 3 };
		mesh.triangles = { Meshes::PackTriangle(0, 2, 1), Meshes::PackTriangle(0, 3, 2) };
		mesh.meshlets = { { 0, 4, 0, 2 } };
		mesh.meshletBounds = { Meshes::EncloseMeshlet(mesh, mesh.meshlets[0]) };
		mesh.submeshes = { { 0, 1, { 1.0f, 1.0f, 1.0f, 1.0f }, "" } };
		const std::array<std::string_view, 3> names = { "Root", "Tip", "End" };
		for (uint32_t i = 0; i < jointCount; i++)
		{
			const Vector3 offset = { 0.0f, i == 0 ? 0.0f : 1.0f, 0.0f };
			mesh.skeleton.joints.push_back({ std::string(names[i]), i == 0 ? Meshes::c_noParent : i - 1, { offset, c_identity, { 1.0f, 1.0f, 1.0f } },
				Math::Translation({ 0.0f, -static_cast<float>(i), 0.0f }) });
		}
		if (jointCount > 0)
		{
			mesh.skin.assign(mesh.vertices.size(), { Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
		}
		return mesh;
	}

	// A stage whose game object Body below the root has a SkinnedMeshRenderer of "Body.mesh", a quad with the joints Root and Tip,
	// with "Long.mesh", which also has End, and the static "Static.mesh".
	struct SkinnedStage : ControllerStage
	{
		SkinnedStage()
		{
			body = Create("Body", root);
			renderer = body->AddComponent<Scene::SkinnedMeshRenderer>();
			renderer->mesh = "Body.mesh";
			Write("Body.mesh", Text(Meshes::SaveMesh(SkinnedQuad(2))));
			Write("Long.mesh", Text(Meshes::SaveMesh(SkinnedQuad(3))));
			Write("Static.mesh", Text(Meshes::SaveMesh(SkinnedQuad(0))));
		}

		const Meshes::JointPose& Joint(size_t index) const
		{
			return renderer->poses.at(index);
		}

		GameObject* body = nullptr;
		Scene::SkinnedMeshRenderer* renderer = nullptr;
	};

	// Holds Tip of the skinned mesh of Body at y.
	std::string HoldTipText(float y)
	{
		return ClipText(1.0f, true, SkeletonText("Body", "Tip", "position", "step", "0", std::format("[0, {}, 0]", y)));
	}

	bool IsBindPose(const Meshes::JointPose& pose, const Meshes::Joint& joint)
	{
		return pose.translation.x == joint.bind.translation.x && pose.translation.y == joint.bind.translation.y &&
			pose.translation.z == joint.bind.translation.z && pose.rotation.w == joint.bind.rotation.w && pose.scale.x == joint.bind.scale.x;
	}

	void TestSkeletonTrack()
	{
		SkinnedStage stage;
		GameObject* const plain = stage.Create("Plain", stage.root);
		stage.Write("bend.json", ClipText(1.0f, true, SkeletonText("Body", "Tip", "position", "linear", "0, 1", "[0, 1, 0], [0, 3, 0]") + ", " +
			SkeletonText("Body", "Tip", "rotation", "step", "0", "[0, 0, 0.70710677, 0.70710677]") + ", " +
			SkeletonText("Body", "Missing", "position", "step", "0", "[9, 9, 9]") + ", " + SkeletonText("Plain", "Tip", "position", "step", "0", "[9, 9, 9]") +
			", " + SkeletonText("Gone", "Tip", "position", "step", "0", "[9, 9, 9]")));
		Check(stage.renderer->skeleton == nullptr && stage.renderer->poses.empty(), "no skeleton before the animation module sets it");
		stage.root->AddComponent<Animator>()->Play("bend.json");
		stage.Frame();
		Scene::SkinnedMeshRenderer& renderer = *stage.renderer;
		Check(renderer.skeleton != nullptr && renderer.skeleton->joints.size() == 2 && renderer.poseMesh == "Body.mesh" && renderer.poses.size() == 2,
			"the animation module sets the skeleton of the mesh and a pose for each joint");
		if (renderer.poses.size() != 2)
		{
			return;
		}
		CheckVector("a joint takes the value of its track", stage.Joint(1).translation, { 0.0f, 1.5f, 0.0f }, c_tolerance);
		CheckQuaternion("of each channel", stage.Joint(1).rotation, c_quarterTurn, c_tolerance);
		Check(IsBindPose(stage.Joint(0), renderer.skeleton->joints[0]) && stage.Joint(1).scale.y == 1.0f, "a joint without a track has its bind pose");
		Check(stage.body->transform.position.y == 0.0f && plain->transform.position.x == 0.0f, "game objects do not move: the joints are not game objects");

		stage.renderer->mesh = "Long.mesh";
		stage.Frame();
		Check(renderer.poseMesh == "Long.mesh" && renderer.skeleton->joints.size() == 3 && renderer.poses.size() == 3,
			"a new mesh path takes the skeleton of its mesh");
		if (renderer.poses.size() == 3)
		{
			CheckVector("whose joint of the name takes the track", stage.Joint(1).translation, { 0.0f, 2.0f, 0.0f }, c_tolerance);
			Check(IsBindPose(stage.Joint(2), renderer.skeleton->joints[2]), "and the joint that the clip lacks has its bind pose");
		}
		stage.renderer->mesh = "Static.mesh";
		stage.Frame();
		Check(renderer.skeleton != nullptr && renderer.skeleton->joints.empty() && renderer.poses.empty(), "a static mesh has no joints to animate");
		stage.renderer->mesh.clear();
		stage.Frame();
		Check(renderer.skeleton == nullptr && renderer.poses.empty() && renderer.poseMesh.empty(), "nor has an empty mesh path");
		stage.renderer->mesh = "Missing.mesh";
		CheckThrowsWith<std::runtime_error>([&] { stage.Frame(); }, "Missing.mesh", "a mesh file that cannot be read throws with its path");
	}

	void TestUntrackedJoints()
	{
		SkinnedStage stage;
		stage.Write("tip.json", HoldTipText(5.0f));
		stage.Write("root.json", ClipText(1.0f, true, SkeletonText("Body", "Root", "position", "step", "0", "[7, 0, 0]")));
		Animator* const animator = stage.root->AddComponent<Animator>();
		animator->Play("tip.json");
		stage.Frame();
		Check(stage.Joint(1).translation.y == 5.0f && stage.Joint(0).translation.x == 0.0f, "the clip animates Tip only");
		animator->Play("root.json");
		stage.Frame();
		Check(stage.Joint(0).translation.x == 7.0f && stage.Joint(1).translation.y == 1.0f,
			"a joint that the clip of the frame does not animate has its bind pose, not the value of an earlier clip");
		stage.renderer->poses[1].translation.y = 100.0f;
		stage.Frame();
		Check(stage.Joint(1).translation.y == 1.0f, "nor a value set between frames");
	}

	void TestSkeletonBlending()
	{
		SkinnedStage stage;
		stage.Write("low.json", ClipText(1.0f, true, SkeletonText("Body", "Tip", "position", "step", "0", "[0, 1, 0]") + ", " +
			SkeletonText("Body", "Tip", "rotation", "step", "0", "[0, 0, 0, 1]")));
		stage.Write("high.json", ClipText(1.0f, true, SkeletonText("Body", "Tip", "position", "step", "0", "[0, 3, 0]") + ", " +
			SkeletonText("Body", "Tip", "rotation", "step", "0", "[0, 0, 0.70710677, 0.70710677]")));
		Animator* const animator = stage.Play(OneLayerText(ParameterText("speed", "float", "0.5"),
			StateText("A", Tree1D("speed", R"({"clip": "low.json", "threshold": 0}, {"clip": "high.json", "threshold": 1})"), ""), ""));
		stage.Frame();
		CheckVector("a 1D blend tree halfway gives the position halfway", stage.Joint(1).translation, { 0.0f, 2.0f, 0.0f }, c_tolerance);
		CheckQuaternion("and the rotation halfway", stage.Joint(1).rotation, c_eighthTurn, c_tolerance);
		animator->SetFloat("speed", 1.0f);
		stage.Frame();
		CheckVector("and at the end, the last clip", stage.Joint(1).translation, { 0.0f, 3.0f, 0.0f }, c_tolerance);

		// A crossfade halfway between two clips.
		SkinnedStage fading;
		fading.Write("low.json", HoldTipText(1.0f));
		fading.Write("high.json", HoldTipText(3.0f));
		Animator* const crossFading = fading.root->AddComponent<Animator>();
		crossFading->Play("low.json");
		fading.Frame();
		crossFading->CrossFade("high.json", 2.0f * c_deltaSeconds);
		fading.Frame();
		CheckVector("a crossfade halfway", fading.Joint(1).translation, { 0.0f, 2.0f, 0.0f }, c_tolerance);
	}

	void TestSkeletonLayers()
	{
		struct Case
		{
			std::string blending;
			float weight;
			std::string mask;
			float tipY;
		};
		// The lower layer holds Tip at y = 1 and the upper one at y = 3, or moves it from its first key by 2 for the additive layer.
		for (const Case& test : { Case{ "override", 1.0f, "", 3.0f }, Case{ "override", 0.5f, "", 2.0f }, Case{ "override", 1.0f, R"("Body")", 3.0f },
			Case{ "override", 1.0f, R"("")", 3.0f }, Case{ "override", 1.0f, R"("Arm")", 1.0f }, Case{ "additive", 1.0f, "", 3.0f },
			Case{ "additive", 0.5f, R"("Body")", 2.0f }, Case{ "additive", 1.0f, R"("Arm")", 1.0f } })
		{
			SkinnedStage stage;
			stage.Write("base.json", HoldTipText(1.0f));
			stage.Write("upper.json", test.blending == "override" ? HoldTipText(3.0f) :
				ClipText(1.0f, true, SkeletonText("Body", "Tip", "position", "step", "0, 0.25", "[0, 5, 0], [0, 7, 0]")));
			stage.Play(ControllerText("", LayerText("Base", "override", 1.0f, "", "A", StateText("A", ClipMotion("base.json"), ""), "") + ", " +
				LayerText("Upper", test.blending, test.weight, test.mask, "A", StateText("A", ClipMotion("upper.json"), ""), "")));
			stage.Frame();
			stage.Frame();
			CheckNear(std::format("Tip with the {} layer of the weight {} and the mask [{}]", test.blending, test.weight, test.mask),
				stage.Joint(1).translation.y, test.tipY, c_tolerance);
		}
	}

	// A skeleton clip file, as MeshConverter makes them, on the game object of the Animator.
	void TestSkeletonClipPlayback()
	{
		Stage stage;
		Scene::SkinnedMeshRenderer* const renderer = stage.root->AddComponent<Scene::SkinnedMeshRenderer>();
		renderer->mesh = "Body.mesh";
		stage.Write("Body.mesh", Text(Meshes::SaveMesh(SkinnedQuad(2))));
		stage.Write("Body.Move.clip", Text(Animation::SaveSkeletonClip(SampleSkeletonClip())));
		stage.root->AddComponent<Animator>()->Play("Body.Move.clip");
		stage.Frame(0.5f);
		Check(renderer->poses.size() == 2, "the renderer of the game object of the Animator has its poses");
		if (renderer->poses.size() == 2)
		{
			CheckVector("a linear curve halfway", renderer->poses[0].translation, { 1.0f, 0.0f, 0.0f }, c_tolerance);
			CheckQuaternion("a stepped curve at its second key", renderer->poses[1].rotation, c_quarterTurn, c_tolerance);
			CheckVector("a cubic spline without tangents halfway", renderer->poses[1].scale, { 2.0f, 2.0f, 2.0f }, c_tolerance);
		}
	}

	// ---------------------------------------------------------------------------------------------------------------- IK

	// Positions in meters after float math over a few joints and passes.
	constexpr double c_ikTolerance = 2e-5;
	constexpr double c_angleTolerance = 1e-4;	// Radians.
	// A chain stops within its tolerance of the target, 0.0001 m by default.
	constexpr double c_chainTolerance = 0.0001 + c_ikTolerance;
	// Two solves of nearly the same goal.
	constexpr double c_sameTolerance = 2e-6;
	constexpr Vector3 c_noOffset = { 0.0f, 0.0f, 0.0f };
	constexpr Vector3 c_up = { 0.0f, 1.0f, 0.0f };

	struct TestJoint
	{
		std::string name;
		uint32_t parent;
		Vector3 offset;	// From the parent, in the bind pose, which turns no joint.
	};

	// The quad of SkinnedQuad with the joints.
	Meshes::MeshData JointMesh(const std::vector<TestJoint>& joints)
	{
		Meshes::MeshData mesh = SkinnedQuad(0);
		std::vector<Vector3> positions;
		for (const TestJoint& joint : joints)
		{
			positions.push_back(joint.parent == Meshes::c_noParent ? joint.offset : positions[joint.parent] + joint.offset);
			mesh.skeleton.joints.push_back({ joint.name, joint.parent, { joint.offset, c_identity, { 1.0f, 1.0f, 1.0f } },
				Math::Translation(positions.back() * -1.0f) });
		}
		mesh.skin.assign(mesh.vertices.size(), { Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } });
		return mesh;
	}

	// Hip at the origin, Knee bent toward +z below it, Foot below Knee and Toe in front of Foot: an upper bone of sqrt(1.04) and a
	// lower one of sqrt(2.29).
	std::vector<TestJoint> LegJoints()
	{
		return { { "Hip", Meshes::c_noParent, c_noOffset }, { "Knee", 0, { 0.0f, -1.0f, 0.2f } }, { "Foot", 1, { 0.0f, -1.5f, -0.2f } },
			{ "Toe", 2, { 0.0f, 0.0f, 0.3f } } };
	}

	const double c_upperLength = std::sqrt(1.04);
	const double c_lowerLength = std::sqrt(2.29);

	// A stage whose root has the SkinnedMeshRenderer of "Limb.mesh" with the joints and an Animator that plays nothing, with the
	// root game object Target.
	struct IKStage : Stage
	{
		explicit IKStage(const std::vector<TestJoint>& joints)
		{
			Write("Limb.mesh", Text(Meshes::SaveMesh(JointMesh(joints))));
			renderer = root->AddComponent<Scene::SkinnedMeshRenderer>();
			renderer->mesh = "Limb.mesh";
			animator = root->AddComponent<Animator>();
			target = level.CreateGameObject("Target");
		}

		void AddPhysics()
		{
			world.AddModule(Physics::CreateImpulsePhysicsModule(Physics::BroadPhaseKind::AabbTree, folder.path));
		}

		// A static box, which turns by the rotation around its center.
		Physics::BoxCollider* AddBox(const Vector3& center, const Vector3& size, const Quaternion& rotation = c_identity)
		{
			GameObject* const box = level.CreateGameObject("Box");
			box->transform.position = center;
			box->transform.rotation = rotation;
			Physics::BoxCollider* const collider = box->AddComponent<Physics::BoxCollider>();
			collider->size = size;
			return collider;
		}

		// Of the skeleton that the animation module set in a frame.
		uint32_t Index(std::string_view name) const
		{
			return Meshes::FindJoint(*renderer->skeleton, name).value();
		}

		const Meshes::JointPose& Local(std::string_view name) const
		{
			return renderer->poses.at(Index(name));
		}

		Math::Matrix4x4 JointMatrix(std::string_view name) const
		{
			const std::vector<Meshes::Joint>& joints = renderer->skeleton->joints;
			uint32_t joint = Index(name);
			Math::Matrix4x4 matrix = Meshes::PoseMatrix(renderer->poses.at(joint));
			for (joint = joints[joint].parent; joint != Meshes::c_noParent; joint = joints[joint].parent)
			{
				matrix = matrix * Meshes::PoseMatrix(renderer->poses.at(joint));
			}
			return matrix * renderer->skeleton->rootParent * root->transform.GetWorldMatrix();
		}

		// In the world.
		Vector3 Position(std::string_view name) const
		{
			return Math::TransformPoint(c_noOffset, JointMatrix(name));
		}

		Quaternion Rotation(std::string_view name) const
		{
			return Math::ToQuaternion(JointMatrix(name));
		}

		Vector3 Axis(std::string_view name, const Vector3& axis) const
		{
			return Math::Normalize(Math::TransformDirection(axis, JointMatrix(name)));
		}

		bool Finite() const
		{
			for (const Meshes::JointPose& pose : renderer->poses)
			{
				for (const float value : { pose.translation.x, pose.translation.y, pose.translation.z, pose.rotation.x, pose.rotation.y,
					pose.rotation.z, pose.rotation.w, pose.scale.x, pose.scale.y, pose.scale.z })
				{
					if (!std::isfinite(value))
					{
						return false;
					}
				}
			}
			return true;
		}

		bool IsBind() const
		{
			for (size_t i = 0; i < renderer->poses.size(); i++)
			{
				if (!IsBindPose(renderer->poses[i], renderer->skeleton->joints[i]))
				{
					return false;
				}
			}
			return true;
		}

		Scene::SkinnedMeshRenderer* renderer = nullptr;
		Animator* animator = nullptr;
		GameObject* target = nullptr;
	};

	double Distance(const Vector3& a, const Vector3& b)
	{
		return Math::Length(a - b);
	}

	// The angle in radians between the vectors.
	double AngleBetween(const Vector3& a, const Vector3& b)
	{
		return std::atan2(Math::Length(Math::Cross(a, b)), Math::Dot(a, b));
	}

	// The part of the vector perpendicular to the unit axis.
	Vector3 Across(const Vector3& vector, const Vector3& axis)
	{
		return vector - axis * Math::Dot(vector, axis);
	}

	// The same rotation as the expected one, which may have the other sign.
	void CheckRotation(const std::string& name, Quaternion actual, const Quaternion& expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		if (actual.x * expected.x + actual.y * expected.y + actual.z * expected.z + actual.w * expected.w < 0.0f)
		{
			actual = { -actual.x, -actual.y, -actual.z, -actual.w };
		}
		CheckQuaternion(name, actual, expected, tolerance, location);
	}

	Animation::TwoBoneIK* AddLegIK(IKStage& stage)
	{
		Animation::TwoBoneIK* const ik = stage.root->AddComponent<Animation::TwoBoneIK>();
		ik->root = "Hip";
		ik->mid = "Knee";
		ik->tip = "Foot";
		ik->target = stage.target;
		return ik;
	}

	constexpr Vector3 c_legTarget = { 0.5f, -1.8f, 0.6f };

	void CheckLegLengths(const IKStage& stage, const std::string& name, double scale = 1.0,
		const std::source_location& location = std::source_location::current())
	{
		CheckNear(name + ": the upper bone keeps its length", Distance(stage.Position("Knee"), stage.Position("Hip")), c_upperLength * scale,
			c_ikTolerance * scale, location);
		CheckNear(name + ": the lower bone keeps its length", Distance(stage.Position("Foot"), stage.Position("Knee")), c_lowerLength * scale,
			c_ikTolerance * scale, location);
		CheckNear(name + ": a joint below the tip keeps its offset", Distance(stage.Position("Toe"), stage.Position("Foot")), 0.3 * scale,
			c_ikTolerance * scale, location);
	}

	void TestTwoBoneIK()
	{
		{
			IKStage stage(LegJoints());
			AddLegIK(stage);
			stage.target->transform.position = c_legTarget;
			stage.Frame();
			CheckVector("the tip of a two-bone IK reaches a target in reach", stage.Position("Foot"), c_legTarget, c_ikTolerance);
			Check(stage.Position("Hip").x == 0.0f && stage.Position("Hip").y == 0.0f && stage.Position("Hip").z == 0.0f, "its root stays");
			CheckLegLengths(stage, "two-bone IK");

			// The pose bends the knee toward +z of the line from the hip to the foot; the limb turns that side with it.
			const Vector3 line = Math::Normalize(c_legTarget);
			const Vector3 side = Math::Rotate({ 0.0f, 0.0f, 1.0f }, Math::RotationBetween({ 0.0f, -1.0f, 0.0f }, line));
			Check(Math::Dot(Across(stage.Position("Knee"), line), side) > 0.0f, "without a hint the limb bends to the side of the pose");

			const std::vector<Meshes::JointPose> first = stage.renderer->poses;
			stage.Frame();
			Check(stage.renderer->poses.size() == first.size() && std::equal(first.begin(), first.end(), stage.renderer->poses.begin(),
				[](const Meshes::JointPose& a, const Meshes::JointPose& b)
				{
					return a.translation.x == b.translation.x && a.translation.y == b.translation.y && a.translation.z == b.translation.z &&
						a.rotation.x == b.rotation.x && a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z && a.rotation.w == b.rotation.w;
				}), "the next frame gives the same pose: nothing of the frame before adds up");

			stage.animation->SetInverseKinematics(false);
			stage.Frame();
			Check(!stage.animation->GetInverseKinematics() && stage.IsBind(), "with IK off the module leaves the pose of the clips");
			stage.animation->SetInverseKinematics(true);
			stage.Frame();
			CheckVector("and turned on again it solves", stage.Position("Foot"), c_legTarget, c_ikTolerance);
		}

		// A hint on either side, then halfway toward one.
		double freeAngle = 0.0;
		const Vector3 line = Math::Normalize(c_legTarget);
		const Vector3 hintPosition = { 2.0f, -1.0f, 0.0f };
		for (const float hintWeight : { 0.0f, 1.0f, 0.5f })
		{
			for (const float side : { 1.0f, -1.0f })
			{
				IKStage stage(LegJoints());
				Animation::TwoBoneIK* const ik = AddLegIK(stage);
				stage.target->transform.position = c_legTarget;
				ik->hint = stage.level.CreateGameObject("Hint");
				ik->hint->transform.position = hintPosition * side;
				ik->hintWeight = hintWeight;
				stage.Frame();
				CheckVector(std::format("the tip reaches the target with the hint weight {}", hintWeight), stage.Position("Foot"), c_legTarget,
					c_ikTolerance);
				CheckLegLengths(stage, "with a hint");
				const double angle = std::atan2(Math::Dot(Math::Cross(Across(stage.Position("Knee"), line), Across(hintPosition * side, line)), line),
					Math::Dot(Across(stage.Position("Knee"), line), Across(hintPosition * side, line)));
				if (hintWeight == 0.0f && side == 1.0f)
				{
					freeAngle = angle;
					Check(std::abs(angle) > 0.1, "the hint is off the plane of the pose");
				}
				else if (hintWeight == 1.0f)
				{
					CheckNear(std::format("the knee bends toward the hint on the side {}", side), angle, 0.0, c_angleTolerance);
				}
				else if (hintWeight == 0.5f && side == 1.0f)
				{
					CheckNear("the hint weight 0.5 turns the knee halfway toward the hint", angle, freeAngle / 2.0, c_angleTolerance);
				}
			}
		}

		// Out of reach, the limb stretches toward the target; nearer than the difference of the bones, it folds.
		{
			IKStage stage(LegJoints());
			AddLegIK(stage);
			stage.target->transform.position = { 0.0f, -5.0f, 1.0f };
			stage.Frame();
			const Vector3 toward = Math::Normalize(stage.target->transform.position);
			CheckVector("a target out of reach stretches the limb toward it", stage.Position("Foot"), toward * static_cast<float>(c_upperLength +
				c_lowerLength), c_ikTolerance);
			CheckNear("with the knee on the line", Math::Length(Math::Cross(stage.Position("Knee"), toward)), 0.0, c_ikTolerance);

			stage.target->transform.position = { 0.0f, -0.1f, 0.0f };
			stage.Frame();
			CheckVector("a target nearer than the difference of the bones folds the limb toward it", stage.Position("Foot"),
				{ 0.0f, static_cast<float>(c_upperLength - c_lowerLength), 0.0f }, c_ikTolerance);
			CheckLegLengths(stage, "folded");

			stage.target->transform.position = c_noOffset;
			stage.Frame();
			CheckNear("a target at the root folds the limb", Math::Length(stage.Position("Foot")), c_lowerLength - c_upperLength, c_ikTolerance);
			Check(stage.Finite(), "without values that are not finite");
		}

		// The weights.
		IKStage solved(LegJoints());
		AddLegIK(solved);
		solved.target->transform.position = c_legTarget;
		solved.Frame();
		{
			IKStage stage(LegJoints());
			AddLegIK(stage)->weight = 0.0f;
			stage.target->transform.position = c_legTarget;
			stage.Frame();
			Check(stage.IsBind(), "the weight 0 leaves the pose");
			stage.root->GetComponent<Animation::TwoBoneIK>()->weight = 0.5f;
			stage.Frame();
			for (const std::string_view joint : { "Hip", "Knee" })
			{
				CheckQuaternion(std::format("the weight 0.5 turns {} halfway", joint), stage.Local(joint).rotation,
					Math::Slerp(c_identity, solved.Local(joint).rotation, 0.5f), c_tolerance);
			}
		}
		{
			IKStage stage(LegJoints());
			AddLegIK(stage)->targetPositionWeight = 0.5f;
			stage.target->transform.position = c_legTarget;
			stage.Frame();
			CheckVector("the target position weight 0.5 moves the tip halfway", stage.Position("Foot"),
				Math::Lerp({ 0.0f, -2.5f, 0.0f }, c_legTarget, 0.5f), c_ikTolerance);
		}
		{
			const Quaternion turned = Math::QuaternionFromAxisAngle({ 1.0f, 2.0f, 3.0f }, 0.7f);
			IKStage stage(LegJoints());
			Animation::TwoBoneIK* const ik = AddLegIK(stage);
			ik->targetRotationWeight = 1.0f;
			stage.target->transform.position = c_legTarget;
			stage.target->transform.rotation = turned;
			stage.Frame();
			CheckRotation("the target rotation weight 1 gives the tip the rotation of the target", stage.Rotation("Foot"), turned, 1e-5);
			CheckVector("and the tip still reaches it", stage.Position("Foot"), c_legTarget, c_ikTolerance);
			ik->targetRotationWeight = 0.5f;
			stage.Frame();
			CheckRotation("the weight 0.5 turns it halfway", stage.Rotation("Foot"), Math::Slerp(solved.Rotation("Foot"), turned, 0.5f), 1e-5);
			const Quaternion free = solved.Rotation("Foot");
			Check(std::abs(free.x * turned.x + free.y * turned.y + free.z * turned.z + free.w * turned.w) < 0.99f,
				"the weight 0 turns the tip with the limb only");
		}
	}

	// Inputs without a direction or a length.
	void TestTwoBoneDegenerate()
	{
		{
			std::vector<TestJoint> joints = LegJoints();
			joints[1].offset = c_noOffset;
			IKStage stage(joints);
			AddLegIK(stage);
			stage.target->transform.position = c_legTarget;
			stage.Frame();
			Check(stage.IsBind(), "a bone of the length 0 leaves the pose");
		}

		// A straight limb bends toward the hint, and without one in some direction.
		std::vector<TestJoint> straight = LegJoints();
		straight[1].offset = { 0.0f, -1.0f, 0.0f };
		straight[2].offset = { 0.0f, -1.0f, 0.0f };
		for (const float side : { 1.0f, -1.0f, 0.0f })
		{
			IKStage stage(straight);
			Animation::TwoBoneIK* const ik = AddLegIK(stage);
			stage.target->transform.position = { 0.0f, -1.5f, 0.0f };
			if (side != 0.0f)
			{
				ik->hint = stage.level.CreateGameObject("Hint");
				ik->hint->transform.position = { 0.0f, -1.0f, side };
			}
			stage.Frame();
			CheckVector(std::format("a straight limb reaches the target with the hint side {}", side), stage.Position("Foot"),
				{ 0.0f, -1.5f, 0.0f }, c_ikTolerance);
			if (side != 0.0f)
			{
				CheckNear("and bends toward the hint", stage.Position("Knee").z, side * std::sqrt(1.0 - 0.75 * 0.75), c_ikTolerance);
			}
			Check(stage.Finite(), "without values that are not finite");
		}

		// A hint on the line from the root to the target says nothing.
		{
			IKStage stage(LegJoints());
			Animation::TwoBoneIK* const ik = AddLegIK(stage);
			stage.target->transform.position = c_legTarget;
			ik->hint = stage.target;
			stage.Frame();
			CheckVector("a hint at the target counts as none", stage.Position("Foot"), c_legTarget, c_ikTolerance);
			CheckVector("and bends as without one", stage.Position("Knee"), [] {
				IKStage free(LegJoints());
				AddLegIK(free);
				free.target->transform.position = c_legTarget;
				free.Frame();
				return free.Position("Knee");
			}(), c_ikTolerance);
		}
	}

	// The game object turns, moves and scales by the same amount along each axis, like the fox at 0.0035.
	void TestIKScale()
	{
		for (const float scale : { 2.0f, 0.0035f })
		{
			IKStage stage(LegJoints());
			AddLegIK(stage);
			stage.root->transform.position = { 1.0f, 2.0f, 3.0f };
			stage.root->transform.rotation = Math::QuaternionFromAxisAngle({ 0.3f, 1.0f, -0.2f }, 0.8f);
			stage.root->transform.scale = { scale, scale, scale };
			const Vector3 goal = Math::TransformPoint(c_legTarget, stage.root->transform.GetWorldMatrix());
			stage.target->transform.position = goal;
			stage.Frame();
			// Floats of the world positions round to about 2e-7 of 3 m.
			const double tolerance = c_ikTolerance * scale + 1e-6;
			CheckVector(std::format("with the scale {} the tip reaches the target", scale), stage.Position("Foot"), goal, tolerance);
			CheckNear("the upper bone keeps its scaled length", Distance(stage.Position("Knee"), stage.Position("Hip")), c_upperLength * scale,
				tolerance);
			CheckNear("the lower bone keeps its scaled length", Distance(stage.Position("Foot"), stage.Position("Knee")), c_lowerLength * scale,
				tolerance);
		}
	}

	// J0 at the origin and four bones up from it, of the lengths 1, sqrt(1.01), sqrt(1.01) and 0.5.
	std::vector<TestJoint> ChainJoints()
	{
		return { { "J0", Meshes::c_noParent, c_noOffset }, { "J1", 0, { 0.0f, 1.0f, 0.0f } }, { "J2", 1, { 0.1f, 1.0f, 0.0f } },
			{ "J3", 2, { 0.0f, 1.0f, 0.1f } }, { "J4", 3, { 0.0f, 0.5f, 0.0f } } };
	}

	Animation::ChainIK* AddChainIK(IKStage& stage, std::string root, std::string tip)
	{
		Animation::ChainIK* const ik = stage.root->AddComponent<Animation::ChainIK>();
		ik->root = std::move(root);
		ik->tip = std::move(tip);
		ik->target = stage.target;
		return ik;
	}

	void CheckChainLengths(const IKStage& stage, const std::string& name, const std::source_location& location = std::source_location::current())
	{
		const std::array<double, 4> lengths = { 1.0, std::sqrt(1.01), std::sqrt(1.01), 0.5 };
		for (size_t i = 0; i < lengths.size(); i++)
		{
			CheckNear(std::format("{}: the bone {} keeps its length", name, i), Distance(stage.Position(std::format("J{}", i + 1)),
				stage.Position(std::format("J{}", i))), lengths[i], c_ikTolerance, location);
		}
	}

	void TestChainIK()
	{
		constexpr Vector3 c_goal = { 1.5f, 2.0f, 0.5f };
		double oneIteration = 0.0;
		for (const int32_t iterations : { 15, 1 })
		{
			IKStage stage(ChainJoints());
			AddChainIK(stage, "J0", "J4")->maxIterations = iterations;
			stage.target->transform.position = c_goal;
			stage.Frame();
			CheckChainLengths(stage, std::format("a chain of {} passes", iterations));
			Check(stage.Position("J0").x == 0.0f && stage.Position("J0").y == 0.0f && stage.Position("J0").z == 0.0f, "its root stays");
			if (iterations == 15)
			{
				CheckNear("the tip of a chain of four bones reaches a target in reach", Distance(stage.Position("J4"), c_goal), 0.0,
					c_chainTolerance);
			}
			else
			{
				oneIteration = Distance(stage.Position("J4"), c_goal);
				Check(oneIteration > 0.001 && oneIteration < Distance({ 0.1f, 3.5f, 0.1f }, c_goal),
					std::format("one pass moves the tip toward the target and stops short of it, at {}", oneIteration));
			}
		}

		// Two and three joints.
		{
			IKStage stage(ChainJoints());
			AddChainIK(stage, "J2", "J4");
			stage.target->transform.position = { 0.8f, 2.5f, 0.3f };
			stage.Frame();
			CheckVector("a chain of two bones reaches a target in reach", stage.Position("J4"), { 0.8f, 2.5f, 0.3f }, c_chainTolerance);
			CheckChainLengths(stage, "two bones");

			stage.root->GetComponent<Animation::ChainIK>()->root = "J3";
			stage.Frame();
			const Vector3 j3 = stage.Position("J3");
			CheckVector("a chain of one bone points at the target", stage.Position("J4"), j3 + Math::Normalize(Vector3{ 0.8f, 2.5f, 0.3f } - j3) * 0.5f,
				c_ikTolerance);
		}

		// Out of reach, the chain stretches toward the target, also in one pass.
		for (const int32_t iterations : { 15, 1 })
		{
			IKStage stage(ChainJoints());
			AddChainIK(stage, "J0", "J4")->maxIterations = iterations;
			stage.target->transform.position = { 3.0f, 4.0f, 0.0f };
			stage.Frame();
			CheckChainLengths(stage, std::format("stretched in {} passes", iterations));
			for (const std::string_view joint : { "J1", "J2", "J3", "J4" })
			{
				CheckNear(std::format("a target out of reach puts {} on the line to it in {} passes", joint, iterations),
					Math::Length(Math::Cross(stage.Position(joint), { 0.6f, 0.8f, 0.0f })), 0.0, c_ikTolerance);
			}
		}

		// The tolerance is a distance in the world: the tip starts 0.25 m above the target, in reach, which is 0.125 bind lengths
		// with the scale 2 and 0.5 with the scale 0.5.
		for (const float scale : { 2.0f, 0.5f })
		{
			IKStage stage(ChainJoints());
			Animation::ChainIK* const ik = AddChainIK(stage, "J0", "J4");
			ik->tolerance = scale == 2.0f ? 0.2f : 0.3f;
			stage.root->transform.scale = { scale, scale, scale };
			stage.target->transform.position = Vector3{ 0.1f, 3.5f, 0.1f } * scale - Vector3{ 0.0f, 0.25f, 0.0f };
			stage.Frame();
			if (scale == 2.0f)
			{
				Check(!stage.IsBind(), "with the scale 2 a tip 0.25 m from the target and the tolerance 0.2 m moves");
				Check(Distance(stage.Position("J4"), stage.target->transform.position) <= ik->tolerance, "to within the tolerance");
			}
			else
			{
				Check(stage.IsBind(), "with the scale 0.5 a tip 0.25 m from the target and the tolerance 0.3 m does not move");
			}
		}

		// A tolerance from where the tip starts leaves the chain; the weights.
		{
			IKStage stage(ChainJoints());
			Animation::ChainIK* const ik = AddChainIK(stage, "J0", "J4");
			ik->tolerance = 10.0f;
			stage.target->transform.position = c_goal;
			stage.Frame();
			Check(stage.IsBind(), "a tip within the tolerance of the target does not move");
			ik->tolerance = 0.0001f;
			ik->weight = 0.0f;
			stage.Frame();
			Check(stage.IsBind(), "nor does the weight 0");

			const Quaternion turned = Math::QuaternionFromAxisAngle({ -1.0f, 0.5f, 2.0f }, 1.1f);
			ik->weight = 1.0f;
			ik->tipRotationWeight = 1.0f;
			stage.target->transform.rotation = turned;
			stage.Frame();
			CheckRotation("the tip rotation weight 1 gives the tip the rotation of the target", stage.Rotation("J4"), turned, 1e-5);
		}
	}

	// Neck at the origin and Head above it.
	std::vector<TestJoint> HeadJoints()
	{
		return { { "Neck", Meshes::c_noParent, c_noOffset }, { "Head", 0, { 0.0f, 1.0f, 0.0f } } };
	}

	Animation::LookAtIK* AddLookAt(IKStage& stage, std::string bone)
	{
		Animation::LookAtIK* const ik = stage.root->AddComponent<Animation::LookAtIK>();
		ik->bone = std::move(bone);
		ik->target = stage.target;
		return ik;
	}

	void TestLookAtIK()
	{
		constexpr Vector3 c_head = { 0.0f, 1.0f, 0.0f };
		constexpr Vector3 c_aim = { 0.0f, 0.0f, 1.0f };
		{
			IKStage stage(HeadJoints());
			AddLookAt(stage, "Head");
			stage.target->transform.position = c_head + Vector3{ 1.0f, 0.5f, 2.0f };
			stage.Frame();
			const Vector3 aim = stage.Axis("Head", c_aim);
			CheckVector("the aim axis points at the target", aim, Math::Normalize(Vector3{ 1.0f, 0.5f, 2.0f }), c_angleTolerance);
			CheckVector("the up axis turns to the side of the world up axis", stage.Axis("Head", c_up), Math::Normalize(Across(c_up, aim)),
				c_angleTolerance);
			CheckVector("the joint stays", stage.Position("Head"), c_head, c_tolerance);

			// The game object turned around z: the world up axis still sets the twist.
			stage.root->transform.rotation = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 0.5f);
			stage.Frame();
			const Vector3 turnedAim = stage.Axis("Head", c_aim);
			CheckVector("under a turned game object the aim axis points at the target", turnedAim,
				Math::Normalize(stage.target->transform.position - stage.Position("Head")), c_angleTolerance);
			CheckVector("and the up axis to the side of the world up axis", stage.Axis("Head", c_up), Math::Normalize(Across(c_up, turnedAim)),
				c_angleTolerance);
		}

		// The largest angle, a target right behind, one right above, axes of other lengths.
		{
			IKStage stage(HeadJoints());
			Animation::LookAtIK* const ik = AddLookAt(stage, "Head");
			ik->maxAngle = std::numbers::pi_v<float> / 4.0f;
			stage.target->transform.position = c_head + Vector3{ 1.0f, 0.0f, -1.0f };
			stage.Frame();
			CheckVector("a target past the largest angle turns the aim by that angle toward it", stage.Axis("Head", c_aim),
				{ c_halfSqrt2, 0.0f, c_halfSqrt2 }, c_angleTolerance);

			ik->maxAngle = std::numbers::pi_v<float>;
			stage.target->transform.position = c_head + Vector3{ 0.0f, 0.0f, -2.0f };
			stage.Frame();
			CheckVector("a target right behind turns no aim", stage.Axis("Head", c_aim), c_aim, c_angleTolerance);
			Check(stage.Finite(), "and gives finite values");

			stage.target->transform.position = c_head + Vector3{ 0.0f, 3.0f, 0.0f };
			stage.Frame();
			CheckVector("a target right above turns the aim up", stage.Axis("Head", c_aim), c_up, c_angleTolerance);
			Check(stage.Finite(), "without a twist and values that are not finite");

			stage.target->transform.position = c_head;
			stage.Frame();
			Check(stage.IsBind(), "a target at the joint turns nothing");

			ik->aimAxis = { 3.0f, 0.0f, 0.0f };
			ik->upAxis = { 0.0f, 0.0f, 2.0f };
			stage.target->transform.position = c_head + Vector3{ -1.0f, 1.0f, 1.0f };
			stage.Frame();
			const Vector3 aim = stage.Axis("Head", { 1.0f, 0.0f, 0.0f });
			CheckVector("axes of any length", aim, Math::Normalize(Vector3{ -1.0f, 1.0f, 1.0f }), c_angleTolerance);
			CheckVector("and the up axis that they give", stage.Axis("Head", { 0.0f, 0.0f, 1.0f }), Math::Normalize(Across(c_up, aim)),
				c_angleTolerance);
		}

		// A neck at half the weight and a head: the head looks at the target.
		{
			IKStage stage(HeadJoints());
			AddLookAt(stage, "Neck")->weight = 0.5f;
			AddLookAt(stage, "Head");
			stage.target->transform.position = { 2.0f, 2.0f, 1.0f };
			stage.Frame();
			Check(std::abs(stage.Local("Neck").rotation.w - 1.0f) > 1e-3f, "the neck turns");
			CheckVector("and the head after it looks at the target", stage.Axis("Head", c_aim),
				Math::Normalize(Vector3{ 2.0f, 2.0f, 1.0f } - stage.Position("Head")), c_angleTolerance);

			IKStage full(HeadJoints());
			AddLookAt(full, "Neck");
			full.target->transform.position = { 2.0f, 2.0f, 1.0f };
			full.Frame();
			CheckQuaternion("the weight 0.5 turns the joint halfway", stage.Local("Neck").rotation,
				Math::Slerp(c_identity, full.Local("Neck").rotation, 0.5f), c_tolerance);
		}
	}

	// Hips 1 m above the origin with three legs: the left and right of three joints, at x = -0.3 and 0.3, and the back one of four, at
	// z = -0.6, each with its foot at y = 0; Head above the hips in front.
	std::vector<TestJoint> BodyJoints()
	{
		return { { "Hips", Meshes::c_noParent, { 0.0f, 1.0f, 0.0f } },
			{ "LThigh", 0, { -0.3f, 0.0f, 0.0f } }, { "LKnee", 1, { 0.0f, -0.5f, 0.05f } }, { "LFoot", 2, { 0.0f, -0.5f, -0.05f } },
			{ "RThigh", 0, { 0.3f, 0.0f, 0.0f } }, { "RKnee", 4, { 0.0f, -0.5f, 0.05f } }, { "RFoot", 5, { 0.0f, -0.5f, -0.05f } },
			{ "BThigh", 0, { 0.0f, 0.0f, -0.6f } }, { "BKnee", 7, { 0.0f, -0.4f, 0.05f } }, { "BAnkle", 8, { 0.0f, -0.4f, -0.1f } },
			{ "BFoot", 9, { 0.0f, -0.2f, 0.05f } }, { "Head", 0, { 0.0f, 0.3f, 0.5f } } };
	}

	constexpr Vector3 c_leftFoot = { -0.3f, 0.0f, 0.0f };
	constexpr Vector3 c_rightFoot = { 0.3f, 0.0f, 0.0f };
	constexpr Vector3 c_backFoot = { 0.0f, 0.0f, -0.6f };
	constexpr Vector3 c_pillar = { 0.2f, 2.0f, 0.2f };	// Under one foot.
	constexpr Vector3 c_floor = { 10.0f, 1.0f, 10.0f };

	Animation::FootPlacement* AddFeet(IKStage& stage)
	{
		Animation::FootPlacement* const feet = stage.root->AddComponent<Animation::FootPlacement>();
		feet->hips = "Hips";
		feet->legRoots = { "LThigh", "RThigh", "BThigh" };
		feet->feet = { "LFoot", "RFoot", "BFoot" };
		feet->smoothTime = 0.0f;
		return feet;
	}

	// A pillar of the top height under the foot.
	Physics::BoxCollider* AddPillar(IKStage& stage, const Vector3& foot, float top)
	{
		return stage.AddBox({ foot.x, top - c_pillar.y / 2.0f, foot.z }, c_pillar);
	}

	struct Heights
	{
		float left;
		float right;
		float back;
	};

	void CheckFeet(const IKStage& stage, const std::string& name, const Heights& heights, double tolerance = c_ikTolerance,
		const std::source_location& location = std::source_location::current())
	{
		CheckVector(name + ": the left foot", stage.Position("LFoot"), c_leftFoot + c_up * heights.left, tolerance, location);
		CheckVector(name + ": the right foot", stage.Position("RFoot"), c_rightFoot + c_up * heights.right, tolerance, location);
		CheckVector(name + ": the back foot, of a chain", stage.Position("BFoot"), c_backFoot + c_up * heights.back,
			tolerance + c_chainTolerance - c_ikTolerance, location);
		const float hips = 1.0f + std::min({ 0.0f, heights.left, heights.right, heights.back });
		CheckVector(name + ": the hips", stage.Position("Hips"), c_up * hips, tolerance, location);
	}

	void TestEnabled()
	{
		{
			EventStage stage;
			Listener* const listener = AddListener(stage.root, "L");
			AddListener(stage.root, "M");
			Animator* const animator = stage.root->AddComponent<Animator>();
			animator->Play("events.json");
			animator->enabled = false;
			listener->enabled = false;
			stage.Frame();
			CheckHeard({});
			Check(animator->GetTime() == 0.0f && stage.root->transform.position.x == 0.0f, "an animator that was never enabled does not play");
			animator->enabled = true;
			stage.Frame();
			CheckHeard({ "M start - events.json 1", "M quarter s:q events.json 1" });
			animator->enabled = false;
			stage.root->transform.position.x = 9.0f;
			stage.Frame();
			CheckHeard({});
			Check(animator->GetTime() == 0.25f && stage.root->transform.position.x == 9.0f, "an animator that is not enabled holds its time and writes no pose");
			animator->enabled = true;
			listener->enabled = true;
			stage.Frame();
			CheckHeard({ "L half f:1.5 events.json 1", "M half f:1.5 events.json 1" });
			Check(animator->GetTime() == 0.5f && stage.root->transform.position.x == 0.5f, "and goes on from there once enabled again");
		}
		{
			IKStage stage(LegJoints());
			Animation::TwoBoneIK* const ik = AddLegIK(stage);
			stage.target->transform.position = c_legTarget;
			ik->enabled = false;
			stage.Frame();
			Check(stage.IsBind() && !ik->HasStarted(), "a two-bone IK that is not enabled leaves the pose");
			ik->enabled = true;
			stage.Frame();
			CheckVector("enabled it solves", stage.Position("Foot"), c_legTarget, c_ikTolerance);
			ik->enabled = false;
			stage.Frame();
			Check(stage.IsBind(), "disabled again it leaves the pose");
		}
		{
			IKStage stage(HeadJoints());
			Animation::LookAtIK* const ik = AddLookAt(stage, "Head");
			stage.target->transform.position = { 1.0f, 1.0f, 1.0f };
			stage.Frame();
			Check(!stage.IsBind(), "a look-at IK turns its joint");
			ik->enabled = false;
			stage.Frame();
			Check(stage.IsBind(), "one that is not enabled leaves the pose");
			ik->enabled = true;
			stage.Frame();
			Check(!stage.IsBind(), "and turns it again once enabled");
		}
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			Animation::FootPlacement* const feet = AddFeet(stage);
			stage.AddBox({ 0.0f, -0.7f, 0.0f }, c_floor);
			stage.Frame();
			CheckFeet(stage, "enabled on lower ground", { -0.2f, -0.2f, -0.2f });
			feet->enabled = false;
			stage.Frame();
			Check(stage.IsBind(), "a foot placement that is not enabled leaves the pose");
			feet->enabled = true;
			stage.Frame();
			CheckFeet(stage, "enabled again on lower ground", { -0.2f, -0.2f, -0.2f });
		}
	}

	void TestFootPlacement()
	{
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			AddFeet(stage);
			stage.AddBox({ 0.0f, -0.5f, 0.0f }, c_floor);
			stage.Frame();
			CheckFeet(stage, "on flat ground at the height of the origin", { 0.0f, 0.0f, 0.0f });
		}
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			AddFeet(stage);
			stage.Frame();
			CheckFeet(stage, "without ground", { 0.0f, 0.0f, 0.0f });
		}

		// Steps: the left foot up, the right one down and the back one of four joints up.
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			AddFeet(stage);
			stage.AddBox({ 0.0f, -0.7f, 0.0f }, c_floor);
			AddPillar(stage, c_leftFoot, 0.1f);
			AddPillar(stage, c_backFoot, 0.15f);
			stage.Frame();
			CheckFeet(stage, "on steps", { 0.1f, -0.2f, 0.15f });
			Check(stage.Finite(), "with finite values");
			stage.Frame();
			CheckFeet(stage, "in the next frame", { 0.1f, -0.2f, 0.15f });

			Animation::FootPlacement* const feet = stage.root->GetComponent<Animation::FootPlacement>();
			feet->maxRaise = 0.05f;
			feet->maxDrop = 0.1f;
			stage.Frame();
			CheckFeet(stage, "with maxRaise 0.05 and maxDrop 0.1, under which the ray does not reach", { 0.05f, 0.0f, 0.05f });

			feet->maxRaise = 0.5f;
			feet->maxDrop = 0.5f;
			feet->weight = 0.0f;
			stage.Frame();
			Check(stage.IsBind(), "the weight 0 leaves the pose");
			feet->weight = 0.5f;
			stage.Frame();
			CheckNear("the weight 0.5 lowers the hips halfway", stage.Local("Hips").translation.y, 0.9, c_ikTolerance);
		}

		// What the rays skip: layers outside the mask and triggers.
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			Animation::FootPlacement* const feet = AddFeet(stage);
			constexpr int32_t c_skippedLayer = 3;
			feet->layerMask = Physics::c_allLayers & ~(1u << c_skippedLayer);
			stage.AddBox({ 0.0f, -0.5f, 0.0f }, c_floor);
			AddPillar(stage, c_leftFoot, 0.1f)->layer = c_skippedLayer;
			AddPillar(stage, c_rightFoot, 0.1f)->trigger = true;
			stage.Frame();
			CheckFeet(stage, "over a collider of a layer outside the mask and a trigger", { 0.0f, 0.0f, 0.0f });
			feet->layerMask = Physics::c_allLayers;
			stage.Frame();
			CheckFeet(stage, "with the layer in the mask", { 0.1f, 0.0f, 0.0f });
		}

		// A slope under the left foot, its top through the point above the foot.
		const float slope = 0.35f;	// Radians, 20 degrees.
		const Quaternion tilt = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, slope);
		const Vector3 normal = Math::Rotate(c_up, tilt);
		for (const auto& [maxFootAngle, footRotationWeight, expected] : { std::tuple{ 0.785f, 1.0f, slope }, std::tuple{ 0.1f, 1.0f, 0.1f },
			std::tuple{ 0.785f, 0.5f, slope / 2.0f }, std::tuple{ 0.785f, 0.0f, 0.0f } })
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			Animation::FootPlacement* const feet = AddFeet(stage);
			feet->maxFootAngle = maxFootAngle;
			feet->footRotationWeight = footRotationWeight;
			stage.AddBox({ 0.0f, -0.5f, 0.0f }, c_floor);
			stage.AddBox(c_leftFoot + c_up * 0.05f - normal * 0.5f, { 0.5f, 1.0f, 0.5f }, tilt);
			stage.Frame();
			const std::string name = std::format("on a slope with maxFootAngle {} and footRotationWeight {}", maxFootAngle, footRotationWeight);
			CheckFeet(stage, name, { 0.05f, 0.0f, 0.0f });
			const Vector3 up = stage.Axis("LFoot", c_up);
			CheckNear(name + ": the foot tilts", AngleBetween(up, c_up), expected, c_angleTolerance);
			CheckNear(name + ": toward the normal", AngleBetween(up, normal), slope - expected, c_angleTolerance);
			CheckVector(name + ": the other feet stay level", stage.Axis("RFoot", c_up), c_up, c_angleTolerance);
		}

		// The FootPlacement goes first: a LookAtIK before it in the components looks from the lowered hips.
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			Animation::LookAtIK* const look = AddLookAt(stage, "Head");
			AddFeet(stage);
			stage.AddBox({ 0.0f, -0.7f, 0.0f }, c_floor);
			stage.target->transform.position = { 1.0f, 2.0f, 3.0f };
			stage.Frame();
			CheckFeet(stage, "with a LookAtIK", { -0.2f, -0.2f, -0.2f });
			CheckVector("the LookAtIK aims from the lowered hips", stage.Axis("Head", { 0.0f, 0.0f, 1.0f }),
				Math::Normalize(stage.target->transform.position - stage.Position("Head")), c_angleTolerance);
			Check(look->HasStarted(), "the LookAtIK started");
		}

		// The game object moves, turns around y and scales: heights are in meters of the world over its origin.
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			AddFeet(stage);
			constexpr float c_scale = 0.5f;
			stage.root->transform.position = { 2.0f, 1.0f, 3.0f };
			stage.root->transform.rotation = Math::QuaternionFromAxisAngle(c_up, 0.5f);
			stage.root->transform.scale = { c_scale, c_scale, c_scale };
			const Math::Matrix4x4 world = stage.root->transform.GetWorldMatrix();
			stage.AddBox({ 2.0f, 0.4f, 3.0f }, c_floor);
			stage.AddBox(Math::TransformPoint(c_leftFoot, world) + Vector3{ 0.0f, 0.05f - c_pillar.y / 2.0f, 0.0f }, c_pillar);
			stage.Frame();
			CheckVector("a scaled game object puts the left foot on its pillar", stage.Position("LFoot"),
				Math::TransformPoint(c_leftFoot, world) + c_up * 0.05f, c_ikTolerance);
			CheckVector("and the right foot on the ground below the origin", stage.Position("RFoot"),
				Math::TransformPoint(c_rightFoot, world) - c_up * 0.1f, c_ikTolerance);
			CheckVector("and lowers the hips by meters of the world", stage.Position("Hips"), Math::TransformPoint(c_up, world) - c_up * 0.1f,
				c_ikTolerance);
		}
	}

	// Heights follow the ground with an exponential decay that splits frames freely.
	void TestFootSmoothing()
	{
		constexpr float c_smoothTime = 0.1f;
		constexpr float c_step = 0.1f;
		std::vector<float> heights;
		for (const int frames : { 1, 2, 4 })
		{
			IKStage stage(BodyJoints());
			stage.AddPhysics();
			AddFeet(stage)->smoothTime = c_smoothTime;
			stage.AddBox({ 0.0f, -0.5f, 0.0f }, c_floor);
			AddPillar(stage, c_leftFoot, c_step);
			for (int frame = 0; frame < frames; frame++)
			{
				stage.Frame(0.05f / static_cast<float>(frames));
			}
			heights.push_back(stage.Position("LFoot").y);
		}
		const double expected = c_step * (1.0 - std::exp(-0.05 / c_smoothTime));
		CheckNear("the foot follows a step by 1 - exp(-dt / smoothTime)", heights[0], expected, c_ikTolerance);
		CheckNear("two frames of half the time give the same", heights[1], heights[0], c_sameTolerance);
		CheckNear("as do four of a quarter", heights[2], heights[0], c_sameTolerance);
	}

	void TestIKErrors()
	{
		// Throws the exception with the name of the game object and the fragment in the message.
		const auto expect = [](auto&& configure, std::string_view fragment, const std::string& expectation, bool physics = false,
			const std::source_location& location = std::source_location::current())
		{
			IKStage stage(BodyJoints());
			if (physics)
			{
				stage.AddPhysics();
			}
			const bool logic = configure(stage);
			bool invalidArgument = false;
			bool logicError = false;
			std::string message = "(nothing thrown)";
			try
			{
				stage.Frame();
			}
			catch (const std::invalid_argument& exception)
			{
				invalidArgument = true;
				message = exception.what();
			}
			catch (const std::logic_error& exception)
			{
				logicError = true;
				message = exception.what();
			}
			Check((logic ? logicError : invalidArgument) && message.find("\"Root\"") != std::string::npos &&
				message.find(fragment) != std::string::npos, std::format("{} throws {} with the game object and \"{}\": \"{}\"", expectation,
				logic ? "std::logic_error" : "std::invalid_argument", fragment, message), location);
		};
		const auto twoBone = [](IKStage& stage)
		{
			Animation::TwoBoneIK* const ik = stage.root->AddComponent<Animation::TwoBoneIK>();
			ik->root = "LThigh";
			ik->mid = "LKnee";
			ik->tip = "LFoot";
			return ik;
		};
		expect([&](IKStage& stage) { twoBone(stage)->weight = 1.5f; return false; }, "weight 1.5", "a weight over 1");
		expect([&](IKStage& stage) { twoBone(stage)->hintWeight = std::numeric_limits<float>::quiet_NaN(); return false; }, "hintWeight",
			"a weight that is NaN");
		expect([&](IKStage& stage) { twoBone(stage)->targetRotationWeight = -0.5f; return false; }, "targetRotationWeight", "a weight under 0");
		expect([&](IKStage& stage) { twoBone(stage)->mid = "Missing"; return false; }, "\"Missing\"", "a joint that the skeleton lacks");
		expect([&](IKStage& stage) { twoBone(stage)->mid = "RKnee"; return false; }, "\"RKnee\"", "a mid joint not below the root");
		expect([&](IKStage& stage) { twoBone(stage)->tip = "LKnee"; return false; }, "\"LKnee\"", "a tip that is the mid joint");

		expect([](IKStage& stage) { AddChainIK(stage, "BThigh", "BFoot")->maxIterations = 0; return false; }, "maxIterations 0",
			"no passes");
		expect([](IKStage& stage) { AddChainIK(stage, "BThigh", "BFoot")->tolerance = -1.0f; return false; }, "tolerance", "a negative tolerance");
		expect([](IKStage& stage) { AddChainIK(stage, "BFoot", "BThigh"); return false; }, "\"BThigh\"", "a tip above the root");
		expect([](IKStage& stage) { AddChainIK(stage, "BThigh", "BThigh"); return false; }, "\"BThigh\"", "a tip that is the root");

		expect([](IKStage& stage) { AddLookAt(stage, "Head")->aimAxis = c_noOffset; return false; }, "aimAxis", "an aim axis without length");
		expect([](IKStage& stage) { AddLookAt(stage, "Head")->upAxis = { 0.0f, 0.0f, -2.0f }; return false; }, "upAxis",
			"an up axis along the aim axis");
		expect([](IKStage& stage) { AddLookAt(stage, "Head")->maxAngle = 4.0f; return false; }, "maxAngle", "an angle over pi");
		expect([](IKStage& stage) { AddLookAt(stage, "Nose"); return false; }, "\"Nose\"", "a bone that the skeleton lacks");

		expect([](IKStage& stage) { AddFeet(stage)->feet.pop_back(); return false; }, "3 legRoots and 2 feet", "legs without feet", true);
		expect([](IKStage& stage) { AddFeet(stage)->legRoots[0] = "LKnee"; return false; }, "\"LFoot\"", "a leg of two joints", true);
		expect([](IKStage& stage) { AddFeet(stage)->hips = "LThigh"; return false; }, "\"RThigh\"", "a leg not below the hips", true);
		expect([](IKStage& stage) { AddFeet(stage)->rayHeight = -0.1f; return false; }, "rayHeight", "a negative ray height", true);
		expect([](IKStage& stage) { AddFeet(stage)->smoothTime = std::numeric_limits<float>::infinity(); return false; }, "smoothTime",
			"a smoothing time that is not finite", true);
		expect([](IKStage& stage) { AddFeet(stage)->maxFootAngle = -0.1f; return false; }, "maxFootAngle", "a negative angle", true);
		expect([](IKStage& stage) { AddFeet(stage); AddFeet(stage); return true; }, "", "two FootPlacements", true);
		CheckThrowsWith<std::logic_error>([] { IKStage stage(BodyJoints()); AddFeet(stage); stage.Frame(); }, "Physics",
			"a FootPlacement without a physics module");

		// The game object has to have both an Animator and a SkinnedMeshRenderer.
		{
			Stage stage;
			GameObject* const bare = stage.level.CreateGameObject("Bare");
			bare->AddComponent<Animation::LookAtIK>();
			CheckThrowsWith<std::logic_error>([&] { stage.Frame(); }, "\"Bare\"", "an IK constraint without an Animator and a renderer throws in Start");
		}
		{
			SkinnedStage stage;
			stage.root->AddComponent<Animator>();
			stage.root->AddComponent<Animation::LookAtIK>();
			CheckThrowsWith<std::logic_error>([&] { stage.Frame(); }, "\"Root\"", "as does one with the renderer on a child");
		}
		{
			IKStage stage(BodyJoints());
			AddLookAt(stage, "Head");
			stage.Frame();
			stage.renderer->Destroy();
			stage.Frame();
			CheckThrowsWith<std::logic_error>([&] { stage.Frame(); }, "\"Root\"", "an IK constraint whose renderer is gone throws while solving");
		}
	}

	void TestIKLevelRoundTrip()
	{
		IKStage stage(BodyJoints());
		stage.target->transform.position = { 1.0f, 2.0f, 3.0f };
		Animation::TwoBoneIK* const twoBone = stage.root->AddComponent<Animation::TwoBoneIK>();
		twoBone->root = "LThigh";
		twoBone->mid = "LKnee";
		twoBone->tip = "LFoot";
		twoBone->target = stage.target;
		twoBone->hint = stage.target;
		twoBone->weight = 0.25f;
		twoBone->targetPositionWeight = 0.5f;
		twoBone->targetRotationWeight = 0.75f;
		twoBone->hintWeight = 0.125f;
		Animation::ChainIK* const chain = AddChainIK(stage, "BThigh", "BFoot");
		chain->weight = 0.5f;
		chain->tipRotationWeight = 0.25f;
		chain->maxIterations = 7;
		chain->tolerance = 0.002f;
		Animation::LookAtIK* const look = AddLookAt(stage, "Head");
		look->weight = 0.75f;
		look->aimAxis = { 1.0f, 0.0f, 0.0f };
		look->upAxis = { 0.0f, 0.0f, 1.0f };
		look->maxAngle = 1.0f;
		Animation::FootPlacement* const feet = AddFeet(stage);
		feet->weight = 0.5f;
		feet->layerMask = 6;
		feet->rayHeight = 0.25f;
		feet->maxRaise = 0.125f;
		feet->maxDrop = 0.375f;
		feet->smoothTime = 0.0625f;
		feet->footRotationWeight = 0.5f;
		feet->maxFootAngle = 0.5f;

		const std::vector<std::byte> data = LevelFile::Save(stage.level);
		const Level& loaded = LevelFile::Load(stage.world, data);
		const GameObject* const root = loaded.GetGameObjects()[0].get();
		const GameObject* const target = loaded.GetGameObjects()[1].get();
		const Animation::TwoBoneIK* const loadedTwoBone = root->GetComponent<Animation::TwoBoneIK>();
		Check(loadedTwoBone != nullptr && loadedTwoBone->root == "LThigh" && loadedTwoBone->mid == "LKnee" && loadedTwoBone->tip == "LFoot" &&
			loadedTwoBone->target == target && loadedTwoBone->hint == target && loadedTwoBone->weight == 0.25f &&
			loadedTwoBone->targetPositionWeight == 0.5f && loadedTwoBone->targetRotationWeight == 0.75f && loadedTwoBone->hintWeight == 0.125f,
			"a TwoBoneIK loads with its properties and targets");
		const Animation::ChainIK* const loadedChain = root->GetComponent<Animation::ChainIK>();
		Check(loadedChain != nullptr && loadedChain->root == "BThigh" && loadedChain->tip == "BFoot" && loadedChain->target == target &&
			loadedChain->weight == 0.5f && loadedChain->tipRotationWeight == 0.25f && loadedChain->maxIterations == 7 &&
			loadedChain->tolerance == 0.002f, "a ChainIK loads with its properties");
		const Animation::LookAtIK* const loadedLook = root->GetComponent<Animation::LookAtIK>();
		Check(loadedLook != nullptr && loadedLook->bone == "Head" && loadedLook->target == target && loadedLook->weight == 0.75f &&
			loadedLook->aimAxis.x == 1.0f && loadedLook->upAxis.z == 1.0f && loadedLook->maxAngle == 1.0f, "a LookAtIK loads with its properties");
		const Animation::FootPlacement* const loadedFeet = root->GetComponent<Animation::FootPlacement>();
		Check(loadedFeet != nullptr && loadedFeet->hips == "Hips" && loadedFeet->legRoots == feet->legRoots && loadedFeet->feet == feet->feet &&
			loadedFeet->weight == 0.5f && loadedFeet->layerMask == 6 && loadedFeet->rayHeight == 0.25f && loadedFeet->maxRaise == 0.125f &&
			loadedFeet->maxDrop == 0.375f && loadedFeet->smoothTime == 0.0625f && loadedFeet->footRotationWeight == 0.5f &&
			loadedFeet->maxFootAngle == 0.5f, "a FootPlacement loads with its properties and its lists of joints");
		Check(LevelFile::Save(loaded) == data, "a level with IK constraints saves and loads the same");
	}

	// The IK of the pose that a clip writes, which the next frame writes again.
	void TestIKOverClip()
	{
		IKStage stage(LegJoints());
		stage.Write("bend.json", ClipText(1.0f, true, SkeletonText("", "Knee", "rotation", "linear", "0, 1",
			"[0, 0, 0, 1], [0.2588190, 0, 0, 0.9659258]")));
		stage.animator->Play("bend.json");
		AddLegIK(stage);
		stage.target->transform.position = c_legTarget;
		stage.Frame();
		CheckVector("over a clip the tip reaches the target", stage.Position("Foot"), c_legTarget, c_ikTolerance);
		CheckLegLengths(stage, "over a clip");
		const Quaternion first = stage.Local("Hip").rotation;
		stage.animation->SetInverseKinematics(false);
		stage.Frame(0.0f);
		Check(stage.Local("Hip").rotation.w == 1.0f, "IK off leaves the pose of the clip");
		stage.animation->SetInverseKinematics(true);
		stage.Frame(0.0f);
		CheckQuaternion("the same time of the clip gives the same IK", stage.Local("Hip").rotation, first, c_tolerance);
	}
}

int main()
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

	try
	{
		TestStepAndLinear();
		TestCubicSpline();
		TestQuaternionCurves();
		TestCurveChecks();
		TestClipRoundTrip();
		TestClipErrors();
		TestTruncatedClip();
		TestCorruptedClip();
		TestClipFile();
		TestAssetPath();
		TestFindTarget();
		TestTargetsInPlayback();
		TestAllTypesPlayback();
		TestLoopAndOnce();
		TestCrossFade();
		TestCrossFadeCoverage();
		TestBlendTypes();
		TestInactiveAndDestroyed();
		TestEnabled();
		TestBeforeStart();
		TestSetTime();
		TestPlayErrors();
		TestClipCache();
		TestZeroLengthAndSpeedZero();
		TestEventsForward();
		TestEventsBackward();
		TestEventOrder();
		TestLapsAndEnds();
		TestCrossFadeEvents();
		TestEventChanges();
		TestDeterminism();
		TestLevelRoundTrip();
		TestTrackKinds();
		TestControllerRoundTrip();
		TestControllerErrors();
		TestTruncatedController();
		TestCorruptedController();
		TestControllerFile();
		TestConditions();
		TestTriggers();
		TestExitTime();
		TestAnyState();
		TestTransitionCrossFade();
		TestBlendWeights();
		TestBlendTrees();
		TestOverrideLayer();
		TestAdditiveLayer();
		TestMasks();
		TestControllerEvents();
		TestAnimatorModes();
		TestControllerLevelRoundTrip();
		TestControllerDeterminism();
		TestSpriteTrack();
		TestSpriteClipData();
		TestSpriteCrossFade();
		TestSpriteLayers();
		TestSkeletonClipFile();
		TestSkeletonClipRules();
		TestSkeletonClips();
		TestSkeletonTrack();
		TestUntrackedJoints();
		TestSkeletonBlending();
		TestSkeletonLayers();
		TestSkeletonClipPlayback();
		TestTwoBoneIK();
		TestTwoBoneDegenerate();
		TestIKScale();
		TestChainIK();
		TestLookAtIK();
		TestFootPlacement();
		TestFootSmoothing();
		TestIKErrors();
		TestIKLevelRoundTrip();
		TestIKOverClip();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
