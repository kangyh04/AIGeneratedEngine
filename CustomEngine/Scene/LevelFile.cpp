#include "LevelFile.h"

#include "AssetPath.h"

#include "..\Common\Log.h"
#include "..\Json\Json.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

// A type added to PropertyType then fails to build here until WriteValue and ReadValue take it.
#pragma warning(error : 4062)

// The data is a JSON object (Json.h):
//   "format": "CustomEngine.Level", "version": 1
//   "gameObjects": an array of game objects, in order, each an object with
//     "id", "parent" (a reference to a game object, or null for a root), "properties",
//     "transform": an object with "id" and "properties",
//     "components": an array of objects with "id", "type" (the class name with its namespaces) and "properties"
//   "prefabs" (none without it): an array of placements of prefabs, in order, each an object with
//     "id", "prefab" (the asset path of the prefab file), "parent" (as for a game object), "properties" (of the root game object
//     of the prefab instance) and "transform": an object with "properties" (of the transform of that root)
//   id: an integer from 0, unique in the level among the objects and the placements, by which references name the objects
//   reference: the id of an object of the level, or an array of two ids, the id of a placement and the id of an object in its
//     prefab, which names that object of the prefab instance
//   properties: an object with a member for every class of the object that declares properties, named after the class and
//     holding a member for every property of that class: a bool, a number or a string for those types, an array of numbers, x
//     first, for Vector2/3/4 and Quaternion, and a reference or null for a pointer
// A prefab is the same object with "format": "CustomEngine.Prefab" and "version": 1 but no placements: exactly one game object
// has no parent, and the references are ids of the prefab.
// Members of other names are ignored, and so is a property value of another shape, like an integer with a fraction or an
// exponent or beyond the range of its type (Json::Value::AsNumber). Save numbers the objects in order: every game object, then
// its transform, then its components, and then the placements.

namespace Scene
{
	// A copy of a prefab in a level, which its game objects share.
	struct PrefabInstance
	{
		std::string prefab;	// The asset path of the prefab file.
		uint64_t root;		// The id in the prefab of its game object without a parent.
	};

	namespace
	{
		using Reflection::PropertyInfo;
		using Reflection::PropertyType;
		using Reflection::TypeInfo;

		using Id = uint64_t;

		constexpr std::string_view c_levelFormat = "CustomEngine.Level";
		constexpr std::string_view c_prefabFormat = "CustomEngine.Prefab";
		constexpr uint32_t c_version = 1;	// Of both formats.

		// Names data that does not come from a file in errors.
		constexpr std::string_view c_dataSource = "Level data";

		// What the data holds, in errors.
		constexpr std::string_view c_level = "level";
		constexpr std::string_view c_prefab = "prefab";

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

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		std::string PrefabSource(const std::filesystem::path& path)
		{
			return std::format("Prefab file {}", Utf8(path));
		}

		// Only the first read of each file in the process: every copy of a prefab reads its file again.
		void LogPrefabRead(const std::filesystem::path& path)
		{
			static std::mutex mutex;
			static std::unordered_set<std::string> logged;
			std::string text = Utf8(path);
			const std::scoped_lock lock(mutex);
			if (!logged.contains(text))
			{
				CustomEngine::Log("First read of the prefab file {}", text);
				logged.insert(std::move(text));
			}
		}

		void LogLevelRead(const Level& level, const std::filesystem::path& path)
		{
			CustomEngine::Log("Read the level file {} with {} game objects", Utf8(path), level.GetGameObjects().size());
		}

		// ------------------------------------------------------------------------------------------------------------ Save

		// How the data names every object of the level or the prefab by its complete object, which readPointer returns: its id,
		// the reference of an object of a prefab instance in a level, or null for one that is not saved, to which pointers are
		// saved as null.
		using ObjectIds = std::unordered_map<const void*, Json::Value>;

		// what: what is saved, c_level or c_prefab.
		[[noreturn]] void FailToSave(std::string_view what, const TypeInfo& declaring, const PropertyInfo& property, const GameObject& owner,
			std::string_view reason)
		{
			throw std::runtime_error(std::format("Cannot save the {}: the property {}::{} of the game object \"{}\" {}.", what, declaring.name,
				property.name, owner.name, reason));
		}

		Json::Value WriteValue(const PropertyInfo& property, void* part, const ObjectIds& objects, std::string_view what, const TypeInfo& declaring,
			const GameObject& owner)
		{
			const auto number = [&](float value) -> Json::Value
			{
				if (!std::isfinite(value))
				{
					FailToSave(what, declaring, property, owner, std::format("holds {}, which JSON has no number for", value));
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
						FailToSave(what, declaring, property, owner, std::format("points to something that is not in the {}", what));
					}
					value = found->second;
				}
				break;
			}
			return value;
		}

		template <typename T>
		Json::Value WriteProperties(T& object, const ObjectIds& objects, std::string_view what, const GameObject& owner)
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
					values.push_back({ std::string(property.name), WriteValue(property, part, objects, what, *declaring, owner) });
				}
				classes.push_back({ std::string(declaring->name), std::move(values) });
			}
			return classes;
		}

		std::vector<std::byte> Bytes(const Json::Value& file)
		{
			const std::string text = Json::Write(file);
			const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
			return std::vector<std::byte>(bytes.begin(), bytes.end());
		}

		// shortcut: a failed write leaves a partial file in place of the old one; write a temporary file and rename it once levels are
		// saved over files that matter, like by an editor.
		void WriteFile(const std::vector<std::byte>& data, const std::filesystem::path& path, std::string_view what)
		{
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
			file.close();
			if (!file)
			{
				throw std::runtime_error(std::format("Cannot write the {} file {}.", what, Utf8(path)));
			}
		}

		bool IsSelfOrDescendant(const GameObject& gameObject, const GameObject& ancestor)
		{
			for (const Transform* current = &gameObject.transform; current != nullptr; current = current->GetParent())
			{
				if (&current->GetGameObject() == &ancestor)
				{
					return true;
				}
			}
			return false;
		}

		// ------------------------------------------------------------------------------------------------------------ Load

		// source: names the data, like a file. where: the path in the data, like gameObjects[2].transform.
		[[noreturn]] void Fail(std::string_view source, std::string_view where, std::string_view message)
		{
			throw std::runtime_error(std::format("{}, {}: {}.", source, where, message));
		}

		// An object named by data: its id, or with a placement, its id in the prefab of the prefab instance of that placement.
		struct Reference
		{
			std::optional<Id> placement;
			Id id;
		};

		std::string ToText(const Reference& reference)
		{
			return reference.placement ? std::format("[{}, {}]", *reference.placement, reference.id) : std::format("{}", reference.id);
		}

		// The reference that the value is, if it is one.
		std::optional<Reference> AsReference(const Json::Value& value)
		{
			constexpr size_t c_placementAndId = 2;
			if (const std::optional<Id> id = value.AsNumber<Id>())
			{
				return Reference{ std::nullopt, *id };
			}
			const Json::Array* const pair = value.AsArray();
			if (pair == nullptr || pair->size() != c_placementAndId)
			{
				return std::nullopt;
			}
			const std::optional<Id> placement = (*pair)[0].AsNumber<Id>();
			const std::optional<Id> id = (*pair)[1].AsNumber<Id>();
			if (!placement || !id)
			{
				return std::nullopt;
			}
			return Reference{ placement, *id };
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

			// nullptr if there is no member of the name.
			const Json::Value* Find(std::string_view name) const
			{
				return m_value.Find(name);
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

			// Nothing for null.
			std::optional<Reference> GetReferenceOrNull(std::string_view name) const
			{
				const Json::Value& value = Get(name);
				if (value.IsNull())
				{
					return std::nullopt;
				}
				const std::optional<Reference> reference = AsReference(value);
				if (!reference)
				{
					Fail(std::format("\"{}\" is not an id, an integer from 0 to {}, nor an array of two ids, nor null", name,
						std::numeric_limits<Id>::max()));
				}
				return reference;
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

		// A pointer property, set once all objects of the data exist.
		struct PendingPointer
		{
			const PropertyInfo* property;
			void* part;		// Of the class that declares the property.
			Reference reference;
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
				else if (const std::optional<Reference> reference = AsReference(value))
				{
					pointers.push_back({ &property, part, *reference, std::format("{}.properties[\"{}\"].{}", objectPath, className, property.name) });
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

		// The parent of a game object that is read: one that the reference names, or else the one at the index in the level, or
		// c_root.
		struct PendingParent
		{
			std::optional<Reference> reference;
			size_t index;
			std::string path;	// Of the data that gives the parent.
		};

		// Throws if the parents form a cycle. Every parent is the index of a game object or c_root. `pending` holds the path of
		// each game object.
		void CheckParents(const std::vector<size_t>& parents, const std::vector<PendingParent>& pending, std::string_view source)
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
					Fail(source, pending[current].path, "the game object is its own ancestor");
				}
				for (const size_t visited : path)
				{
					visits[visited] = Visit::Done;
				}
				path.clear();
			}
		}

		// The objects of data by their ids, and the game objects among them by their index in the level.
		struct Scope
		{
			std::map<Id, Target> objects;
			std::map<Id, size_t> gameObjects;
		};

		// A prefab instance that a level places, with the objects of its prefab.
		struct Placement
		{
			std::string prefab;
			Scope scope;
		};

		Json::Value Parse(std::span<const std::byte> data, std::string_view source)
		{
			return Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), source);
		}

		void CheckFormat(const Node& file, std::string_view format)
		{
			if (file.GetString("format") != format)
			{
				file.Fail(std::format("the format is not \"{}\"", format));
			}
			const std::optional<uint32_t> version = file.Get("version").AsNumber<uint32_t>();
			if (version != c_version)
			{
				file.Fail(version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
			}
		}

		// The bytes of the file. Calls fail, which throws, with the end of the message: empty if the file cannot be read, or why
		// its size is wrong.
		template <typename TFail>
		std::vector<std::byte> ReadFile(const std::filesystem::path& path, TFail fail)
		{
			// Each step does nothing on a stream that failed before, so one check at the end covers them all.
			std::ifstream file(path, std::ios::binary | std::ios::ate);
			const std::streamoff size = file.tellg();
			if (size > static_cast<std::streamoff>(Json::c_maxTextBytes))
			{
				fail(std::format(": it has {} bytes, more than the {} that JSON reading allows", size, Json::c_maxTextBytes));
			}
			std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
			file.seekg(0);
			file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
			if (!file)
			{
				fail("");
			}
			return data;
		}
	}

	// Numbers the objects of a level or a prefab and writes game objects.
	class LevelFile::Writer
	{
	public:
		explicit Writer(std::string_view what) : m_what(what) {}

		// Gives the game object, its transform and its components the next ids, or nothing to those that are destroyed.
		void Number(const GameObject& gameObject, bool destroyed)
		{
			const auto number = [&](const void* object, bool left)
			{
				m_objects.emplace(object, left ? Json::Value() : Json::Value(m_nextId++));
			};
			number(dynamic_cast<const void*>(&gameObject), destroyed);
			number(dynamic_cast<const void*>(&gameObject.transform), destroyed);
			for (const std::unique_ptr<Component>& component : gameObject.m_components)
			{
				number(dynamic_cast<const void*>(component.get()), destroyed || component->m_destroyRequested);
			}
		}

		// Names the objects of a game object of a prefab instance by the placement and their ids in the prefab. Nothing for a
		// placement that is not saved, and for destroyed components and those that the prefab did not give.
		void NameInPlacement(const GameObject& gameObject, std::optional<Id> placement)
		{
			const auto name = [&](const void* object, std::optional<Id> prefabId)
			{
				m_objects.emplace(object, placement && prefabId ? Json::Value(Json::Array{ *placement, *prefabId }) : Json::Value());
			};
			name(dynamic_cast<const void*>(&gameObject), gameObject.m_prefabId);
			name(dynamic_cast<const void*>(&gameObject.transform), gameObject.transform.m_prefabId);
			for (const std::unique_ptr<Component>& component : gameObject.m_components)
			{
				name(dynamic_cast<const void*>(component.get()), component->m_destroyRequested ? std::nullopt : component->m_prefabId);
			}
		}

		Id TakeId()
		{
			return m_nextId++;
		}

		// How the data names the parent of the game object; null for a root.
		Json::Value ParentOf(const GameObject& gameObject) const
		{
			const Transform* const parent = gameObject.transform.GetParent();
			if (parent == nullptr)
			{
				return {};
			}
			const auto found = m_objects.find(dynamic_cast<const void*>(&parent->GetGameObject()));
			if (found == m_objects.end() || found->second.IsNull())
			{
				throw std::runtime_error(std::format("Cannot save the {}: the parent of the game object \"{}\" is not in the {}.", m_what,
					gameObject.name, m_what));
			}
			return found->second;
		}

		template <typename T>
		Json::Value Properties(T& object, const GameObject& owner) const
		{
			return WriteProperties(object, m_objects, m_what, owner);
		}

		Json::Value Write(GameObject& gameObject, Json::Value parent) const
		{
			Json::Array components;
			for (const std::unique_ptr<Component>& component : gameObject.m_components)
			{
				if (component->m_destroyRequested)
				{
					continue;
				}
				const TypeInfo& type = component->GetType();
				if (type.create == nullptr)
				{
					throw std::runtime_error(std::format("Cannot save the {}: the component {} of the game object \"{}\" has no public default "
						"constructor, which loading needs.", m_what, type.name, gameObject.name));
				}
				Json::Object entry;
				entry.push_back({ "id", IdOf(component.get()) });
				entry.push_back({ "type", std::string(type.name) });
				entry.push_back({ "properties", Properties(*component, gameObject) });
				components.push_back(std::move(entry));
			}

			Json::Object transform;
			transform.push_back({ "id", IdOf(&gameObject.transform) });
			transform.push_back({ "properties", Properties(gameObject.transform, gameObject) });

			Json::Object object;
			object.push_back({ "id", IdOf(&gameObject) });
			object.push_back({ "parent", std::move(parent) });
			object.push_back({ "properties", Properties(gameObject, gameObject) });
			object.push_back({ "transform", std::move(transform) });
			object.push_back({ "components", std::move(components) });
			return object;
		}

	private:
		template <typename T>
		const Json::Value& IdOf(const T* object) const
		{
			return m_objects.at(dynamic_cast<const void*>(object));
		}

		std::string_view m_what;
		ObjectIds m_objects;
		Id m_nextId = 0;
	};

	// Reads the game objects of level or prefab data into a level, after those that it holds, and connects their parents and
	// pointers.
	class LevelFile::Reader
	{
	public:
		// what: what the data holds, c_level or c_prefab.
		Reader(Level& level, std::string_view source, std::string_view what) :
			m_level(level),
			m_source(source),
			m_what(what),
			m_first(level.m_gameObjects.size())
		{
		}

		// The game objects of the data with their transforms and components, as part of the prefab instance if there is one.
		void ReadGameObjects(const Node& file, const std::shared_ptr<const PrefabInstance>& instance)
		{
			const Json::Array& values = file.GetArray("gameObjects");
			for (size_t i = 0; i < values.size(); i++)
			{
				const Node node(values[i], m_source, GameObjectPath(i));
				GameObject* const gameObject = m_level.CreateGameObject({});
				const Id id = Add(node, TargetOf(*gameObject));
				m_scope.gameObjects.emplace(id, m_level.m_gameObjects.size() - 1);
				m_parents.push_back({ node.GetReferenceOrNull("parent"), c_root, node.Path() });
				ReadProperties(node, TargetOf(*gameObject), m_pointers);

				const Node transform = node.Child("transform");
				const Id transformId = Add(transform, TargetOf(gameObject->transform));
				ReadProperties(transform, TargetOf(gameObject->transform), m_pointers);
				if (instance)
				{
					gameObject->m_prefabInstance = instance;
					gameObject->m_prefabId = id;
					gameObject->transform.m_prefabId = transformId;
				}

				const Json::Array& components = node.GetArray("components");
				for (size_t j = 0; j < components.size(); j++)
				{
					const Node componentNode(components[j], m_source, std::format("{}.components[{}]", node.Path(), j));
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
					Component& added = *component;
					added.m_gameObject = gameObject;
					gameObject->m_components.push_back(std::move(component));
					const Id componentId = Add(componentNode, TargetOf(added));
					ReadProperties(componentNode, TargetOf(added), m_pointers);
					if (instance)
					{
						added.m_prefabId = componentId;
					}
				}
			}
		}

		// The prefab instances that the data places, with the properties of each placement on the root of its instance.
		void ReadPlacements(const Node& file, const std::filesystem::path* assetRoot)
		{
			const Json::Value* const value = file.Find("prefabs");
			if (value == nullptr)
			{
				return;
			}
			const Json::Array* const placements = value->AsArray();
			if (placements == nullptr)
			{
				file.Fail("\"prefabs\" is not an array");
			}
			if (!placements->empty() && assetRoot == nullptr)
			{
				Fail(m_source, "prefabs", "the level places prefabs, which loading needs an asset root for");
			}
			for (size_t i = 0; i < placements->size(); i++)
			{
				const Node node((*placements)[i], m_source, std::format("prefabs[{}]", i));
				const Id id = node.GetId("id");
				if (m_scope.objects.contains(id) || m_placements.contains(id))
				{
					node.Fail(std::format("the id {} is the id of an object or a placement before it", id));
				}
				const std::string& prefab = node.GetString("prefab");
				if (const std::optional<std::string> error = FindAssetPathError(prefab))
				{
					node.Fail(std::format("the prefab path \"{}\" {}", prefab, *error));
				}
				const std::optional<Reference> parent = node.GetReferenceOrNull("parent");

				const std::filesystem::path path = AssetFilePath(*assetRoot, prefab);
				const std::vector<std::byte> data = ReadFile(path, [&](std::string_view reason)
				{
					node.Fail(std::format("cannot read the prefab file {}{}", Utf8(path), reason));
				});
				LogPrefabRead(path);
				const std::string source = PrefabSource(path);
				Reader reader(m_level, source, c_prefab);
				const size_t root = reader.ReadPrefab(data, prefab);
				for (size_t k = 0; k < reader.m_parents.size(); k++)
				{
					const bool isRoot = reader.m_first + k == root;
					m_parents.push_back({ isRoot ? parent : std::nullopt, isRoot ? c_root : reader.m_parents[k].index, node.Path() });
				}
				m_placements.emplace(id, Placement{ prefab, std::move(reader.m_scope) });

				GameObject& rootObject = *m_level.m_gameObjects[root];
				ReadProperties(node, TargetOf(rootObject), m_pointers);
				const Node transform = node.Child("transform");
				ReadProperties(transform, TargetOf(rootObject.transform), m_pointers);
			}
		}

		// Reads prefab data as an instance of the prefab at the asset path, with the parents found but not set, and returns the
		// index in the level of its root.
		size_t ReadPrefab(std::span<const std::byte> data, std::string_view prefab)
		{
			const Json::Value root = Parse(data, m_source);
			const Node file(root, m_source, "the root");
			CheckFormat(file, c_prefabFormat);
			const auto instance = std::make_shared<PrefabInstance>(PrefabInstance{ std::string(prefab), 0 });
			ReadGameObjects(file, instance);
			ResolveParents();

			std::optional<size_t> rootIndex;
			for (size_t k = 0; k < m_parents.size(); k++)
			{
				if (m_parents[k].index != c_root)
				{
					continue;
				}
				if (rootIndex)
				{
					Fail(m_source, m_parents[k].path, "the game object is a second one without a parent, but a prefab has one");
				}
				rootIndex = m_first + k;
			}
			if (!rootIndex)
			{
				Fail(m_source, "gameObjects", "no game object is without a parent, but a prefab has one");
			}
			ResolvePointers();
			instance->root = m_level.m_gameObjects[*rootIndex]->m_prefabId;
			return *rootIndex;
		}

		// Finds the parents that references name, and throws if they form a cycle.
		void ResolveParents()
		{
			std::vector<size_t> parents;
			for (PendingParent& parent : m_parents)
			{
				if (parent.reference)
				{
					parent.index = FindGameObject(*parent.reference, parent.path);
					parent.reference.reset();
				}
				parents.push_back(parent.index == c_root ? c_root : parent.index - m_first);
			}
			CheckParents(parents, m_parents, m_source);
		}

		// After ResolveParents.
		void SetParents() const
		{
			for (size_t k = 0; k < m_parents.size(); k++)
			{
				if (m_parents[k].index != c_root)
				{
					m_level.m_gameObjects[m_first + k]->transform.SetParent(&m_level.m_gameObjects[m_parents[k].index]->transform);
				}
			}
		}

		void ResolvePointers() const
		{
			for (const PendingPointer& pointer : m_pointers)
			{
				const Reference& reference = pointer.reference;
				const auto [scope, prefab] = ScopeOf(reference, "pointer", pointer.path);
				const auto found = scope.objects.find(reference.id);
				if (found == scope.objects.end())
				{
					if (reference.placement)
					{
						Fail(m_source, pointer.path, std::format("the pointer is {}, and {} is not an id in the prefab {}", ToText(reference), reference.id,
							prefab));
					}
					Fail(m_source, pointer.path, std::format("the pointer is {}, which is not an id in the {}", reference.id, m_what));
				}
				const Target& target = found->second;
				const TypeInfo& pointeeType = pointer.property->pointeeType();
				if (!target.type->IsA(pointeeType))
				{
					Fail(m_source, pointer.path, std::format("the pointer is {}, the id of a {}, which is not a {}", ToText(reference), target.type->name,
						pointeeType.name));
				}
				pointer.property->writePointer(pointer.part, Reflection::Upcast(target.object, *target.type, pointeeType));
			}
		}

	private:
		Id Add(const Node& node, const Target& target)
		{
			const Id id = node.GetId("id");
			if (!m_scope.objects.emplace(id, target).second)
			{
				node.Fail(std::format("the id {} is the id of an object before it", id));
			}
			return id;
		}

		// The objects among which the reference names one, and the asset path of their prefab if they are of a placement.
		// kind: "parent" or "pointer", for errors.
		std::pair<const Scope&, std::string_view> ScopeOf(const Reference& reference, std::string_view kind, std::string_view path) const
		{
			if (!reference.placement)
			{
				if (m_placements.contains(reference.id))
				{
					Fail(m_source, path, std::format("the {} is {}, the id of a placement and not of an object, which [{}, id] would name", kind,
						reference.id, reference.id));
				}
				return { m_scope, {} };
			}
			const auto found = m_placements.find(*reference.placement);
			if (found == m_placements.end())
			{
				Fail(m_source, path, std::format("the {} is {}, and {} is not the id of a placement", kind, ToText(reference), *reference.placement));
			}
			return { found->second.scope, found->second.prefab };
		}

		size_t FindGameObject(const Reference& reference, std::string_view path) const
		{
			const auto [scope, prefab] = ScopeOf(reference, "parent", path);
			const auto found = scope.gameObjects.find(reference.id);
			if (found == scope.gameObjects.end())
			{
				if (reference.placement)
				{
					Fail(m_source, path, std::format("the parent is {}, and {} is not the id of a game object in the prefab {}", ToText(reference),
						reference.id, prefab));
				}
				Fail(m_source, path, std::format("the parent is {}, which is not the id of a game object in the {}", reference.id, m_what));
			}
			return found->second;
		}

		Level& m_level;
		std::string_view m_source;
		std::string_view m_what;
		size_t m_first;	// The index in the level of the first game object that this reads.
		Scope m_scope;
		std::map<Id, Placement> m_placements;
		std::vector<PendingParent> m_parents;	// Of each game object that this reads, in order.
		std::vector<PendingPointer> m_pointers;
	};

	std::vector<std::byte> LevelFile::Save(const Level& level)
	{
		// Numbered as Load creates them: the game objects of the level in order, then the placements. The destroyed objects get
		// nothing, so that pointers to them are saved as null. A prefab instance is saved as a placement while its root is.
		struct SavedPlacement
		{
			const PrefabInstance* instance;
			GameObject* root;
			std::optional<Id> id;
		};
		Writer writer(c_level);
		std::vector<GameObject*> saved;
		std::vector<SavedPlacement> placements;	// In the order of the first game object of each instance.
		std::unordered_map<const PrefabInstance*, size_t> placementIndices;
		for (const std::unique_ptr<GameObject>& gameObject : level.m_gameObjects)
		{
			const bool destroyed = World::IsDestroyRequestedInHierarchy(*gameObject);
			if (const PrefabInstance* const instance = gameObject->m_prefabInstance.get())
			{
				const auto [found, added] = placementIndices.emplace(instance, placements.size());
				if (added)
				{
					placements.push_back({ instance, nullptr, std::nullopt });
				}
				if (gameObject->m_prefabId == instance->root && !destroyed)
				{
					placements[found->second].root = gameObject.get();
				}
				continue;
			}
			if (!destroyed)
			{
				saved.push_back(gameObject.get());
			}
			writer.Number(*gameObject, destroyed);
		}
		for (SavedPlacement& placement : placements)
		{
			if (placement.root != nullptr)
			{
				placement.id = writer.TakeId();
			}
		}
		for (const std::unique_ptr<GameObject>& gameObject : level.m_gameObjects)
		{
			if (gameObject->m_prefabInstance != nullptr)
			{
				const SavedPlacement& placement = placements[placementIndices.at(gameObject->m_prefabInstance.get())];
				writer.NameInPlacement(*gameObject, World::IsDestroyRequestedInHierarchy(*gameObject) ? std::nullopt : placement.id);
			}
		}

		Json::Array gameObjects;
		for (GameObject* const gameObject : saved)
		{
			gameObjects.push_back(writer.Write(*gameObject, writer.ParentOf(*gameObject)));
		}

		// shortcut: the parents are saved as they are, so after a game object of a prefab instance moved out of it, a parent inside
		// that instance can make a cycle once the prefab puts the game object back, which Load rejects; check the cycles here if
		// game code moves such game objects.
		Json::Array prefabs;
		for (const SavedPlacement& placement : placements)
		{
			if (!placement.id)
			{
				continue;
			}
			Json::Object transform;
			transform.push_back({ "properties", writer.Properties(placement.root->transform, *placement.root) });
			Json::Object entry;
			entry.push_back({ "id", *placement.id });
			entry.push_back({ "prefab", placement.instance->prefab });
			entry.push_back({ "parent", writer.ParentOf(*placement.root) });
			entry.push_back({ "properties", writer.Properties(*placement.root, *placement.root) });
			entry.push_back({ "transform", std::move(transform) });
			prefabs.push_back(std::move(entry));
		}

		Json::Object file;
		file.push_back({ "format", std::string(c_levelFormat) });
		file.push_back({ "version", c_version });
		file.push_back({ "gameObjects", std::move(gameObjects) });
		if (!prefabs.empty())
		{
			file.push_back({ "prefabs", std::move(prefabs) });
		}
		return Bytes(file);
	}

	Level& LevelFile::Load(World& world, std::span<const std::byte> data)
	{
		return Load(world, data, c_dataSource, nullptr);
	}

	Level& LevelFile::Load(World& world, std::span<const std::byte> data, const std::filesystem::path& assetRoot)
	{
		return Load(world, data, c_dataSource, &assetRoot);
	}

	Level& LevelFile::Load(World& world, std::span<const std::byte> data, std::string_view source, const std::filesystem::path* assetRoot)
	{
		const Json::Value root = Parse(data, source);
		const Node file(root, source, "the root");
		CheckFormat(file, c_levelFormat);

		// The world gets the level once all of it is read. Until then an exception deletes the level and what it holds.
		std::unique_ptr<Level> level(new Level(world));
		Reader reader(*level, source, c_level);
		reader.ReadGameObjects(file, nullptr);
		reader.ReadPlacements(file, assetRoot);
		reader.ResolveParents();
		reader.SetParents();
		reader.ResolvePointers();

		world.m_levels.push_back(std::move(level));
		return *world.m_levels.back();
	}

	void LevelFile::SaveFile(const Level& level, const std::filesystem::path& path)
	{
		WriteFile(Save(level), path, c_level);
	}

	Level& LevelFile::LoadFile(World& world, const std::filesystem::path& path)
	{
		Level& level = Load(world, ReadFile(path, [&](std::string_view reason)
		{
			throw std::runtime_error(std::format("Cannot read the level file {}{}.", Utf8(path), reason));
		}), std::format("Level file {}", Utf8(path)), nullptr);
		LogLevelRead(level, path);
		return level;
	}

	Level& LevelFile::LoadFile(World& world, const std::filesystem::path& path, const std::filesystem::path& assetRoot)
	{
		Level& level = Load(world, ReadFile(path, [&](std::string_view reason)
		{
			throw std::runtime_error(std::format("Cannot read the level file {}{}.", Utf8(path), reason));
		}), std::format("Level file {}", Utf8(path)), &assetRoot);
		LogLevelRead(level, path);
		return level;
	}

	std::vector<std::byte> LevelFile::SavePrefab(const GameObject& root)
	{
		if (World::IsDestroyRequestedInHierarchy(root))
		{
			throw std::runtime_error(std::format("Cannot save the prefab: the game object \"{}\" is destroyed.", root.name));
		}

		// The root and its descendants in the order of the level, which Instantiate keeps.
		Writer writer(c_prefab);
		std::vector<GameObject*> saved;
		for (const std::unique_ptr<GameObject>& gameObject : root.GetLevel().m_gameObjects)
		{
			if (!IsSelfOrDescendant(*gameObject, root))
			{
				continue;
			}
			const bool destroyed = World::IsDestroyRequestedInHierarchy(*gameObject);
			if (!destroyed)
			{
				if (gameObject->m_prefabInstance != nullptr)
				{
					throw std::runtime_error(std::format("Cannot save the prefab: the game object \"{}\" belongs to an instance of the prefab {}, "
						"and a prefab cannot hold prefab instances.", gameObject->name, gameObject->m_prefabInstance->prefab));
				}
				saved.push_back(gameObject.get());
			}
			writer.Number(*gameObject, destroyed);
		}

		Json::Array gameObjects;
		for (GameObject* const gameObject : saved)
		{
			gameObjects.push_back(writer.Write(*gameObject, gameObject == &root ? Json::Value() : writer.ParentOf(*gameObject)));
		}
		Json::Object file;
		file.push_back({ "format", std::string(c_prefabFormat) });
		file.push_back({ "version", c_version });
		file.push_back({ "gameObjects", std::move(gameObjects) });
		return Bytes(file);
	}

	void LevelFile::SavePrefabFile(const GameObject& root, const std::filesystem::path& path)
	{
		WriteFile(SavePrefab(root), path, c_prefab);
	}

	GameObject& LevelFile::Instantiate(Level& level, const std::filesystem::path& assetRoot, std::string_view prefab, Transform* parent)
	{
		const std::filesystem::path path = AssetFilePath(assetRoot, prefab);
		const std::vector<std::byte> data = ReadFile(path, [&](std::string_view reason)
		{
			throw std::runtime_error(std::format("Cannot read the prefab file {}{}.", Utf8(path), reason));
		});
		LogPrefabRead(path);
		const std::string source = PrefabSource(path);

		// Until the copy is complete, an exception removes the game objects that it added, which nothing else points to yet.
		struct Rollback
		{
			std::vector<std::unique_ptr<GameObject>>& gameObjects;
			size_t kept;
			~Rollback()
			{
				gameObjects.erase(gameObjects.begin() + static_cast<ptrdiff_t>(kept), gameObjects.end());
			}
		} rollback{ level.m_gameObjects, level.m_gameObjects.size() };

		Reader reader(level, source, c_prefab);
		GameObject& root = *level.m_gameObjects[reader.ReadPrefab(data, prefab)];
		reader.SetParents();
		rollback.kept = level.m_gameObjects.size();
		root.transform.SetParent(parent);
		return root;
	}
}
