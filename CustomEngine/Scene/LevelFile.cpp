#include "LevelFile.h"

#include "..\Json\Json.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

// A type added to PropertyType then fails to build here until WriteValue and ReadValue take it.
#pragma warning(error : 4062)

// The data is a JSON object (Json.h):
//   "format": "CustomEngine.Level", "version": 1
//   "gameObjects": an array of game objects, in order, each an object with
//     "id", "parent" (the id of a game object, or null for a root), "properties",
//     "transform": an object with "id" and "properties",
//     "components": an array of objects with "id", "type" (the class name with its namespaces) and "properties"
//   id: an integer from 0, unique in the level, by which parents and pointers name the objects
//   properties: an object with a member for every class of the object that declares properties, named after the class and
//     holding a member for every property of that class: a bool, a number or a string for those types, an array of numbers, x
//     first, for Vector2/3/4 and Quaternion, and the id of an object or null for a pointer
// Members of other names are ignored, and so is a property value of another shape, like an integer with a fraction or an
// exponent or beyond the range of its type (Json::Value::AsNumber). Save numbers the objects in order: every game object, then
// its transform, then its components.

namespace Scene
{
	namespace
	{
		using Reflection::PropertyInfo;
		using Reflection::PropertyType;
		using Reflection::TypeInfo;

		using Id = uint64_t;

		constexpr std::string_view c_format = "CustomEngine.Level";
		constexpr uint32_t c_version = 1;

		// Names data that does not come from a file in errors.
		constexpr std::string_view c_dataSource = "Level data";

		// The property with this name declared in the class named className, which is `type` or one of its parents, and that
		// class. nullptr for both if there is none.
		std::pair<const PropertyInfo*, const TypeInfo*> FindProperty(const TypeInfo& type, std::string_view className, std::string_view name)
		{
			for (const TypeInfo* declaring = &type; declaring != nullptr; declaring = declaring->parent)
			{
				if (declaring->name != className)
				{
					continue;
				}
				for (const PropertyInfo& property : declaring->properties)
				{
					if (property.name == name)
					{
						return { &property, declaring };
					}
				}
				break;
			}
			return { nullptr, nullptr };
		}

		// ------------------------------------------------------------------------------------------------------------ Save

		// The id of every object of the level by its complete object, which readPointer returns. Nothing for a destroyed one.
		using ObjectIds = std::unordered_map<const void*, std::optional<Id>>;

		[[noreturn]] void FailToSave(const TypeInfo& declaring, const PropertyInfo& property, const GameObject& owner, std::string_view reason)
		{
			throw std::runtime_error(std::format("Cannot save the level: the property {}::{} of the game object \"{}\" {}.", declaring.name,
				property.name, owner.name, reason));
		}

		Json::Value WriteValue(const PropertyInfo& property, void* part, const ObjectIds& objects, const TypeInfo& declaring,
			const GameObject& owner)
		{
			const auto number = [&](float value) -> Json::Value
			{
				if (!std::isfinite(value))
				{
					FailToSave(declaring, property, owner, std::format("holds {}, which JSON has no number for", value));
				}
				return value;
			};
			const auto numbers = [&](std::initializer_list<float> values) -> Json::Value
			{
				Json::Array array;
				for (const float value : values)
				{
					array.push_back(number(value));
				}
				return array;
			};

			Json::Value value;
			switch (property.type)
			{
			case PropertyType::Bool:
				value = property.Value<bool>(part);
				break;
			case PropertyType::Int32:
				value = property.Value<int32_t>(part);
				break;
			case PropertyType::UInt32:
				value = property.Value<uint32_t>(part);
				break;
			case PropertyType::Float:
				value = number(property.Value<float>(part));
				break;
			case PropertyType::Vector2:
			{
				const Math::Vector2& vector = property.Value<Math::Vector2>(part);
				value = numbers({ vector.x, vector.y });
				break;
			}
			case PropertyType::Vector3:
			{
				const Math::Vector3& vector = property.Value<Math::Vector3>(part);
				value = numbers({ vector.x, vector.y, vector.z });
				break;
			}
			case PropertyType::Vector4:
			{
				const Math::Vector4& vector = property.Value<Math::Vector4>(part);
				value = numbers({ vector.x, vector.y, vector.z, vector.w });
				break;
			}
			case PropertyType::Quaternion:
			{
				const Math::Quaternion& quaternion = property.Value<Math::Quaternion>(part);
				value = numbers({ quaternion.x, quaternion.y, quaternion.z, quaternion.w });
				break;
			}
			case PropertyType::String:
				value = property.Value<std::string>(part);
				break;
			case PropertyType::Pointer:
				if (const void* const pointee = property.readPointer(part))
				{
					const auto found = objects.find(pointee);
					if (found == objects.end())
					{
						FailToSave(declaring, property, owner, "points to something that is not in the level");
					}
					if (found->second.has_value())
					{
						value = *found->second;
					}
				}
				break;
			}
			return value;
		}

		template <typename T>
		Json::Value WriteProperties(T& object, const ObjectIds& objects, const GameObject& owner)
		{
			Json::Object classes;
			for (const TypeInfo* declaring = &object.GetType(); declaring != nullptr; declaring = declaring->parent)
			{
				if (declaring->properties.empty())
				{
					continue;
				}
				void* const part = Reflection::PartOf(object, *declaring);
				Json::Object values;
				for (const PropertyInfo& property : declaring->properties)
				{
					values.push_back({ std::string(property.name), WriteValue(property, part, objects, *declaring, owner) });
				}
				classes.push_back({ std::string(declaring->name), std::move(values) });
			}
			return classes;
		}

		// ------------------------------------------------------------------------------------------------------------ Load

		// source: names the data, like a file. where: the path in the data, like gameObjects[2].transform.
		[[noreturn]] void Fail(std::string_view source, std::string_view where, std::string_view message)
		{
			throw std::runtime_error(std::format("{}, {}: {}.", source, where, message));
		}

		// An object of the data, which reports the members that it lacks or that are of the wrong kind.
		class Node
		{
		public:
			Node(const Json::Value& value, std::string_view source, std::string path) : m_value(value), m_source(source), m_path(std::move(path))
			{
				if (m_value.AsObject() == nullptr)
				{
					Fail("it is not an object");
				}
			}

			const std::string& Path() const { return m_path; }
			const Json::Object& Members() const { return *m_value.AsObject(); }

			[[noreturn]] void Fail(std::string_view message) const
			{
				Scene::Fail(m_source, m_path, message);
			}

			const Json::Value& Get(std::string_view name) const
			{
				const Json::Value* const value = m_value.Find(name);
				if (value == nullptr)
				{
					Fail(std::format("\"{}\" is missing", name));
				}
				return *value;
			}

			Node Child(std::string_view name) const
			{
				return Node(Get(name), m_source, std::format("{}.{}", m_path, name));
			}

			const Json::Array& GetArray(std::string_view name) const
			{
				return Expect(Get(name).AsArray(), name, "an array");
			}

			const std::string& GetString(std::string_view name) const
			{
				return Expect(Get(name).AsString(), name, "a string");
			}

			Id GetId(std::string_view name) const
			{
				const std::optional<Id> id = Get(name).AsNumber<Id>();
				if (!id)
				{
					Fail(std::format("\"{}\" is not an id, an integer from 0 to {}", name, std::numeric_limits<Id>::max()));
				}
				return *id;
			}

		private:
			template <typename T>
			const T& Expect(const T* value, std::string_view name, std::string_view kind) const
			{
				if (value == nullptr)
				{
					Fail(std::format("\"{}\" is not {}", name, kind));
				}
				return *value;
			}

			const Json::Value& m_value;
			std::string_view m_source;
			std::string m_path;
		};

		// An object that a pointer property can point to.
		struct Target
		{
			void* object;	// The complete object.
			const TypeInfo* type;
		};

		template <typename T>
		Target TargetOf(T& object)
		{
			return { dynamic_cast<void*>(&object), &object.GetType() };
		}

		// A pointer property, set once all objects of the level exist.
		struct PendingPointer
		{
			const PropertyInfo* property;
			void* part;		// Of the class that declares the property.
			Id id;
			std::string path;
		};

		// The floats of an array of N numbers that floats hold. Nothing for another value.
		template <size_t N>
		std::optional<std::array<float, N>> Floats(const Json::Value& value)
		{
			const Json::Array* const array = value.AsArray();
			if (array == nullptr || array->size() != N)
			{
				return std::nullopt;
			}
			std::array<float, N> floats = {};
			for (size_t i = 0; i < N; i++)
			{
				const std::optional<float> element = (*array)[i].AsNumber<float>();
				if (!element)
				{
					return std::nullopt;
				}
				floats[i] = *element;
			}
			return floats;
		}

		template <typename T>
		void SetIfPresent(T& property, const std::optional<T>& value)
		{
			if (value)
			{
				property = *value;
			}
		}

		// Sets the property to the value if the value can be one of its type.
		void ReadValue(const Json::Value& value, const PropertyInfo& property, void* part, std::vector<PendingPointer>& pointers,
			std::string_view objectPath, std::string_view className)
		{
			switch (property.type)
			{
			case PropertyType::Bool:
				if (const bool* const boolean = value.AsBool())
				{
					property.Value<bool>(part) = *boolean;
				}
				break;
			case PropertyType::Int32:
				SetIfPresent(property.Value<int32_t>(part), value.AsNumber<int32_t>());
				break;
			case PropertyType::UInt32:
				SetIfPresent(property.Value<uint32_t>(part), value.AsNumber<uint32_t>());
				break;
			case PropertyType::Float:
				SetIfPresent(property.Value<float>(part), value.AsNumber<float>());
				break;
			case PropertyType::Vector2:
				if (const std::optional<std::array<float, 2>> floats = Floats<2>(value))
				{
					property.Value<Math::Vector2>(part) = { (*floats)[0], (*floats)[1] };
				}
				break;
			case PropertyType::Vector3:
				if (const std::optional<std::array<float, 3>> floats = Floats<3>(value))
				{
					property.Value<Math::Vector3>(part) = { (*floats)[0], (*floats)[1], (*floats)[2] };
				}
				break;
			case PropertyType::Vector4:
				if (const std::optional<std::array<float, 4>> floats = Floats<4>(value))
				{
					property.Value<Math::Vector4>(part) = { (*floats)[0], (*floats)[1], (*floats)[2], (*floats)[3] };
				}
				break;
			case PropertyType::Quaternion:
				if (const std::optional<std::array<float, 4>> floats = Floats<4>(value))
				{
					property.Value<Math::Quaternion>(part) = { (*floats)[0], (*floats)[1], (*floats)[2], (*floats)[3] };
				}
				break;
			case PropertyType::String:
				if (const std::string* const text = value.AsString())
				{
					property.Value<std::string>(part) = *text;
				}
				break;
			case PropertyType::Pointer:
				if (value.IsNull())
				{
					property.writePointer(part, nullptr);
				}
				else if (const std::optional<Id> id = value.AsNumber<Id>())
				{
					pointers.push_back({ &property, part, *id, std::format("{}.properties[\"{}\"].{}", objectPath, className, property.name) });
				}
				break;
			}
		}

		void ReadProperties(const Node& node, const Target& target, std::vector<PendingPointer>& pointers)
		{
			const Node properties = node.Child("properties");
			for (const Json::Member& classMember : properties.Members())
			{
				const Json::Object* const values = classMember.value.AsObject();
				if (values == nullptr)
				{
					properties.Fail(std::format("\"{}\" is not an object", classMember.name));
				}
				for (const Json::Member& valueMember : *values)
				{
					const auto [property, declaring] = FindProperty(*target.type, classMember.name, valueMember.name);
					if (property != nullptr)
					{
						ReadValue(valueMember.value, *property, Reflection::Upcast(target.object, *target.type, *declaring), pointers, node.Path(),
							classMember.name);
					}
				}
			}
		}

		std::string GameObjectPath(size_t index)
		{
			return std::format("gameObjects[{}]", index);
		}

		constexpr size_t c_root = std::numeric_limits<size_t>::max();	// The parent of a root.

		// Throws if the parents form a cycle. Every parent is the index of a game object or c_root.
		void CheckParents(const std::vector<size_t>& parents, std::string_view source)
		{
			enum class Visit : uint8_t
			{
				NotYet,
				OnPath,	// An ancestor of the game object that the walk started from.
				Done,	// Reaches a root.
			};
			std::vector<Visit> visits(parents.size(), Visit::NotYet);
			std::vector<size_t> path;
			for (size_t start = 0; start < parents.size(); start++)
			{
				size_t current = start;
				while (current != c_root && visits[current] == Visit::NotYet)
				{
					visits[current] = Visit::OnPath;
					path.push_back(current);
					current = parents[current];
				}
				if (current != c_root && visits[current] == Visit::OnPath)
				{
					Fail(source, GameObjectPath(current), "the game object is its own ancestor");
				}
				for (const size_t visited : path)
				{
					visits[visited] = Visit::Done;
				}
				path.clear();
			}
		}

		void ResolvePointers(const std::vector<PendingPointer>& pointers, const std::map<Id, Target>& objects, std::string_view source)
		{
			for (const PendingPointer& pointer : pointers)
			{
				const auto found = objects.find(pointer.id);
				if (found == objects.end())
				{
					Fail(source, pointer.path, std::format("the pointer is {}, which is not an id in the level", pointer.id));
				}
				const Target& target = found->second;
				const TypeInfo& pointeeType = pointer.property->pointeeType();
				if (!target.type->IsA(pointeeType))
				{
					Fail(source, pointer.path, std::format("the pointer is {}, the id of a {}, which is not a {}", pointer.id, target.type->name,
						pointeeType.name));
				}
				pointer.property->writePointer(pointer.part, Reflection::Upcast(target.object, *target.type, pointeeType));
			}
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	std::vector<std::byte> LevelFile::Save(const Level& level)
	{
		// Numbered as Load creates them. The destroyed ones get nothing, so that pointers to them are saved as null.
		ObjectIds objects;
		std::vector<GameObject*> saved;
		Id nextId = 0;
		const auto number = [&](const void* object, bool destroyed)
		{
			objects.emplace(object, destroyed ? std::nullopt : std::optional<Id>(nextId++));
		};
		for (const std::unique_ptr<GameObject>& gameObject : level.m_gameObjects)
		{
			const bool destroyed = World::IsDestroyRequestedInHierarchy(*gameObject);
			if (!destroyed)
			{
				saved.push_back(gameObject.get());
			}
			number(dynamic_cast<const void*>(gameObject.get()), destroyed);
			number(dynamic_cast<const void*>(&gameObject->transform), destroyed);
			for (const std::unique_ptr<Component>& component : gameObject->m_components)
			{
				number(dynamic_cast<const void*>(component.get()), destroyed || component->m_destroyRequested);
			}
		}
		const auto idOf = [&](const void* object) { return *objects.at(object); };

		Json::Array gameObjects;
		for (GameObject* const gameObject : saved)
		{
			Json::Value parent;
			if (const Transform* const parentTransform = gameObject->transform.GetParent())
			{
				const auto found = objects.find(dynamic_cast<const void*>(&parentTransform->GetGameObject()));
				if (found == objects.end() || !found->second.has_value())
				{
					throw std::runtime_error(std::format("Cannot save the level: the parent of the game object \"{}\" is not in the level.",
						gameObject->name));
				}
				parent = *found->second;
			}

			Json::Array components;
			for (const std::unique_ptr<Component>& component : gameObject->m_components)
			{
				if (component->m_destroyRequested)
				{
					continue;
				}
				const TypeInfo& type = component->GetType();
				if (type.create == nullptr)
				{
					throw std::runtime_error(std::format("Cannot save the level: the component {} of the game object \"{}\" has no public "
						"default constructor, which loading needs.", type.name, gameObject->name));
				}
				Json::Object entry;
				entry.push_back({ "id", idOf(dynamic_cast<const void*>(component.get())) });
				entry.push_back({ "type", std::string(type.name) });
				entry.push_back({ "properties", WriteProperties(*component, objects, *gameObject) });
				components.push_back(std::move(entry));
			}

			Json::Object transform;
			transform.push_back({ "id", idOf(dynamic_cast<const void*>(&gameObject->transform)) });
			transform.push_back({ "properties", WriteProperties(gameObject->transform, objects, *gameObject) });

			Json::Object object;
			object.push_back({ "id", idOf(dynamic_cast<const void*>(gameObject)) });
			object.push_back({ "parent", std::move(parent) });
			object.push_back({ "properties", WriteProperties(*gameObject, objects, *gameObject) });
			object.push_back({ "transform", std::move(transform) });
			object.push_back({ "components", std::move(components) });
			gameObjects.push_back(std::move(object));
		}

		Json::Object file;
		file.push_back({ "format", std::string(c_format) });
		file.push_back({ "version", c_version });
		file.push_back({ "gameObjects", std::move(gameObjects) });
		const std::string text = Json::Write(file);
		const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}

	Level& LevelFile::Load(World& world, std::span<const std::byte> data)
	{
		return Load(world, data, c_dataSource);
	}

	Level& LevelFile::Load(World& world, std::span<const std::byte> data, std::string_view source)
	{
		const Json::Value root = Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), source);
		const Node file(root, source, "the root");
		if (file.GetString("format") != c_format)
		{
			file.Fail(std::format("the format is not \"{}\"", c_format));
		}
		const std::optional<uint32_t> version = file.Get("version").AsNumber<uint32_t>();
		if (version != c_version)
		{
			file.Fail(version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
		}
		const Json::Array& gameObjectValues = file.GetArray("gameObjects");

		// The world gets the level once all of it is read. Until then an exception deletes the level and what it holds.
		std::unique_ptr<Level> level(new Level(world));
		std::map<Id, Target> objects;
		std::map<Id, size_t> gameObjectIndices;
		std::vector<std::optional<Id>> parentIds;
		std::vector<PendingPointer> pointers;
		const auto add = [&](const Node& node, const Target& target)
		{
			const Id id = node.GetId("id");
			if (!objects.emplace(id, target).second)
			{
				node.Fail(std::format("the id {} is the id of an object before it", id));
			}
			return id;
		};

		for (size_t i = 0; i < gameObjectValues.size(); i++)
		{
			const Node node(gameObjectValues[i], source, GameObjectPath(i));
			GameObject* const gameObject = level->CreateGameObject({});
			gameObjectIndices.emplace(add(node, TargetOf(*gameObject)), i);
			parentIds.push_back(node.Get("parent").IsNull() ? std::nullopt : std::optional<Id>(node.GetId("parent")));
			ReadProperties(node, TargetOf(*gameObject), pointers);

			const Node transform = node.Child("transform");
			add(transform, TargetOf(gameObject->transform));
			ReadProperties(transform, TargetOf(gameObject->transform), pointers);

			const Json::Array& components = node.GetArray("components");
			for (size_t j = 0; j < components.size(); j++)
			{
				const Node componentNode(components[j], source, std::format("{}.components[{}]", node.Path(), j));
				const std::string& typeName = componentNode.GetString("type");
				const TypeInfo* const type = Reflection::FindType(typeName);
				if (type == nullptr)
				{
					componentNode.Fail(std::format("there is no type {}", typeName));
				}
				if (!type->IsA(Component::StaticType()))
				{
					componentNode.Fail(std::format("{} is not a component", typeName));
				}
				if (type->create == nullptr)
				{
					componentNode.Fail(std::format("the component {} has no public default constructor", typeName));
				}
				std::unique_ptr<Component> component = type->Create<Component>();
				component->m_gameObject = gameObject;
				const Target target = TargetOf(*component);
				gameObject->m_components.push_back(std::move(component));
				add(componentNode, target);
				ReadProperties(componentNode, target, pointers);
			}
		}

		std::vector<size_t> parents;
		for (size_t i = 0; i < parentIds.size(); i++)
		{
			if (!parentIds[i])
			{
				parents.push_back(c_root);
				continue;
			}
			const auto found = gameObjectIndices.find(*parentIds[i]);
			if (found == gameObjectIndices.end())
			{
				Fail(source, GameObjectPath(i), std::format("the parent is {}, which is not the id of a game object in the level", *parentIds[i]));
			}
			parents.push_back(found->second);
		}
		CheckParents(parents, source);
		for (size_t i = 0; i < parents.size(); i++)
		{
			if (parents[i] != c_root)
			{
				level->m_gameObjects[i]->transform.SetParent(&level->m_gameObjects[parents[i]]->transform);
			}
		}
		ResolvePointers(pointers, objects, source);

		world.m_levels.push_back(std::move(level));
		return *world.m_levels.back();
	}

	// shortcut: a failed write leaves a partial file in place of the old one; write a temporary file and rename it once levels are
	// saved over files that matter, like by an editor.
	void LevelFile::SaveFile(const Level& level, const std::filesystem::path& path)
	{
		const std::vector<std::byte> data = Save(level);
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		file.close();
		if (!file)
		{
			throw std::runtime_error(std::format("Cannot write the level file {}.", Utf8(path)));
		}
	}

	Level& LevelFile::LoadFile(World& world, const std::filesystem::path& path)
	{
		// Each step does nothing on a stream that failed before, so one check at the end covers them all.
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		if (size > static_cast<std::streamoff>(Json::c_maxTextBytes))
		{
			throw std::runtime_error(std::format("Cannot read the level file {}: it has {} bytes, more than the {} that JSON reading allows.",
				Utf8(path), size, Json::c_maxTextBytes));
		}
		std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
		file.seekg(0);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error(std::format("Cannot read the level file {}.", Utf8(path)));
		}
		return Load(world, data, std::format("Level file {}", Utf8(path)));
	}
}
