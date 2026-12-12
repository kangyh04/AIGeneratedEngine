#include "BehaviorTree.h"

#include "..\..\Common\Fingerprint.h"
#include "..\..\Json\Json.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <array>
#include <format>
#include <limits>

// The text is a JSON object (Json.h) with these members and no others:
//   "format": "CustomEngine.BehaviorTree", "version": 1
//   "keys": an array of up to c_maxKeys objects with "name" (each name once), "type" ("bool", "int", "float" or "vector3") and, for
//     a key that starts with a value, "value": a bool for bool, an integer from -2^31 to 2^31 - 1 for int, a number that a float
//     holds for float, an array of three such numbers, x first, for vector3
//   "root": a node, which is an object with "type" and, by the type, these members and no others:
//     "sequence", "reactiveSequence" or "reactiveSelector": "children", an array of 1 to c_maxChildren nodes
//     "forceSuccess": "child", a node
//     "hasValue" or "clearValue": "key", the name of a key
//     the name of a leaf type (LeafCatalog): a member for each of its parameters, by its name, with a value of its type or, for a
//       key parameter, the name of a key of its type
// Names have 1 to c_maxNameBytes bytes. A tree has at most c_maxNodes nodes in at most c_maxDepth levels. For example:
//   { "format": "CustomEngine.BehaviorTree", "version": 1,
//     "keys": [{ "name": "lastSeen", "type": "vector3" }],
//     "root": { "type": "reactiveSelector", "children": [
//       { "type": "reactiveSequence", "children": [
//         { "type": "canSee", "range": 12, "seen": "lastSeen" },
//         { "type": "chase" }] },
//       { "type": "sequence", "children": [
//         { "type": "hasValue", "key": "lastSeen" },
//         { "type": "forceSuccess", "child": { "type": "moveTo", "destination": "lastSeen" } },
//         { "type": "clearValue", "key": "lastSeen" }] },
//       { "type": "patrol" }] } }

namespace AI
{
	namespace
	{
		constexpr std::string_view c_format = "CustomEngine.BehaviorTree";
		constexpr uint32_t c_version = 1;
		constexpr size_t c_vectorComponents = 3;
		constexpr size_t c_rootLevel = 1;

		// Names the root object of the text in errors.
		constexpr std::string_view c_rootPath = "the root";

		// In the order of ValueType.
		constexpr std::array<std::string_view, 4> c_valueTypeNames = { "bool", "int", "float", "vector3" };

		// In the order of TreeAsset::NodeKind, which has Leaf after them.
		constexpr std::array<std::string_view, 6> c_builtInNames =
			{ "sequence", "reactiveSequence", "reactiveSelector", "forceSuccess", "hasValue", "clearValue" };

		std::string_view NameOf(ValueType type)
		{
			return c_valueTypeNames[static_cast<size_t>(type)];
		}

		std::string Describe(ValueType type)
		{
			switch (type)
			{
			case ValueType::Bool:
				return "a bool";
			case ValueType::Int:
				return std::format("an integer from {} to {}", std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max());
			case ValueType::Float:
				return "a number that a float holds";
			case ValueType::Vector3:
				return "an array of three numbers that a float holds";
			}
			return std::string(NameOf(type));
		}

		// Nothing if the JSON value is not of the type.
		std::optional<Value> ReadValue(const Json::Value& json, ValueType type)
		{
			switch (type)
			{
			case ValueType::Bool:
				if (const bool* const boolean = json.AsBool())
				{
					return Value(*boolean);
				}
				break;
			case ValueType::Int:
				if (const std::optional<int32_t> number = json.AsNumber<int32_t>())
				{
					return Value(*number);
				}
				break;
			case ValueType::Float:
				if (const std::optional<float> number = json.AsNumber<float>())
				{
					return Value(*number);
				}
				break;
			case ValueType::Vector3:
				if (const Json::Array* const array = json.AsArray(); array != nullptr && array->size() == c_vectorComponents)
				{
					std::array<float, c_vectorComponents> components{};
					for (size_t i = 0; i < c_vectorComponents; i++)
					{
						const std::optional<float> number = (*array)[i].AsNumber<float>();
						if (!number)
						{
							return std::nullopt;
						}
						components[i] = *number;
					}
					return Value(Math::Vector3{ components[0], components[1], components[2] });
				}
				break;
			}
			return std::nullopt;
		}

		// What is wrong with a name, nothing if it fits.
		std::optional<std::string> CheckName(std::string_view name)
		{
			if (name.empty())
			{
				return "is empty";
			}
			if (name.size() > c_maxNameBytes)
			{
				return std::format("has more than {} bytes", c_maxNameBytes);
			}
			return std::nullopt;
		}

		bool IsBuiltIn(std::string_view name)
		{
			return std::ranges::find(c_builtInNames, name) != c_builtInNames.end();
		}
	}

	Blackboard::Blackboard(const TreeAsset& asset) :
		m_source(asset.GetSource()),
		m_keys(asset.GetKeys())
	{
		m_values.reserve(m_keys.size());
		for (const KeyDeclaration& key : m_keys)
		{
			m_values.push_back(key.initialValue);
		}
	}

	uint32_t Blackboard::FindKey(std::string_view name, ValueType type) const
	{
		for (uint32_t i = 0; i < m_keys.size(); i++)
		{
			if (m_keys[i].name == name)
			{
				if (m_keys[i].type != type)
				{
					throw std::runtime_error(std::format("{}: the key \"{}\" is of the type {}, not {}.", m_source, name, NameOf(m_keys[i].type), NameOf(type)));
				}
				return i;
			}
		}
		throw std::runtime_error(std::format("{}: no key is named \"{}\".", m_source, name));
	}

	std::optional<Value>& Blackboard::Slot(const KeyDeclaration* declaration, uint32_t index)
	{
		CheckKey(declaration, index);
		return m_values[index];
	}

	const std::optional<Value>& Blackboard::Slot(const KeyDeclaration* declaration, uint32_t index) const
	{
		CheckKey(declaration, index);
		return m_values[index];
	}

	void Blackboard::CheckKey(const KeyDeclaration* declaration, uint32_t index) const
	{
		if (index >= m_keys.size() || &m_keys[index] != declaration)
		{
			throw std::logic_error(std::format("{}: the key is of the blackboard of another behavior tree asset.", m_source));
		}
	}

	const Argument& Parameters::Find(std::string_view name, ValueType type, bool isKey) const
	{
		for (const Argument& argument : m_arguments)
		{
			const ParameterDeclaration& declaration = argument.declaration;
			if (declaration.name == name && declaration.type == type && declaration.isKey == isKey)
			{
				return argument;
			}
		}
		throw std::logic_error(std::format("The behavior tree leaf has no {} parameter \"{}\" of the type {}.", isKey ? "key" : "value", name,
			NameOf(type)));
	}

	const LeafSignature* LeafCatalog::Find(std::string_view name) const
	{
		const auto found = m_signatures.find(name);
		return found == m_signatures.end() ? nullptr : &found->second;
	}

	void LeafCatalog::Add(std::string name, LeafSignature signature)
	{
		if (const std::optional<std::string> error = CheckName(name))
		{
			throw std::logic_error(std::format("The behavior tree leaf type name \"{}\" {}.", name, *error));
		}
		if (IsBuiltIn(name))
		{
			throw std::logic_error(std::format("The behavior tree leaf type \"{}\" has the name of a built-in node type.", name));
		}
		if (m_signatures.contains(name))
		{
			throw std::logic_error(std::format("The behavior tree leaf type \"{}\" is registered before.", name));
		}
		const std::vector<ParameterDeclaration>& parameters = signature.parameters;
		for (size_t i = 0; i < parameters.size(); i++)
		{
			const std::string& parameter = parameters[i].name;
			if (const std::optional<std::string> error = CheckName(parameter))
			{
				throw std::logic_error(std::format("The parameter name \"{}\" of the behavior tree leaf type \"{}\" {}.", parameter, name, *error));
			}
			if (parameter == "type")
			{
				throw std::logic_error(std::format("The behavior tree leaf type \"{}\" has a parameter \"type\", which names the node type.", name));
			}
			for (size_t before = 0; before < i; before++)
			{
				if (parameters[before].name == parameter)
				{
					throw std::logic_error(std::format("The behavior tree leaf type \"{}\" has the parameter \"{}\" twice.", name, parameter));
				}
			}
		}
		m_signatures.emplace(std::move(name), std::move(signature));
	}

	// Reads the text into an asset. Errors name the source and the path in the text, like root.children[1].child.
	class TreeAsset::Reader
	{
	public:
		Reader(TreeAsset& asset, const LeafCatalog& leaves) : m_asset(asset), m_leaves(leaves) {}

		void Read(const Json::Value& root)
		{
			const Json::Object& object = GetObject(root, c_rootPath);
			const std::string* const format = Get(root, c_rootPath, "format").AsString();
			if (format == nullptr || *format != c_format)
			{
				Fail(c_rootPath, std::format("the format is not \"{}\"", c_format));
			}
			const std::optional<uint32_t> version = Get(root, c_rootPath, "version").AsNumber<uint32_t>();
			if (version != c_version)
			{
				Fail(c_rootPath, version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
			}
			static constexpr std::array<std::string_view, 4> members = { "format", "version", "keys", "root" };
			CheckMembers(object, c_rootPath, [](std::string_view name) { return std::ranges::find(members, name) != members.end(); });

			const Json::Array* const keys = Get(root, c_rootPath, "keys").AsArray();
			if (keys == nullptr)
			{
				Fail(c_rootPath, "\"keys\" is not an array");
			}
			if (keys->size() > c_maxKeys)
			{
				Fail(c_rootPath, std::format("there are more than {} keys", c_maxKeys));
			}
			for (size_t i = 0; i < keys->size(); i++)
			{
				ReadKey((*keys)[i], std::format("keys[{}]", i));
			}

			ReadNode(Get(root, c_rootPath, "root"), "root", c_rootLevel);
		}

	private:
		[[noreturn]] void Fail(std::string_view path, std::string_view message) const
		{
			throw std::runtime_error(std::format("{}, {}: {}.", m_asset.m_source, path, message));
		}

		const Json::Object& GetObject(const Json::Value& value, std::string_view path) const
		{
			const Json::Object* const object = value.AsObject();
			if (object == nullptr)
			{
				Fail(path, "it is not an object");
			}
			return *object;
		}

		const Json::Value& Get(const Json::Value& object, std::string_view path, std::string_view name) const
		{
			const Json::Value* const value = object.Find(name);
			if (value == nullptr)
			{
				Fail(path, std::format("\"{}\" is missing", name));
			}
			return *value;
		}

		// The member, a string that is a name (CheckName).
		std::string_view GetName(const Json::Value& object, std::string_view path, std::string_view member) const
		{
			const std::string* const name = Get(object, path, member).AsString();
			if (name == nullptr)
			{
				Fail(path, std::format("\"{}\" is not a string", member));
			}
			if (const std::optional<std::string> error = CheckName(*name))
			{
				Fail(path, std::format("\"{}\" {}", member, *error));
			}
			return *name;
		}

		template <typename TAllowed>
		void CheckMembers(const Json::Object& object, std::string_view path, const TAllowed& allowed) const
		{
			for (const Json::Member& member : object)
			{
				if (!allowed(member.name))
				{
					Fail(path, CheckName(member.name) ? "it has a member whose name does not fit" : std::format("it has a member \"{}\", which does not belong there", member.name));
				}
			}
		}

		void CheckMembers(const Json::Object& object, std::string_view path, std::string_view first, std::string_view second) const
		{
			CheckMembers(object, path, [&](std::string_view name) { return name == first || name == second; });
		}

		// The index of the key, which has to be of the type if there is one.
		uint32_t FindKey(std::string_view path, std::string_view member, std::string_view name, std::optional<ValueType> type) const
		{
			const std::vector<KeyDeclaration>& keys = m_asset.m_keys;
			for (uint32_t i = 0; i < keys.size(); i++)
			{
				if (keys[i].name == name)
				{
					if (type && keys[i].type != *type)
					{
						Fail(path, std::format("\"{}\" names the key \"{}\", which is of the type {}, not {}", member, name, NameOf(keys[i].type), NameOf(*type)));
					}
					return i;
				}
			}
			Fail(path, std::format("\"{}\" is \"{}\", which no key is named", member, name));
		}

		void ReadKey(const Json::Value& value, const std::string& path)
		{
			CheckMembers(GetObject(value, path), path, [](std::string_view name) { return name == "name" || name == "type" || name == "value"; });
			const std::string_view name = GetName(value, path, "name");
			if (std::ranges::any_of(m_asset.m_keys, [&](const KeyDeclaration& key) { return key.name == name; }))
			{
				Fail(path, std::format("the key \"{}\" is there before", name));
			}
			const std::string_view typeName = GetName(value, path, "type");
			const auto type = std::ranges::find(c_valueTypeNames, typeName);
			if (type == c_valueTypeNames.end())
			{
				Fail(path, std::format("\"type\" is \"{}\" instead of \"bool\", \"int\", \"float\" or \"vector3\"", typeName));
			}
			KeyDeclaration key{ std::string(name), static_cast<ValueType>(type - c_valueTypeNames.begin()), std::nullopt };
			if (const Json::Value* const initial = value.Find("value"))
			{
				key.initialValue = ReadValue(*initial, key.type);
				if (!key.initialValue)
				{
					Fail(path, std::format("\"value\" is not {}", Describe(key.type)));
				}
			}
			m_asset.m_keys.push_back(std::move(key));
		}

		uint32_t ReadNode(const Json::Value& value, const std::string& path, size_t level)
		{
			if (level > c_maxDepth)
			{
				Fail(path, std::format("the node is deeper than {} levels", c_maxDepth));
			}
			if (m_asset.m_nodes.size() == c_maxNodes)
			{
				Fail(path, std::format("the tree has more than {} nodes", c_maxNodes));
			}
			const Json::Object& object = GetObject(value, path);
			const std::string_view type = GetName(value, path, "type");
			const uint32_t index = static_cast<uint32_t>(m_asset.m_nodes.size());
			m_asset.m_nodes.emplace_back();

			const auto builtIn = std::ranges::find(c_builtInNames, type);
			if (builtIn == c_builtInNames.end())
			{
				ReadLeaf(value, object, path, type, index);
				return index;
			}
			Node node{ static_cast<NodeKind>(builtIn - c_builtInNames.begin()), 0, {} };
			switch (node.kind)
			{
			case NodeKind::Sequence:
			case NodeKind::ReactiveSequence:
			case NodeKind::ReactiveSelector:
			{
				CheckMembers(object, path, "type", "children");
				const Json::Array* const children = Get(value, path, "children").AsArray();
				if (children == nullptr)
				{
					Fail(path, "\"children\" is not an array");
				}
				if (children->empty() || children->size() > c_maxChildren)
				{
					Fail(path, std::format("\"children\" has {} nodes instead of 1 to {}", children->size(), c_maxChildren));
				}
				for (size_t i = 0; i < children->size(); i++)
				{
					node.children.push_back(ReadNode((*children)[i], std::format("{}.children[{}]", path, i), level + 1));
				}
				break;
			}
			case NodeKind::ForceSuccess:
				CheckMembers(object, path, "type", "child");
				node.children.push_back(ReadNode(Get(value, path, "child"), path + ".child", level + 1));
				break;
			case NodeKind::HasValue:
			case NodeKind::ClearValue:
				CheckMembers(object, path, "type", "key");
				node.index = FindKey(path, "key", GetName(value, path, "key"), std::nullopt);
				break;
			case NodeKind::Leaf:
				break;
			}
			m_asset.m_nodes[index] = std::move(node);
			return index;
		}

		void ReadLeaf(const Json::Value& value, const Json::Object& object, const std::string& path, std::string_view type, uint32_t index)
		{
			const LeafSignature* const signature = m_leaves.Find(type);
			if (signature == nullptr)
			{
				Fail(path, std::format("the node type \"{}\" is neither built in nor a leaf type", type));
			}
			CheckMembers(object, path, [&](std::string_view name)
			{
				return name == "type" || std::ranges::any_of(signature->parameters, [&](const ParameterDeclaration& parameter) { return parameter.name == name; });
			});

			std::vector<Argument> arguments;
			for (const ParameterDeclaration& parameter : signature->parameters)
			{
				Argument argument{ parameter, Value(), 0 };
				if (parameter.isKey)
				{
					argument.key = FindKey(path, parameter.name, GetName(value, path, parameter.name), parameter.type);
				}
				else
				{
					const std::optional<Value> read = ReadValue(Get(value, path, parameter.name), parameter.type);
					if (!read)
					{
						Fail(path, std::format("\"{}\" is not {}", parameter.name, Describe(parameter.type)));
					}
					argument.value = *read;
				}
				arguments.push_back(std::move(argument));
			}
			if (signature->check)
			{
				if (const std::optional<std::string> error = signature->check(Parameters(arguments, m_asset.m_keys)))
				{
					Fail(path, *error);
				}
			}

			m_asset.m_nodes[index] = { NodeKind::Leaf, static_cast<uint32_t>(m_asset.m_leaves.size()), {} };
			m_asset.m_leaves.push_back({ std::string(type), std::move(arguments) });
		}

		TreeAsset& m_asset;
		const LeafCatalog& m_leaves;
	};

	std::shared_ptr<const TreeAsset> TreeAsset::Load(std::string_view text, std::string_view source, const LeafCatalog& leaves)
	{
		const Json::Value root = Json::Parse(text, source);
		std::shared_ptr<TreeAsset> asset(new TreeAsset());
		asset->m_source = source;
		asset->m_fingerprint = Common::Fingerprint(text);
		Reader(*asset, leaves).Read(root);
		return asset;
	}

	namespace
	{
		const std::shared_ptr<const TreeAsset>& Required(const std::shared_ptr<const TreeAsset>& asset)
		{
			if (!asset)
			{
				throw std::logic_error("A behavior tree needs an asset.");
			}
			return asset;
		}
	}

	Tree::Tree(std::shared_ptr<const TreeAsset> asset, std::vector<std::unique_ptr<Leaf>> leaves) :
		m_asset(std::move(asset)),
		m_leaves(std::move(leaves)),
		m_blackboard(*Required(m_asset)),
		m_running(m_asset->m_nodes.size(), false),
		m_current(m_asset->m_nodes.size(), 0)
	{
		if (m_leaves.size() != m_asset->m_leaves.size())
		{
			throw std::logic_error(std::format("{}: the behavior tree has {} nodes of leaf types but gets {} leaves.", m_asset->m_source,
				m_asset->m_leaves.size(), m_leaves.size()));
		}
		for (size_t i = 0; i < m_leaves.size(); i++)
		{
			if (!m_leaves[i])
			{
				throw std::logic_error(std::format("{}: the leaf for the node of the leaf type \"{}\" is null.", m_asset->m_source, m_asset->m_leaves[i].type));
			}
		}
	}

	Tree::~Tree()
	{
		Halt();
	}

	Status Tree::Tick()
	{
		if (!m_asset)
		{
			throw std::logic_error("The behavior tree was moved from.");
		}
		return TickNode(0);
	}

	void Tree::Halt() noexcept
	{
		if (m_asset)
		{
			HaltNode(0);
		}
	}

	Status Tree::TickNode(uint32_t index)
	{
		const TreeAsset::Node& node = m_asset->m_nodes[index];
		Status status;
		switch (node.kind)
		{
		case TreeAsset::NodeKind::Sequence:
			status = TickSequence(index);
			break;
		case TreeAsset::NodeKind::ReactiveSequence:
			status = TickReactive(index, Status::Failure, Status::Success);
			break;
		case TreeAsset::NodeKind::ReactiveSelector:
			status = TickReactive(index, Status::Success, Status::Failure);
			break;
		case TreeAsset::NodeKind::ForceSuccess:
			status = TickNode(node.children.front()) == Status::Running ? Status::Running : Status::Success;
			break;
		case TreeAsset::NodeKind::HasValue:
			status = m_blackboard.m_values[node.index] ? Status::Success : Status::Failure;
			break;
		case TreeAsset::NodeKind::ClearValue:
			m_blackboard.m_values[node.index].reset();
			status = Status::Success;
			break;
		case TreeAsset::NodeKind::Leaf:
			status = m_leaves[node.index]->Tick(m_blackboard);
			if (status != Status::Success && status != Status::Failure && status != Status::Running)
			{
				throw std::logic_error(std::format("{}: the leaf of the type \"{}\" gave {}, which is not a status.", m_asset->m_source,
					m_asset->m_leaves[node.index].type, static_cast<int>(status)));
			}
			break;
		}
		m_running[index] = status == Status::Running;
		return status;
	}

	Status Tree::TickSequence(uint32_t index)
	{
		const std::vector<uint32_t>& children = m_asset->m_nodes[index].children;
		for (uint32_t i = m_current[index]; i < children.size(); i++)
		{
			const Status status = TickNode(children[i]);
			if (status == Status::Running)
			{
				m_current[index] = i;
				return status;
			}
			if (status == Status::Failure)
			{
				m_current[index] = 0;
				return status;
			}
		}
		m_current[index] = 0;
		return Status::Success;
	}

	Status Tree::TickReactive(uint32_t index, Status stop, Status allDone)
	{
		const std::vector<uint32_t>& children = m_asset->m_nodes[index].children;
		for (size_t i = 0; i < children.size(); i++)
		{
			const Status status = TickNode(children[i]);
			if (status == Status::Running || status == stop)
			{
				// The children before ended in this tick, so only those after can still run.
				for (size_t after = i + 1; after < children.size(); after++)
				{
					HaltNode(children[after]);
				}
				return status;
			}
		}
		return allDone;
	}

	void Tree::HaltNode(uint32_t index) noexcept
	{
		if (!m_running[index])
		{
			return;
		}
		const TreeAsset::Node& node = m_asset->m_nodes[index];
		for (const uint32_t child : node.children)
		{
			HaltNode(child);
		}
		if (node.kind == TreeAsset::NodeKind::Leaf)
		{
			m_leaves[node.index]->Halt();
		}
		m_running[index] = false;
		m_current[index] = 0;
	}
}

namespace AI
{
	namespace
	{
		Json::Value WriteValue(const Value& value)
		{
			return std::visit([](const auto& held) -> Json::Value
				{
					if constexpr (std::same_as<std::decay_t<decltype(held)>, Math::Vector3>)
					{
						return Scene::StateWriter::Write(held);
					}
					else
					{
						return held;
					}
				}, value);
		}

		Value ReadValue(const Json::Value& value, ValueType type, const Scene::StateReader& reader, std::string_view what)
		{
			switch (type)
			{
			case ValueType::Bool:
				return reader.Bool(value, what);
			case ValueType::Int:
				return reader.Number<int32_t>(value, what);
			case ValueType::Float:
				return reader.Number<float>(value, what);
			case ValueType::Vector3:
				return reader.Vector3(value, what);
			}
			reader.Fail(std::format("\"{}\" has a key of an unknown type", what));
		}
	}

	void Tree::SaveState(Json::Object& state, const Scene::StateWriter& writer) const
	{
		Json::Array running;
		for (const bool node : m_running)
		{
			running.push_back(node);
		}
		Json::Array blackboard;
		for (const std::optional<Value>& value : m_blackboard.m_values)
		{
			blackboard.push_back(value ? WriteValue(*value) : Json::Value());
		}
		Json::Array leaves;
		for (const std::unique_ptr<Leaf>& leaf : m_leaves)
		{
			Json::Object leafState;
			leaf->SaveState(leafState, writer);
			leaves.push_back(std::move(leafState));
		}
		state.push_back({ "running", std::move(running) });
		state.push_back({ "current", Json::Array(m_current.begin(), m_current.end()) });
		state.push_back({ "blackboard", std::move(blackboard) });
		state.push_back({ "leaves", std::move(leaves) });
	}

	void Tree::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		const std::vector<TreeAsset::Node>& nodes = m_asset->m_nodes;
		const Json::Array& running = reader.Array(reader.Get(state, "running"), nodes.size(), "running");
		const Json::Array& current = reader.Array(reader.Get(state, "current"), nodes.size(), "current");
		for (size_t i = 0; i < nodes.size(); i++)
		{
			m_running[i] = reader.Bool(running[i], "running");
			m_current[i] = reader.Number<uint32_t>(current[i], "current");
			if (m_current[i] != 0 && m_current[i] >= nodes[i].children.size())
			{
				reader.Fail(std::format("the node {} goes on at the child {} of {}", i, m_current[i], nodes[i].children.size()));
			}
		}
		const std::span<const KeyDeclaration> keys = m_asset->GetKeys();
		const Json::Array& blackboard = reader.Array(reader.Get(state, "blackboard"), keys.size(), "blackboard");
		for (size_t i = 0; i < keys.size(); i++)
		{
			m_blackboard.m_values[i] = blackboard[i].IsNull() ? std::nullopt : std::optional<Value>(ReadValue(blackboard[i], keys[i].type, reader,
				keys[i].name));
		}
		const Json::Array& leaves = reader.Array(reader.Get(state, "leaves"), m_leaves.size(), "leaves");
		for (size_t i = 0; i < m_leaves.size(); i++)
		{
			const Scene::StateReader at = reader.At(std::format("leaves[{}]", i));
			m_leaves[i]->LoadState(at.Object(leaves[i], "leaf"), at);
		}
	}
}
