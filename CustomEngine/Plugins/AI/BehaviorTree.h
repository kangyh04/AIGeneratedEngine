// Behavior trees. A tree asset holds blackboard keys and nodes that JSON text describes (format in BehaviorTree.cpp); it does not
// change once loaded, so that agents share it. A Tree runs an asset for one agent with its own node states, leaves and blackboard.
//
// Each Tick runs the root, and a node runs its children by its type:
//   sequence: from the child that was running, or else the first; a child that succeeds leads to the next. Running while a child
//     runs, Failure as soon as one fails, Success once all succeeded. After Success or Failure it starts at the first child again.
//   reactiveSequence: from the first child on every tick, so that the conditions before a running child are tested again. Running
//     or Failure as soon as a child gives it, Success once all succeeded.
//   reactiveSelector: from the first child on every tick, so that a child of higher priority takes over from a running one of
//     lower priority. Running or Success as soon as a child gives it, Failure once all failed.
//   forceSuccess: Running while its child runs, Success once it ends either way.
//   hasValue: Success if its key has a value, Failure if not. clearValue: removes the value of its key and succeeds.
//   a node of a leaf type (LeafTypes): what its Leaf::Tick gives.
// A node runs from a tick that gives Running until a tick gives Success or Failure or it is halted. A reactive node that stops at a
// child halts the running children after it right after ticking it, before it returns. A tree halts its root on Halt and when it
// is destroyed. Halting a node halts its running children first, in their order, and then the node; a halted sequence starts at
// its first child again. As no node runs two children at once, at most one leaf runs at a time, and a leaf that loses to one of
// higher priority is halted after the Tick of that leaf. The same asset, leaves and blackboard give the same ticks and halts.
#pragma once

#include "..\..\Json\Json.h"
#include "..\..\Math\Vector.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Scene
{
	class StateReader;
	class StateWriter;
}

namespace AI
{
	// TreeAsset::Load rejects assets past these, so that untrusted text takes bounded memory and time to load and tick, and ticking
	// and halting, which recurse once per level, a bounded stack. A tree that patrols, chases and searches has 10 nodes in 4
	// levels, with 3 children at most and 1 key. A node one level too deep nests 34 deep in JSON, within Json::c_maxDepth, so
	// that the error names this limit.
	constexpr size_t c_maxNodes = 1024;
	constexpr size_t c_maxDepth = 16;		// Levels of nodes, the root being the first.
	constexpr size_t c_maxChildren = 32;	// Of one node.
	constexpr size_t c_maxKeys = 64;		// Of the blackboard.
	constexpr size_t c_maxNameBytes = 64;	// Of a key, a node type and a parameter, in UTF-8.

	enum class Status
	{
		Success,
		Failure,
		Running,
	};

	// In the order of Value.
	enum class ValueType
	{
		Bool,
		Int,
		Float,
		Vector3,
	};

	using Value = std::variant<bool, int32_t, float, Math::Vector3>;

	template <typename T>
	concept BlackboardValue = std::same_as<T, bool> || std::same_as<T, int32_t> || std::same_as<T, float> || std::same_as<T, Math::Vector3>;

	template <BlackboardValue T>
	constexpr ValueType TypeOf()
	{
		if constexpr (std::same_as<T, bool>)
		{
			return ValueType::Bool;
		}
		else if constexpr (std::same_as<T, int32_t>)
		{
			return ValueType::Int;
		}
		else if constexpr (std::same_as<T, float>)
		{
			return ValueType::Float;
		}
		else
		{
			return ValueType::Vector3;
		}
	}

	struct KeyDeclaration
	{
		std::string name;
		ValueType type;
		std::optional<Value> initialValue;	// Of the type; none for a key that starts without a value.
	};

	// A key of T values of the blackboards of one asset, from Blackboard::GetKey or Parameters::GetKey.
	template <BlackboardValue T>
	class Key
	{
	private:
		friend class Blackboard;
		friend class Parameters;

		Key(const KeyDeclaration* declaration, uint32_t index) : m_declaration(declaration), m_index(index) {}

		const KeyDeclaration* m_declaration;	// Of the asset, which tells its keys from those of other assets.
		uint32_t m_index;
	};

	class TreeAsset;

	// The values of the keys of an asset for one tree. A key holds a value of its type or none.
	class Blackboard
	{
	public:
		// The key with this name and type. Throws std::runtime_error, naming the asset, if there is none.
		template <BlackboardValue T>
		Key<T> GetKey(std::string_view name) const
		{
			const uint32_t index = FindKey(name, TypeOf<T>());
			return Key<T>(&m_keys[index], index);
		}

		// Throw std::logic_error for a key of another asset.
		template <BlackboardValue T>
		std::optional<T> Get(Key<T> key) const
		{
			const std::optional<Value>& slot = Slot(key.m_declaration, key.m_index);
			return slot ? std::optional<T>(std::get<T>(*slot)) : std::nullopt;
		}
		template <BlackboardValue T>
		void Set(Key<T> key, T value) { Slot(key.m_declaration, key.m_index) = value; }
		template <BlackboardValue T>
		void Clear(Key<T> key) { Slot(key.m_declaration, key.m_index).reset(); }

	private:
		friend class Tree;

		explicit Blackboard(const TreeAsset& asset);

		uint32_t FindKey(std::string_view name, ValueType type) const;
		void CheckKey(const KeyDeclaration* declaration, uint32_t index) const;
		std::optional<Value>& Slot(const KeyDeclaration* declaration, uint32_t index);
		const std::optional<Value>& Slot(const KeyDeclaration* declaration, uint32_t index) const;

		std::string_view m_source;
		std::span<const KeyDeclaration> m_keys;
		std::vector<std::optional<Value>> m_values;
	};

	// A parameter of a leaf type: a value of the type that the asset gives, or the name of a key of the type.
	struct ParameterDeclaration
	{
		std::string name;
		ValueType type;
		bool isKey;
	};

	// A parameter of a leaf node of an asset with what the asset gives for it.
	struct Argument
	{
		ParameterDeclaration declaration;
		Value value;	// If not a key.
		uint32_t key;	// Of the keys of the asset, if a key.
	};

	// The parameters of a leaf node, which the check and the factory of its type get.
	class Parameters
	{
	public:
		Parameters(std::span<const Argument> arguments, std::span<const KeyDeclaration> keys) : m_arguments(arguments), m_keys(keys) {}

		// Throw std::logic_error for a name that is not of a parameter of the leaf type declared so.
		template <BlackboardValue T>
		T Get(std::string_view name) const { return std::get<T>(Find(name, TypeOf<T>(), false).value); }
		template <BlackboardValue T>
		Key<T> GetKey(std::string_view name) const
		{
			const uint32_t index = Find(name, TypeOf<T>(), true).key;
			return Key<T>(&m_keys[index], index);
		}

	private:
		const Argument& Find(std::string_view name, ValueType type, bool isKey) const;

		std::span<const Argument> m_arguments;
		std::span<const KeyDeclaration> m_keys;
	};

	// The action or condition of a leaf node for one tree.
	class Leaf
	{
	public:
		Leaf() = default;
		Leaf(const Leaf&) = delete;
		Leaf& operator=(const Leaf&) = delete;
		virtual ~Leaf() = default;

		virtual Status Tick(Blackboard& blackboard) = 0;

		// Tells a leaf whose last Tick gave Running that it stops before it ends: a node of higher priority took over, a node above
		// ended, or the tree is halted or destroyed. A leaf that takes over has been ticked by then, so a leaf undoes only what it
		// started itself. Does not throw, as destroying the tree calls it.
		virtual void Halt() noexcept {}

		// What the leaf keeps between ticks, for a snapshot of the world (Scene/WorldSnapshot.h), as Scene::Component::SaveState
		// and LoadState do for components. LoadState gets a new leaf of a tree of the same asset, or an empty object for a snapshot
		// without its state, and fails through the reader for state that does not fit. The defaults save and take nothing.
		virtual void SaveState([[maybe_unused]] Json::Object& state, [[maybe_unused]] const Scene::StateWriter& writer) const {}
		virtual void LoadState([[maybe_unused]] const Json::Object& state, [[maybe_unused]] const Scene::StateReader& reader) {}
	};

	// An error message for parameters that do not fit, nothing for those that do.
	using ParameterCheck = std::function<std::optional<std::string>(const Parameters& parameters)>;

	struct LeafSignature
	{
		std::vector<ParameterDeclaration> parameters;
		ParameterCheck check;	// Empty if the types are check enough.
	};

	// The names and parameters of leaf types, which TreeAsset::Load checks the nodes of leaf types against.
	class LeafCatalog
	{
	public:
		// nullptr if no leaf type has the name.
		const LeafSignature* Find(std::string_view name) const;

	protected:
		// Throws std::logic_error for a name that is empty, longer than c_maxNameBytes, of a built-in node type or added before, and
		// for a parameter name that is empty, longer than c_maxNameBytes, "type" or there twice.
		void Add(std::string name, LeafSignature signature);

	private:
		std::map<std::string, LeafSignature, std::less<>> m_signatures;
	};

	// Blackboard keys and nodes, shared by the trees that run them.
	class TreeAsset
	{
	public:
		// Reads JSON text that people write, which it treats as untrusted. Throws std::runtime_error naming `source`, like a file, and
		// where in the text for text that is not JSON (Json::Parse), is not a tree of this format and version, has a member that is
		// missing, of another kind or unknown, a node type that is neither built in nor in `leaves`, a key or parameter value of
		// another type, a key name twice or one that no key has, a parameter that the check of its leaf type rejects, or more than
		// c_maxNodes, c_maxDepth, c_maxChildren, c_maxKeys or c_maxNameBytes.
		static std::shared_ptr<const TreeAsset> Load(std::string_view text, std::string_view source, const LeafCatalog& leaves);

		std::string_view GetSource() const { return m_source; }
		std::span<const KeyDeclaration> GetKeys() const { return m_keys; }
		// Of the JSON data that it loaded from (Common::Fingerprint).
		uint64_t GetFingerprint() const { return m_fingerprint; }

		// The nodes of leaf types in the order of a depth-first walk from the root, children in their order.
		size_t GetLeafCount() const { return m_leaves.size(); }
		const std::string& GetLeafType(size_t leaf) const { return m_leaves.at(leaf).type; }
		Parameters GetLeafParameters(size_t leaf) const { return Parameters(m_leaves.at(leaf).arguments, m_keys); }

	private:
		friend class Tree;
		class Reader;

		enum class NodeKind : uint8_t
		{
			Sequence,
			ReactiveSequence,
			ReactiveSelector,
			ForceSuccess,
			HasValue,
			ClearValue,
			Leaf,
		};

		struct Node
		{
			NodeKind kind;
			uint32_t index;		// Of the keys for HasValue and ClearValue, of the leaves for Leaf.
			std::vector<uint32_t> children;
		};

		struct LeafNode
		{
			std::string type;
			std::vector<Argument> arguments;
		};

		TreeAsset() = default;

		std::string m_source;
		std::vector<KeyDeclaration> m_keys;
		std::vector<Node> m_nodes;	// The root first.
		std::vector<LeafNode> m_leaves;
		uint64_t m_fingerprint = 0;
	};

	// Runs an asset for one agent. Not copyable, as leaves act on their agent; moving keeps the running nodes running.
	class Tree
	{
	public:
		// With a leaf for each node of a leaf type of the asset, in its order (TreeAsset::GetLeafCount). Throws std::logic_error for
		// a null asset, a count that differs or a null leaf.
		Tree(std::shared_ptr<const TreeAsset> asset, std::vector<std::unique_ptr<Leaf>> leaves);
		Tree(Tree&& other) noexcept = default;
		Tree& operator=(Tree&&) = delete;
		~Tree();

		// Throws what the leaves throw, and std::logic_error for a leaf status that is not a Status.
		Status Tick();
		// Halts the running nodes, so that the next Tick starts from scratch.
		void Halt() noexcept;

		Blackboard& GetBlackboard() { return m_blackboard; }
		const Blackboard& GetBlackboard() const { return m_blackboard; }
		const TreeAsset& GetAsset() const { return *m_asset; }

		// The running nodes, where each sequence goes on, the blackboard and what the leaves save, for a snapshot of the world
		// (Scene/WorldSnapshot.h). LoadState takes them into a new tree of the same asset, and fails through the reader for state
		// that does not fit it.
		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader);

	private:
		Status TickNode(uint32_t index);
		Status TickSequence(uint32_t index);
		Status TickReactive(uint32_t index, Status stop, Status allDone);
		void HaltNode(uint32_t index) noexcept;

		std::shared_ptr<const TreeAsset> m_asset;	// Null once moved from.
		std::vector<std::unique_ptr<Leaf>> m_leaves;
		Blackboard m_blackboard;
		std::vector<bool> m_running;		// For each node.
		std::vector<uint32_t> m_current;	// For each sequence, the child where it goes on.
	};

	// Leaf types whose leaves act on a TTarget, like the agent of a game: each makes leaves for a target with the parameters of a
	// node, so that leaves reach their target through its own type.
	template <typename TTarget>
	class LeafTypes : public LeafCatalog
	{
	public:
		using Factory = std::function<std::unique_ptr<Leaf>(TTarget& target, const Parameters& parameters)>;

		// Throws as LeafCatalog::Add, and std::logic_error for an empty factory.
		void Register(std::string name, std::vector<ParameterDeclaration> parameters, ParameterCheck check, Factory factory)
		{
			if (!factory)
			{
				throw std::logic_error("The behavior tree leaf type \"" + name + "\" has no factory.");
			}
			std::string key = name;
			Add(std::move(name), { std::move(parameters), std::move(check) });
			m_factories.emplace(std::move(key), std::move(factory));
		}

		// A tree that runs the asset for the target, which has to outlive it. Throws std::logic_error for a null asset or a leaf
		// type of the asset that is not registered here, and as the Tree constructor and the factories.
		Tree Instantiate(std::shared_ptr<const TreeAsset> asset, TTarget& target) const
		{
			if (!asset)
			{
				throw std::logic_error("A behavior tree needs an asset.");
			}
			std::vector<std::unique_ptr<Leaf>> leaves;
			for (size_t leaf = 0; leaf < asset->GetLeafCount(); leaf++)
			{
				const auto found = m_factories.find(asset->GetLeafType(leaf));
				if (found == m_factories.end())
				{
					throw std::logic_error("The behavior tree leaf type \"" + asset->GetLeafType(leaf) + "\" is not registered here.");
				}
				leaves.push_back(found->second(target, asset->GetLeafParameters(leaf)));
			}
			return Tree(std::move(asset), std::move(leaves));
		}

	private:
		std::map<std::string, Factory, std::less<>> m_factories;
	};
}
