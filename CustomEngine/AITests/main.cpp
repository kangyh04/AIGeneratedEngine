// Tests behavior trees: each built-in node type, a higher-priority branch taking over and the order of halts, halting and destroying
// a tree, moving one, the blackboard and its keys, leaf parameters, JSON errors and limits, registration errors, determinism, and a
// patrol, chase and search tree through a scripted sequence of frames. Then the AI module in a world with physics: the shapes of
// the nav mesh from colliders, NavAgent paths, arrival, places without a path, its height over steps and ramps, requests and who
// stops them, pushing a box, its rules, Sight, BehaviorTreeComponent and the leaves for game objects, the order in which the module
// ticks trees and agents and that it skips inactive ones, a chase that loses its target, the tree of the fox demo through
// a scripted camera, the same frames twice, levels saved and loaded, and nav meshes built again with exclusions. Prints every failed check and returns 1 if there is one.

#include "..\Plugins\AI\AIModule.h"
#include "..\Plugins\AI\BehaviorTree.h"
#include "..\Plugins\AI\BehaviorTreeComponent.h"
#include "..\Plugins\AI\NavAgent.h"
#include "..\Plugins\AI\NavigationLeaves.h"
#include "..\Plugins\AI\Sight.h"
#include "..\Math\Quaternion.h"
#include "..\Meshes\MeshFile.h"
#include "..\Plugins\AI\NavMesh.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Physics\Rigidbody.h"
#include "..\Scene\Level.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
	using AI::Blackboard;
	using AI::LeafTypes;
	using AI::Parameters;
	using AI::Status;
	using AI::Tree;
	using AI::TreeAsset;
	using AI::ValueType;
	using Math::Vector3;

	constexpr std::string_view c_source = "test.tree";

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

	std::string_view NameOf(Status status)
	{
		switch (status)
		{
		case Status::Success:
			return "Success";
		case Status::Failure:
			return "Failure";
		case Status::Running:
			return "Running";
		}
		return "not a status";
	}

	std::string Joined(const std::vector<std::string>& entries)
	{
		std::string text;
		for (const std::string& entry : entries)
		{
			text += (text.empty() ? "" : ", ") + entry;
		}
		return text;
	}

	std::string Text(std::string_view keys, std::string_view root)
	{
		return std::format(R"({{ "format": "CustomEngine.BehaviorTree", "version": 1, "keys": [{}], "root": {} }})", keys, root);
	}

	std::string Step(int id)
	{
		return std::format(R"({{ "type": "step", "id": {} }})", id);
	}

	std::string Composite(std::string_view type, const std::vector<std::string>& children)
	{
		std::string list;
		for (const std::string& child : children)
		{
			list += (list.empty() ? "" : ", ") + child;
		}
		return std::format(R"({{ "type": "{}", "children": [{}] }})", type, list);
	}

	std::string ForceSuccess(std::string_view child)
	{
		return std::format(R"({{ "type": "forceSuccess", "child": {} }})", child);
	}

	// The target of the step leaves: what each gives by its id, and the ticks and halts in order.
	struct Agent
	{
		std::map<int32_t, Status> statuses;
		std::vector<std::string> log;
	};

	class StepLeaf final : public AI::Leaf
	{
	public:
		StepLeaf(Agent& agent, int32_t id) : m_agent(agent), m_id(id) {}

		Status Tick(Blackboard&) override
		{
			m_agent.log.push_back(std::format("tick {}", m_id));
			return m_agent.statuses.at(m_id);
		}

		void Halt() noexcept override
		{
			m_agent.log.push_back(std::format("halt {}", m_id));
		}

	private:
		Agent& m_agent;
		int32_t m_id;
	};

	LeafTypes<Agent> Steps()
	{
		LeafTypes<Agent> types;
		types.Register("step", { { "id", ValueType::Int, false } }, {},
			[](Agent& agent, const Parameters& parameters) { return std::make_unique<StepLeaf>(agent, parameters.Get<int32_t>("id")); });
		return types;
	}

	std::shared_ptr<const TreeAsset> Load(const std::string& text)
	{
		return TreeAsset::Load(text, c_source, Steps());
	}

	// Ticks the tree once and checks its status and the log of the agent, which it then clears.
	void CheckTick(Tree& tree, Agent& agent, Status status, std::string_view log, const std::source_location& location = std::source_location::current())
	{
		const Status actual = tree.Tick();
		Check(actual == status, std::format("the tick gives {} instead of {}", NameOf(actual), NameOf(status)), location);
		Check(Joined(agent.log) == log, std::format("the tick logs \"{}\" instead of \"{}\"", Joined(agent.log), log), location);
		agent.log.clear();
	}

	void CheckLog(Agent& agent, std::string_view log, const std::source_location& location = std::source_location::current())
	{
		Check(Joined(agent.log) == log, std::format("the log is \"{}\" instead of \"{}\"", Joined(agent.log), log), location);
		agent.log.clear();
	}

	void TestSequence()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		Tree tree = types.Instantiate(Load(Text("", Composite("sequence", { Step(1), Step(2), Step(3) }))), agent);
		agent.statuses = { { 1, Status::Success }, { 2, Status::Running }, { 3, Status::Success } };
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2");
		CheckTick(tree, agent, Status::Running, "tick 2");	// Goes on at the running child.
		agent.statuses[2] = Status::Success;
		CheckTick(tree, agent, Status::Success, "tick 2, tick 3");
		CheckTick(tree, agent, Status::Success, "tick 1, tick 2, tick 3");	// Starts again after Success.
		agent.statuses[2] = Status::Failure;
		CheckTick(tree, agent, Status::Failure, "tick 1, tick 2");
		agent.statuses[2] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2");	// Starts again after Failure.
		agent.statuses[2] = Status::Failure;
		CheckTick(tree, agent, Status::Failure, "tick 2");
		agent.statuses[2] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2");
		tree.Halt();
		CheckLog(agent, "halt 2");
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2");	// Starts again after a halt.
	}

	void TestReactiveSequence()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		Tree tree = types.Instantiate(Load(Text("", Composite("reactiveSequence", { Step(1), Step(2), Step(3) }))), agent);
		agent.statuses = { { 1, Status::Success }, { 2, Status::Running }, { 3, Status::Success } };
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2");
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2");	// Tests the condition before the running child again.
		agent.statuses[1] = Status::Failure;
		CheckTick(tree, agent, Status::Failure, "tick 1, halt 2");
		agent.statuses[1] = Status::Success;
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2");
		agent.statuses[1] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, halt 2");
		agent.statuses = { { 1, Status::Success }, { 2, Status::Success }, { 3, Status::Success } };
		CheckTick(tree, agent, Status::Success, "tick 1, tick 2, tick 3");
		tree.Halt();
		CheckLog(agent, "");	// Nothing runs after Success.
	}

	void TestReactiveSelector()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		Tree tree = types.Instantiate(Load(Text("", Composite("reactiveSelector", { Step(1), Step(2), Step(3) }))), agent);
		agent.statuses = { { 1, Status::Failure }, { 2, Status::Failure }, { 3, Status::Running } };
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2, tick 3");
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2, tick 3");	// The lower child keeps running.
		agent.statuses[2] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2, halt 3");	// Takes over, ticked before the halt.
		agent.statuses[1] = Status::Success;
		CheckTick(tree, agent, Status::Success, "tick 1, halt 2");	// Success takes over too.
		agent.statuses = { { 1, Status::Failure }, { 2, Status::Failure }, { 3, Status::Failure } };
		CheckTick(tree, agent, Status::Failure, "tick 1, tick 2, tick 3");
		agent.statuses[3] = Status::Success;
		CheckTick(tree, agent, Status::Success, "tick 1, tick 2, tick 3");
		tree.Halt();
		CheckLog(agent, "");
	}

	void TestForceSuccess()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		Tree tree = types.Instantiate(Load(Text("", ForceSuccess(Step(1)))), agent);
		agent.statuses = { { 1, Status::Running } };
		CheckTick(tree, agent, Status::Running, "tick 1");
		agent.statuses[1] = Status::Failure;
		CheckTick(tree, agent, Status::Success, "tick 1");
		agent.statuses[1] = Status::Success;
		CheckTick(tree, agent, Status::Success, "tick 1");
		agent.statuses[1] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1");
		tree.Halt();
		CheckLog(agent, "halt 1");
	}

	void TestValueNodes()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		const std::string keys = R"({ "name": "seen", "type": "vector3" }, { "name": "count", "type": "int", "value": 0 })";
		const std::string root = Composite("sequence", { R"({ "type": "hasValue", "key": "seen" })", Step(1), R"({ "type": "clearValue", "key": "seen" })" });
		Tree tree = types.Instantiate(Load(Text(keys, root)), agent);
		agent.statuses = { { 1, Status::Success } };
		CheckTick(tree, agent, Status::Failure, "");
		Blackboard& blackboard = tree.GetBlackboard();
		const AI::Key<Vector3> seen = blackboard.GetKey<Vector3>("seen");
		blackboard.Set(seen, Vector3{ 1.0f, 2.0f, 3.0f });
		CheckTick(tree, agent, Status::Success, "tick 1");
		Check(!blackboard.Get(seen), "clearValue removes the value");
		CheckTick(tree, agent, Status::Failure, "");

		// A value of 0 is a value.
		Tree count = types.Instantiate(Load(Text(keys, R"({ "type": "hasValue", "key": "count" })")), agent);
		CheckTick(count, agent, Status::Success, "");
		count.GetBlackboard().Clear(count.GetBlackboard().GetKey<int32_t>("count"));
		CheckTick(count, agent, Status::Failure, "");
	}

	void TestHalts()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		const std::string root = Composite("reactiveSelector", {
			Composite("reactiveSequence", { Step(1), Step(2) }),
			Composite("sequence", { Step(3), ForceSuccess(Step(4)) }) });
		const std::shared_ptr<const TreeAsset> asset = Load(Text("", root));
		{
			Tree tree = types.Instantiate(asset, agent);
			agent.statuses = { { 1, Status::Failure }, { 2, Status::Running }, { 3, Status::Success }, { 4, Status::Running } };
			CheckTick(tree, agent, Status::Running, "tick 1, tick 3, tick 4");
			CheckTick(tree, agent, Status::Running, "tick 1, tick 4");
			agent.statuses[1] = Status::Success;
			CheckTick(tree, agent, Status::Running, "tick 1, tick 2, halt 4");	// Through the sequence and forceSuccess.
			agent.statuses[1] = Status::Failure;
			CheckTick(tree, agent, Status::Running, "tick 1, halt 2, tick 3, tick 4");	// The halted sequence starts at its first child.
		}
		CheckLog(agent, "halt 4");	// Destroying the tree halts the running leaf.

		Tree tree = types.Instantiate(asset, agent);
		CheckTick(tree, agent, Status::Running, "tick 1, tick 3, tick 4");
		tree.Halt();
		tree.Halt();
		CheckLog(agent, "halt 4");	// Once.
		CheckTick(tree, agent, Status::Running, "tick 1, tick 3, tick 4");

		// A leaf that ended is not halted.
		agent.statuses[4] = Status::Success;
		CheckTick(tree, agent, Status::Success, "tick 1, tick 4");
		tree.Halt();
		CheckLog(agent, "");

		// Moving keeps the leaf running; only the tree moved to halts it.
		agent.statuses[4] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, tick 3, tick 4");
		{
			std::optional<Tree> moved;
			moved.emplace(std::move(tree));
			tree.Halt();
			CheckLog(agent, "");
			CheckTick(*moved, agent, Status::Running, "tick 1, tick 4");
		}
		CheckLog(agent, "halt 4");
		CheckThrows<std::logic_error>([&] { tree.Tick(); }, "moved from", "ticking a tree that was moved from");
	}

	// Each branch that takes over halts the leaf that ran below it in priority, after its own tick.
	void TestOrderOfTakeOver()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		const std::string root = Composite("reactiveSelector", { Step(1), Composite("reactiveSelector", { Step(2), Step(3) }), Step(4) });
		Tree tree = types.Instantiate(Load(Text("", root)), agent);
		agent.statuses = { { 1, Status::Failure }, { 2, Status::Failure }, { 3, Status::Failure }, { 4, Status::Running } };
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2, tick 3, tick 4");
		agent.statuses[3] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2, tick 3, halt 4");
		agent.statuses[2] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, tick 2, halt 3");
		agent.statuses[1] = Status::Running;
		CheckTick(tree, agent, Status::Running, "tick 1, halt 2");
	}

	void TestBlackboard()
	{
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		const std::string keys = R"({ "name": "flag", "type": "bool", "value": true },
			{ "name": "count", "type": "int", "value": -5 },
			{ "name": "speed", "type": "float", "value": 2.5 },
			{ "name": "home", "type": "vector3", "value": [1, 2.5, -3] },
			{ "name": "seen", "type": "vector3" },
			{ "name": "most", "type": "int", "value": 2147483647 },
			{ "name": "least", "type": "int", "value": -2147483648 })";
		const std::shared_ptr<const TreeAsset> asset = Load(Text(keys, Step(1)));
		Check(asset->GetKeys().size() == 7, "the asset has 7 keys");
		Check(asset->GetSource() == c_source, "the asset keeps its source");
		Tree tree = types.Instantiate(asset, agent);
		Blackboard& blackboard = tree.GetBlackboard();

		Check(blackboard.Get(blackboard.GetKey<bool>("flag")) == true, "flag starts true");
		Check(blackboard.Get(blackboard.GetKey<int32_t>("count")) == -5, "count starts at -5");
		Check(blackboard.Get(blackboard.GetKey<float>("speed")) == 2.5f, "speed starts at 2.5");
		const std::optional<Vector3> home = blackboard.Get(blackboard.GetKey<Vector3>("home"));
		Check(home && home->x == 1.0f && home->y == 2.5f && home->z == -3.0f, "home starts at (1, 2.5, -3)");
		Check(blackboard.Get(blackboard.GetKey<int32_t>("most")) == 2147483647, "an int holds 2^31 - 1");
		Check(blackboard.Get(blackboard.GetKey<int32_t>("least")) == std::numeric_limits<int32_t>::min(), "an int holds -2^31");

		const AI::Key<Vector3> seen = blackboard.GetKey<Vector3>("seen");
		Check(!blackboard.Get(seen), "seen starts without a value");
		blackboard.Set(seen, Vector3{ 4.0f, 5.0f, 6.0f });
		Check(blackboard.Get(seen).has_value() && blackboard.Get(seen)->y == 5.0f, "seen has the value set");
		blackboard.Clear(seen);
		Check(!blackboard.Get(seen), "seen has no value once cleared");
		blackboard.Set(blackboard.GetKey<bool>("flag"), false);
		Check(blackboard.Get(blackboard.GetKey<bool>("flag")) == false, "flag is false once set so");

		CheckThrows<std::runtime_error>([&] { blackboard.GetKey<float>("count"); }, "test.tree: the key \"count\" is of the type int, not float",
			"a key of another type");
		CheckThrows<std::runtime_error>([&] { blackboard.GetKey<bool>("missing"); }, "test.tree: no key is named \"missing\"", "a key that is missing");

		// Trees of an asset have their own values and share its keys.
		Tree other = types.Instantiate(asset, agent);
		blackboard.Set(seen, Vector3{ 7.0f, 8.0f, 9.0f });
		Check(!other.GetBlackboard().Get(seen), "the value of another tree of the asset stays");
		other.GetBlackboard().Set(seen, Vector3{ 1.0f, 1.0f, 1.0f });
		Check(blackboard.Get(seen)->x == 7.0f, "the value of this tree stays");

		// A key of another asset with the same keys is not one of these.
		Tree foreign = types.Instantiate(Load(Text(keys, Step(1))), agent);
		const AI::Key<bool> foreignFlag = foreign.GetBlackboard().GetKey<bool>("flag");
		CheckThrows<std::logic_error>([&] { blackboard.Get(foreignFlag); }, "another behavior tree asset", "getting with a key of another asset");
		CheckThrows<std::logic_error>([&] { blackboard.Set(foreignFlag, true); }, "another behavior tree asset", "setting with a key of another asset");
		CheckThrows<std::logic_error>([&] { blackboard.Clear(foreignFlag); }, "another behavior tree asset", "clearing with a key of another asset");
		Tree small = types.Instantiate(Load(Text(R"({ "name": "flag", "type": "bool" })", Step(1))), agent);
		const AI::Key<int32_t> least = blackboard.GetKey<int32_t>("least");
		CheckThrows<std::logic_error>([&] { small.GetBlackboard().Get(least); }, "another behavior tree asset", "a key past the keys of the asset");
	}

	// What the probe leaf got from its parameters.
	struct Probe
	{
		float speed = 0.0f;
		int32_t count = 0;
		bool flag = false;
		Vector3 offset{};
		std::optional<AI::Key<Vector3>> target;
	};

	class NothingLeaf final : public AI::Leaf
	{
	public:
		Status Tick(Blackboard&) override { return Status::Success; }
	};

	LeafTypes<Probe> Probes()
	{
		LeafTypes<Probe> types;
		types.Register("probe",
			{ { "speed", ValueType::Float, false }, { "count", ValueType::Int, false }, { "flag", ValueType::Bool, false },
				{ "offset", ValueType::Vector3, false }, { "target", ValueType::Vector3, true } },
			[](const Parameters& parameters) -> std::optional<std::string>
			{
				if (!(parameters.Get<float>("speed") > 0.0f))
				{
					return "\"speed\" is not more than 0";
				}
				return std::nullopt;
			},
			[](Probe& probe, const Parameters& parameters)
			{
				probe.speed = parameters.Get<float>("speed");
				probe.count = parameters.Get<int32_t>("count");
				probe.flag = parameters.Get<bool>("flag");
				probe.offset = parameters.Get<Vector3>("offset");
				probe.target = parameters.GetKey<Vector3>("target");
				return std::make_unique<NothingLeaf>();
			});
		return types;
	}

	std::string ProbeNode(std::string_view speed, std::string_view target)
	{
		return std::format(R"({{ "type": "probe", "speed": {}, "count": 3, "flag": true, "offset": [0, 1, 0], "target": {} }})", speed, target);
	}

	void TestParameters()
	{
		const LeafTypes<Probe> types = Probes();
		const std::string keys = R"({ "name": "goal", "type": "vector3", "value": [5, 0, 5] }, { "name": "count", "type": "int" })";
		const std::shared_ptr<const TreeAsset> asset = TreeAsset::Load(Text(keys, ProbeNode("1.5", "\"goal\"")), c_source, types);
		Check(asset->GetLeafCount() == 1 && asset->GetLeafType(0) == "probe", "the asset has the probe leaf");
		Probe probe;
		Tree tree = types.Instantiate(asset, probe);
		Check(probe.speed == 1.5f && probe.count == 3 && probe.flag && probe.offset.y == 1.0f, "the factory gets the values");
		Check(probe.target && tree.GetBlackboard().Get(*probe.target)->x == 5.0f, "the factory gets the key, which reads the blackboard");

		const Parameters parameters = asset->GetLeafParameters(0);
		CheckThrows<std::logic_error>([&] { parameters.Get<int32_t>("speed"); }, "no value parameter \"speed\" of the type int",
			"a parameter of another type");
		CheckThrows<std::logic_error>([&] { parameters.Get<Vector3>("target"); }, "no value parameter \"target\"", "a key parameter as a value");
		CheckThrows<std::logic_error>([&] { parameters.GetKey<float>("target"); }, "no key parameter \"target\" of the type float",
			"a key parameter of another type");
		CheckThrows<std::logic_error>([&] { parameters.Get<bool>("missing"); }, "no value parameter \"missing\"", "a parameter that is missing");

		const auto load = [&](const std::string& root) { TreeAsset::Load(Text(keys, root), c_source, types); };
		CheckThrows<std::runtime_error>([&] { load(ProbeNode("0", "\"goal\"")); }, "test.tree, root: \"speed\" is not more than 0.",
			"a parameter that the check rejects");
		CheckThrows<std::runtime_error>([&] { load(ProbeNode("1", "\"nope\"")); }, "test.tree, root: \"target\" is \"nope\", which no key is named",
			"a key parameter that names no key");
		CheckThrows<std::runtime_error>([&] { load(ProbeNode("1", "\"count\"")); },
			"\"target\" names the key \"count\", which is of the type int, not vector3", "a key parameter that names a key of another type");
		CheckThrows<std::runtime_error>([&] { load(ProbeNode("1", "3")); }, "\"target\" is not a string", "a key parameter that is not a name");
		CheckThrows<std::runtime_error>([&] { load(ProbeNode("true", "\"goal\"")); }, "\"speed\" is not a number that a float holds",
			"a float parameter of another type");
		CheckThrows<std::runtime_error>([&] { load(ProbeNode("1e39", "\"goal\"")); }, "\"speed\" is not a number that a float holds",
			"a float parameter past the range of a float");
		CheckThrows<std::runtime_error>([&] { load(R"({ "type": "probe", "speed": 1, "count": 1.5, "flag": true, "offset": [0, 0, 0], "target": "goal" })"); },
			"\"count\" is not an integer from -2147483648 to 2147483647", "an int parameter with a fraction");
		CheckThrows<std::runtime_error>([&] { load(R"({ "type": "probe", "speed": 1, "count": 1, "flag": 1, "offset": [0, 0, 0], "target": "goal" })"); },
			"\"flag\" is not a bool", "a bool parameter of another type");
		CheckThrows<std::runtime_error>([&] { load(R"({ "type": "probe", "speed": 1, "count": 1, "flag": true, "offset": [0, 0], "target": "goal" })"); },
			"\"offset\" is not an array of three numbers", "a vector3 parameter of two numbers");
		CheckThrows<std::runtime_error>([&] { load(R"({ "type": "probe", "speed": 1, "count": 1, "flag": true, "target": "goal" })"); },
			"\"offset\" is missing", "a parameter that is missing");
		CheckThrows<std::runtime_error>([&] { load(R"({ "type": "probe", "speed": 1, "count": 1, "flag": true, "offset": [0, 0, 0], "target": "goal", "sped": 1 })"); },
			"it has a member \"sped\", which does not belong there", "a member that is not a parameter");
	}

	std::string Repeated(char letter, size_t count)
	{
		return std::string(count, letter);
	}

	void TestJsonErrors()
	{
		const auto load = [](const std::string& text) { Load(text); };
		const auto loadRoot = [](const std::string& root) { Load(Text("", root)); };
		const auto loadKeys = [](const std::string& keys) { Load(Text(keys, Step(1))); };

		CheckThrows<std::runtime_error>([&] { load("{"); }, "test.tree", "text that is not JSON");
		CheckThrows<std::runtime_error>([&] { load("[]"); }, "test.tree, the root: it is not an object.", "a root that is not an object");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.Other", "version": 1, "keys": [], "root": { "type": "step", "id": 1 } })"); },
			"the format is not \"CustomEngine.BehaviorTree\"", "another format");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.AnimatorController", "version": 1, "parameters": [], "layers": [] })"); },
			"the format is not \"CustomEngine.BehaviorTree\"", "a file of another format with its own members");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.BehaviorTree", "version": 2, "keys": [], "root": { "type": "step", "id": 1 } })"); },
			"the version is 2 instead of 1", "another version");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.BehaviorTree", "version": "1", "keys": [], "root": { "type": "step", "id": 1 } })"); },
			"the version is not 1", "a version that is not a number");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.BehaviorTree", "version": 1, "root": { "type": "step", "id": 1 } })"); },
			"\"keys\" is missing", "no keys");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.BehaviorTree", "version": 1, "keys": {}, "root": { "type": "step", "id": 1 } })"); },
			"\"keys\" is not an array", "keys that are not an array");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.BehaviorTree", "version": 1, "keys": [] })"); }, "\"root\" is missing",
			"no root");
		CheckThrows<std::runtime_error>([&] { load(R"({ "format": "CustomEngine.BehaviorTree", "version": 1, "keys": [], "root": { "type": "step", "id": 1 }, "name": "x" })"); },
			"the root: it has a member \"name\", which does not belong there", "a member of the root that is unknown");

		// Keys.
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "bool" }, { "name": "a", "type": "int" })"); },
			"test.tree, keys[1]: the key \"a\" is there before", "a key name twice");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "string" })"); },
			"\"type\" is \"string\" instead of \"bool\", \"int\", \"float\" or \"vector3\"", "a key type that is unknown");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "int", "value": 1.5 })"); }, "keys[0]: \"value\" is not an integer",
			"an int value with a fraction");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "int", "value": 2147483648 })"); }, "\"value\" is not an integer",
			"an int value past 2^31 - 1");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "float", "value": "1" })"); }, "\"value\" is not a number that a float holds",
			"a float value that is a string");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "bool", "value": null })"); }, "\"value\" is not a bool",
			"a bool value of null");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "vector3", "value": [1, 2, 3, 4] })"); },
			"\"value\" is not an array of three numbers", "a vector3 value of four numbers");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "vector3", "value": [1, "2", 3] })"); },
			"\"value\" is not an array of three numbers", "a vector3 value with a string");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "", "type": "bool" })"); }, "\"name\" is empty", "an empty key name");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": 1, "type": "bool" })"); }, "\"name\" is not a string", "a key name that is a number");
		CheckThrows<std::runtime_error>([&] { loadKeys(R"({ "name": "a", "type": "bool", "initial": true })"); },
			"keys[0]: it has a member \"initial\", which does not belong there", "a member of a key that is unknown");
		CheckThrows<std::runtime_error>([&] { loadKeys("3"); }, "keys[0]: it is not an object", "a key that is not an object");

		// Nodes.
		CheckThrows<std::runtime_error>([&] { loadRoot(Composite("sequence", { Step(1), R"({ "type": "nope" })" })); },
			"test.tree, root.children[1]: the node type \"nope\" is neither built in nor a leaf type", "a node type that is unknown");
		CheckThrows<std::runtime_error>([&] { loadRoot(Composite("sequence", { Step(1), "[]" })); }, "root.children[1]: it is not an object",
			"a node that is not an object");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "id": 1 })"); }, "root: \"type\" is missing", "a node without a type");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "sequence" })"); }, "root: \"children\" is missing", "a sequence without children");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "sequence", "children": {} })"); }, "\"children\" is not an array",
			"children that are not an array");
		CheckThrows<std::runtime_error>([&] { loadRoot(Composite("reactiveSelector", {})); }, "\"children\" has 0 nodes instead of 1 to 32",
			"a selector without children");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "sequence", "children": [{ "type": "step", "id": 1 }], "child": {} })"); },
			"root: it has a member \"child\", which does not belong there", "a sequence with a child member");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "forceSuccess" })"); }, "root: \"child\" is missing", "forceSuccess without a child");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "forceSuccess", "children": [{ "type": "step", "id": 1 }] })"); },
			"root: it has a member \"children\", which does not belong there", "forceSuccess with children");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "forceSuccess", "child": { "type": "step" } })"); }, "root.child: \"id\" is missing",
			"a leaf without its parameter");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "hasValue", "key": "nope" })"); }, "root: \"key\" is \"nope\", which no key is named",
			"hasValue of a key that is missing");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "clearValue" })"); }, "root: \"key\" is missing", "clearValue without a key");
		CheckThrows<std::runtime_error>([&] { loadRoot(R"({ "type": "step", "id": 1, "children": [] })"); },
			"root: it has a member \"children\", which does not belong there", "a leaf with children");
		CheckThrows<std::runtime_error>([&] { loadRoot(std::format(R"({{ "type": "step", "id": 1, "{}": 1 }})", Repeated('m', AI::c_maxNameBytes + 1))); },
			"root: it has a member whose name does not fit", "a member with a long name");
	}

	void TestLimits()
	{
		const auto loadRoot = [](const std::string& root) { Load(Text("", root)); };

		// Names.
		const std::string longest = Repeated('k', AI::c_maxNameBytes);
		Load(Text(std::format(R"({{ "name": "{}", "type": "bool" }})", longest), std::format(R"({{ "type": "hasValue", "key": "{}" }})", longest)));
		CheckThrows<std::runtime_error>([&] { Load(Text(std::format(R"({{ "name": "{}k", "type": "bool" }})", longest), Step(1))); },
			"keys[0]: \"name\" has more than 64 bytes", "a key name past c_maxNameBytes");
		CheckThrows<std::runtime_error>([&] { loadRoot(std::format(R"({{ "type": "{}" }})", Repeated('t', AI::c_maxNameBytes + 1))); },
			"root: \"type\" has more than 64 bytes", "a node type past c_maxNameBytes");

		// Keys.
		std::string keys;
		for (size_t i = 0; i < AI::c_maxKeys; i++)
		{
			keys += std::format(R"({}{{ "name": "k{}", "type": "int", "value": {} }})", i == 0 ? "" : ", ", i, i);
		}
		const std::shared_ptr<const TreeAsset> mostKeys = Load(Text(keys, Step(1)));
		Check(mostKeys->GetKeys().size() == AI::c_maxKeys, "an asset has c_maxKeys keys");
		CheckThrows<std::runtime_error>([&] { Load(Text(keys + R"(, { "name": "last", "type": "int" })", Step(1))); }, "the root: there are more than 64 keys",
			"keys past c_maxKeys");

		// Children.
		std::vector<std::string> children;
		for (size_t i = 0; i < AI::c_maxChildren; i++)
		{
			children.push_back(Step(static_cast<int>(i)));
		}
		const LeafTypes<Agent> types = Steps();
		Agent agent;
		for (size_t i = 0; i < AI::c_maxChildren; i++)
		{
			agent.statuses[static_cast<int32_t>(i)] = Status::Success;
		}
		Tree widest = types.Instantiate(Load(Text("", Composite("sequence", children))), agent);
		Check(widest.Tick() == Status::Success && agent.log.size() == AI::c_maxChildren, "a sequence of c_maxChildren children ticks each");
		agent.log.clear();
		children.push_back(Step(0));
		CheckThrows<std::runtime_error>([&] { loadRoot(Composite("sequence", children)); }, "root: \"children\" has 33 nodes instead of 1 to 32",
			"children past c_maxChildren");

		// Nodes: a root of 31 sequences of 32 steps has 1 + 31 * 33 = 1024.
		const std::string branch = Composite("sequence", std::vector<std::string>(AI::c_maxChildren, Step(0)));
		std::vector<std::string> branches(AI::c_maxNodes / (AI::c_maxChildren + 1), branch);
		const std::shared_ptr<const TreeAsset> mostNodes = Load(Text("", Composite("reactiveSelector", branches)));
		Check(mostNodes->GetLeafCount() == (AI::c_maxNodes / (AI::c_maxChildren + 1)) * AI::c_maxChildren, "an asset has c_maxNodes nodes");
		branches.push_back(Step(0));
		CheckThrows<std::runtime_error>([&] { loadRoot(Composite("reactiveSelector", branches)); }, "root.children[31]: the tree has more than 1024 nodes",
			"nodes past c_maxNodes");

		// Levels.
		std::string deepest = Step(1);
		std::string path = "root";
		for (size_t level = 1; level < AI::c_maxDepth; level++)
		{
			deepest = ForceSuccess(deepest);
			path += ".child";
		}
		agent.statuses[1] = Status::Running;
		Tree deep = types.Instantiate(Load(Text("", deepest)), agent);
		CheckTick(deep, agent, Status::Running, "tick 1");
		deep.Halt();
		CheckLog(agent, "halt 1");
		CheckThrows<std::runtime_error>([&] { loadRoot(ForceSuccess(deepest)); }, std::format("{}.child: the node is deeper than 16 levels", path),
			"a node past c_maxDepth");
	}

	void TestRegistration()
	{
		const auto factory = [](Agent& agent, const Parameters&) { return std::make_unique<StepLeaf>(agent, 0); };
		LeafTypes<Agent> types = Steps();
		CheckThrows<std::logic_error>([&] { types.Register("step", {}, {}, factory); }, "\"step\" is registered before", "a leaf type name twice");
		CheckThrows<std::logic_error>([&] { types.Register("sequence", {}, {}, factory); }, "\"sequence\" has the name of a built-in node type",
			"a leaf type of a built-in name");
		CheckThrows<std::logic_error>([&] { types.Register("clearValue", {}, {}, factory); }, "has the name of a built-in node type",
			"a leaf type named clearValue");
		CheckThrows<std::logic_error>([&] { types.Register("", {}, {}, factory); }, "is empty", "an empty leaf type name");
		CheckThrows<std::logic_error>([&] { types.Register(Repeated('n', AI::c_maxNameBytes + 1), {}, {}, factory); }, "has more than 64 bytes",
			"a leaf type name past c_maxNameBytes");
		CheckThrows<std::logic_error>([&] { types.Register("a", { { "type", ValueType::Int, false } }, {}, factory); }, "has a parameter \"type\"",
			"a parameter named type");
		CheckThrows<std::logic_error>([&] { types.Register("b", { { "x", ValueType::Int, false }, { "x", ValueType::Float, true } }, {}, factory); },
			"has the parameter \"x\" twice", "a parameter name twice");
		CheckThrows<std::logic_error>([&] { types.Register("c", { { "", ValueType::Int, false } }, {}, factory); }, "is empty", "an empty parameter name");
		CheckThrows<std::logic_error>([&] { types.Register("d", {}, {}, {}); }, "\"d\" has no factory", "a leaf type without a factory");
		Check(types.Find("a") == nullptr && types.Find("d") == nullptr, "a leaf type that fails to register is not there");
		types.Register("d", {}, {}, factory);
		Check(types.Find("d") != nullptr, "a leaf type registers after a failed try");

		// An asset of leaf types that the leaf types of the instance lack.
		LeafTypes<Agent> more = Steps();
		more.Register("other", {}, {}, factory);
		const std::shared_ptr<const TreeAsset> asset = TreeAsset::Load(Text("", R"({ "type": "other" })"), c_source, more);
		Agent agent;
		CheckThrows<std::logic_error>([&] { Steps().Instantiate(asset, agent); }, "\"other\" is not registered here", "a leaf type of another catalog");
		CheckThrows<std::logic_error>([&] { Steps().Instantiate(nullptr, agent); }, "needs an asset", "no asset");

		LeafTypes<Agent> nulls;
		nulls.Register("step", { { "id", ValueType::Int, false } }, {}, [](Agent&, const Parameters&) { return std::unique_ptr<AI::Leaf>(); });
		CheckThrows<std::logic_error>([&] { nulls.Instantiate(Load(Text("", Step(1))), agent); }, "test.tree: the leaf for the node of the leaf type \"step\" is null",
			"a factory that gives null");
		CheckThrows<std::logic_error>([&] { Tree(Load(Text("", Step(1))), {}); }, "has 1 nodes of leaf types but gets 0 leaves", "too few leaves");
		CheckThrows<std::logic_error>([&] { Tree(nullptr, {}); }, "needs an asset", "a tree without an asset");

		// A leaf that gives a status that is not one.
		agent.statuses[1] = static_cast<Status>(7);
		Tree broken = Steps().Instantiate(Load(Text("", Step(1))), agent);
		CheckThrows<std::logic_error>([&] { broken.Tick(); }, "test.tree: the leaf of the type \"step\" gave 7, which is not a status", "a status that is not one");
	}

	// The same asset, leaves and statuses give the same ticks and halts, and trees of one asset do not share state.
	void TestDeterminism()
	{
		constexpr int c_frames = 500;
		constexpr uint32_t c_multiplier = 1664525;
		constexpr uint32_t c_increment = 1013904223;
		constexpr uint32_t c_statusBits = 30;
		constexpr int c_steps = 6;
		constexpr uint32_t c_statusCount = 3;

		const std::string root = Composite("reactiveSelector", {
			Composite("reactiveSequence", { Step(1), Step(2) }),
			Composite("sequence", { Step(3), ForceSuccess(Step(4)), Step(5) }),
			Step(6) });
		const std::shared_ptr<const TreeAsset> asset = Load(Text("", root));
		const LeafTypes<Agent> types = Steps();

		const auto run = [&](uint32_t seed)
		{
			Agent agent;
			std::vector<Status> statuses;
			{
				Tree tree = types.Instantiate(asset, agent);
				uint32_t state = seed;
				for (int frame = 0; frame < c_frames; frame++)
				{
					for (int step = 1; step <= c_steps; step++)
					{
						state = state * c_multiplier + c_increment;
						agent.statuses[step] = static_cast<Status>((state >> c_statusBits) % c_statusCount);
					}
					statuses.push_back(tree.Tick());
					agent.log.push_back("|");
				}
			}
			return std::pair(statuses, agent.log);
		};

		const auto first = run(1);
		const auto second = run(1);
		Check(first == second, "two runs of the same frames give the same ticks and halts");
		Check(run(2) != first, "another seed gives other ticks");
		size_t halts = 0;
		for (const std::string& entry : first.second)
		{
			halts += entry.starts_with("halt") ? 1 : 0;
		}
		Check(halts > 0, "the frames halt leaves");

		// Ticking one tree of the asset does not move another.
		Agent a;
		Agent b;
		Tree treeA = types.Instantiate(asset, a);
		Tree treeB = types.Instantiate(asset, b);
		a.statuses = { { 1, Status::Failure }, { 2, Status::Failure }, { 3, Status::Success }, { 4, Status::Running }, { 5, Status::Success }, { 6, Status::Running } };
		b.statuses = a.statuses;
		CheckTick(treeA, a, Status::Running, "tick 1, tick 3, tick 4");
		CheckTick(treeA, a, Status::Running, "tick 1, tick 4");
		CheckTick(treeB, b, Status::Running, "tick 1, tick 3, tick 4");
	}

	// The world of the patrol, chase and search tree: whether the fox sees the target, where it is and whether a place is reachable.
	struct Fox
	{
		bool seesTarget = false;
		Vector3 target{};
		bool reachable = true;
		std::vector<std::string> log;
	};

	constexpr int c_framesToArrive = 2;

	class CanSeeLeaf final : public AI::Leaf
	{
	public:
		CanSeeLeaf(Fox& fox, AI::Key<Vector3> seen) : m_fox(fox), m_seen(seen) {}

		Status Tick(Blackboard& blackboard) override
		{
			if (!m_fox.seesTarget)
			{
				return Status::Failure;
			}
			blackboard.Set(m_seen, m_fox.target);
			m_fox.log.push_back("see");
			return Status::Success;
		}

	private:
		Fox& m_fox;
		AI::Key<Vector3> m_seen;
	};

	// Logs its ticks as its name, Running on each, and its halts.
	class ActionLeaf final : public AI::Leaf
	{
	public:
		ActionLeaf(Fox& fox, std::string name) : m_fox(fox), m_name(std::move(name)) {}

		Status Tick(Blackboard&) override
		{
			m_fox.log.push_back(m_name);
			return Status::Running;
		}

		void Halt() noexcept override
		{
			m_fox.log.push_back("halt " + m_name);
		}

	private:
		Fox& m_fox;
		std::string m_name;
	};

	// Goes to the place of the key over c_framesToArrive ticks, or fails at once if it is unreachable.
	class MoveToLeaf final : public AI::Leaf
	{
	public:
		MoveToLeaf(Fox& fox, AI::Key<Vector3> destination) : m_fox(fox), m_destination(destination) {}

		Status Tick(Blackboard& blackboard) override
		{
			if (m_remaining == 0)
			{
				const std::optional<Vector3> destination = blackboard.Get(m_destination);
				if (!destination || !m_fox.reachable)
				{
					m_fox.log.push_back("unreachable");
					return Status::Failure;
				}
				m_fox.log.push_back(std::format("moveTo ({}, {}, {})", destination->x, destination->y, destination->z));
				m_remaining = c_framesToArrive;
			}
			if (--m_remaining > 0)
			{
				return Status::Running;
			}
			m_fox.log.push_back("arrive");
			return Status::Success;
		}

		void Halt() noexcept override
		{
			m_remaining = 0;
			m_fox.log.push_back("halt moveTo");
		}

	private:
		Fox& m_fox;
		AI::Key<Vector3> m_destination;
		int m_remaining = 0;
	};

	constexpr float c_maxFieldOfViewDegrees = 360.0f;

	LeafTypes<Fox> FoxLeaves()
	{
		LeafTypes<Fox> types;
		types.Register("canSee",
			{ { "range", ValueType::Float, false }, { "fieldOfViewDegrees", ValueType::Float, false }, { "seen", ValueType::Vector3, true } },
			[](const Parameters& parameters) -> std::optional<std::string>
			{
				if (!(parameters.Get<float>("range") > 0.0f))
				{
					return "\"range\" is not more than 0";
				}
				const float fieldOfView = parameters.Get<float>("fieldOfViewDegrees");
				if (!(fieldOfView > 0.0f && fieldOfView <= c_maxFieldOfViewDegrees))
				{
					return "\"fieldOfViewDegrees\" is not more than 0 and at most 360";
				}
				return std::nullopt;
			},
			[](Fox& fox, const Parameters& parameters) { return std::make_unique<CanSeeLeaf>(fox, parameters.GetKey<Vector3>("seen")); });
		types.Register("chase", {}, {}, [](Fox& fox, const Parameters&) { return std::make_unique<ActionLeaf>(fox, "chase"); });
		types.Register("patrol", {}, {}, [](Fox& fox, const Parameters&) { return std::make_unique<ActionLeaf>(fox, "patrol"); });
		types.Register("moveTo", { { "destination", ValueType::Vector3, true } }, {},
			[](Fox& fox, const Parameters& parameters) { return std::make_unique<MoveToLeaf>(fox, parameters.GetKey<Vector3>("destination")); });
		return types;
	}

	constexpr std::string_view c_foxTree = R"({
		"format": "CustomEngine.BehaviorTree",
		"version": 1,
		"keys": [{ "name": "lastSeen", "type": "vector3" }],
		"root": {
			"type": "reactiveSelector",
			"children": [
				{
					"type": "reactiveSequence",
					"children": [
						{ "type": "canSee", "range": 12, "fieldOfViewDegrees": 90, "seen": "lastSeen" },
						{ "type": "chase" }
					]
				},
				{
					"type": "sequence",
					"children": [
						{ "type": "hasValue", "key": "lastSeen" },
						{ "type": "forceSuccess", "child": { "type": "moveTo", "destination": "lastSeen" } },
						{ "type": "clearValue", "key": "lastSeen" }
					]
				},
				{ "type": "patrol" }
			]
		}
	})";

	// The text with its only `from` replaced, which has to be there.
	std::string Replaced(std::string_view text, std::string_view from, std::string_view to)
	{
		std::string replaced(text);
		const size_t at = replaced.find(from);
		if (at == std::string::npos || replaced.find(from, at + 1) != std::string::npos)
		{
			throw std::logic_error(std::format("The text has not one \"{}\".", from));
		}
		return replaced.replace(at, from.size(), to);
	}

	struct Frame
	{
		bool seesTarget;
		Vector3 target;
		bool reachable;
		Status status;
		std::string_view log;
		bool remembers;	// Whether lastSeen has a value after the tick.
	};

	void TestPatrolChaseSearch()
	{
		const LeafTypes<Fox> types = FoxLeaves();
		const std::shared_ptr<const TreeAsset> asset = TreeAsset::Load(c_foxTree, "fox.tree", types);
		Check(asset->GetLeafCount() == 4, "the fox tree has 4 nodes of leaf types");

		const Vector3 none{};
		const std::vector<Frame> frames = {
			{ false, none, true, Status::Running, "patrol", false },
			{ false, none, true, Status::Running, "patrol", false },
			// Sees the target: chases, and patrolling stops after the chase starts.
			{ true, { 4.0f, 0.0f, 2.0f }, true, Status::Running, "see, chase, halt patrol", true },
			{ true, { 5.0f, 0.0f, 2.0f }, true, Status::Running, "see, chase", true },
			// Loses it: goes to where it saw it last, then patrols again.
			{ false, none, true, Status::Running, "halt chase, moveTo (5, 0, 2)", true },
			{ false, none, true, Status::Success, "arrive", false },
			{ false, none, true, Status::Running, "patrol", false },
			// Sees it again on the way to where it saw it last: chases from there.
			{ true, { 1.0f, 0.0f, 1.0f }, true, Status::Running, "see, chase, halt patrol", true },
			{ false, none, true, Status::Running, "halt chase, moveTo (1, 0, 1)", true },
			{ true, { 2.0f, 0.0f, 2.0f }, true, Status::Running, "see, chase, halt moveTo", true },
			{ false, none, true, Status::Running, "halt chase, moveTo (2, 0, 2)", true },
			{ false, none, true, Status::Success, "arrive", false },
			{ false, none, true, Status::Running, "patrol", false },
			// Where it saw it last is unreachable: forgets it and patrols.
			{ true, { 3.0f, 0.0f, 3.0f }, true, Status::Running, "see, chase, halt patrol", true },
			{ false, none, false, Status::Success, "halt chase, unreachable", false },
			{ false, none, false, Status::Running, "patrol", false },
		};

		Fox fox;
		Tree tree = types.Instantiate(asset, fox);
		const AI::Key<Vector3> lastSeen = tree.GetBlackboard().GetKey<Vector3>("lastSeen");
		for (size_t i = 0; i < frames.size(); i++)
		{
			const Frame& frame = frames[i];
			fox.seesTarget = frame.seesTarget;
			fox.target = frame.target;
			fox.reachable = frame.reachable;
			const Status status = tree.Tick();
			Check(status == frame.status, std::format("frame {} gives {} instead of {}", i, NameOf(status), NameOf(frame.status)));
			Check(Joined(fox.log) == frame.log, std::format("frame {} logs \"{}\" instead of \"{}\"", i, Joined(fox.log), frame.log));
			Check(tree.GetBlackboard().Get(lastSeen).has_value() == frame.remembers, std::format("frame {} {} the last place", i,
				frame.remembers ? "remembers" : "forgets"));
			fox.log.clear();
		}

		CheckThrows<std::runtime_error>([&] { TreeAsset::Load(Replaced(c_foxTree, "\"range\": 12", "\"range\": 0"), "fox.tree", types); },
			"fox.tree, root.children[0].children[0]: \"range\" is not more than 0", "a range of 0");
		CheckThrows<std::runtime_error>([&] { TreeAsset::Load(Replaced(c_foxTree, "\"fieldOfViewDegrees\": 90", "\"fieldOfViewDegrees\": 400"), "fox.tree", types); },
			"\"fieldOfViewDegrees\" is not more than 0 and at most 360", "a field of view of 400 degrees");
	}
}

namespace
{
	using AI::MoveStatus;
	using AI::NavAgent;
	using Math::Quaternion;
	using Physics::BoxCollider;
	using Physics::Rigidbody;
	using Physics::SphereCollider;
	using Scene::GameObject;
	using Scene::Level;
	using Scene::World;

	constexpr float c_step = Physics::c_fixedStepSeconds;
	// As for the fox of the demo: cells of 2 cm and 1 cm, fine enough for steps of 4 cm.
	constexpr Navigation::Settings c_navMeshSettings = { .cellSize = 0.02f, .cellHeight = 0.01f, .agentRadius = 0.1f, .agentHeight = 0.3f,
		.maxClimb = 0.05f, .maxSlopeDegrees = 30.0f };
	constexpr Quaternion c_noRotation = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr Vector3 c_up = { 0.0f, 1.0f, 0.0f };
	constexpr Vector3 c_zAxis = { 0.0f, 0.0f, 1.0f };
	constexpr float c_pi = std::numbers::pi_v<float>;
	constexpr float c_near = 1e-4f;
	constexpr float c_heightSlack = 1e-6f;	// For rounding, in checks of the height limit of an agent recomputed from its positions.
	constexpr float c_floorThickness = 0.1f;
	constexpr float c_sinkDepth = 0.05f;	// Of blocks into the floor.
	constexpr int32_t c_agentLayer = 1;
	constexpr uint32_t c_withoutAgentLayer = Physics::c_allLayers & ~(1u << c_agentLayer);
	constexpr float c_walk = 0.4f;	// Meters per second.
	constexpr float c_maxSeconds = 20.0f;	// For a walk across a test scene.

	bool Near(float a, float b, float tolerance)
	{
		return std::abs(a - b) <= tolerance;
	}

	bool Near(const Vector3& a, const Vector3& b, float tolerance)
	{
		return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) && Near(a.z, b.z, tolerance);
	}

	std::string Shown(const Vector3& vector)
	{
		return std::format("({:.4f}, {:.4f}, {:.4f})", vector.x, vector.y, vector.z);
	}

	float GroundDistance(const Vector3& from, const Vector3& to)
	{
		return std::hypot(to.x - from.x, to.z - from.z);
	}

	Vector3 Forward(const GameObject& gameObject)
	{
		return Math::Rotate(c_zAxis, gameObject.transform.rotation);
	}

	float Angle(const Vector3& a, const Vector3& b)
	{
		return std::acos(std::clamp(Math::Dot(Math::Normalize(a), Math::Normalize(b)), -1.0f, 1.0f));
	}

	int FramesFor(float seconds)
	{
		return static_cast<int>(std::lround(seconds / c_step));
	}

	// TechDemo\Assets\ of the source tree, from the test in x64\<configuration>\.
	std::filesystem::path SourceAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path().parent_path().parent_path() / "TechDemo" / "Assets";
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("AITests-{}-{}", _getpid(), s_count++))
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
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	// A world with the AI module before a physics module, impulse physics unless given, as the app adds them, and one level.
	struct AIWorld
	{
		explicit AIWorld(const std::filesystem::path& assetRoot = SourceAssets(),
			Physics::CreatePhysicsFunction createPhysics = Physics::CreateImpulsePhysicsModule) : level(world.AddLevel())
		{
			AI::GameObjectLeafTypes leafTypes;
			AI::RegisterNavigationLeaves(leafTypes);
			world.AddModule(AI::CreateAIModule(world, assetRoot, c_navMeshSettings, std::move(leafTypes)));
			world.AddModule(createPhysics(Physics::BroadPhaseKind::AabbTree, assetRoot));
		}

		AI::AIModule& GetAI() const
		{
			return world.GetModule<AI::AIModule>();
		}

		void Run(int frames)
		{
			for (int frame = 0; frame < frames; frame++)
			{
				world.Update(c_step);
			}
		}

		World world;
		Level& level;
	};

	// A box collider, static until a Rigidbody joins it.
	GameObject* AddBox(Level& level, std::string name, const Vector3& center, const Vector3& size, const Quaternion& rotation = c_noRotation)
	{
		GameObject* const gameObject = level.CreateGameObject(std::move(name));
		gameObject->transform.position = center;
		gameObject->transform.rotation = rotation;
		gameObject->AddComponent<BoxCollider>()->size = size;
		return gameObject;
	}

	// A floor whose top is at y = 0.
	void AddFloor(Level& level, float left, float right, float back, float front)
	{
		AddBox(level, "Floor", { (left + right) / 2.0f, -c_floorThickness / 2.0f, (back + front) / 2.0f },
			{ right - left, c_floorThickness, front - back });
	}

	// A box from the floor up to the height, sunk into the floor.
	void AddBlock(Level& level, std::string name, float left, float right, float back, float front, float height)
	{
		AddBox(level, std::move(name), { (left + right) / 2.0f, (height - c_sinkDepth) / 2.0f, (back + front) / 2.0f },
			{ right - left, height + c_sinkDepth, front - back });
	}

	NavAgent* AddAgent(Level& level, const Vector3& position, std::string name = "Agent")
	{
		GameObject* const gameObject = level.CreateGameObject(std::move(name));
		gameObject->transform.position = position;
		return gameObject->AddComponent<NavAgent>();
	}

	// Updates the world until the agent no longer follows the request, for at most the seconds.
	void RunUntilDone(AIWorld& world, const NavAgent& agent, uint64_t request, float seconds)
	{
		for (int frame = 0; frame < FramesFor(seconds) && agent.GetStatus(request) == MoveStatus::Moving; frame++)
		{
			world.world.Update(c_step);
		}
	}

	void TestNavMeshShapes()
	{
		World world;
		Level& level = world.AddLevel();
		const Quaternion turned = Math::QuaternionFromAxisAngle(c_up, 0.5f);

		GameObject* const box = level.CreateGameObject("Box");
		box->transform.position = { 1.0f, 2.0f, 3.0f };
		box->transform.rotation = turned;
		box->transform.scale = { 2.0f, -3.0f, 0.5f };
		box->AddComponent<BoxCollider>()->size = { 1.0f, 2.0f, 4.0f };

		GameObject* const ball = level.CreateGameObject("Ball");
		ball->transform.position = { -1.0f, 0.0f, 0.0f };
		ball->transform.scale = { 1.0f, -4.0f, 2.0f };
		ball->AddComponent<SphereCollider>()->radius = 0.5f;

		GameObject* const both = level.CreateGameObject("Both");
		both->AddComponent<SphereCollider>();
		both->AddComponent<BoxCollider>();

		GameObject* const dynamic = level.CreateGameObject("Dynamic");
		dynamic->AddComponent<BoxCollider>();
		dynamic->AddComponent<Rigidbody>();
		GameObject* const kinematic = level.CreateGameObject("Kinematic");
		kinematic->AddComponent<SphereCollider>();
		kinematic->AddComponent<Rigidbody>()->kinematic = true;
		level.CreateGameObject("Trigger")->AddComponent<BoxCollider>()->trigger = true;
		GameObject* const inactive = level.CreateGameObject("Inactive");
		inactive->active = false;
		inactive->AddComponent<BoxCollider>();
		GameObject* const inactiveChild = level.CreateGameObject("Child of the inactive game object");
		inactiveChild->transform.SetParent(&inactive->transform);
		inactiveChild->AddComponent<SphereCollider>();
		GameObject* const destroyed = level.CreateGameObject("Destroyed");
		destroyed->AddComponent<SphereCollider>();
		destroyed->Destroy();
		level.CreateGameObject("Destroyed collider")->AddComponent<BoxCollider>()->Destroy();
		level.CreateGameObject("No collider");

		const AI::NavMeshShapes shapes = AI::CollectNavMeshShapes(level);
		Check(shapes.boxes.size() == 2 && shapes.spheres.size() == 2, std::format("the static colliders that tick give 2 boxes and 2 spheres, "
			"not {} and {}", shapes.boxes.size(), shapes.spheres.size()));
		if (shapes.boxes.size() == 2 && shapes.spheres.size() == 2)
		{
			const Navigation::Box& first = shapes.boxes[0];
			const bool sameRotation = Near(first.rotation.x, turned.x, c_near) && Near(first.rotation.y, turned.y, c_near) &&
				Near(first.rotation.z, turned.z, c_near) && Near(first.rotation.w, turned.w, c_near);
			Check(first.name == "Box" && Near(first.center, { 1.0f, 2.0f, 3.0f }, c_near) && sameRotation,
				"a box is where its game object is, turned as it is");
			Check(Near(first.halfExtents, { 1.0f, 3.0f, 1.0f }, c_near), std::format("the size of a box is scaled by the absolute scale: half "
				"extents {} instead of (1, 3, 1)", Shown(first.halfExtents)));
			Check(shapes.boxes[1].name == "Both" && Near(shapes.boxes[1].halfExtents, { 0.5f, 0.5f, 0.5f }, c_near), "the box of a game "
				"object with a sphere too");
			Check(shapes.spheres[0].name == "Ball" && Near(shapes.spheres[0].center, { -1.0f, 0.0f, 0.0f }, c_near), "a sphere is where "
				"its game object is");
			Check(Near(shapes.spheres[0].radius, 2.0f, c_near), std::format("the radius of a sphere is scaled by the largest absolute scale: "
				"{} instead of 2", shapes.spheres[0].radius));
			Check(shapes.spheres[1].name == "Both" && Near(shapes.spheres[1].radius, 0.5f, c_near), "the sphere of a game object with a box "
				"too");
		}

		GameObject* const mesh = level.CreateGameObject("Mesh");
		mesh->AddComponent<Physics::MeshCollider>()->mesh = "Meshes/Rock.mesh";
		CheckThrows<std::logic_error>([&] { AI::CollectNavMeshShapes(level); }, "\"Mesh\" has no mesh for the nav mesh",
			"a mesh collider that has not started, here in a world without physics");
		mesh->Destroy();

		GameObject* const child = level.CreateGameObject("Child");
		child->transform.SetParent(&both->transform);
		child->AddComponent<BoxCollider>();
		CheckThrows<std::logic_error>([&] { AI::CollectNavMeshShapes(level); }, "\"Child\" has a collider but has a parent",
			"a collider of a game object with a parent");
	}

	using MeshTriangle = std::array<uint32_t, 3>;

	// Writes the triangles, each counterclockwise seen from its front, as the mesh converter writes them: each with three vertices of
	// its own, whose normal is that of its front, clockwise seen from its front.
	void WriteMesh(const std::filesystem::path& path, const std::vector<Vector3>& positions, const std::vector<MeshTriangle>& triangles)
	{
		constexpr uint32_t trianglesPerMeshlet = Meshes::c_maxMeshletVertices / Meshes::c_cornersPerTriangle;
		Meshes::MeshData data;
		for (size_t first = 0; first < triangles.size(); first += trianglesPerMeshlet)
		{
			const uint32_t count = static_cast<uint32_t>(std::min<size_t>(trianglesPerMeshlet, triangles.size() - first));
			data.meshlets.push_back({ static_cast<uint32_t>(data.meshletVertices.size()), count * Meshes::c_cornersPerTriangle,
				static_cast<uint32_t>(data.triangles.size()), count });
			for (uint32_t i = 0; i < count; i++)
			{
				const MeshTriangle& triangle = triangles[first + i];
				const Vector3& a = positions[triangle[0]];
				const Vector3 normal = Math::Normalize(Math::Cross(positions[triangle[1]] - a, positions[triangle[2]] - a));
				for (const uint32_t corner : { triangle[0], triangle[2], triangle[1] })
				{
					data.meshletVertices.push_back(static_cast<uint32_t>(data.vertices.size()));
					data.vertices.push_back({ positions[corner], { 0.0f, 0.0f }, normal, { 1.0f, 0.0f, 0.0f, 1.0f } });
				}
				const uint32_t local = i * Meshes::c_cornersPerTriangle;
				data.triangles.push_back(Meshes::PackTriangle(local, local + 1, local + 2));
			}
			data.meshletBounds.push_back(Meshes::EncloseMeshlet(data, data.meshlets.back()));
		}
		data.submeshes.push_back({ .firstMeshlet = 0, .meshletCount = static_cast<uint32_t>(data.meshlets.size()),
			.baseColor = { 1.0f, 1.0f, 1.0f, 1.0f }, .metallic = 0.0f, .roughness = 1.0f, .normalScale = 1.0f, .occlusionStrength = 1.0f,
			.emissive = { 0.0f, 0.0f, 0.0f } });
		std::filesystem::create_directories(path.parent_path());
		const std::vector<std::byte> bytes = Meshes::SaveMesh(data);
		WriteText(path, { reinterpret_cast<const char*>(bytes.data()), bytes.size() });
	}

	// A hill 2 m along x and 1 m along z, as triangles facing up on a grid of 25 cm: from x = -1 up to a crest 15 cm high at x = 0,
	// 8.5 degrees, and down to x = 1.
	constexpr float c_hillCrest = 0.15f;

	float HillHeight(float x)
	{
		return c_hillCrest * (1.0f - std::abs(x));
	}

	void WriteHill(const std::filesystem::path& path)
	{
		constexpr float step = 0.25f;
		constexpr uint32_t columns = 8;
		constexpr uint32_t rows = 4;
		std::vector<Vector3> positions;
		for (uint32_t row = 0; row <= rows; row++)
		{
			for (uint32_t column = 0; column <= columns; column++)
			{
				const float x = -1.0f + step * static_cast<float>(column);
				positions.push_back({ x, HillHeight(x), -0.5f + step * static_cast<float>(row) });
			}
		}
		std::vector<MeshTriangle> triangles;
		for (uint32_t row = 0; row < rows; row++)
		{
			for (uint32_t column = 0; column < columns; column++)
			{
				const uint32_t p00 = row * (columns + 1) + column;
				const uint32_t p01 = p00 + columns + 1;
				triangles.push_back({ p00, p01, p00 + 1 });
				triangles.push_back({ p00 + 1, p01, p01 + 1 });
			}
		}
		WriteMesh(path, positions, triangles);
	}

	// A closed box 1.2 m by 0.1 m by 0.6 m around the origin.
	void WriteSlab(const std::filesystem::path& path)
	{
		std::vector<Vector3> positions;
		for (int corner = 0; corner < 8; corner++)
		{
			positions.push_back({ corner & 1 ? 0.6f : -0.6f, corner & 2 ? 0.05f : -0.05f, corner & 4 ? 0.3f : -0.3f });
		}
		std::vector<MeshTriangle> triangles = { { 0, 1, 3 }, { 0, 3, 2 }, { 4, 6, 7 }, { 4, 7, 5 }, { 0, 4, 5 }, { 0, 5, 1 }, { 2, 3, 7 },
			{ 2, 7, 6 }, { 0, 2, 6 }, { 0, 6, 4 }, { 1, 5, 7 }, { 1, 7, 3 } };
		for (MeshTriangle& triangle : triangles)
		{
			const Vector3& a = positions[triangle[0]];
			const Vector3 middle = (a + positions[triangle[1]] + positions[triangle[2]]) / 3.0f;
			if (Math::Dot(Math::Cross(positions[triangle[1]] - a, positions[triangle[2]] - a), middle) < 0.0f)
			{
				std::swap(triangle[1], triangle[2]);
			}
		}
		WriteMesh(path, positions, triangles);
	}

	GameObject* AddMesh(Level& level, std::string name, const char* mesh, bool convex, const Vector3& position)
	{
		GameObject* const gameObject = level.CreateGameObject(std::move(name));
		gameObject->transform.position = position;
		Physics::MeshCollider* const collider = gameObject->AddComponent<Physics::MeshCollider>();
		collider->mesh = mesh;
		collider->convex = convex;
		return gameObject;
	}

	// Mesh colliders give the nav mesh the triangles that physics collides, where physics collides them, and agents walk on them.
	void TestNavMeshFromMeshColliders()
	{
		const TemporaryFolder folder;
		WriteHill(folder.path / "Meshes" / "Hill.mesh");
		WriteSlab(folder.path / "Meshes" / "Slab.mesh");
		{
			AIWorld world(folder.path);
			// Turned and mirrored along z, which leaves the hill as it is but turns its triangles around.
			GameObject* const hill = AddMesh(world.level, "Hill", "Meshes/Hill.mesh", false, { 3.0f, 1.0f, -2.0f });
			hill->transform.rotation = Math::QuaternionFromAxisAngle(c_up, c_pi);
			hill->transform.scale = { 2.0f, 1.5f, -1.0f };
			AddMesh(world.level, "Slab", "Meshes/Slab.mesh", true, { 0.0f, 0.0f, 0.0f });
			world.Run(1);
			const AI::NavMeshShapes shapes = AI::CollectNavMeshShapes(world.level);
			const size_t hillTriangles = 64;
			const size_t slabTriangles = 12;
			Check(shapes.triangles.size() == hillTriangles + slabTriangles && shapes.boxes.empty() && shapes.spheres.empty(), std::format(
				"the hill gives its 64 triangles and the convex slab the 12 of its hull: {}", shapes.triangles.size()));
			size_t placed = 0;
			size_t facingUp = 0;
			for (size_t index = 0; index < std::min(shapes.triangles.size(), hillTriangles); index++)
			{
				const Navigation::Triangle& triangle = shapes.triangles[index];
				for (const Vector3& corner : triangle.corners)
				{
					// The hill is symmetric in x and z, so the turn and the mirror leave each corner on the scaled hill.
					const Vector3 local = corner - Vector3{ 3.0f, 1.0f, -2.0f };
					placed += triangle.name == "Hill" && Near(local.y, 1.5f * HillHeight(local.x / 2.0f), c_near) &&
						std::abs(local.x) <= 2.0f + c_near && std::abs(local.z) <= 0.5f + c_near ? 1 : 0;
				}
				const std::array<Vector3, 3>& c = triangle.corners;
				facingUp += Math::Cross(c[1] - c[0], c[2] - c[0]).y > 0.0f ? 1 : 0;
			}
			Check(placed == 3 * hillTriangles && facingUp == hillTriangles, std::format("the triangles of the turned and mirrored hill lie "
				"on it where its game object puts it and face up as physics collides them: {} corners and {} triangles", placed, facingUp));
		}
		{
			AIWorld world(folder.path);
			AddMesh(world.level, "Hill", "Meshes/Hill.mesh", false, { 0.0f, 0.0f, 0.0f });
			NavAgent* const agent = AddAgent(world.level, { -0.8f, HillHeight(-0.8f), 0.0f });
			world.Run(1);
			const Vector3 destination = { 0.8f, HillHeight(0.8f), 0.0f };
			const uint64_t request = agent->SetDestination(destination, c_walk);
			float highest = -std::numeric_limits<float>::infinity();
			for (int frame = 0; frame < FramesFor(c_maxSeconds) && agent->GetStatus(request) == MoveStatus::Moving; frame++)
			{
				world.world.Update(c_step);
				highest = std::max(highest, agent->GetGameObject().transform.position.y);
			}
			Check(agent->GetStatus(request) == MoveStatus::Arrived && GroundDistance(agent->GetGameObject().transform.position,
				destination) <= c_near, "an agent walks across the hill of a mesh collider");
			Check(Near(highest, c_hillCrest, 2.0f * c_navMeshSettings.cellHeight), std::format("it walks over the crest {} m high: {} m",
				c_hillCrest, highest));
		}
		{
			AIWorld world(folder.path);
			AddMesh(world.level, "Slab", "Meshes/Slab.mesh", true, { 0.0f, -0.05f, 0.0f });
			NavAgent* const agent = AddAgent(world.level, { -0.4f, 0.0f, 0.0f });
			world.Run(1);
			const uint64_t request = agent->SetDestination({ 0.4f, 0.0f, 0.1f }, c_walk);
			RunUntilDone(world, *agent, request, c_maxSeconds);
			Check(agent->GetStatus(request) == MoveStatus::Arrived, "an agent walks across a convex mesh collider");
		}
		{
			AIWorld world(folder.path);
			AddAgent(world.level, { 0.0f, 0.0f, 0.0f });
			AddMesh(world.level, "Late hill", "Meshes/Hill.mesh", false, { 0.0f, 0.0f, 0.0f });
			CheckThrows<std::logic_error>([&] { world.Run(1); }, "\"Late hill\" has no mesh for the nav mesh",
				"a mesh collider that starts after the first agent of its level");
		}
		{
			AIWorld world(folder.path, Physics::CreateNullPhysicsModule);
			AddMesh(world.level, "Hill", "Meshes/Hill.mesh", false, { 0.0f, 0.0f, 0.0f });
			AddAgent(world.level, { 0.0f, 0.0f, 0.0f });
			bool ran = true;
			try
			{
				world.Run(1);
			}
			catch (const std::exception& exception)
			{
				ran = false;
				std::printf("  %s\n", exception.what());
			}
			Check(ran && AI::CollectNavMeshShapes(world.level).triangles.empty(), "with the null physics module, which loads no meshes, a "
				"started mesh collider adds nothing to the nav mesh");
		}
	}

	// The distance along the ground from the point to the box of TestPathFollowing.
	float DistanceToObstacle(const Vector3& point)
	{
		constexpr float halfWidth = 0.1f;
		constexpr float halfDepth = 0.3f;
		return std::hypot(std::max(std::abs(point.x) - halfWidth, 0.0f), std::max(std::abs(point.z) - halfDepth, 0.0f));
	}

	void TestPathFollowing()
	{
		AIWorld world;
		// A floor of 2 x 1.5 m from a unit box scaled to it, which only a nav mesh built with the scale covers.
		GameObject* const floor = AddBox(world.level, "Floor", { 0.0f, -c_floorThickness / 2.0f, 0.0f }, { 1.0f, 1.0f, 1.0f });
		floor->transform.scale = { 2.0f, c_floorThickness, 1.5f };
		// Across the middle, with a way around it on each side.
		AddBox(world.level, "Obstacle", { 0.0f, 0.15f, 0.0f }, { 0.2f, 0.3f, 0.6f });
		NavAgent* const agent = AddAgent(world.level, { -0.7f, 0.0f, 0.0f });
		GameObject& gameObject = agent->GetGameObject();
		world.Run(1);

		const Vector3 destination = { 0.7f, 0.0f, 0.0f };
		const uint64_t request = agent->SetDestination(destination, c_walk);
		Check(agent->GetStatus(request) == MoveStatus::Moving, "the agent follows a path to the other side");
		Vector3 previous = gameObject.transform.position;
		Vector3 previousForward = Forward(gameObject);
		Vector3 lastMove = {};
		float previousSpeed = 0.0f;
		float topSpeed = 0.0f;
		float worstSpeedExcess = -1.0f;
		std::string worstSpeeds;
		float worstTurn = 0.0f;
		float worstTilt = 0.0f;
		float nearest = std::numeric_limits<float>::infinity();
		float walked = 0.0f;
		for (int frame = 0; frame < FramesFor(c_maxSeconds) && agent->GetStatus(request) == MoveStatus::Moving; frame++)
		{
			world.world.Update(c_step);
			const Vector3 position = gameObject.transform.position;
			const Vector3 forward = Forward(gameObject);
			topSpeed = std::max(topSpeed, agent->GetSpeed());
			// In the frame where it arrives, it slows down once more and then stands.
			const float frames = agent->GetStatus(request) == MoveStatus::Moving ? 1.0f : 2.0f;
			const float excess = std::abs(agent->GetSpeed() - previousSpeed) - frames * agent->acceleration * c_step;
			if (excess > worstSpeedExcess)
			{
				worstSpeedExcess = excess;
				worstSpeeds = std::format("from {} to {} m/s in frame {}", previousSpeed, agent->GetSpeed(), frame);
			}
			worstTurn = std::max(worstTurn, Angle(previousForward, forward));
			worstTilt = std::max(worstTilt, std::abs(forward.y));
			nearest = std::min(nearest, DistanceToObstacle(position));
			walked += GroundDistance(previous, position);
			if (GroundDistance(previous, position) > 0.0f)
			{
				lastMove = { position.x - previous.x, 0.0f, position.z - previous.z };
			}
			previous = position;
			previousForward = forward;
			previousSpeed = agent->GetSpeed();
		}

		const Vector3 end = gameObject.transform.position;
		Check(agent->GetStatus(request) == MoveStatus::Arrived, "the agent arrives");
		Check(GroundDistance(end, destination) <= c_near && Near(end.y, destination.y, c_navMeshSettings.cellHeight),
			std::format("it stands at the destination: {}", Shown(end)));
		Check(agent->GetSpeed() == 0.0f, "it stands still once it arrives");
		Check(Near(topSpeed, c_walk, c_near), std::format("it reaches the speed of the request and no more: {} m/s", topSpeed));
		Check(worstSpeedExcess <= c_near, std::format("its speed changes by at most the acceleration, and as it arrives by two frames of it: "
			"{}", worstSpeeds));
		Check(worstTurn <= agent->angularSpeed * c_step + c_near, std::format("it turns by at most the angular speed: {} rad in a frame",
			worstTurn));
		Check(worstTilt <= c_near, "it turns only about the y axis");
		Check(nearest >= c_navMeshSettings.agentRadius - c_navMeshSettings.cellSize, std::format("it keeps its radius from the obstacle, to "
			"a cell: {} m", nearest));
		Check(walked > GroundDistance({ -0.7f, 0.0f, 0.0f }, destination) + c_navMeshSettings.agentRadius, std::format("it walks around the "
			"obstacle: {} m", walked));
		Check(Math::Length(lastMove) > 0.0f && Angle(Forward(gameObject), lastMove) <= agent->angularSpeed * c_step, "it moved and faces "
			"where it moved last");
	}

	Scene::MeshInstances* AddObjects(GameObject* gameObject, const std::vector<Vector3>& positions, const std::vector<Quaternion>& rotations,
		const std::vector<Vector3>& scales)
	{
		Scene::MeshInstances* const instances = gameObject->AddComponent<Scene::MeshInstances>();
		instances->positions = positions;
		instances->rotations = rotations;
		instances->scales = scales;
		return instances;
	}

	// A collider at the objects of a MeshInstances gives a shape at each object, where physics collides it.
	void TestNavMeshShapesAtObjects()
	{
		const Quaternion turned = Math::QuaternionFromAxisAngle(c_up, 0.5f);
		World world;
		Level& level = world.AddLevel();
		GameObject* const stones = AddBox(level, "Stones", { 1.0f, 2.0f, 3.0f }, { 1.0f, 2.0f, 4.0f }, turned);
		stones->transform.scale = { 2.0f, 2.0f, 2.0f };
		AddObjects(stones, { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 2.0f } }, { c_noRotation, turned }, { { 1.0f, 1.0f, 1.0f }, { 1.0f, -0.5f, 2.0f } });
		GameObject* const pebbles = level.CreateGameObject("Pebbles");
		pebbles->AddComponent<SphereCollider>()->radius = 0.5f;
		AddObjects(pebbles, { {}, { 3.0f, 0.0f, 0.0f } }, { c_noRotation, c_noRotation }, { { 1.0f, 1.0f, 1.0f }, { 1.0f, 2.0f, 1.0f } });
		AddObjects(AddBox(level, "None", {}, { 1.0f, 1.0f, 1.0f }), {}, {}, {});

		const AI::NavMeshShapes shapes = AI::CollectNavMeshShapes(level);
		Check(shapes.boxes.size() == 2 && shapes.spheres.size() == 2, std::format("a box and a sphere at each of two objects, and none "
			"without objects: {} boxes and {} spheres", shapes.boxes.size(), shapes.spheres.size()));
		if (shapes.boxes.size() == 2 && shapes.spheres.size() == 2)
		{
			const Navigation::Box& first = shapes.boxes[0];
			const Navigation::Box& second = shapes.boxes[1];
			Check(first.name == "Stones" && second.name == "Stones", "the shapes have the name of their game object");
			Check(Near(first.center, Vector3{ 1.0f, 2.0f, 3.0f } + Math::Rotate({ 2.0f, 0.0f, 0.0f }, turned), c_near) &&
				Near(second.center, Vector3{ 1.0f, 2.0f, 3.0f } + Math::Rotate({ 0.0f, 0.0f, 4.0f }, turned), c_near),
				"each box is at its object, as for a child game object");
			const Quaternion both = turned * turned;
			Check(Near(first.rotation.y, turned.y, c_near) && Near(first.rotation.w, turned.w, c_near) && Near(second.rotation.y, both.y, c_near) &&
				Near(second.rotation.w, both.w, c_near), "each box is turned by its object and its game object");
			Check(Near(first.halfExtents, { 1.0f, 2.0f, 4.0f }, c_near) && Near(second.halfExtents, { 1.0f, 1.0f, 8.0f }, c_near),
				std::format("each box is scaled by the absolute scale of its object and its game object: {} and {}", Shown(first.halfExtents),
					Shown(second.halfExtents)));
			Check(Near(shapes.spheres[0].center, {}, c_near) && Near(shapes.spheres[0].radius, 0.5f, c_near) &&
				Near(shapes.spheres[1].center, { 3.0f, 0.0f, 0.0f }, c_near) && Near(shapes.spheres[1].radius, 1.0f, c_near),
				"each sphere is at its object, scaled by its largest scale");
		}

		const TemporaryFolder folder;
		WriteSlab(folder.path / "Meshes" / "Slab.mesh");
		AIWorld meshes(folder.path);
		GameObject* const slabs = AddMesh(meshes.level, "Slabs", "Meshes/Slab.mesh", true, { 0.0f, 0.0f, 0.0f });
		AddObjects(slabs, { { -5.0f, 0.0f, 0.0f }, { 5.0f, 0.0f, 0.0f } }, { c_noRotation, c_noRotation }, { { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } });
		meshes.Run(1);
		const AI::NavMeshShapes slabShapes = AI::CollectNavMeshShapes(meshes.level);
		const size_t slabTriangles = 12;
		size_t left = 0;
		for (const Navigation::Triangle& triangle : slabShapes.triangles)
		{
			left += triangle.corners[0].x < 0.0f && triangle.corners[1].x < 0.0f && triangle.corners[2].x < 0.0f ? 1 : 0;
		}
		Check(slabShapes.triangles.size() == 2 * slabTriangles && left == slabTriangles,
			std::format("a mesh collider gives its triangles at each object, the first object first: {} triangles, {} at the first",
				slabShapes.triangles.size(), left));
	}

	// The nav mesh leaves out the ground under an object, as under a game object.
	void TestPathAroundObject()
	{
		AIWorld world;
		AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
		// The obstacle of TestPathFollowing at the one object of a game object off the floor.
		GameObject* const obstacles = AddBox(world.level, "Obstacles", { 5.0f, 0.0f, 5.0f }, { 0.2f, 0.3f, 0.6f });
		AddObjects(obstacles, { { -5.0f, 0.15f, -5.0f } }, { c_noRotation }, { { 1.0f, 1.0f, 1.0f } });
		NavAgent* const agent = AddAgent(world.level, { -0.7f, 0.0f, 0.0f });
		GameObject& gameObject = agent->GetGameObject();
		world.Run(1);

		const Vector3 destination = { 0.7f, 0.0f, 0.0f };
		const uint64_t request = agent->SetDestination(destination, c_walk);
		float nearest = std::numeric_limits<float>::infinity();
		float walked = 0.0f;
		Vector3 previous = gameObject.transform.position;
		for (int frame = 0; frame < FramesFor(c_maxSeconds) && agent->GetStatus(request) == MoveStatus::Moving; frame++)
		{
			world.world.Update(c_step);
			nearest = std::min(nearest, DistanceToObstacle(gameObject.transform.position));
			walked += GroundDistance(previous, gameObject.transform.position);
			previous = gameObject.transform.position;
		}
		Check(agent->GetStatus(request) == MoveStatus::Arrived, "the agent arrives past the object");
		Check(nearest >= c_navMeshSettings.agentRadius - c_navMeshSettings.cellSize, std::format("it keeps its radius from the object, to a "
			"cell: {} m", nearest));
		Check(walked > GroundDistance({ -0.7f, 0.0f, 0.0f }, destination) + c_navMeshSettings.agentRadius, std::format("it walks around the "
			"object: {} m", walked));
	}

	void TestNoPath()
	{
		AIWorld world;
		AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
		// Too high to climb, with a top wide enough to walk on: an island of the nav mesh.
		AddBlock(world.level, "Crate", 0.25f, 0.75f, -0.25f, 0.25f, 0.2f);
		NavAgent* const agent = AddAgent(world.level, { -0.7f, 0.0f, 0.0f });
		NavAgent* const floating = AddAgent(world.level, { 0.0f, 2.0f, 0.0f }, "Floating");
		GameObject& gameObject = agent->GetGameObject();
		world.Run(1);
		const Vector3 start = gameObject.transform.position;

		const uint64_t toIsland = agent->SetDestination({ 0.5f, 0.2f, 0.0f }, c_walk);
		Check(agent->GetStatus(toIsland) == MoveStatus::NoPath, "no path joins the floor to the top of the crate");
		const uint64_t offMesh = agent->SetDestination({ 5.0f, 0.0f, 0.0f }, c_walk);
		Check(offMesh > toIsland && agent->GetStatus(offMesh) == MoveStatus::NoPath, "far off the nav mesh has no path");
		Check(floating->GetStatus(floating->SetDestination({ 0.0f, 0.0f, 0.5f }, c_walk)) == MoveStatus::NoPath,
			"an agent off the nav mesh has no path");
		world.Run(FramesFor(0.2f));
		Check(Near(gameObject.transform.position, start, 0.0f) && agent->GetSpeed() == 0.0f, "an agent without a path stands");

		// Past the edge of the floor: to the nearest point of the nav mesh within destinationSearch.
		const uint64_t pastEdge = agent->SetDestination({ -0.7f, 0.0f, 0.95f }, c_walk);
		RunUntilDone(world, *agent, pastEdge, c_maxSeconds);
		// The ledge filter and the voxels take up to two cells more than the agent radius from the edge of the floor.
		const float edge = 0.75f - c_navMeshSettings.agentRadius;
		const float z = gameObject.transform.position.z;
		Check(agent->GetStatus(pastEdge) == MoveStatus::Arrived && z <= edge && z >= edge - 2.0f * c_navMeshSettings.cellSize - c_near,
			std::format("a destination past the edge leads to the edge: {}", Shown(gameObject.transform.position)));
		agent->destinationSearch = { 0.1f, 0.1f, 0.1f };
		Check(agent->GetStatus(agent->SetDestination({ -0.7f, 0.0f, 0.95f }, c_walk)) == MoveStatus::NoPath,
			"past the edge by more than destinationSearch has no path");
		agent->destinationSearch = { 0.5f, 0.5f, 0.5f };

		// Moving, then asked for the island: slows down to a stop along the path it was on.
		const uint64_t moving = agent->SetDestination({ -0.7f, 0.0f, -0.6f }, c_walk);
		world.Run(FramesFor(0.5f));
		const float speed = agent->GetSpeed();
		const Vector3 stoppedFrom = gameObject.transform.position;
		const uint64_t island = agent->SetDestination({ 0.5f, 0.2f, 0.0f }, c_walk);
		Check(agent->GetStatus(moving) == MoveStatus::Canceled && agent->GetStatus(island) == MoveStatus::NoPath, "the request without a "
			"path replaces the one before");
		float worstRise = 0.0f;
		int frames = 0;
		for (float previousSpeed = speed; agent->GetSpeed() > 0.0f && frames < FramesFor(1.0f); frames++)
		{
			world.world.Update(c_step);
			worstRise = std::max(worstRise, agent->GetSpeed() - previousSpeed);
			previousSpeed = agent->GetSpeed();
		}
		const float braking = speed * speed / (2.0f * agent->acceleration);
		const float slid = GroundDistance(stoppedFrom, gameObject.transform.position);
		Check(Near(speed, c_walk, c_near) && worstRise <= 0.0f && agent->GetSpeed() == 0.0f, std::format("it slows down from {} m/s to a stop: "
			"{} m/s after {} frames", speed, agent->GetSpeed(), frames));
		Check(Near(slid, braking, speed * c_step), std::format("it slides {} m, the braking distance {} m", slid, braking));
		Check(gameObject.transform.position.z < stoppedFrom.z && Near(gameObject.transform.position.x, stoppedFrom.x, c_near),
			"it slides along the path it was on");
		const Vector3 stopped = gameObject.transform.position;
		world.Run(FramesFor(0.2f));
		Check(Near(gameObject.transform.position, stopped, 0.0f), "then it stands");
	}

	// A floor from x = -1.6 to 2 across z = -0.6 to 0.6 with a platform 0.12 m high across it from x = 0.46 to 1, two steps of
	// 0.04 m up to it from the left, each 0.13 m deep, and a ramp of 13.5 degrees from it down to the floor at x = 1.5: the way from
	// one end to the other goes over them. Beside the way a wall, 0.6 m high, from x = -1 to -0.3 at z = 0.3 to 0.36.
	constexpr float c_stepHeight = 0.04f;
	constexpr float c_platformHeight = 0.12f;
	constexpr float c_platformRight = 1.0f;
	constexpr float c_rampFoot = 1.5f;
	constexpr float c_courseBack = -0.6f;
	constexpr float c_courseFront = 0.6f;
	constexpr Vector3 c_nearEnd = { -1.3f, 0.0f, 0.0f };
	constexpr Vector3 c_farEnd = { 1.8f, 0.0f, 0.0f };

	float RampHeight(float x)
	{
		return c_platformHeight * (c_rampFoot - x) / (c_rampFoot - c_platformRight);
	}

	void AddCourse(Level& level)
	{
		constexpr float rampThickness = 0.1f;
		AddFloor(level, -1.6f, 2.0f, c_courseBack, c_courseFront);
		AddBlock(level, "Step 1", 0.2f, 0.33f, c_courseBack, c_courseFront, c_stepHeight);
		AddBlock(level, "Step 2", 0.33f, 0.46f, c_courseBack, c_courseFront, 2.0f * c_stepHeight);
		AddBlock(level, "Platform", 0.46f, c_platformRight, c_courseBack, c_courseFront, c_platformHeight);
		const float run = c_rampFoot - c_platformRight;
		const float angle = std::atan2(c_platformHeight, run);
		const Vector3 topMiddle = { (c_platformRight + c_rampFoot) / 2.0f, c_platformHeight / 2.0f, 0.0f };
		const Vector3 up = { std::sin(angle), std::cos(angle), 0.0f };
		AddBox(level, "Ramp", topMiddle - up * (rampThickness / 2.0f), { std::hypot(run, c_platformHeight), rampThickness,
			c_courseFront - c_courseBack }, Math::QuaternionFromAxisAngle(c_zAxis, -angle));
		AddBlock(level, "Wall", -1.0f, -0.3f, 0.3f, 0.36f, 0.6f);
	}

	void TestHeightContinuity()
	{
		const Navigation::Settings& settings = c_navMeshSettings;
		AIWorld world;
		AddCourse(world.level);
		NavAgent* const agent = AddAgent(world.level, c_nearEnd);
		GameObject& gameObject = agent->GetGameObject();
		world.Run(1);
		// The same shapes and settings give the mesh of the AI module to the bit, here without the limit of the agent on its height.
		const AI::NavMeshShapes shapes = AI::CollectNavMeshShapes(world.level);
		const Navigation::NavMesh navMesh(settings, shapes.boxes, shapes.spheres, shapes.triangles);
		const Vector3 searchExtents = { settings.cellSize, settings.agentHeight, settings.cellSize };
		constexpr float rampMiddle = (c_platformRight + c_rampFoot) / 2.0f;

		const uint64_t request = agent->SetDestination(c_farEnd, c_walk);
		Vector3 previous = gameObject.transform.position;
		float worstExcess = -1.0f;
		float worstClimb = 0.0f;
		int heldFrames = 0;
		float highest = 0.0f;
		std::optional<float> rampError;
		for (int frame = 0; frame < FramesFor(c_maxSeconds) && agent->GetStatus(request) == MoveStatus::Moving; frame++)
		{
			world.world.Update(c_step);
			const Vector3 position = gameObject.transform.position;
			const float climb = std::abs(position.y - previous.y);
			const float limit = std::min(settings.maxClimb, GroundDistance(previous, position) * settings.maxClimb / settings.cellSize);
			worstExcess = std::max(worstExcess, climb - limit);
			worstClimb = std::max(worstClimb, climb);
			const std::optional<Vector3> ground = navMesh.FindNearestPoint({ position.x, previous.y, position.z }, searchExtents);
			heldFrames += ground && std::abs(ground->y - position.y) > c_near ? 1 : 0;
			highest = std::max(highest, position.y);
			if (!rampError && position.x >= rampMiddle)
			{
				rampError = std::abs(position.y - RampHeight(position.x));
			}
			previous = position;
		}

		const Vector3 end = gameObject.transform.position;
		Check(agent->GetStatus(request) == MoveStatus::Arrived && GroundDistance(end, c_farEnd) <= c_near && Near(end.y, 0.0f,
			settings.cellHeight), std::format("the agent crosses the course: at {}", Shown(end)));
		Check(worstExcess <= c_heightSlack, std::format("in a frame its height changes by at most maxClimb for each cell size along the "
			"ground: {} m more", worstExcess));
		Check(worstClimb <= settings.maxClimb, std::format("and never by more than maxClimb: {} m", worstClimb));
		Check(heldFrames > 0, "the limit held its height back where the height of the nav mesh jumps");
		Check(Near(highest, c_platformHeight, settings.cellHeight + c_near), std::format("it goes over the platform: {} m high", highest));
		Check(rampError && *rampError <= 2.0f * settings.cellHeight, std::format("it follows the ramp: {} m off in its middle",
			rampError.value_or(-1.0f)));
	}

	void TestRequests()
	{
		AIWorld world;
		AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
		NavAgent* const agent = AddAgent(world.level, { -0.7f, 0.0f, 0.0f });
		GameObject& gameObject = agent->GetGameObject();
		const Vector3 destination = { 0.5f, 0.0f, 0.0f };
		CheckThrows<std::logic_error>([&] { agent->SetDestination(destination, c_walk); }, "\"Agent\" was asked to move while it has not "
			"started", "a request before Start");
		world.Run(1);

		CheckThrows<std::invalid_argument>([&] { agent->SetDestination(destination, 0.0f); }, "cannot move at 0 m/s", "a speed of 0");
		CheckThrows<std::invalid_argument>([&] { agent->SetDestination(destination, std::numeric_limits<float>::quiet_NaN()); },
			"cannot move at nan m/s", "a speed that is not a number");
		CheckThrows<std::invalid_argument>([&] { agent->SetDestination({ std::numeric_limits<float>::infinity(), 0.0f, 0.0f }, c_walk); },
			"is not finite", "a destination that is not finite");
		agent->destinationSearch = { -1.0f, 0.5f, 0.5f };
		CheckThrows<std::invalid_argument>([&] { agent->SetDestination(destination, c_walk); }, "half extents (-1, 0.5, 0.5)",
			"a negative destinationSearch");
		agent->destinationSearch = { 0.5f, 0.5f, 0.5f };
		CheckThrows<std::invalid_argument>([&] { agent->GetStatus(1); }, "returned no request 1", "a request that the throws did not make");

		const uint64_t first = agent->SetDestination({ 0.5f, 0.0f, 0.2f }, c_walk);
		const uint64_t second = agent->SetDestination({ 0.5f, 0.0f, -0.2f }, c_walk);
		Check(second > first && agent->GetStatus(first) == MoveStatus::Canceled && agent->GetStatus(second) == MoveStatus::Moving,
			"a request replaces the one before");
		CheckThrows<std::invalid_argument>([&] { agent->GetStatus(0); }, "returned no request 0", "the id 0");
		CheckThrows<std::invalid_argument>([&] { agent->GetStatus(second + 1); }, std::format("returned no request {}", second + 1),
			"an id after the last");
		world.Run(FramesFor(0.25f));
		const float cruising = agent->GetSpeed();
		agent->Stop(first);
		world.Run(1);
		Check(agent->GetStatus(second) == MoveStatus::Moving && agent->GetSpeed() == cruising, "stopping a request that was replaced leaves "
			"the one that replaced it");

		const float speed = agent->GetSpeed();
		const Vector3 stoppedFrom = gameObject.transform.position;
		agent->Stop(second);
		Check(agent->GetStatus(second) == MoveStatus::Canceled, "Stop cancels the request that the agent follows");
		int frames = 0;
		for (; agent->GetSpeed() > 0.0f && frames < FramesFor(1.0f); frames++)
		{
			world.world.Update(c_step);
		}
		const float braking = speed * speed / (2.0f * agent->acceleration);
		const float slid = GroundDistance(stoppedFrom, gameObject.transform.position);
		Check(frames <= static_cast<int>(std::ceil(speed / (agent->acceleration * c_step))) + 1 && Near(slid, braking, speed * c_step),
			std::format("then it slows down to a stop: {} m in {} frames", slid, frames));
		agent->Stop(second);
		Check(agent->GetStatus(second) == MoveStatus::Canceled, "stopping it again changes nothing");

		const uint64_t third = agent->SetDestination(destination, c_walk);
		RunUntilDone(world, *agent, third, c_maxSeconds);
		agent->Stop(third);
		Check(agent->GetStatus(third) == MoveStatus::Arrived, "stopping a request that arrived changes nothing");
		const uint64_t here = agent->SetDestination(gameObject.transform.position, c_walk);
		Check(agent->GetStatus(here) == MoveStatus::Arrived && agent->GetSpeed() == 0.0f, "a request to where the agent stands arrives at "
			"once");
	}

	// Walks the agent to `from` and on to `to`, checks that it stood while it faced away from `to` by more than its turnInPlaceAngle,
	// and returns the z of where it faced halfway through the turn.
	float TurnBack(AIWorld& world, NavAgent& agent, const Vector3& from, const Vector3& to, const std::string& name)
	{
		GameObject& gameObject = agent.GetGameObject();
		const uint64_t there = agent.SetDestination(from, c_walk);
		RunUntilDone(world, agent, there, c_maxSeconds);
		const Vector3 stood = gameObject.transform.position;
		const Vector3 direction = to - stood;
		Check(agent.GetStatus(there) == MoveStatus::Arrived && Angle(Forward(gameObject), direction) > c_pi - 0.02f, name + ": it arrives with "
			"its back to where it goes next");

		const uint64_t back = agent.SetDestination(to, c_walk);
		float halfwayZ = 0.0f;
		float worstTurn = 0.0f;
		float turned = 0.0f;
		bool stands = true;
		for (int frame = 0; frame < FramesFor(c_maxSeconds) && agent.GetStatus(back) == MoveStatus::Moving; frame++)
		{
			const Vector3 before = Forward(gameObject);
			const float angle = Angle(before, direction);
			world.world.Update(c_step);
			const Vector3 after = Forward(gameObject);
			worstTurn = std::max(worstTurn, Angle(before, after));
			turned += Angle(before, after);
			if (angle > agent.turnInPlaceAngle + c_near)
			{
				stands = stands && Near(gameObject.transform.position, stood, 0.0f) && agent.GetSpeed() == 0.0f;
			}
			if (std::abs(after.z) > std::abs(halfwayZ))
			{
				halfwayZ = after.z;
			}
		}
		Check(agent.GetStatus(back) == MoveStatus::Arrived && GroundDistance(gameObject.transform.position, to) <= c_near,
			name + ": then it walks there");
		Check(stands, name + ": it does not move before it faces where it goes");
		Check(worstTurn <= agent.angularSpeed * c_step + c_near, std::format("{}: it turns by at most the angular speed: {} rad in a frame", name,
			worstTurn));
		Check(Near(turned, c_pi, 0.05f), std::format("{}: it turns half a turn and not to and fro: {} rad", name, turned));
		return halfwayZ;
	}

	void TestTurningInPlace()
	{
		const Vector3 left = { -0.6f, 0.0f, 0.0f };
		const Vector3 right = { 0.6f, 0.0f, 0.0f };
		AIWorld world;
		AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
		NavAgent* const agent = AddAgent(world.level, right);
		GameObject& gameObject = agent->GetGameObject();
		agent->angularSpeed = 2.0f;
		agent->turnInPlaceAngle = c_pi / 18.0f;
		world.Run(1);

		// Straight back is always toward the smaller yaw, at either end.
		const float fromLeft = TurnBack(world, *agent, left, right, "from the left");
		Check(fromLeft < -0.99f, std::format("from -x to +x it turns over -z: {}", fromLeft));
		const float fromRight = TurnBack(world, *agent, right, left, "from the right");
		Check(fromRight > 0.99f, std::format("from +x to -x it turns over +z: {}", fromRight));
		// A degree off straight back, the shorter way is over +z.
		const float offset = 1.2f * std::tan(c_pi / 180.0f);
		RunUntilDone(world, *agent, agent->SetDestination({ right.x, 0.0f, -offset }, c_walk), c_maxSeconds);
		const float shorter = TurnBack(world, *agent, left, right, "a degree off");
		Check(shorter > 0.99f, std::format("a degree off it turns the shorter way: {}", shorter));

		// Asked to go aside while it walks, it slows down to a stop before it goes on.
		static_cast<void>(agent->SetDestination(left, c_walk));
		RunUntilDone(world, *agent, agent->SetDestination({ 0.0f, 0.0f, 0.0f }, c_walk), 2.5f);
		Check(agent->GetSpeed() == c_walk, std::format("it walks at full speed: {} m/s", agent->GetSpeed()));
		const Vector3 asked = gameObject.transform.position;
		const uint64_t aside = agent->SetDestination({ asked.x, 0.0f, 0.3f }, c_walk);
		float worstSpeedChange = 0.0f;
		float previousSpeed = agent->GetSpeed();
		while (agent->GetSpeed() > 0.0f && worstSpeedChange <= c_walk)
		{
			world.world.Update(c_step);
			worstSpeedChange = std::max(worstSpeedChange, std::abs(agent->GetSpeed() - previousSpeed));
			previousSpeed = agent->GetSpeed();
		}
		const float braking = c_walk * c_walk / (2.0f * agent->acceleration);
		const float slid = GroundDistance(asked, gameObject.transform.position);
		Check(worstSpeedChange <= agent->acceleration * c_step + c_near && slid <= braking + c_near, std::format("it slows down to a stop with "
			"its acceleration: {} m", slid));
		Check(agent->GetStatus(aside) == MoveStatus::Moving, "it still follows the request while it stands and turns");
		RunUntilDone(world, *agent, aside, c_maxSeconds);
		Check(agent->GetStatus(aside) == MoveStatus::Arrived, "then it goes on and arrives");

		// Canceled while it turns, it stops turning.
		const uint64_t canceled = agent->SetDestination({ asked.x, 0.0f, -0.3f }, c_walk);
		world.Run(FramesFor(0.5f));
		agent->Stop(canceled);
		world.Run(1);
		const Vector3 facing = Forward(gameObject);
		world.Run(FramesFor(0.5f));
		Check(Near(Forward(gameObject), facing, 0.0f) && facing.z > -0.9f, "Stop ends the turn too");

		// By default it walks as it turns.
		NavAgent* const plain = AddAgent(world.level, { 0.0f, 0.0f, -0.3f }, "Plain");
		world.Run(1);
		static_cast<void>(plain->SetDestination({ 0.0f, 0.0f, -0.4f }, c_walk));
		world.Run(1);
		Check(plain->GetSpeed() > 0.0f && plain->GetGameObject().transform.position.z < -0.3f, "by default it walks in the first frame, even "
			"straight back");
	}

	void TestPushingBox()
	{
		AIWorld world;
		AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
		NavAgent* const agent = AddAgent(world.level, { -0.6f, 0.0f, 0.0f });
		GameObject& gameObject = agent->GetGameObject();
		gameObject.AddComponent<Rigidbody>()->kinematic = true;
		gameObject.AddComponent<BoxCollider>()->size = { 0.2f, 0.3f, 0.2f };
		// Dynamic, so the nav mesh leaves it out and the agent walks into it.
		GameObject* const box = AddBox(world.level, "Box", { 0.0f, 0.05f, 0.0f }, { 0.1f, 0.1f, 0.1f });
		box->AddComponent<Rigidbody>();
		world.Run(FramesFor(0.5f));
		const Vector3 boxStart = box->transform.position;

		const Vector3 destination = { 0.6f, 0.0f, 0.0f };
		const uint64_t request = agent->SetDestination(destination, c_walk);
		RunUntilDone(world, *agent, request, c_maxSeconds);
		Check(agent->GetStatus(request) == MoveStatus::Arrived && GroundDistance(gameObject.transform.position, destination) <= c_near,
			"nothing pushes a kinematic agent off its path");
		Check(box->transform.position.x - boxStart.x > 0.5f, std::format("the agent pushed the box ahead of it: from {} to {}",
			Shown(boxStart), Shown(box->transform.position)));
	}

	void TestAgentRules()
	{
		World plain;
		Navigation::Settings wrong = c_navMeshSettings;
		wrong.cellSize = 0.0f;
		CheckThrows<std::invalid_argument>([&] { AI::CreateAIModule(plain, SourceAssets(), wrong, AI::GameObjectLeafTypes()); },
			"The nav mesh setting", "settings that the nav mesh rejects");

		{
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			GameObject* const parent = world.level.CreateGameObject("Parent");
			AddAgent(world.level, { 0.0f, 0.0f, 0.0f }, "Child agent")->GetGameObject().transform.SetParent(&parent->transform);
			CheckThrows<std::logic_error>([&] { world.Run(1); }, "\"Child agent\" has a NavAgent but has a parent", "an agent with a parent");
		}
		{
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			GameObject& gameObject = AddAgent(world.level, { 0.0f, 0.05f, 0.0f }, "Falling agent")->GetGameObject();
			gameObject.AddComponent<Rigidbody>();
			gameObject.AddComponent<BoxCollider>()->size = { 0.1f, 0.1f, 0.1f };
			CheckThrows<std::logic_error>([&] { world.Run(1); }, "\"Falling agent\" has a NavAgent and a Rigidbody that is not kinematic",
				"an agent with a dynamic Rigidbody");
		}
		{
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			AddAgent(world.level, { 0.0f, 0.0f, 0.0f })->acceleration = 0.0f;
			CheckThrows<std::invalid_argument>([&] { world.Run(1); }, "the acceleration 0, which is not finite and more than 0",
				"an acceleration of 0");
		}
		{
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			AddAgent(world.level, { 0.0f, 0.0f, 0.0f })->angularSpeed = std::numeric_limits<float>::infinity();
			CheckThrows<std::invalid_argument>([&] { world.Run(1); }, "the angular speed inf", "an angular speed that is not finite");
		}
		{
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			AddAgent(world.level, { 0.0f, 0.0f, 0.0f })->turnInPlaceAngle = 0.0f;
			CheckThrows<std::invalid_argument>([&] { world.Run(1); }, "the turn in place angle 0", "a turn in place angle of 0");
		}
		{
			// Each level has its own nav mesh, built when its first agent starts.
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			NavAgent* const here = AddAgent(world.level, { -0.7f, 0.0f, 0.0f });
			Level& other = world.world.AddLevel();
			AddFloor(other, 3.0f, 5.0f, -0.5f, 0.5f);
			NavAgent* const there = AddAgent(other, { 3.3f, 0.0f, 0.0f });
			world.Run(1);
			AddBlock(world.level, "Late wall", -0.05f, 0.05f, -0.5f, 0.5f, 0.3f);
			world.Run(1);
			Check(here->GetStatus(here->SetDestination({ 0.7f, 0.0f, 0.0f }, c_walk)) == MoveStatus::Moving, "a collider added after the "
				"first agent of the level started does not change its nav mesh");
			Check(there->GetStatus(there->SetDestination({ 0.5f, 0.0f, 0.0f }, c_walk)) == MoveStatus::NoPath, "the floor of another level "
				"is not on the nav mesh of the level");
			Check(there->GetStatus(there->SetDestination({ 4.5f, 0.0f, 0.0f }, c_walk)) == MoveStatus::Moving, "the floor of its level is");
		}
	}

	void TestSight()
	{
		constexpr float range = 1.5f;
		AIWorld world;
		GameObject* const watcher = world.level.CreateGameObject("Watcher");
		AI::Sight* const sight = watcher->AddComponent<AI::Sight>();
		sight->range = range;
		sight->fieldOfView = 2.0f * c_pi / 3.0f;
		sight->eyeHeight = 0.2f;
		// Its own collider, below its eyes, on its layer.
		BoxCollider* const own = watcher->AddComponent<BoxCollider>();
		own->size = { 0.3f, 0.2f, 0.3f };
		own->layer = c_agentLayer;
		// On layer 2, between the eyes and a target ahead to the left.
		AddBox(world.level, "Wall", { -0.3f, 0.2f, 0.5f }, { 0.2f, 0.6f, 0.05f })->GetComponent<BoxCollider>()->layer = 2;
		GameObject* const post = AddBox(world.level, "Post", { 0.6f, 0.2f, 1.0f }, { 0.1f, 0.4f, 0.1f });
		GameObject* const target = world.level.CreateGameObject("Target");
		world.Run(1);

		Check(!sight->CanSeeTarget(), "nothing to see without a target");
		sight->target = target;
		const auto seesAt = [&](const Vector3& position)
		{
			target->transform.position = position;
			return sight->CanSeeTarget();
		};
		const float close = 1.0f;
		const auto at = [&](float degrees, float distance)
		{
			const float radians = degrees * c_pi / 180.0f;
			return Vector3{ distance * std::sin(radians), sight->eyeHeight, distance * std::cos(radians) };
		};
		Check(seesAt(at(0.0f, close)), "a target ahead within range");
		Check(!seesAt(at(0.0f, range + 0.1f)), "not a target beyond the range");
		Check(seesAt(at(50.0f, close)), "a target 50 degrees to the side, within the field of view of 120");
		Check(!seesAt(at(70.0f, close)), "not a target 70 degrees to the side");
		Check(!seesAt(at(180.0f, close)), "not a target behind");
		Check(seesAt({ 0.0f, sight->eyeHeight, 0.0f }), "a target at the eyes");
		Check(!seesAt({ -0.6f, sight->eyeHeight, 1.0f }), "not a target behind a wall");
		sight->layerMask = Physics::c_allLayers & ~(1u << 2);
		Check(seesAt({ -0.6f, sight->eyeHeight, 1.0f }), "a target behind a wall on a layer out of the mask");
		sight->layerMask = Physics::c_allLayers;
		sight->target = post;
		Check(sight->CanSeeTarget(), "a target whose own collider the ray hits");
		sight->target = target;

		// Down past its own collider, within a field of view of 180 degrees.
		sight->fieldOfView = c_pi;
		const Vector3 below = { 0.0f, -0.5f, 0.3f };
		Check(!seesAt(below), "its own collider hides what is behind it when its layer is in the mask");
		sight->layerMask = c_withoutAgentLayer;
		Check(seesAt(below), "not when its layer is out of the mask");
		sight->fieldOfView = 2.0f * c_pi;
		Check(seesAt(at(180.0f, close)), "a field of view of 360 degrees sees behind");
		sight->fieldOfView = 2.0f * c_pi / 3.0f;

		watcher->transform.rotation = Math::QuaternionFromAxisAngle(c_up, c_pi / 2.0f);
		Check(seesAt(at(90.0f, close)) && !seesAt(at(0.0f, close)), "the field of view turns with the game object");
		watcher->transform.rotation = c_noRotation;

		const auto checkRejected = [&](std::string_view part, const std::string& expectation)
		{
			CheckThrows<std::invalid_argument>([&] { sight->CanSeeTarget(); }, std::string(part), expectation);
		};
		sight->range = -1.0f;
		checkRejected("a Sight with the range -1", "a negative range");
		sight->range = range;
		sight->fieldOfView = 2.0f * c_pi + 0.1f;
		checkRejected("which is not from 0 to 2 pi", "a field of view of more than 2 pi");
		sight->fieldOfView = -0.1f;
		checkRejected("a Sight with the field of view -0.1", "a negative field of view");
		sight->fieldOfView = c_pi;
		sight->eyeHeight = std::numeric_limits<float>::infinity();
		checkRejected("a Sight with the eye height inf", "an eye height that is not finite");

		World plain;
		Level& level = plain.AddLevel();
		AI::Sight* const blind = level.CreateGameObject("Blind")->AddComponent<AI::Sight>();
		blind->target = level.CreateGameObject("Seen");
		blind->target->transform.position = { 0.0f, 0.0f, 1.0f };
		CheckThrows<std::logic_error>([&] { blind->CanSeeTarget(); }, "The world has no module that is a", "a world without physics");
	}

	constexpr std::string_view c_moveTree = R"({ "format": "CustomEngine.BehaviorTree", "version": 1,
		"keys": [ { "name": "goal", "type": "vector3" } ],
		"root": { "type": "moveTo", "destination": "goal", "speed": 0.3 } })";
	constexpr std::string_view c_patrolTree = R"({ "format": "CustomEngine.BehaviorTree", "version": 1, "keys": [],
		"root": { "type": "patrol", "speed": 0.4 } })";

	// Gives the blackboard key "goal" of the tree of the game object the value.
	void SetGoal(GameObject& gameObject, const Vector3& goal)
	{
		AI::Tree& tree = *gameObject.GetComponent<AI::BehaviorTreeComponent>()->GetTree();
		tree.GetBlackboard().Set(tree.GetBlackboard().GetKey<Vector3>("goal"), goal);
	}

	AI::BehaviorTreeComponent* AddTree(GameObject& gameObject, std::string path)
	{
		AI::BehaviorTreeComponent* const component = gameObject.AddComponent<AI::BehaviorTreeComponent>();
		component->tree = std::move(path);
		return component;
	}

	void TestTreeComponent()
	{
		const TemporaryFolder folder;
		std::filesystem::create_directories(folder.path / "AI");
		WriteText(folder.path / "AI" / "Move.json", c_moveTree);
		WriteText(folder.path / "AI" / "Broken.json", "{");

		AIWorld world(folder.path);
		AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
		NavAgent* const agent = AddAgent(world.level, { -0.7f, 0.0f, -0.2f });
		AI::BehaviorTreeComponent* const component = AddTree(agent->GetGameObject(), "AI/Move.json");
		NavAgent* const other = AddAgent(world.level, { -0.7f, 0.0f, 0.2f }, "Other");
		AI::BehaviorTreeComponent* const otherComponent = AddTree(other->GetGameObject(), "AI/Move.json");
		Check(component->GetTree() == nullptr, "no tree before Start");
		world.Run(1);
		Check(component->GetTree() != nullptr && otherComponent->GetTree() != nullptr, "Start makes the tree");

		AI::AIModule& ai = world.GetAI();
		const std::shared_ptr<const TreeAsset> asset = ai.LoadTree("AI/Move.json");
		std::filesystem::remove(folder.path / "AI" / "Move.json");
		Check(ai.LoadTree("AI/Move.json") == asset, "the AI module reads a tree file once and shares it");
		CheckThrows<std::runtime_error>([&] { ai.LoadTree("AI/Missing.json"); }, "Cannot read the behavior tree file", "a missing file");
		CheckThrows<std::runtime_error>([&] { ai.LoadTree("AI/Broken.json"); }, "Behavior tree file", "a file that is not a tree");
		CheckThrows<std::runtime_error>([&] { ai.LoadTree("../Move.json"); }, "The asset path \"../Move.json\"", "a path out of the folder");

		// The first frame ticked the trees while the goals had no value: moveTo failed without a request.
		SetGoal(agent->GetGameObject(), { 0.6f, 0.0f, -0.2f });
		SetGoal(other->GetGameObject(), { 0.6f, 0.0f, 0.2f });
		world.Run(1);
		constexpr uint64_t leafRequest = 1;
		Check(agent->GetStatus(leafRequest) == MoveStatus::Moving && other->GetStatus(leafRequest) == MoveStatus::Moving, "the leaves asked "
			"the agents to move");

		// Someone else asks the first agent; halting the trees stops only the requests of the leaves.
		const uint64_t outside = agent->SetDestination({ 0.0f, 0.0f, -0.4f }, c_walk);
		component->Destroy();
		otherComponent->Destroy();
		world.Run(1);
		Check(agent->GetStatus(outside) == MoveStatus::Moving, "a halted leaf does not stop a request that is not its own");
		Check(other->GetStatus(leafRequest) == MoveStatus::Canceled, "a halted leaf stops its own request");
		world.Run(FramesFor(0.5f));
		Check(other->GetSpeed() == 0.0f, "and its agent slows down to a stop");

		// OnDestroy of a game object with both halts the tree while the NavAgent still exists.
		NavAgent* const third = AddAgent(world.level, { -0.7f, 0.0f, 0.0f }, "Third");
		AddTree(third->GetGameObject(), "AI/Move.json");
		world.Run(1);
		SetGoal(third->GetGameObject(), { 0.6f, 0.0f, 0.0f });
		world.Run(1);
		Check(third->GetStatus(leafRequest) == MoveStatus::Moving, "the leaf of the third agent asked it to move");
		third->GetGameObject().Destroy();
		world.Run(1);
		Check(std::ranges::none_of(world.level.GetGameObjects(), [](const std::unique_ptr<GameObject>& gameObject)
		{
			return gameObject->name == "Third";
		}), "the game object with the agent and the tree is gone");

		const auto checkStartThrows = [&](const char* name, std::string path, std::string_view part, const std::string& expectation)
		{
			AIWorld broken(folder.path);
			AddTree(*broken.level.CreateGameObject(name), std::move(path));
			CheckThrows<std::runtime_error>([&] { broken.Run(1); }, std::string(part), expectation);
		};
		checkStartThrows("Missing", "AI/Missing.json", "Cannot read the behavior tree file", "Start with a missing file");
		WriteText(folder.path / "AI" / "Move.json", c_moveTree);
		{
			AIWorld bare(folder.path);
			AddTree(*bare.level.CreateGameObject("Bare"), "AI/Move.json");
			CheckThrows<std::logic_error>([&] { bare.Run(1); }, "The behavior tree leaf \"moveTo\" needs a NavAgent on the game object "
				"\"Bare\"", "a moveTo leaf without a NavAgent");
		}
	}

	// The AI module ticks the trees before it moves the agents, skips both on an inactive game object, and a chase without a target
	// stops its request.
	void TestModuleTicks()
	{
		constexpr std::string_view chaseTree = R"({ "format": "CustomEngine.BehaviorTree", "version": 1,
			"keys": [ { "name": "goal", "type": "vector3" } ],
			"root": { "type": "chase", "target": "goal", "speed": 0.3 } })";
		const TemporaryFolder folder;
		std::filesystem::create_directories(folder.path / "AI");
		WriteText(folder.path / "AI" / "Move.json", c_moveTree);
		WriteText(folder.path / "AI" / "Chase.json", chaseTree);

		AIWorld world(folder.path);
		AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
		NavAgent* const agent = AddAgent(world.level, { -0.7f, 0.0f, -0.2f });
		AddTree(agent->GetGameObject(), "AI/Move.json");
		NavAgent* const idle = AddAgent(world.level, { -0.7f, 0.0f, 0.2f }, "Idle");
		AddTree(idle->GetGameObject(), "AI/Move.json");
		world.Run(1);
		SetGoal(agent->GetGameObject(), { 0.6f, 0.0f, -0.2f });
		world.Run(1);
		Check(agent->GetSpeed() > 0.0f, "an agent moves in the frame that its leaf asks it to");

		GameObject& moving = agent->GetGameObject();
		moving.active = false;
		const Vector3 held = moving.transform.position;
		world.Run(FramesFor(0.5f));
		Check(Near(moving.transform.position, held, 0.0f), "an agent of an inactive game object stays where it is");
		moving.active = true;
		world.Run(1);
		Check(GroundDistance(moving.transform.position, held) > 0.0f, "it moves on once the game object is active again");

		idle->GetGameObject().active = false;
		SetGoal(idle->GetGameObject(), { 0.6f, 0.0f, 0.2f });
		world.Run(FramesFor(0.5f));
		idle->GetGameObject().active = true;
		Check(idle->SetDestination(idle->GetGameObject().transform.position, c_walk) == 1, "the tree of an inactive game object asks nothing");

		NavAgent* const chaser = AddAgent(world.level, { -0.7f, 0.0f, 0.0f }, "Chaser");
		AI::BehaviorTreeComponent* const chase = AddTree(chaser->GetGameObject(), "AI/Chase.json");
		world.Run(1);
		SetGoal(chaser->GetGameObject(), { 0.6f, 0.0f, 0.0f });
		world.Run(FramesFor(0.5f));
		Check(chaser->GetSpeed() > 0.0f, "the chase leaf moves its agent");
		AI::Blackboard& blackboard = chase->GetTree()->GetBlackboard();
		blackboard.Clear(blackboard.GetKey<Vector3>("goal"));
		world.Run(FramesFor(0.5f));
		Check(chaser->GetSpeed() == 0.0f && GroundDistance(chaser->GetGameObject().transform.position, { 0.6f, 0.0f, 0.0f }) > c_near,
			"without a target the chase leaf stops its request, and its agent stops before the old target");
	}

	GameObject* AddWaypoint(Level& level, std::string name, const Vector3& position)
	{
		GameObject* const gameObject = level.CreateGameObject(std::move(name));
		gameObject->transform.position = position;
		gameObject->AddComponent<AI::Waypoint>();
		return gameObject;
	}

	void TestEnabled()
	{
		const TemporaryFolder folder;
		std::filesystem::create_directories(folder.path / "AI");
		WriteText(folder.path / "AI" / "Move.json", c_moveTree);
		WriteText(folder.path / "AI" / "Patrol.json", c_patrolTree);
		{
			AIWorld world(folder.path);
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			NavAgent* const agent = AddAgent(world.level, { -0.7f, 0.0f, 0.0f });
			GameObject& gameObject = agent->GetGameObject();
			AI::BehaviorTreeComponent* const tree = AddTree(gameObject, "AI/Move.json");
			tree->enabled = false;
			world.Run(1);
			Check(tree->GetTree() == nullptr, "a tree that was never enabled does not start");
			tree->enabled = true;
			world.Run(1);
			SetGoal(gameObject, { 0.6f, 0.0f, 0.0f });
			tree->enabled = false;
			world.Run(FramesFor(0.5f));
			constexpr uint64_t leafRequest = 1;
			Check(agent->GetSpeed() == 0.0f, "a tree that is not enabled asks nothing");
			tree->enabled = true;
			world.Run(1);
			Check(agent->GetStatus(leafRequest) == MoveStatus::Moving && agent->GetSpeed() > 0.0f, "enabled again it asks its agent to move");

			agent->enabled = false;
			const Vector3 held = gameObject.transform.position;
			world.Run(FramesFor(0.5f));
			Check(Near(gameObject.transform.position, held, 0.0f) && agent->GetStatus(leafRequest) == MoveStatus::Moving,
				"an agent that is not enabled stays where it is and keeps its request");
			agent->enabled = true;
			world.Run(1);
			Check(GroundDistance(gameObject.transform.position, held) > 0.0f, "enabled again it moves on");

			// The tree stops asking, but the agent goes on to where it was asked.
			tree->enabled = false;
			RunUntilDone(world, *agent, leafRequest, c_maxSeconds);
			Check(agent->GetStatus(leafRequest) == MoveStatus::Arrived, "an agent arrives without its tree");

			// Physics would move the game object too only with a Rigidbody that is enabled.
			Rigidbody* const body = gameObject.AddComponent<Rigidbody>();
			body->enabled = false;
			agent->SetDestination({ 0.0f, 0.0f, 0.0f }, c_walk);
			world.Run(2);
			Check(agent->GetSpeed() > 0.0f, "an agent moves beside a Rigidbody that is not enabled");
			body->enabled = true;
			CheckThrows<std::logic_error>([&] { world.Run(1); }, "a Rigidbody that is not kinematic", "one that is enabled");
		}
		{
			AIWorld world(folder.path);
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			const Vector3 start = { -0.7f, 0.0f, 0.0f };
			const Vector3 last = { 0.7f, 0.0f, 0.0f };
			AddWaypoint(world.level, "Not enabled", start)->GetComponent<AI::Waypoint>()->enabled = false;
			AddWaypoint(world.level, "Last", last);
			NavAgent* const agent = AddAgent(world.level, start);
			AddTree(agent->GetGameObject(), "AI/Patrol.json");
			world.Run(FramesFor(c_maxSeconds));
			Check(GroundDistance(agent->GetGameObject().transform.position, last) <= c_near, "a patrol starts at the nearest enabled waypoint");
		}
		{
			AIWorld world;
			AI::Sight* const sight = world.level.CreateGameObject("Watcher")->AddComponent<AI::Sight>();
			sight->target = world.level.CreateGameObject("Target");
			sight->target->transform.position = { 0.0f, 0.0f, 1.0f };
			GameObject* const wall = AddBox(world.level, "Wall", { 0.0f, 0.0f, 0.5f }, { 1.0f, 1.0f, 0.1f });
			world.Run(1);
			Check(!sight->CanSeeTarget(), "the wall hides the target");
			wall->GetComponent<BoxCollider>()->enabled = false;
			Check(sight->CanSeeTarget(), "a wall that is not enabled hides nothing");
			sight->enabled = false;
			Check(!sight->CanSeeTarget(), "a sight that is not enabled sees nothing");
			sight->enabled = true;
			Check(sight->CanSeeTarget(), "and sees again once enabled");
		}
		{
			World world;
			Level& level = world.AddLevel();
			GameObject* const box = AddBox(level, "Box", {}, { 1.0f, 1.0f, 1.0f });
			BoxCollider* const collider = box->GetComponent<BoxCollider>();
			Rigidbody* const body = box->AddComponent<Rigidbody>();
			const auto boxes = [&] { return AI::CollectNavMeshShapes(level).boxes.size(); };
			Check(boxes() == 0, "a box with a Rigidbody is not in the nav mesh");
			body->enabled = false;
			Check(boxes() == 1, "one whose Rigidbody is not enabled is static, so it is");
			collider->enabled = false;
			Check(boxes() == 0, "a collider that is not enabled is not");
		}
	}

	void TestPatrol()
	{
		const TemporaryFolder folder;
		std::filesystem::create_directories(folder.path / "AI");
		WriteText(folder.path / "AI" / "Patrol.json", c_patrolTree);
		const Vector3 start = { -0.7f, 0.0f, 0.0f };
		const Vector3 middle = { 0.0f, 0.0f, 0.3f };
		const Vector3 last = { 0.7f, 0.0f, 0.0f };

		{
			// Starts at the first waypoint, where it stands, and ends at the last.
			AIWorld world(folder.path);
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			// Where the agent stands, before the first waypoint in the level, and the end of a route, but inactive.
			AddWaypoint(world.level, "Inactive waypoint", start)->active = false;
			GameObject* const first = AddWaypoint(world.level, "Waypoint 1", start);
			GameObject* const second = AddWaypoint(world.level, "Waypoint 2", middle);
			GameObject* const third = AddWaypoint(world.level, "Waypoint 3", last);
			first->GetComponent<AI::Waypoint>()->next = second;
			second->GetComponent<AI::Waypoint>()->next = third;
			NavAgent* const agent = AddAgent(world.level, start);
			GameObject& gameObject = agent->GetGameObject();
			AddTree(gameObject, "AI/Patrol.json");
			float nearestToMiddle = std::numeric_limits<float>::infinity();
			for (int frame = 0; frame < FramesFor(c_maxSeconds); frame++)
			{
				world.world.Update(c_step);
				nearestToMiddle = std::min(nearestToMiddle, GroundDistance(gameObject.transform.position, middle));
			}
			Check(nearestToMiddle <= c_near, std::format("the patrol goes on from the waypoint where the agent stands to the next: {} m from "
				"it", nearestToMiddle));
			Check(GroundDistance(gameObject.transform.position, last) <= c_near && agent->GetSpeed() == 0.0f, std::format("and stands at the "
				"end of the route: {}", Shown(gameObject.transform.position)));
		}
		{
			AIWorld world(folder.path);
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			NavAgent* const agent = AddAgent(world.level, start);
			AddTree(agent->GetGameObject(), "AI/Patrol.json");
			world.Run(FramesFor(0.5f));
			Check(Near(agent->GetGameObject().transform.position, start, 0.0f), "without waypoints the patrol fails and the agent stands");
		}
		{
			AIWorld world(folder.path);
			AddFloor(world.level, -1.0f, 1.0f, -0.5f, 0.5f);
			GameObject* const first = AddWaypoint(world.level, "Waypoint", last);
			first->GetComponent<AI::Waypoint>()->next = world.level.CreateGameObject("Not a waypoint");
			NavAgent* const agent = AddAgent(world.level, start);
			AddTree(agent->GetGameObject(), "AI/Patrol.json");
			CheckThrows<std::logic_error>([&] { world.Run(FramesFor(c_maxSeconds)); }, "The behavior tree leaf \"patrol\" needs a Waypoint on "
				"the game object \"Not a waypoint\"", "a route that goes on to a game object without a Waypoint");
		}
	}

	struct Pose
	{
		Vector3 position;
		Quaternion rotation;
	};

	// The fox of the demo, with its tree file, on the course of TestHeightContinuity: it patrols between the ends of the course, sees
	// the camera put in front of it, chases it, loses it when the camera steps behind the wall, goes to where it saw it last, and
	// patrols on. Returns where the fox was after each frame.
	std::vector<Pose> RunFoxScenario()
	{
		const Navigation::Settings& settings = c_navMeshSettings;
		constexpr float patrolSpeed = 0.35f;	// Of the tree.
		constexpr float arrival = 0.005f;
		constexpr Vector3 cameraAway = { 0.0f, 4.0f, 0.0f };
		constexpr Vector3 cameraSeen = { -0.6f, 0.25f, 0.0f };
		// Behind the wall from the way between x = -1 and -0.6.
		constexpr Vector3 cameraHidden = { -0.45f, 0.2f, 0.5f };
		constexpr float alignedCosine = 0.99f;

		AIWorld world;
		AddCourse(world.level);
		GameObject* const camera = world.level.CreateGameObject("Camera");
		camera->transform.position = cameraAway;
		GameObject* const nearEnd = AddWaypoint(world.level, "Near end", c_nearEnd);
		GameObject* const farEnd = AddWaypoint(world.level, "Far end", c_farEnd);
		nearEnd->GetComponent<AI::Waypoint>()->next = farEnd;
		farEnd->GetComponent<AI::Waypoint>()->next = nearEnd;

		GameObject* const fox = world.level.CreateGameObject("Fox");
		fox->transform.position = c_nearEnd;
		fox->transform.rotation = Math::QuaternionFromAxisAngle(c_up, c_pi / 2.0f);
		fox->AddComponent<Rigidbody>()->kinematic = true;
		BoxCollider* const collider = fox->AddComponent<BoxCollider>();
		collider->size = { 0.1f, 0.5f, 0.4f };
		collider->layer = c_agentLayer;
		NavAgent* const agent = fox->AddComponent<NavAgent>();
		agent->acceleration = 1.5f;
		agent->destinationSearch = { 1.0f, 0.3f, 1.0f };
		AI::Sight* const sight = fox->AddComponent<AI::Sight>();
		sight->target = camera;
		sight->range = 1.5f;
		sight->fieldOfView = 2.0f * c_pi / 3.0f;
		sight->eyeHeight = 0.2f;
		sight->layerMask = c_withoutAgentLayer;
		AddTree(*fox, "AI/FoxTree.json");
		world.Run(1);

		AI::Tree& tree = *fox->GetComponent<AI::BehaviorTreeComponent>()->GetTree();
		const AI::Key<Vector3> lastSeen = tree.GetBlackboard().GetKey<Vector3>("lastSeen");
		const auto remembers = [&] { return tree.GetBlackboard().Get(lastSeen).has_value(); };
		std::vector<Pose> poses;
		Vector3 previous = fox->transform.position;
		float worstExcess = -1.0f;
		const auto frame = [&]
		{
			world.world.Update(c_step);
			const Vector3 position = fox->transform.position;
			const float limit = std::min(settings.maxClimb, GroundDistance(previous, position) * settings.maxClimb / settings.cellSize);
			worstExcess = std::max(worstExcess, std::abs(position.y - previous.y) - limit);
			previous = position;
			poses.push_back({ position, fox->transform.rotation });
		};
		const auto distanceTo = [&](const Vector3& point) { return GroundDistance(fox->transform.position, point); };

		// Patrol, the camera far out of range: to the far end over the steps, the platform and the ramp, and back.
		bool reachedFarEnd = false;
		bool back = false;
		bool remembered = false;
		float highest = 0.0f;
		float fastest = 0.0f;
		for (int i = 0; i < FramesFor(2.0f * c_maxSeconds) && !back; i++)
		{
			frame();
			reachedFarEnd = reachedFarEnd || distanceTo(c_farEnd) <= arrival;
			back = reachedFarEnd && distanceTo(c_nearEnd) <= arrival;
			remembered = remembered || remembers();
			highest = std::max(highest, fox->transform.position.y);
			fastest = std::max(fastest, agent->GetSpeed());
		}
		Check(reachedFarEnd && back, std::format("the fox patrols to the far end and back: at {}", Shown(fox->transform.position)));
		Check(Near(highest, c_platformHeight, settings.cellHeight + c_near), std::format("over the platform: {} m high", highest));
		Check(Near(fastest, patrolSpeed, c_near) && !remembered, std::format("walking, at {} m/s, without seeing the camera", fastest));

		// It turns toward the far end again and sees the camera ahead.
		for (int i = 0; i < FramesFor(1.0f) && Forward(*fox).x < alignedCosine; i++)
		{
			frame();
		}
		Check(Forward(*fox).x >= alignedCosine && fox->transform.position.x < cameraSeen.x, std::format("it heads for the far end from {}",
			Shown(fox->transform.position)));
		camera->transform.position = cameraSeen;
		const float yWhenSeen = fox->transform.position.y;
		frame();
		const std::optional<Vector3> seen = tree.GetBlackboard().Get(lastSeen);
		Check(seen && Near(seen->x, cameraSeen.x, c_near) && Near(seen->z, cameraSeen.z, c_near) && Near(seen->y, yWhenSeen, c_near),
			std::format("it sees the camera and keeps where, at its own height: {}", seen ? Shown(*seen) : "nothing"));
		const float distanceSeen = distanceTo(cameraSeen);
		for (int i = 0; i < FramesFor(0.33f); i++)
		{
			frame();
		}
		Check(remembers() && distanceTo(cameraSeen) < distanceSeen - 0.1f, std::format("it chases the camera: {} m from it, from {} m",
			distanceTo(cameraSeen), distanceSeen));
		Check(agent->GetSpeed() > patrolSpeed + 0.1f, std::format("running, at {} m/s", agent->GetSpeed()));

		// The camera steps behind the wall, within range and the field of view.
		camera->transform.position = cameraHidden;
		const Vector3 toCamera = cameraHidden - (fox->transform.position + Vector3{ 0.0f, sight->eyeHeight, 0.0f });
		Check(Math::Length(toCamera) <= sight->range && Angle(toCamera, Forward(*fox)) <= sight->fieldOfView / 2.0f, "the camera behind the "
			"wall is within range and the field of view");
		Check(!sight->CanSeeTarget(), "the wall hides the camera");
		bool sawAgain = false;
		for (int i = 0; i < FramesFor(c_maxSeconds) && remembers(); i++)
		{
			frame();
			const std::optional<Vector3> place = tree.GetBlackboard().Get(lastSeen);
			sawAgain = sawAgain || (place && (place->x != seen.value_or(Vector3{}).x || place->z != seen.value_or(Vector3{}).z));
		}
		Check(!remembers() && !sawAgain, "it loses the camera and forgets where it saw it after going there");
		Check(distanceTo(cameraSeen) <= arrival, std::format("it went to where it saw the camera last: {}", Shown(fox->transform.position)));

		// It patrols on to the far end, where it was going.
		remembered = false;
		bool arrived = false;
		for (int i = 0; i < FramesFor(c_maxSeconds) && !arrived; i++)
		{
			frame();
			arrived = distanceTo(c_farEnd) <= arrival;
			remembered = remembered || remembers();
		}
		Check(arrived && !remembered, std::format("it patrols on to the far end: at {}", Shown(fox->transform.position)));
		Check(worstExcess <= c_heightSlack, std::format("its height never jumps: {} m more than the limit in a frame", worstExcess));
		return poses;
	}

	void TestFoxScenario()
	{
		const std::vector<Pose> first = RunFoxScenario();
		const std::vector<Pose> second = RunFoxScenario();
		const auto same = [](const Pose& a, const Pose& b)
		{
			return a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z &&
				a.rotation.x == b.rotation.x && a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z && a.rotation.w == b.rotation.w;
		};
		Check(first.size() == second.size() && std::equal(first.begin(), first.end(), second.begin(), same), std::format("the same frames "
			"give the same poses to the bit, {} frames", first.size()));
	}

	void TestLevelFile()
	{
		World world;
		Level& level = world.AddLevel();
		GameObject* const camera = level.CreateGameObject("Camera");
		GameObject* const first = AddWaypoint(level, "Waypoint 1", { 1.0f, 0.0f, 0.0f });
		GameObject* const second = AddWaypoint(level, "Waypoint 2", { 2.0f, 0.0f, 0.0f });
		first->GetComponent<AI::Waypoint>()->next = second;
		second->GetComponent<AI::Waypoint>()->next = first;
		GameObject* const fox = level.CreateGameObject("Fox");
		NavAgent* const agent = fox->AddComponent<NavAgent>();
		agent->acceleration = 1.5f;
		agent->angularSpeed = 3.0f;
		agent->turnInPlaceAngle = 0.25f;
		agent->destinationSearch = { 1.0f, 0.3f, 0.75f };
		AI::Sight* const sight = fox->AddComponent<AI::Sight>();
		sight->target = camera;
		sight->range = 1.25f;
		sight->fieldOfView = 2.0f;
		sight->eyeHeight = 0.2f;
		sight->layerMask = c_withoutAgentLayer;
		AddTree(*fox, "AI/FoxTree.json");

		World loadedWorld;
		const Level& loaded = Scene::LevelFile::Load(loadedWorld, Scene::LevelFile::Save(level));
		const auto find = [&](std::string_view name) -> GameObject*
		{
			for (const std::unique_ptr<GameObject>& gameObject : loaded.GetGameObjects())
			{
				if (gameObject->name == name)
				{
					return gameObject.get();
				}
			}
			return nullptr;
		};
		GameObject* const loadedFox = find("Fox");
		GameObject* const loadedFirst = find("Waypoint 1");
		GameObject* const loadedSecond = find("Waypoint 2");
		if (loadedFox == nullptr || loadedFirst == nullptr || loadedSecond == nullptr || find("Camera") == nullptr)
		{
			Check(false, "the loaded level has the game objects");
			return;
		}
		const NavAgent* const loadedAgent = loadedFox->GetComponent<NavAgent>();
		const AI::Sight* const loadedSight = loadedFox->GetComponent<AI::Sight>();
		const AI::BehaviorTreeComponent* const loadedTree = loadedFox->GetComponent<AI::BehaviorTreeComponent>();
		Check(loadedAgent != nullptr && loadedAgent->acceleration == 1.5f && loadedAgent->angularSpeed == 3.0f &&
			loadedAgent->turnInPlaceAngle == 0.25f && Near(loadedAgent->destinationSearch, { 1.0f, 0.3f, 0.75f }, 0.0f), "the properties of a NavAgent load");
		Check(loadedSight != nullptr && loadedSight->target == find("Camera") && loadedSight->range == 1.25f && loadedSight->fieldOfView == 2.0f &&
			loadedSight->eyeHeight == 0.2f && loadedSight->layerMask == c_withoutAgentLayer, "the properties of a Sight load, its target as the "
			"loaded game object");
		Check(loadedTree != nullptr && loadedTree->tree == "AI/FoxTree.json", "the tree path of a BehaviorTreeComponent loads");
		Check(loadedFirst->GetComponent<AI::Waypoint>()->next == loadedSecond && loadedSecond->GetComponent<AI::Waypoint>()->next == loadedFirst,
			"a loop of waypoints loads");
	}

	constexpr Vector3 c_leftEnd = { -0.7f, 0.0f, 0.0f };
	constexpr Vector3 c_rightEnd = { 0.7f, 0.0f, 0.0f };
	constexpr float c_fireRadius = 0.3f;

	AI::NavExclusion* AddFire(Level& level, const Vector3& position, float radius)
	{
		GameObject* const gameObject = level.CreateGameObject("Fire");
		gameObject->transform.position = position;
		AI::NavExclusion* const exclusion = gameObject->AddComponent<AI::NavExclusion>();
		exclusion->radius = radius;
		return exclusion;
	}

	void TestCollectExclusions()
	{
		World world;
		Level& level = world.AddLevel();
		GameObject* const parent = level.CreateGameObject("Parent");
		parent->transform.position = { 1.0f, 0.0f, 0.0f };
		parent->transform.scale = { 2.0f, 2.0f, 2.0f };
		AI::NavExclusion* const child = AddFire(level, { 1.0f, 2.0f, 0.0f }, 0.5f);
		child->GetGameObject().transform.SetParent(&parent->transform);
		AddFire(level, { 5.0f, 0.0f, 0.0f }, 0.25f)->GetGameObject().AddComponent<Rigidbody>();
		AddFire(level, {}, 1.0f)->enabled = false;
		AddFire(level, {}, 1.0f)->GetGameObject().active = false;
		AddFire(level, {}, 1.0f)->GetGameObject().Destroy();

		const std::vector<Navigation::Exclusion> exclusions = AI::CollectNavMeshShapes(level).exclusions;
		Check(exclusions.size() == 2, std::format("the exclusions that tick are collected: {} instead of 2", exclusions.size()));
		if (exclusions.size() == 2)
		{
			Check(exclusions[0].name == "Fire" && Near(exclusions[0].center, { 3.0f, 4.0f, 0.0f }, c_near) && exclusions[0].radius == 0.5f,
				std::format("an exclusion is at the world position of its game object, not scaled: {}", Shown(exclusions[0].center)));
			Check(Near(exclusions[1].center, { 5.0f, 0.0f, 0.0f }, c_near) && exclusions[1].radius == 0.25f, "a Rigidbody does not matter");
		}
	}

	void TestRebuildNavMesh()
	{
		const float straight = GroundDistance(c_leftEnd, c_rightEnd);
		const float detour = 0.05f;	// Less than the way around the fire is longer.
		{
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
			AI::NavExclusion* const fire = AddFire(world.level, {}, c_fireRadius);
			fire->enabled = false;
			NavAgent* const agent = AddAgent(world.level, c_leftEnd);
			const Vector3& position = agent->GetGameObject().transform.position;
			world.Run(1);
			Check(agent->GetRemainingDistance() == 0.0f, "nothing remains without a path");

			fire->enabled = true;
			const uint64_t request = agent->SetDestination(c_rightEnd, c_walk);
			Check(Near(agent->GetRemainingDistance(), straight, c_near), "an exclusion enabled later has no effect before the nav mesh is built again");
			world.Run(FramesFor(0.5f));
			const float speed = agent->GetSpeed();
			world.GetAI().RebuildNavMesh(world.level);
			Check(agent->GetStatus(request) == MoveStatus::Moving && agent->GetSpeed() == speed && speed > 0.0f,
				"a walking agent keeps its request and its speed");
			float remaining = agent->GetRemainingDistance();
			Check(remaining > GroundDistance(position, c_rightEnd) + detour, std::format("its new path goes around the exclusion: {} m", remaining));

			float nearest = std::numeric_limits<float>::infinity();
			bool shrinks = true;
			for (int frame = 0; frame < FramesFor(c_maxSeconds) && agent->GetStatus(request) == MoveStatus::Moving; frame++)
			{
				world.world.Update(c_step);
				nearest = std::min(nearest, GroundDistance(position, {}));
				shrinks = shrinks && agent->GetRemainingDistance() < remaining;
				remaining = agent->GetRemainingDistance();
			}
			Check(agent->GetStatus(request) == MoveStatus::Arrived && GroundDistance(position, c_rightEnd) <= c_near,
				std::format("it arrives where it was asked to go: {}", Shown(position)));
			Check(nearest >= c_fireRadius - c_navMeshSettings.cellSize - c_near, std::format("it stays out of the exclusion, to a cell: {} m from "
				"its middle", nearest));
			Check(shrinks && remaining == 0.0f, std::format("the remaining distance shrinks as it walks, to 0: {} m", remaining));

			fire->enabled = false;
			Check(agent->GetStatus(request) == MoveStatus::Arrived, "disabling an exclusion changes no request");
			const uint64_t around = agent->SetDestination(c_leftEnd, c_walk);
			Check(agent->GetRemainingDistance() > straight + detour, "and has no effect before the nav mesh is built again");
			world.GetAI().RebuildNavMesh(world.level);
			Check(agent->GetStatus(around) == MoveStatus::Moving && Near(agent->GetRemainingDistance(), straight, c_near),
				"after that the agent goes straight through");
		}
		{
			// The destination burns. An agent that stands and one that stops are left alone.
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
			AI::NavExclusion* const fire = AddFire(world.level, c_rightEnd, c_fireRadius);
			fire->enabled = false;
			NavAgent* const agent = AddAgent(world.level, c_leftEnd);
			agent->destinationSearch = { 0.1f, 0.1f, 0.1f };
			NavAgent* const standing = AddAgent(world.level, { -0.7f, 0.0f, 0.4f }, "Standing");
			NavAgent* const stopping = AddAgent(world.level, { -0.7f, 0.0f, -0.4f }, "Stopping");
			world.Run(1);
			const uint64_t stood = standing->SetDestination(standing->GetGameObject().transform.position, c_walk);
			const uint64_t request = agent->SetDestination(c_rightEnd, c_walk);
			const uint64_t stopped = stopping->SetDestination({ 0.7f, 0.0f, -0.4f }, c_walk);
			world.Run(FramesFor(0.5f));
			stopping->Stop(stopped);
			const float stoppingDistance = stopping->GetRemainingDistance();
			fire->enabled = true;
			world.GetAI().RebuildNavMesh(world.level);
			Check(agent->GetStatus(request) == MoveStatus::NoPath && agent->GetSpeed() > 0.0f, "a destination in an exclusion has no path");
			Check(standing->GetStatus(stood) == MoveStatus::Arrived && stopping->GetStatus(stopped) == MoveStatus::Canceled &&
				stopping->GetSpeed() > 0.0f && stopping->GetRemainingDistance() == stoppingDistance, "the other agents stay as they are");
			world.Run(FramesFor(1.0f));
			Check(agent->GetSpeed() == 0.0f && agent->GetRemainingDistance() == 0.0f && agent->GetGameObject().transform.position.x < 0.0f,
				"the agent slows down to a stop on the path it was on");
		}
		{
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
			// Beside the floor, then across it.
			GameObject* const wall = AddBox(world.level, "Wall", { 0.0f, 0.15f, 2.0f }, { 0.1f, 0.3f, 1.5f });
			NavAgent* const agent = AddAgent(world.level, c_leftEnd);
			world.Run(1);
			const uint64_t request = agent->SetDestination(c_rightEnd, c_walk);
			wall->transform.position.z = 0.0f;
			Check(agent->GetStatus(agent->SetDestination(c_rightEnd, c_walk)) == MoveStatus::Moving, "a moved collider has no effect yet");
			world.GetAI().RebuildNavMesh(world.level);
			Check(agent->GetStatus(request + 1) == MoveStatus::NoPath, "the nav mesh built again has the collider where it is now");
			wall->transform.position.z = 2.0f;
			world.GetAI().RebuildNavMesh(world.level);
			Check(agent->GetStatus(request + 1) == MoveStatus::NoPath, "a request that ended does not start again");
			Check(agent->GetStatus(agent->SetDestination(c_rightEnd, c_walk)) == MoveStatus::Moving, "a new one finds the way that is free again");
		}
		{
			// What throws leaves the nav mesh and the agents as they were.
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
			AI::NavExclusion* const fire = AddFire(world.level, {}, c_fireRadius);
			fire->enabled = false;
			NavAgent* const agent = AddAgent(world.level, c_leftEnd);
			NavAgent* const other = AddAgent(world.level, c_rightEnd, "Other");
			world.Run(1);
			const uint64_t request = agent->SetDestination(c_rightEnd, c_walk);
			const uint64_t otherRequest = other->SetDestination(c_leftEnd, c_walk);
			const auto checkUnchanged = [&](const std::string& name)
			{
				Check(agent->GetStatus(request) == MoveStatus::Moving && agent->GetRemainingDistance() == straight &&
					other->GetStatus(otherRequest) == MoveStatus::Moving && other->GetRemainingDistance() == straight, name + ": the agents keep "
					"their paths");
			};
			fire->enabled = true;
			fire->radius = 0.0f;
			CheckThrows<std::invalid_argument>([&] { world.GetAI().RebuildNavMesh(world.level); }, "The exclusion \"Fire\" of the nav mesh has the "
				"radius 0", "building with a radius of 0");
			checkUnchanged("a radius of 0");
			// The path of the second agent throws, after the first has found its own.
			fire->radius = c_fireRadius;
			other->destinationSearch = { -1.0f, 0.5f, 0.5f };
			CheckThrows<std::invalid_argument>([&] { world.GetAI().RebuildNavMesh(world.level); }, "half extents (-1, 0.5, 0.5)",
				"building with an agent whose destinationSearch is negative");
			checkUnchanged("a negative destinationSearch");
			static_cast<void>(agent->SetDestination(c_rightEnd, c_walk));
			Check(Near(agent->GetRemainingDistance(), straight, c_near), "and the nav mesh is the one before");
		}
		{
			// A radius that building rejects shows that nothing is built.
			AIWorld world;
			AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
			AI::NavExclusion* const fire = AddFire(world.level, {}, 0.0f);
			bool built = false;
			try
			{
				world.GetAI().RebuildNavMesh(world.level);
			}
			catch (const std::invalid_argument&)
			{
				built = true;
			}
			Check(!built, "a level without a nav mesh does not get one");
			fire->radius = c_fireRadius;
			NavAgent* const agent = AddAgent(world.level, c_leftEnd);
			world.Run(1);
			static_cast<void>(agent->SetDestination(c_rightEnd, c_walk));
			Check(agent->GetRemainingDistance() > straight + detour, "its first agent builds it, with the exclusions");
		}
	}

	class RebuildLeaf final : public AI::Leaf
	{
	public:
		explicit RebuildLeaf(GameObject& gameObject) : m_gameObject(gameObject) {}

		Status Tick(Blackboard&) override
		{
			const Level& level = m_gameObject.GetLevel();
			level.GetWorld().GetModule<AI::AIModule>().RebuildNavMesh(level);
			return Status::Success;
		}

	private:
		GameObject& m_gameObject;
	};

	// A tree that builds the nav mesh again in each frame, before the leaf that moves its agent.
	void TestRebuildFromLeaf()
	{
		constexpr std::string_view tree = R"({ "format": "CustomEngine.BehaviorTree", "version": 1,
			"keys": [ { "name": "goal", "type": "vector3" } ],
			"root": { "type": "reactiveSequence", "children": [ { "type": "rebuild" }, { "type": "moveTo", "destination": "goal", "speed": 1.0 } ] } })";
		constexpr float radius = 0.2f;
		const TemporaryFolder folder;
		std::filesystem::create_directories(folder.path / "AI");
		WriteText(folder.path / "AI" / "Rebuild.json", tree);
		AI::GameObjectLeafTypes leafTypes;
		AI::RegisterNavigationLeaves(leafTypes);
		leafTypes.Register("rebuild", {}, {}, [](GameObject& gameObject, const Parameters&) { return std::make_unique<RebuildLeaf>(gameObject); });
		World world;
		Level& level = world.AddLevel();
		world.AddModule(AI::CreateAIModule(world, folder.path, c_navMeshSettings, std::move(leafTypes)));
		world.AddModule(Physics::CreateImpulsePhysicsModule(Physics::BroadPhaseKind::AabbTree, folder.path));
		AddFloor(level, -0.7f, 0.7f, -0.5f, 0.5f);
		AI::NavExclusion* const fire = AddFire(level, {}, radius);
		fire->enabled = false;
		NavAgent* const agent = AddAgent(level, { -0.5f, 0.0f, 0.0f });
		GameObject& gameObject = agent->GetGameObject();
		AddTree(gameObject, "AI/Rebuild.json");
		world.Update(c_step);
		const Vector3 goal = { 0.5f, 0.0f, 0.0f };
		SetGoal(gameObject, goal);
		world.Update(c_step);
		constexpr uint64_t leafRequest = 1;
		Check(agent->GetStatus(leafRequest) == MoveStatus::Moving, "the leaf asked the agent to move");
		fire->enabled = true;
		float nearest = std::numeric_limits<float>::infinity();
		for (int frame = 0; frame < FramesFor(c_maxSeconds) && agent->GetStatus(leafRequest) == MoveStatus::Moving; frame++)
		{
			world.Update(c_step);
			nearest = std::min(nearest, GroundDistance(gameObject.transform.position, {}));
		}
		Check(agent->GetStatus(leafRequest) == MoveStatus::Arrived && GroundDistance(gameObject.transform.position, goal) <= c_near,
			std::format("the agent arrives under the request of the leaf: {}", Shown(gameObject.transform.position)));
		Check(nearest >= radius - c_navMeshSettings.cellSize - c_near, std::format("around the exclusion: {} m from its middle", nearest));
	}

	// The state of the AI module and of an agent, written and read as a snapshot of the world does.
	void TestNavMeshState()
	{
		AIWorld world;
		AddFloor(world.level, -1.0f, 1.0f, -0.75f, 0.75f);
		AddFire(world.level, {}, c_fireRadius);
		NavAgent* const agent = AddAgent(world.level, c_leftEnd);
		world.Run(1);
		const uint64_t request = agent->SetDestination(c_rightEnd, c_walk);
		world.Run(FramesFor(0.5f));

		constexpr Scene::Data::Id agentId = 1;
		Scene::Data::ObjectIds ids;
		ids.emplace(dynamic_cast<const void*>(agent), Json::Value(agentId));
		const Scene::StateWriter writer(world.world, ids);
		Scene::LoadedObjects loaded;
		loaded.objects.emplace(agentId, Scene::Data::TargetOf(*agent));
		loaded.components.push_back(agent);
		loaded.levels.push_back(&world.level);
		const Scene::StateReader reader(world.world, loaded, "Test state", "modules");

		// What another module saves after it loaded the state.
		const auto reload = [&](const Json::Object& modules)
		{
			const std::unique_ptr<AI::AIModule> other = AI::CreateAIModule(world.world, SourceAssets(), c_navMeshSettings, AI::GameObjectLeafTypes());
			other->LoadState(modules, reader)();
			Json::Object saved;
			other->SaveState(saved, writer);
			return Json::Write(saved);
		};
		// The module state with the navMeshes entry of the level changed.
		const auto edited = [](Json::Object modules, const auto& edit)
		{
			Json::Object state = *modules.at(0).value.AsObject();
			for (Json::Member& member : state)
			{
				if (member.name == "navMeshes")
				{
					Json::Array navMeshes = *member.value.AsArray();
					Json::Object navMesh = *navMeshes.at(0).AsObject();
					edit(navMesh);
					navMeshes[0] = Json::Value(std::move(navMesh));
					member.value = Json::Value(std::move(navMeshes));
				}
			}
			modules[0].value = Json::Value(std::move(state));
			return modules;
		};
		const auto isExclusions = [](const Json::Member& member) { return member.name == "exclusions"; };

		Json::Object modules;
		world.GetAI().SaveState(modules, writer);
		const std::string text = Json::Write(modules);
		Check(reload(modules) == text, "a nav mesh with an exclusion loads and saves the same");
		const Json::Object without = edited(modules, [&](Json::Object& navMesh)
		{
			Check(std::erase_if(navMesh, isExclusions) == 1, "the saved nav mesh has its exclusions");
		});
		const Json::Object none = edited(modules, [&](Json::Object& navMesh)
		{
			std::ranges::find_if(navMesh, isExclusions)->value = Json::Value(Json::Array{});
		});
		Check(reload(without) == Json::Write(none) && Json::Write(none) != text, "a saved nav mesh without the member has no exclusions");

		// Without its destination in the state, the agent goes on to where its path ends.
		Json::Object agentState;
		agent->SaveState(agentState, writer);
		Check(std::erase_if(agentState, [](const Json::Member& member) { return member.name == "destination"; }) == 1, "an agent saves its destination");
		agent->LoadState(agentState, reader);
		world.GetAI().RebuildNavMesh(world.level);
		RunUntilDone(world, *agent, request, c_maxSeconds);
		Check(agent->GetStatus(request) == MoveStatus::Arrived && GroundDistance(agent->GetGameObject().transform.position, c_rightEnd) <= c_near,
			"an agent loaded without its destination finds its path again");
	}

	void TestExclusionLevelFile()
	{
		World world;
		Level& level = world.AddLevel();
		AddFire(level, { 1.0f, 2.0f, 3.0f }, 6.0f)->enabled = false;
		World loadedWorld;
		const Level& loaded = Scene::LevelFile::Load(loadedWorld, Scene::LevelFile::Save(level));
		const AI::NavExclusion* const exclusion = loaded.GetGameObjects().empty() ? nullptr :
			loaded.GetGameObjects()[0]->GetComponent<AI::NavExclusion>();
		Check(exclusion != nullptr && exclusion->radius == 6.0f && !exclusion->enabled, "a NavExclusion loads");
	}
}

int main()
{
	try
	{
		TestSequence();
		TestReactiveSequence();
		TestReactiveSelector();
		TestForceSuccess();
		TestValueNodes();
		TestHalts();
		TestOrderOfTakeOver();
		TestBlackboard();
		TestParameters();
		TestJsonErrors();
		TestLimits();
		TestRegistration();
		TestDeterminism();
		TestPatrolChaseSearch();
		TestNavMeshShapes();
		TestNavMeshFromMeshColliders();
		TestPathFollowing();
		TestNavMeshShapesAtObjects();
		TestPathAroundObject();
		TestNoPath();
		TestHeightContinuity();
		TestRequests();
		TestTurningInPlace();
		TestPushingBox();
		TestAgentRules();
		TestSight();
		TestTreeComponent();
		TestModuleTicks();
		TestEnabled();
		TestPatrol();
		TestFoxScenario();
		TestLevelFile();
		TestCollectExclusions();
		TestRebuildNavMesh();
		TestRebuildFromLeaf();
		TestNavMeshState();
		TestExclusionLevelFile();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}
	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
