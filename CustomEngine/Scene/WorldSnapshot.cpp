#include "WorldSnapshot.h"

#include "AssetPath.h"

#include <format>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>

// The data is a JSON object (Json.h):
//   "format": "CustomEngine.Snapshot", "version": 1
//   "prefabInstances": an array of the prefab instances that game objects belong to, each an object with "prefab" (the asset path
//     of the prefab file) and "root" (the id in the prefab of its game object without a parent)
//   "levels": an array of levels, in order, each an object with "gameObjects": an array of game objects, in order, each an
//     object with
//       "id", "children" (an array of the ids of the game objects whose parent it is, in order),
//       "properties", "state", "prefab" (none outside a prefab instance: an array of the index of the instance in
//       "prefabInstances" and the id of the game object in the prefab),
//       "transform": an object with "id", "properties", "state" and "prefabId" (none for none),
//       "components": an array of objects with "id", "type" (the class name with its namespaces), "started", "properties",
//       "state", "saveState" (what Component::SaveState wrote) and "prefabId" (none for none)
//   "modules": an object with the members that the modules wrote (Module::SaveState)
//   id: an integer from 0, unique in the snapshot, by which references name the game objects, transforms and components
//   properties and state: the PROPERTY() and the STATE() members, written as the properties of level files (LevelFile.cpp), with
//     a pointer as an id or null
// Save numbers the objects in order: the levels, in each its game objects, and for each game object itself, its transform and
// its components.

namespace Scene
{
	using namespace Data;

	namespace
	{
		constexpr std::string_view c_format = "CustomEngine.Snapshot";
		constexpr uint32_t c_version = 1;

		// Names data that does not come from a file in errors.
		constexpr std::string_view c_dataSource = "Snapshot data";

		// What is saved, in errors.
		constexpr std::string_view c_world = "world";

		constexpr size_t c_instanceAndId = 2;	// The elements of "prefab".

		[[noreturn]] void ThrowDuringUpdate(std::string_view action)
		{
			throw std::logic_error(std::format("A snapshot of the world is {} between frames, not during World::Update.", action));
		}

		std::string GameObjectPath(size_t level, size_t index)
		{
			return std::format("levels[{}].gameObjects[{}]", level, index);
		}
	}

	// Numbers the objects of the world and writes them.
	class WorldSnapshot::Writer
	{
	public:
		explicit Writer(const World& world) : m_world(world)
		{
			if (world.m_updating)
			{
				ThrowDuringUpdate("saved");
			}
			Id next = 0;
			for (const std::unique_ptr<Level>& level : world.m_levels)
			{
				if (level->m_removeRequested)
				{
					ThrowWaiting("a level");
				}
				for (const std::unique_ptr<GameObject>& gameObject : level->m_gameObjects)
				{
					if (gameObject->m_destroyRequested)
					{
						ThrowWaiting(std::format("the game object \"{}\"", gameObject->name));
					}
					m_objects.emplace(dynamic_cast<const void*>(gameObject.get()), next++);
					m_objects.emplace(dynamic_cast<const void*>(&gameObject->transform), next++);
					for (const std::unique_ptr<Component>& component : gameObject->m_components)
					{
						if (component->m_destroyRequested)
						{
							ThrowWaiting(std::format("the component {} of the game object \"{}\"", component->GetType().name, gameObject->name));
						}
						m_objects.emplace(dynamic_cast<const void*>(component.get()), next++);
					}
				}
			}
		}

		Json::Value Write()
		{
			Json::Array levels;
			for (const std::unique_ptr<Level>& level : m_world.m_levels)
			{
				Json::Array gameObjects;
				for (const std::unique_ptr<GameObject>& gameObject : level->m_gameObjects)
				{
					gameObjects.push_back(WriteGameObject(*gameObject));
				}
				Json::Object entry;
				entry.push_back({ "gameObjects", std::move(gameObjects) });
				levels.push_back(std::move(entry));
			}

			Json::Array instances;
			for (const PrefabInstance* const instance : m_instances)
			{
				Json::Object entry;
				entry.push_back({ "prefab", instance->prefab });
				entry.push_back({ "root", instance->root });
				instances.push_back(std::move(entry));
			}

			const StateWriter writer(m_world, m_objects);
			Json::Object modules;
			for (const std::unique_ptr<Module>& module : m_world.m_modules)
			{
				const size_t before = modules.size();
				module->SaveState(modules, writer);
				for (size_t added = before; added < modules.size(); added++)
				{
					for (size_t other = 0; other < added; other++)
					{
						if (modules[other].name == modules[added].name)
						{
							throw std::logic_error(std::format("The module {} saves its state as \"{}\", which a module before it saved.",
								typeid(*module).name(), modules[added].name));
						}
					}
				}
			}

			Json::Object file;
			file.push_back({ "format", std::string(c_format) });
			file.push_back({ "version", c_version });
			file.push_back({ "prefabInstances", std::move(instances) });
			file.push_back({ "levels", std::move(levels) });
			file.push_back({ "modules", std::move(modules) });
			return file;
		}

	private:
		[[noreturn]] static void ThrowWaiting(std::string_view what)
		{
			throw std::logic_error(std::format("Cannot save the world: {} waits to be deleted at the end of a frame.", what));
		}

		template <typename T>
		void WriteMembers(Json::Object& entry, T& object, const GameObject& owner) const
		{
			entry.push_back({ "properties", WriteProperties(object, &TypeInfo::properties, m_objects, c_world, owner) });
			entry.push_back({ "state", WriteProperties(object, &TypeInfo::states, m_objects, c_world, owner) });
		}

		static void WritePrefabId(Json::Object& entry, const std::optional<uint64_t>& prefabId)
		{
			if (prefabId)
			{
				entry.push_back({ "prefabId", *prefabId });
			}
		}

		Json::Value WriteGameObject(GameObject& gameObject)
		{
			Json::Array children;
			for (const Transform* const child : gameObject.transform.GetChildren())
			{
				children.push_back(IdOf(&child->GetGameObject()));
			}

			Json::Object transform;
			transform.push_back({ "id", IdOf(&gameObject.transform) });
			WriteMembers(transform, gameObject.transform, gameObject);
			WritePrefabId(transform, gameObject.transform.m_prefabId);

			const StateWriter writer(m_world, m_objects);
			Json::Array components;
			for (const std::unique_ptr<Component>& component : gameObject.m_components)
			{
				const TypeInfo& type = component->GetType();
				if (type.create == nullptr)
				{
					throw std::runtime_error(std::format("Cannot save the world: the component {} of the game object \"{}\" has no public default "
						"constructor, which loading needs.", type.name, gameObject.name));
				}
				Json::Object saveState;
				component->SaveState(saveState, writer);
				Json::Object entry;
				entry.push_back({ "id", IdOf(component.get()) });
				entry.push_back({ "type", std::string(type.name) });
				entry.push_back({ "started", component->m_started });
				WriteMembers(entry, *component, gameObject);
				entry.push_back({ "saveState", std::move(saveState) });
				WritePrefabId(entry, component->m_prefabId);
				components.push_back(std::move(entry));
			}

			Json::Object object;
			object.push_back({ "id", IdOf(&gameObject) });
			object.push_back({ "children", std::move(children) });
			WriteMembers(object, gameObject, gameObject);
			if (const PrefabInstance* const instance = gameObject.m_prefabInstance.get())
			{
				const auto [found, added] = m_instanceIndices.emplace(instance, m_instances.size());
				if (added)
				{
					m_instances.push_back(instance);
				}
				object.push_back({ "prefab", Json::Array{ found->second, gameObject.m_prefabId } });
			}
			object.push_back({ "transform", std::move(transform) });
			object.push_back({ "components", std::move(components) });
			return object;
		}

		template <typename T>
		const Json::Value& IdOf(const T* object) const
		{
			return m_objects.at(dynamic_cast<const void*>(object));
		}

		const World& m_world;
		ObjectIds m_objects;
		std::vector<const PrefabInstance*> m_instances;	// In the order of the first game object of each.
		std::unordered_map<const PrefabInstance*, size_t> m_instanceIndices;
	};

	// Reads a snapshot into levels outside the world, then puts them in place of the levels of the world.
	class WorldSnapshot::Reader
	{
	public:
		Reader(World& world, std::string_view source) : m_world(world), m_source(source) {}

		Reader(const Reader&) = delete;
		Reader& operator=(const Reader&) = delete;

		// What was read and did not join the world: the components of each game object last first, each out of its game object
		// before it is deleted, so that what a destructor does with the others of its game object, like a behavior tree that halts
		// its leaves, finds only living ones.
		~Reader()
		{
			for (const std::unique_ptr<Level>& level : m_levels)
			{
				for (const std::unique_ptr<GameObject>& gameObject : level->m_gameObjects)
				{
					while (!gameObject->m_components.empty())
					{
						const std::unique_ptr<Component> last = std::move(gameObject->m_components.back());
						gameObject->m_components.pop_back();
					}
				}
			}
		}

		void Read(const Node& file)
		{
			ReadPrefabInstances(file);
			const Json::Array& levels = file.GetArray("levels");
			for (size_t i = 0; i < levels.size(); i++)
			{
				ReadLevel(Node(levels[i], m_source, std::format("levels[{}]", i)), i);
			}
			SetParents();
			ResolvePointers();

			const Json::Object empty;
			for (const LoadedComponent& loaded : m_components)
			{
				const StateReader reader(m_world, m_loaded, m_source, loaded.path + ".saveState");
				loaded.component->LoadState(loaded.saveState != nullptr ? reader.Object(*loaded.saveState, "saveState") : empty, reader);
			}

			const Node modules = file.Child("modules");
			const StateReader reader(m_world, m_loaded, m_source, modules.Path());
			for (const std::unique_ptr<Module>& module : m_world.m_modules)
			{
				m_applies.push_back(module->LoadState(modules.Members(), reader));
			}
		}

		void Commit()
		{
			for (const std::unique_ptr<Level>& level : m_world.m_levels)
			{
				level->m_removeRequested = true;
			}
			m_world.DeleteDestroyed();
			for (std::unique_ptr<Level>& level : m_levels)
			{
				m_world.m_levels.push_back(std::move(level));
			}
			m_levels.clear();
			for (const std::function<void()>& apply : m_applies)
			{
				if (apply)
				{
					apply();
				}
			}
			// Also when the world held nothing to delete: the objects that modules kept pointers to are not those of the world now.
			m_world.m_deleteCount++;
		}

	private:
		struct LoadedComponent
		{
			Component* component;
			std::string path;
			const Json::Value* saveState;	// nullptr if the data has none.
		};

		// The children of a game object, set once all game objects exist.
		struct PendingChildren
		{
			size_t level;
			size_t index;	// Of the parent in its level.
			const Json::Array* children;
			std::string path;
		};

		struct Place
		{
			size_t level;
			size_t index;
		};

		void ReadPrefabInstances(const Node& file)
		{
			const Json::Array& instances = file.GetArray("prefabInstances");
			for (size_t i = 0; i < instances.size(); i++)
			{
				const Node node(instances[i], m_source, std::format("prefabInstances[{}]", i));
				const std::string& prefab = node.GetString("prefab");
				if (const std::optional<std::string> error = FindAssetPathError(prefab))
				{
					node.Fail(std::format("the prefab path \"{}\" {}", prefab, *error));
				}
				m_instances.push_back(std::make_shared<const PrefabInstance>(PrefabInstance{ prefab, node.GetId("root") }));
			}
		}

		void ReadLevel(const Node& node, size_t levelIndex)
		{
			Level& level = *m_levels.emplace_back(std::unique_ptr<Level>(new Level(m_world)));
			m_loaded.levels.push_back(&level);
			const Json::Array& gameObjects = node.GetArray("gameObjects");
			for (size_t i = 0; i < gameObjects.size(); i++)
			{
				const Node gameObjectNode(gameObjects[i], m_source, GameObjectPath(levelIndex, i));
				GameObject& gameObject = *level.CreateGameObject({});
				m_places.emplace(Add(gameObjectNode, TargetOf(gameObject)), Place{ levelIndex, i });
				m_children.push_back({ levelIndex, i, &gameObjectNode.GetArray("children"), gameObjectNode.Path() });
				ReadMembers(gameObjectNode, TargetOf(gameObject));
				ReadPrefab(gameObjectNode, gameObject);

				const Node transform = gameObjectNode.Child("transform");
				Add(transform, TargetOf(gameObject.transform));
				ReadMembers(transform, TargetOf(gameObject.transform));
				gameObject.transform.m_prefabId = ReadPrefabId(transform);

				const Json::Array& components = gameObjectNode.GetArray("components");
				for (size_t j = 0; j < components.size(); j++)
				{
					ReadComponent(Node(components[j], m_source, std::format("{}.components[{}]", gameObjectNode.Path(), j)), gameObject);
				}
			}
		}

		void ReadComponent(const Node& node, GameObject& gameObject)
		{
			const Id id = node.GetId("id");
			const std::string& typeName = node.GetString("type");
			const TypeInfo* const type = Reflection::FindType(typeName);
			if (type == nullptr)
			{
				if (m_loaded.objects.contains(id) || !m_loaded.skipped.insert(id).second)
				{
					FailRepeatedId(node, id);
				}
				return;
			}
			if (!type->IsA(Component::StaticType()))
			{
				node.Fail(std::format("{} is not a component", typeName));
			}
			if (type->create == nullptr)
			{
				node.Fail(std::format("the component {} has no public default constructor", typeName));
			}
			std::unique_ptr<Component> created = type->Create<Component>();
			Component& component = *created;
			component.m_gameObject = &gameObject;
			gameObject.m_components.push_back(std::move(created));
			AddId(node, id, TargetOf(component));
			ReadMembers(node, TargetOf(component));
			component.m_started = node.GetBool("started");
			component.m_prefabId = ReadPrefabId(node);
			m_loaded.components.push_back(&component);
			m_components.push_back({ &component, node.Path(), node.Find("saveState") });
		}

		void ReadMembers(const Node& node, const Target& target)
		{
			for (const auto& [member, list] : { std::pair{ "properties", &TypeInfo::properties }, std::pair{ "state", &TypeInfo::states } })
			{
				if (node.Find(member) != nullptr)
				{
					// Silent: a save of an earlier version of the game may hold members that the classes no longer have.
					ReadProperties(node, member, list, target, m_pointers, [](std::string_view) {});
				}
			}
		}

		void ReadPrefab(const Node& node, GameObject& gameObject) const
		{
			const Json::Value* const value = node.Find("prefab");
			if (value == nullptr)
			{
				return;
			}
			const Json::Array* const pair = value->AsArray();
			const std::optional<size_t> index = pair != nullptr && pair->size() == c_instanceAndId ? (*pair)[0].AsNumber<size_t>() : std::nullopt;
			const std::optional<Id> prefabId = index ? (*pair)[1].AsNumber<Id>() : std::nullopt;
			if (!prefabId || *index >= m_instances.size())
			{
				node.Fail(std::format("\"prefab\" is not an array of the index of one of the {} prefab instances and an id", m_instances.size()));
			}
			gameObject.m_prefabInstance = m_instances[*index];
			gameObject.m_prefabId = *prefabId;
		}

		static std::optional<uint64_t> ReadPrefabId(const Node& node)
		{
			return node.Find("prefabId") != nullptr ? std::optional<uint64_t>(node.GetId("prefabId")) : std::nullopt;
		}

		Id Add(const Node& node, const Target& target)
		{
			const Id id = node.GetId("id");
			AddId(node, id, target);
			return id;
		}

		void AddId(const Node& node, Id id, const Target& target)
		{
			if (m_loaded.skipped.contains(id) || !m_loaded.objects.emplace(id, target).second)
			{
				FailRepeatedId(node, id);
			}
		}

		[[noreturn]] static void FailRepeatedId(const Node& node, Id id)
		{
			node.Fail(std::format("the id {} is the id of an object before it", id));
		}

		// Sets the parents in the order of the children of each game object, which keeps the order of the children.
		void SetParents() const
		{
			std::vector<std::vector<size_t>> parents;
			for (const std::unique_ptr<Level>& level : m_levels)
			{
				parents.emplace_back(level->m_gameObjects.size(), c_root);
			}
			std::vector<std::vector<size_t>> childIndices(m_children.size());
			for (size_t p = 0; p < m_children.size(); p++)
			{
				const PendingChildren& pending = m_children[p];
				for (size_t c = 0; c < pending.children->size(); c++)
				{
					const std::string where = std::format("{}.children[{}]", pending.path, c);
					const std::optional<Id> id = (*pending.children)[c].AsNumber<Id>();
					if (!id)
					{
						Fail(m_source, where, "the child is not an id");
					}
					const auto found = m_places.find(*id);
					if (found == m_places.end())
					{
						Fail(m_source, where, std::format("the child is {}, which is not the id of a game object", *id));
					}
					if (found->second.level != pending.level)
					{
						Fail(m_source, where, std::format("the child is {}, a game object of another level", *id));
					}
					size_t& parent = parents[pending.level][found->second.index];
					if (parent != c_root)
					{
						Fail(m_source, where, std::format("the child is {}, which is the child of a game object before it", *id));
					}
					parent = pending.index;
					childIndices[p].push_back(found->second.index);
				}
			}
			for (size_t level = 0; level < m_levels.size(); level++)
			{
				CheckParents(parents[level], [level](size_t index) { return GameObjectPath(level, index); }, m_source);
			}
			for (size_t p = 0; p < m_children.size(); p++)
			{
				const std::vector<std::unique_ptr<GameObject>>& gameObjects = m_levels[m_children[p].level]->m_gameObjects;
				for (const size_t child : childIndices[p])
				{
					gameObjects[child]->transform.SetParent(&gameObjects[m_children[p].index]->transform);
				}
			}
		}

		void ResolvePointers() const
		{
			for (const PendingPointer& pointer : m_pointers)
			{
				const Reference& reference = pointer.reference;
				if (reference.placement)
				{
					Fail(m_source, pointer.path, std::format("the pointer is {}, but a snapshot names objects by their ids", ToText(reference)));
				}
				if (m_loaded.skipped.contains(reference.id))
				{
					pointer.property->writePointer(pointer.part, nullptr);
					continue;
				}
				const auto found = m_loaded.objects.find(reference.id);
				if (found == m_loaded.objects.end())
				{
					Fail(m_source, pointer.path, std::format("the pointer is {}, which is not an id in the snapshot", reference.id));
				}
				const Target& target = found->second;
				const TypeInfo& pointeeType = pointer.property->pointeeType();
				if (!target.type->IsA(pointeeType))
				{
					Fail(m_source, pointer.path, std::format("the pointer is {}, the id of a {}, which is not a {}", reference.id, target.type->name,
						pointeeType.name));
				}
				pointer.property->writePointer(pointer.part, Reflection::Upcast(target.object, *target.type, pointeeType));
			}
		}

		World& m_world;
		std::string_view m_source;
		std::vector<std::shared_ptr<const PrefabInstance>> m_instances;
		std::vector<std::unique_ptr<Level>> m_levels;	// Until they join the world.
		LoadedObjects m_loaded;
		std::map<Id, Place> m_places;	// Of the game objects, by id.
		std::vector<PendingChildren> m_children;
		std::vector<PendingPointer> m_pointers;
		std::vector<LoadedComponent> m_components;
		std::vector<std::function<void()>> m_applies;	// Of the modules, in their order.
	};

	std::vector<std::byte> WorldSnapshot::Save(const World& world)
	{
		std::vector<std::byte> data = Bytes(SaveValue(world));
		if (data.size() > Json::c_maxTextBytes)
		{
			throw std::runtime_error(std::format("Cannot save the world: its snapshot has {} bytes, more than the {} that loading reads.", data.size(),
				Json::c_maxTextBytes));
		}
		return data;
	}

	Json::Value WorldSnapshot::SaveValue(const World& world)
	{
		return Writer(world).Write();
	}

	void WorldSnapshot::Load(World& world, std::span<const std::byte> data)
	{
		if (world.m_updating)
		{
			ThrowDuringUpdate("loaded");
		}
		LoadValue(world, Parse(data, c_dataSource), c_dataSource);
	}

	void WorldSnapshot::LoadValue(World& world, const Json::Value& snapshot, std::string_view source)
	{
		if (world.m_updating)
		{
			ThrowDuringUpdate("loaded");
		}
		const Node file(snapshot, source, "the root");
		CheckFormat(file, c_format, c_version);
		Reader reader(world, source);
		reader.Read(file);
		reader.Commit();
	}
}
