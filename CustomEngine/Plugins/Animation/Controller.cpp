#include "Controller.h"

#include "Clip.h"
#include "Tracks.h"

#include "..\..\Common\Fingerprint.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

// The data is a JSON object (Json.h):
//   "format": "CustomEngine.AnimatorController", "version": 1
//   "parameters": an array of objects with "name", "type" ("bool", "int", "float" or "trigger") and "value", the initial value: a
//     bool for bool and trigger, an integer from -2^31 to 2^31 - 1 for int, a number for float
//   "layers": an array of at least one object, the bottom layer first, with
//     "name", "blending" ("override" or "additive"), "weight" (from 0 to 1), "mask" (an array of paths, see Tracks.h), "defaultState"
//     (the name of a state of the layer), "states" and "anyStateTransitions" (an array of transitions)
//   state: an object with "name", "speed" (a number, 1 if missing), either "clip" (an asset path, see Scene\AssetPath.h) or
//     "blendTree", and "transitions" (an array of transitions)
//   blendTree: an object with "type" ("1d" or "2d"), "parameter" (the name of a float parameter) for 1d or "parameters" (the names of
//     two) for 2d, and "children", an array of 1 to c_maxBlendChildren objects with "clip" and "threshold" (a number, more than the
//     one before) for 1d or "position" (an array of two numbers, x first, each pair once) for 2d
//   transition: an object with "to" (the name of a state of the layer), "duration" (seconds from 0), "exitTime" (a normalized time
//     from 0, none if missing), "canTransitionToSelf" (a bool, false if missing; read only from Any State) and "conditions", which
//     has to have an element if there is no exit time. The normalized time is the time that the state has played over its length:
//     it goes on past 1, by the passes of a state that loops and after the end of one that does not, and below 0 backwards
//   condition: an object with "parameter" (a name), "mode" and for some modes "threshold": "true" or "false" for a bool, "set" for a
//     trigger, "greater" or "less" with a threshold for an int or a float, "equals" or "notEquals" with a threshold for an int
// Members of other names are ignored. Save writes the members in this order, "speed" and "canTransitionToSelf" always.

namespace Animation
{
	namespace
	{
		constexpr std::string_view c_format = "CustomEngine.AnimatorController";
		constexpr uint32_t c_version = 1;

		// Names data that does not come from a file in errors.
		constexpr std::string_view c_dataSource = "Controller data";

		constexpr float c_defaultStateSpeed = 1.0f;
		constexpr size_t c_dimensions2D = 2;

		// The names in the data, in the order of the enumerations.
		constexpr std::array<std::string_view, 4> c_parameterTypeNames = { "bool", "int", "float", "trigger" };
		constexpr std::array<std::string_view, 2> c_blendingNames = { "override", "additive" };
		constexpr std::array<std::string_view, 7> c_conditionModeNames = { "true", "false", "set", "greater", "less", "equals", "notEquals" };
		constexpr std::array<std::string_view, 2> c_blendTreeTypeNames = { "1d", "2d" };

		template <typename TEnum, size_t count>
		std::string_view NameOf(const std::array<std::string_view, count>& names, TEnum value)
		{
			return names[static_cast<size_t>(value)];
		}

		// The member, which is one of the names, as the enumeration in their order.
		template <typename TEnum, size_t count>
		TEnum ReadName(const JsonNode& node, std::string_view member, const std::array<std::string_view, count>& names)
		{
			const std::string& name = node.GetString(member);
			const auto found = std::ranges::find(names, name);
			if (found == names.end())
			{
				std::string choices;
				for (size_t i = 0; i < count; i++)
				{
					choices += std::format("{}\"{}\"", i == 0 ? "" : i + 1 == count ? " or " : ", ", names[i]);
				}
				node.Fail(std::format("\"{}\" is \"{}\" instead of {}", member, name, choices));
			}
			return static_cast<TEnum>(found - names.begin());
		}

		int32_t ReadInt(const JsonNode& node, std::string_view member)
		{
			const std::optional<int32_t> number = node.Get(member).AsNumber<int32_t>();
			if (!number)
			{
				node.Fail(std::format("\"{}\" is not an integer from {} to {}", member, std::numeric_limits<int32_t>::min(),
					std::numeric_limits<int32_t>::max()));
			}
			return *number;
		}

		float ReadFromZero(const JsonNode& node, std::string_view member)
		{
			const float number = node.GetFloat(member);
			if (number < 0.0f)
			{
				node.Fail(std::format("\"{}\" is {}, which is less than 0", member, number));
			}
			return number;
		}

		bool Tests(ConditionMode mode, ParameterType type)
		{
			switch (mode)
			{
			case ConditionMode::True:
			case ConditionMode::False:
				return type == ParameterType::Bool;
			case ConditionMode::Set:
				return type == ParameterType::Trigger;
			case ConditionMode::Greater:
			case ConditionMode::Less:
				return type == ParameterType::Int || type == ParameterType::Float;
			case ConditionMode::Equals:
			case ConditionMode::NotEquals:
				return type == ParameterType::Int;
			}
			return false;
		}

		bool HasThreshold(ConditionMode mode)
		{
			return mode != ConditionMode::True && mode != ConditionMode::False && mode != ConditionMode::Set;
		}

		Json::Value ToJson(const ParameterValue& value)
		{
			return std::visit([](auto typed) { return Json::Value(typed); }, value);
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		// Reads the parts of the data that refer to one another by name.
		class Reader
		{
		public:
			Reader(AnimationModule& clips, std::vector<Parameter>& parameters) : m_clips(clips), m_parameters(parameters) {}

			void ReadParameter(const JsonNode& node)
			{
				const std::string& name = node.GetString("name");
				if (FindParameter(name))
				{
					node.Fail(std::format("the parameter \"{}\" is there before", name));
				}
				const ParameterType type = ReadName<ParameterType>(node, "type", c_parameterTypeNames);
				ParameterValue value;
				switch (type)
				{
				case ParameterType::Bool:
				case ParameterType::Trigger:
					value = node.GetBool("value");
					break;
				case ParameterType::Int:
					value = ReadInt(node, "value");
					break;
				case ParameterType::Float:
					value = node.GetFloat("value");
					break;
				}
				m_parameters.push_back({ name, type, value });
			}

			ControllerLayer ReadLayer(const JsonNode& node)
			{
				ControllerLayer layer;
				layer.name = node.GetString("name");
				layer.blending = ReadName<LayerBlending>(node, "blending", c_blendingNames);
				layer.weight = node.GetFloat("weight");
				if (!(layer.weight >= 0.0f && layer.weight <= 1.0f))
				{
					node.Fail(std::format("\"weight\" is {}, which is not from 0 to 1", layer.weight));
				}
				const Json::Array& mask = node.GetArray("mask");
				for (size_t i = 0; i < mask.size(); i++)
				{
					const std::string* const path = mask[i].AsString();
					if (path == nullptr)
					{
						node.Fail(std::format("mask[{}] is not a string", i));
					}
					if (const std::optional<std::string> error = CheckTarget(*path))
					{
						node.Fail(std::format("mask[{}]: {}", i, *error));
					}
					layer.mask.push_back(*path);
				}

				// The names first, so that transitions can lead to the states after theirs.
				const Json::Array& states = node.GetArray("states");
				m_stateNames.clear();
				for (size_t i = 0; i < states.size(); i++)
				{
					const JsonNode state = node.Element("states", i);
					const std::string& name = state.GetString("name");
					if (!m_stateNames.emplace(name, i).second)
					{
						state.Fail(std::format("the state \"{}\" is in the layer before", name));
					}
				}
				const std::string& defaultState = node.GetString("defaultState");
				layer.defaultState = FindState(node, defaultState, "defaultState");
				for (size_t i = 0; i < states.size(); i++)
				{
					layer.states.push_back(ReadState(node.Element("states", i)));
				}
				layer.anyStateTransitions = ReadTransitions(node, "anyStateTransitions", true);
				return layer;
			}

		private:
			std::optional<size_t> FindParameter(std::string_view name) const
			{
				const auto found = std::ranges::find(m_parameters, name, &Parameter::name);
				return found == m_parameters.end() ? std::nullopt : std::optional<size_t>(found - m_parameters.begin());
			}

			size_t ReadParameterName(const JsonNode& node, std::string_view name) const
			{
				const std::optional<size_t> found = FindParameter(name);
				if (!found)
				{
					node.Fail(std::format("there is no parameter \"{}\"", name));
				}
				return *found;
			}

			size_t ReadFloatParameter(const JsonNode& node, std::string_view name) const
			{
				const size_t index = ReadParameterName(node, name);
				if (m_parameters[index].type != ParameterType::Float)
				{
					node.Fail(std::format("the parameter \"{}\" is a {}, not a float", name, NameOf(c_parameterTypeNames, m_parameters[index].type)));
				}
				return index;
			}

			size_t FindState(const JsonNode& node, const std::string& name, std::string_view member) const
			{
				const auto found = m_stateNames.find(name);
				if (found == m_stateNames.end())
				{
					node.Fail(std::format("\"{}\" is \"{}\", which is not a state of the layer", member, name));
				}
				return found->second;
			}

			State ReadState(const JsonNode& node)
			{
				State state;
				state.name = node.GetString("name");
				state.speed = node.Find("speed") != nullptr ? node.GetFloat("speed") : c_defaultStateSpeed;
				const bool hasClip = node.Find("clip") != nullptr;
				const bool hasBlendTree = node.Find("blendTree") != nullptr;
				if (hasClip == hasBlendTree)
				{
					node.Fail("there has to be one of \"clip\" and \"blendTree\"");
				}
				if (hasClip)
				{
					state.motion = m_clips.LoadClip(node.GetString("clip"));
				}
				else
				{
					state.motion = ReadBlendTree(node.Child("blendTree"));
				}
				state.transitions = ReadTransitions(node, "transitions", false);
				return state;
			}

			BlendTree ReadBlendTree(const JsonNode& node)
			{
				BlendTree tree = { ReadName<BlendTreeType>(node, "type", c_blendTreeTypeNames), {}, {} };
				if (tree.type == BlendTreeType::Simple1D)
				{
					tree.parameters[0] = ReadFloatParameter(node, node.GetString("parameter"));
				}
				else
				{
					const Json::Array& names = node.GetArray("parameters");
					if (names.size() != c_dimensions2D || names[0].AsString() == nullptr || names[1].AsString() == nullptr)
					{
						node.Fail("\"parameters\" is not an array of two names");
					}
					tree.parameters[0] = ReadFloatParameter(node, *names[0].AsString());
					tree.parameters[1] = ReadFloatParameter(node, *names[1].AsString());
				}

				const Json::Array& children = node.GetArray("children");
				if (children.empty())
				{
					node.Fail("there are no children");
				}
				if (children.size() > c_maxBlendChildren)
				{
					node.Fail(std::format("there are {} children, more than {}", children.size(), c_maxBlendChildren));
				}
				for (size_t i = 0; i < children.size(); i++)
				{
					const JsonNode child = node.Element("children", i);
					BlendChild blendChild = { m_clips.LoadClip(child.GetString("clip")), { 0.0f, 0.0f } };
					if (tree.type == BlendTreeType::Simple1D)
					{
						blendChild.position.x = child.GetFloat("threshold");
						if (i > 0 && !(blendChild.position.x > tree.children.back().position.x))
						{
							child.Fail(std::format("the threshold {} is not more than that of children[{}]", blendChild.position.x, i - 1));
						}
					}
					else
					{
						const Json::Array& position = child.GetArray("position");
						const std::optional<float> x = position.size() == c_dimensions2D ? position[0].AsNumber<float>() : std::nullopt;
						const std::optional<float> y = position.size() == c_dimensions2D ? position[1].AsNumber<float>() : std::nullopt;
						if (!x || !y)
						{
							child.Fail("\"position\" is not an array of two numbers that floats hold");
						}
						blendChild.position = { *x, *y };
						for (size_t j = 0; j < tree.children.size(); j++)
						{
							if (tree.children[j].position.x == *x && tree.children[j].position.y == *y)
							{
								child.Fail(std::format("the position [{}, {}] is that of children[{}]", *x, *y, j));
							}
						}
					}
					const bool looping = blendChild.clip.clip->IsLooping();
					if (i > 0 && looping != tree.children[0].clip.clip->IsLooping())
					{
						child.Fail(std::format("the clip \"{}\" {} and that of children[0] {}", blendChild.clip.path, looping ? "loops" : "does not loop",
							looping ? "does not" : "does"));
					}
					tree.children.push_back(blendChild);
				}
				return tree;
			}

			std::vector<Transition> ReadTransitions(const JsonNode& node, std::string_view member, bool fromAnyState)
			{
				std::vector<Transition> transitions;
				const Json::Array& array = node.GetArray(member);
				for (size_t i = 0; i < array.size(); i++)
				{
					const JsonNode transitionNode = node.Element(member, i);
					Transition transition = { FindState(transitionNode, transitionNode.GetString("to"), "to"), ReadFromZero(transitionNode, "duration"),
						std::nullopt, false, {} };
					if (transitionNode.Find("exitTime") != nullptr)
					{
						transition.exitTime = ReadFromZero(transitionNode, "exitTime");
					}
					if (fromAnyState && transitionNode.Find("canTransitionToSelf") != nullptr)
					{
						transition.canTransitionToSelf = transitionNode.GetBool("canTransitionToSelf");
					}
					const Json::Array& conditions = transitionNode.GetArray("conditions");
					for (size_t j = 0; j < conditions.size(); j++)
					{
						transition.conditions.push_back(ReadCondition(transitionNode.Element("conditions", j)));
					}
					if (transition.conditions.empty() && !transition.exitTime)
					{
						transitionNode.Fail("it has neither conditions nor an exit time, so nothing would hold it back");
					}
					transitions.push_back(std::move(transition));
				}
				return transitions;
			}

			Condition ReadCondition(const JsonNode& node) const
			{
				const std::string& name = node.GetString("parameter");
				const size_t parameter = ReadParameterName(node, name);
				const ParameterType type = m_parameters[parameter].type;
				const ConditionMode mode = ReadName<ConditionMode>(node, "mode", c_conditionModeNames);
				if (!Tests(mode, type))
				{
					node.Fail(std::format("the mode \"{}\" does not test the {} parameter \"{}\"", NameOf(c_conditionModeNames, mode),
						NameOf(c_parameterTypeNames, type), name));
				}
				Condition condition = { parameter, mode, false };
				if (HasThreshold(mode))
				{
					if (type == ParameterType::Int)
					{
						condition.threshold = ReadInt(node, "threshold");
					}
					else
					{
						condition.threshold = node.GetFloat("threshold");
					}
				}
				return condition;
			}

			AnimationModule& m_clips;
			std::vector<Parameter>& m_parameters;
			std::map<std::string, size_t, std::less<>> m_stateNames;	// Of the layer being read.
		};

		Json::Object WriteTransition(const Transition& transition, const ControllerLayer& layer, std::span<const Parameter> parameters,
			bool fromAnyState)
		{
			Json::Array conditions;
			for (const Condition& condition : transition.conditions)
			{
				Json::Object object;
				object.push_back({ "parameter", parameters[condition.parameter].name });
				object.push_back({ "mode", std::string(NameOf(c_conditionModeNames, condition.mode)) });
				if (HasThreshold(condition.mode))
				{
					object.push_back({ "threshold", ToJson(condition.threshold) });
				}
				conditions.push_back(std::move(object));
			}

			Json::Object object;
			object.push_back({ "to", layer.states[transition.destination].name });
			object.push_back({ "duration", transition.duration });
			if (transition.exitTime)
			{
				object.push_back({ "exitTime", *transition.exitTime });
			}
			if (fromAnyState)
			{
				object.push_back({ "canTransitionToSelf", transition.canTransitionToSelf });
			}
			object.push_back({ "conditions", std::move(conditions) });
			return object;
		}

		Json::Object WriteBlendTree(const BlendTree& tree, std::span<const Parameter> parameters)
		{
			Json::Object object;
			object.push_back({ "type", std::string(NameOf(c_blendTreeTypeNames, tree.type)) });
			if (tree.type == BlendTreeType::Simple1D)
			{
				object.push_back({ "parameter", parameters[tree.parameters[0]].name });
			}
			else
			{
				object.push_back({ "parameters", Json::Array{ parameters[tree.parameters[0]].name, parameters[tree.parameters[1]].name } });
			}
			Json::Array children;
			for (const BlendChild& child : tree.children)
			{
				Json::Object childObject;
				childObject.push_back({ "clip", std::string(child.clip.path) });
				if (tree.type == BlendTreeType::Simple1D)
				{
					childObject.push_back({ "threshold", child.position.x });
				}
				else
				{
					childObject.push_back({ "position", Json::Array{ child.position.x, child.position.y } });
				}
				children.push_back(std::move(childObject));
			}
			object.push_back({ "children", std::move(children) });
			return object;
		}
	}

	std::vector<std::byte> Controller::Save() const
	{
		Json::Array parameters;
		for (const Parameter& parameter : m_parameters)
		{
			Json::Object object;
			object.push_back({ "name", parameter.name });
			object.push_back({ "type", std::string(NameOf(c_parameterTypeNames, parameter.type)) });
			object.push_back({ "value", ToJson(parameter.initialValue) });
			parameters.push_back(std::move(object));
		}

		Json::Array layers;
		for (const ControllerLayer& layer : m_layers)
		{
			Json::Array mask;
			for (const std::string& path : layer.mask)
			{
				mask.push_back(path);
			}
			Json::Array states;
			for (const State& state : layer.states)
			{
				Json::Object object;
				object.push_back({ "name", state.name });
				object.push_back({ "speed", state.speed });
				if (const LoadedClip* const clip = std::get_if<LoadedClip>(&state.motion))
				{
					object.push_back({ "clip", std::string(clip->path) });
				}
				else
				{
					object.push_back({ "blendTree", WriteBlendTree(std::get<BlendTree>(state.motion), m_parameters) });
				}
				Json::Array transitions;
				for (const Transition& transition : state.transitions)
				{
					transitions.push_back(WriteTransition(transition, layer, m_parameters, false));
				}
				object.push_back({ "transitions", std::move(transitions) });
				states.push_back(std::move(object));
			}
			Json::Array anyStateTransitions;
			for (const Transition& transition : layer.anyStateTransitions)
			{
				anyStateTransitions.push_back(WriteTransition(transition, layer, m_parameters, true));
			}

			Json::Object object;
			object.push_back({ "name", layer.name });
			object.push_back({ "blending", std::string(NameOf(c_blendingNames, layer.blending)) });
			object.push_back({ "weight", layer.weight });
			object.push_back({ "mask", std::move(mask) });
			object.push_back({ "defaultState", layer.states[layer.defaultState].name });
			object.push_back({ "states", std::move(states) });
			object.push_back({ "anyStateTransitions", std::move(anyStateTransitions) });
			layers.push_back(std::move(object));
		}

		Json::Object file;
		file.push_back({ "format", std::string(c_format) });
		file.push_back({ "version", c_version });
		file.push_back({ "parameters", std::move(parameters) });
		file.push_back({ "layers", std::move(layers) });
		const std::string text = Json::Write(file);
		const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}

	Controller Controller::Load(std::span<const std::byte> data, AnimationModule& clips)
	{
		return Load(data, clips, c_dataSource);
	}

	Controller Controller::Load(std::span<const std::byte> data, AnimationModule& clips, std::string_view source)
	{
		const std::string_view json(reinterpret_cast<const char*>(data.data()), data.size());
		const Json::Value root = Json::Parse(json, source);
		const JsonNode file(root, source, "the root");
		if (file.GetString("format") != c_format)
		{
			file.Fail(std::format("the format is not \"{}\"", c_format));
		}
		const std::optional<uint32_t> version = file.Get("version").AsNumber<uint32_t>();
		if (version != c_version)
		{
			file.Fail(version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
		}

		Controller controller;
		controller.m_fingerprint = Common::Fingerprint(json);
		Reader reader(clips, controller.m_parameters);
		const Json::Array& parameters = file.GetArray("parameters");
		for (size_t i = 0; i < parameters.size(); i++)
		{
			reader.ReadParameter(JsonNode(parameters[i], source, std::format("parameters[{}]", i)));
		}
		const Json::Array& layers = file.GetArray("layers");
		if (layers.empty())
		{
			file.Fail("there are no layers");
		}
		for (size_t i = 0; i < layers.size(); i++)
		{
			controller.m_layers.push_back(reader.ReadLayer(JsonNode(layers[i], source, std::format("layers[{}]", i))));
		}
		return controller;
	}

	Controller Controller::LoadFile(const std::filesystem::path& path, AnimationModule& clips)
	{
		return Load(ReadJsonFile(path, "controller"), clips, std::format("Controller file {}", Utf8(path)));
	}

	void BlendWeights1D(std::span<const BlendChild> children, float value, std::span<float> weights)
	{
		assert(!children.empty() && weights.size() == children.size() && "there is not a weight for each child");
		std::ranges::fill(weights, 0.0f);
		const auto above = std::ranges::upper_bound(children, value, {}, [](const BlendChild& child) { return child.position.x; });
		if (above == children.begin())
		{
			weights.front() = 1.0f;
			return;
		}
		if (above == children.end())
		{
			weights.back() = 1.0f;
			return;
		}
		// In double, so that the differences of any floats are finite and those of thresholds that differ are more than 0.
		const size_t index = static_cast<size_t>(above - children.begin());
		const double low = children[index - 1].position.x;
		const double fraction = (value - low) / (above->position.x - low);
		weights[index - 1] = static_cast<float>(1.0 - fraction);
		weights[index] = static_cast<float>(fraction);
	}

	void BlendWeights2D(std::span<const BlendChild> children, Math::Vector2 point, std::span<float> weights)
	{
		assert(!children.empty() && weights.size() == children.size() && "there is not a weight for each child");
		if (children.size() == 1)
		{
			weights[0] = 1.0f;
			return;
		}
		// In double, as in BlendWeights1D, which holds the weights before they are divided by their sum. The nearest child gets at
		// least 1/2, so the sum is more than 0.
		const auto weightOf = [&](size_t i)
		{
			const double x = static_cast<double>(point.x) - children[i].position.x;
			const double y = static_cast<double>(point.y) - children[i].position.y;
			double weight = std::numeric_limits<double>::max();
			for (size_t j = 0; j < children.size(); j++)
			{
				if (j != i)
				{
					const double edgeX = static_cast<double>(children[j].position.x) - children[i].position.x;
					const double edgeY = static_cast<double>(children[j].position.y) - children[i].position.y;
					weight = std::min(weight, 1.0 - (x * edgeX + y * edgeY) / (edgeX * edgeX + edgeY * edgeY));
				}
			}
			return std::max(weight, 0.0);
		};
		double sum = 0.0;
		for (size_t i = 0; i < children.size(); i++)
		{
			sum += weightOf(i);
		}
		for (size_t i = 0; i < children.size(); i++)
		{
			weights[i] = static_cast<float>(weightOf(i) / sum);
		}
	}

	bool MaskCovers(std::span<const std::string> mask, std::optional<std::string_view> target)
	{
		if (mask.empty())
		{
			return true;
		}
		if (!target)
		{
			return false;
		}
		return std::ranges::any_of(mask, [&](const std::string& path)
		{
			return path.empty() || *target == path || (target->starts_with(path) && (*target)[path.size()] == '/');
		});
	}
}
