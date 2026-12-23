// JSON of reflected scene objects, shared by LevelFile and WorldSnapshot: the members of a list (PROPERTY() or STATE()) under the
// class that declares them and their names, references between objects by id, and a reader of the data whose errors name where
// in it they are.
#pragma once

#include "GameObject.h"

#include "..\Json\Json.h"

#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Scene
{
	// A copy of a prefab in a level, which its game objects share.
	struct PrefabInstance
	{
		std::string prefab;	// The asset path of the prefab file.
		uint64_t root;		// The id in the prefab of its game object without a parent.
	};

	namespace Data
	{
		using Reflection::PropertyInfo;
		using Reflection::PropertyType;
		using Reflection::TypeInfo;

		using Id = uint64_t;

		// Which members of each class: &TypeInfo::properties or &TypeInfo::states.
		using MemberList = std::span<const PropertyInfo> TypeInfo::*;

		// The class of this name, which is `type` or one of its parents. nullptr if there is none.
		inline const TypeInfo* FindClass(const TypeInfo& type, std::string_view name)
		{
			const TypeInfo* declaring = &type;
			while (declaring != nullptr && declaring->name != name)
			{
				declaring = declaring->parent;
			}
			return declaring;
		}

		// The member with this name in the list of the class itself. nullptr if there is none.
		inline const PropertyInfo* FindProperty(const TypeInfo& declaring, MemberList list, std::string_view name)
		{
			for (const PropertyInfo& property : declaring.*list)
			{
				if (property.name == name)
				{
					return &property;
				}
			}
			return nullptr;
		}

		inline std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		// ------------------------------------------------------------------------------------------------------------ Save

		// How the data names every object by its complete object, which readPointer returns: its id, the reference of an object
		// of a prefab instance in a level, or null for one that is not saved, to which pointers are saved as null.
		using ObjectIds = std::unordered_map<const void*, Json::Value>;

		// what: what is saved, like "level".
		[[noreturn]] inline void FailToSave(std::string_view what, const TypeInfo& declaring, const PropertyInfo& property, const GameObject& owner,
			std::string_view reason)
		{
			throw std::runtime_error(std::format("Cannot save the {}: the property {}::{} of the game object \"{}\" {}.", what, declaring.name,
				property.name, owner.name, reason));
		}

// A type added to PropertyType then fails to build here until WriteValue and ReadValue take it.
#pragma warning(push)
#pragma warning(error : 4062)

		inline Json::Value WriteValue(const PropertyInfo& property, void* part, const ObjectIds& objects, std::string_view what,
			const TypeInfo& declaring, const GameObject& owner)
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
			// A value of a type before Pointer.
			const auto write = [&]<typename T>(const T& value) -> Json::Value
			{
				if constexpr (std::is_same_v<T, float>) return number(value);
				else if constexpr (std::is_same_v<T, Math::Vector2>) return numbers({ value.x, value.y });
				else if constexpr (std::is_same_v<T, Math::Vector3>) return numbers({ value.x, value.y, value.z });
				else if constexpr (std::is_same_v<T, Math::Vector4> || std::is_same_v<T, Math::Quaternion>) return numbers({ value.x, value.y, value.z, value.w });
				else return value;
			};
			const auto writeArray = [&]<typename T>(const std::vector<T>& values) -> Json::Value
			{
				Json::Array array;
				array.reserve(values.size());
				for (const T& element : values)
				{
					array.push_back(write(element));
				}
				return array;
			};

			Json::Value value;
			switch (property.type)
			{
			case PropertyType::Bool:
				value = write(property.Value<bool>(part));
				break;
			case PropertyType::Int32:
				value = write(property.Value<int32_t>(part));
				break;
			case PropertyType::UInt32:
				value = write(property.Value<uint32_t>(part));
				break;
			case PropertyType::Float:
				value = write(property.Value<float>(part));
				break;
			case PropertyType::Vector2:
				value = write(property.Value<Math::Vector2>(part));
				break;
			case PropertyType::Vector3:
				value = write(property.Value<Math::Vector3>(part));
				break;
			case PropertyType::Vector4:
				value = write(property.Value<Math::Vector4>(part));
				break;
			case PropertyType::Quaternion:
				value = write(property.Value<Math::Quaternion>(part));
				break;
			case PropertyType::String:
				value = write(property.Value<std::string>(part));
				break;
			case PropertyType::Array:
				switch (property.element)
				{
				case PropertyType::Bool:
					value = writeArray(property.Value<std::vector<bool>>(part));
					break;
				case PropertyType::Int32:
					value = writeArray(property.Value<std::vector<int32_t>>(part));
					break;
				case PropertyType::UInt32:
					value = writeArray(property.Value<std::vector<uint32_t>>(part));
					break;
				case PropertyType::Float:
					value = writeArray(property.Value<std::vector<float>>(part));
					break;
				case PropertyType::Vector2:
					value = writeArray(property.Value<std::vector<Math::Vector2>>(part));
					break;
				case PropertyType::Vector3:
					value = writeArray(property.Value<std::vector<Math::Vector3>>(part));
					break;
				case PropertyType::Vector4:
					value = writeArray(property.Value<std::vector<Math::Vector4>>(part));
					break;
				case PropertyType::Quaternion:
					value = writeArray(property.Value<std::vector<Math::Quaternion>>(part));
					break;
				case PropertyType::String:
					value = writeArray(property.Value<std::vector<std::string>>(part));
					break;
				case PropertyType::Pointer:
				case PropertyType::Array:
					assert(false && "arrays hold the types before Pointer");
					break;
				}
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

#pragma warning(pop)

		// An object with a member for every class of the object whose list is not empty, named after the class.
		template <typename T>
		Json::Value WriteProperties(T& object, MemberList list, const ObjectIds& objects, std::string_view what, const GameObject& owner)
		{
			Json::Object classes;
			for (const TypeInfo* declaring = &object.GetType(); declaring != nullptr; declaring = declaring->parent)
			{
				if ((declaring->*list).empty())
				{
					continue;
				}
				void* const part = Reflection::PartOf(object, *declaring);
				Json::Object values;
				for (const PropertyInfo& property : declaring->*list)
				{
					values.push_back({ std::string(property.name), WriteValue(property, part, objects, what, *declaring, owner) });
				}
				classes.push_back({ std::string(declaring->name), std::move(values) });
			}
			return classes;
		}

		inline std::vector<std::byte> Bytes(const Json::Value& file)
		{
			const std::string text = Json::Write(file);
			const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
			return std::vector<std::byte>(bytes.begin(), bytes.end());
		}

		// ------------------------------------------------------------------------------------------------------------ Load

		// source: names the data, like a file. where: the path in the data, like gameObjects[2].transform.
		[[noreturn]] inline void Fail(std::string_view source, std::string_view where, std::string_view message)
		{
			throw std::runtime_error(std::format("{}, {}: {}.", source, where, message));
		}

		// An object named by data: its id, or with a placement, its id in the prefab of the prefab instance of that placement.
		struct Reference
		{
			std::optional<Id> placement;
			Id id;
		};

		inline std::string ToText(const Reference& reference)
		{
			return reference.placement ? std::format("[{}, {}]", *reference.placement, reference.id) : std::format("{}", reference.id);
		}

		// The reference that the value is, if it is one.
		inline std::optional<Reference> AsReference(const Json::Value& value)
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
			std::string_view Source() const { return m_source; }
			const Json::Object& Members() const { return *m_value.AsObject(); }

			[[noreturn]] void Fail(std::string_view message) const
			{
				Data::Fail(m_source, m_path, message);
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

			bool GetBool(std::string_view name) const
			{
				return Expect(Get(name).AsBool(), name, "true or false");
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

		// An object that a pointer can point to.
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

		// A pointer member, set once all objects of the data exist.
		struct PendingPointer
		{
			const PropertyInfo* property;
			void* part;		// Of the class that declares the member.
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

		// Whether there is a value.
		template <typename T>
		bool SetIfPresent(T& property, std::optional<T> value)
		{
			if (value)
			{
				property = std::move(*value);
			}
			return value.has_value();
		}

		// The value of a type before Pointer that the JSON can be. Nothing for another value.
		template <typename T>
		std::optional<T> ReadElement(const Json::Value& value)
		{
			if constexpr (std::is_same_v<T, bool>)
			{
				const bool* const boolean = value.AsBool();
				return boolean != nullptr ? std::optional<T>(*boolean) : std::nullopt;
			}
			else if constexpr (std::is_same_v<T, std::string>)
			{
				const std::string* const text = value.AsString();
				return text != nullptr ? std::optional<T>(*text) : std::nullopt;
			}
			else if constexpr (std::is_same_v<T, Math::Vector2>)
			{
				const std::optional<std::array<float, 2>> floats = Floats<2>(value);
				return floats ? std::optional<T>(T{ (*floats)[0], (*floats)[1] }) : std::nullopt;
			}
			else if constexpr (std::is_same_v<T, Math::Vector3>)
			{
				const std::optional<std::array<float, 3>> floats = Floats<3>(value);
				return floats ? std::optional<T>(T{ (*floats)[0], (*floats)[1], (*floats)[2] }) : std::nullopt;
			}
			else if constexpr (std::is_same_v<T, Math::Vector4> || std::is_same_v<T, Math::Quaternion>)
			{
				const std::optional<std::array<float, 4>> floats = Floats<4>(value);
				return floats ? std::optional<T>(T{ (*floats)[0], (*floats)[1], (*floats)[2], (*floats)[3] }) : std::nullopt;
			}
			else
			{
				return value.AsNumber<T>();
			}
		}

		// The values if the JSON is an array of values that each can be a T. Nothing otherwise, also for one element that cannot.
		template <typename T>
		std::optional<std::vector<T>> ReadArray(const Json::Value& value)
		{
			const Json::Array* const array = value.AsArray();
			if (array == nullptr)
			{
				return std::nullopt;
			}
			std::vector<T> values;
			values.reserve(array->size());
			for (const Json::Value& element : *array)
			{
				std::optional<T> read = ReadElement<T>(element);
				if (!read)
				{
					return std::nullopt;
				}
				values.push_back(std::move(*read));
			}
			return values;
		}

#pragma warning(push)
#pragma warning(error : 4062)

		// The values that ReadElement takes for a type before Pointer, or that ReadValue takes for a pointer.
		inline std::string_view KindOf(PropertyType type)
		{
			switch (type)
			{
			case PropertyType::Bool:
				return "true or false";
			case PropertyType::Int32:
				return "an integer from -2147483648 to 2147483647 without a fraction or an exponent";
			case PropertyType::UInt32:
				return "an integer from 0 to 4294967295 without a fraction or an exponent";
			case PropertyType::Float:
				return "a number in the range of a float";
			case PropertyType::Vector2:
				return "an array of 2 numbers";
			case PropertyType::Vector3:
				return "an array of 3 numbers";
			case PropertyType::Vector4:
			case PropertyType::Quaternion:
				return "an array of 4 numbers";
			case PropertyType::String:
				return "a string";
			case PropertyType::Pointer:
				return "an id, an array of two ids or null";
			case PropertyType::Array:
				assert(false && "arrays hold the types before Pointer");
				break;
			}
			return {};
		}

		// Sets the member to the value if the value can be one of its type, and returns whether it can. path: of the value in the
		// data, for errors.
		inline bool ReadValue(const Json::Value& value, const PropertyInfo& property, void* part, std::vector<PendingPointer>& pointers,
			const std::string& path)
		{
			const auto read = [&]<typename T>()
			{
				return SetIfPresent(property.Value<T>(part), ReadElement<T>(value));
			};
			const auto readArray = [&]<typename T>()
			{
				return SetIfPresent(property.Value<std::vector<T>>(part), ReadArray<T>(value));
			};
			switch (property.type)
			{
			case PropertyType::Bool:
				return read.template operator()<bool>();
			case PropertyType::Int32:
				return read.template operator()<int32_t>();
			case PropertyType::UInt32:
				return read.template operator()<uint32_t>();
			case PropertyType::Float:
				return read.template operator()<float>();
			case PropertyType::Vector2:
				return read.template operator()<Math::Vector2>();
			case PropertyType::Vector3:
				return read.template operator()<Math::Vector3>();
			case PropertyType::Vector4:
				return read.template operator()<Math::Vector4>();
			case PropertyType::Quaternion:
				return read.template operator()<Math::Quaternion>();
			case PropertyType::String:
				return read.template operator()<std::string>();
			case PropertyType::Array:
				switch (property.element)
				{
				case PropertyType::Bool:
					return readArray.template operator()<bool>();
				case PropertyType::Int32:
					return readArray.template operator()<int32_t>();
				case PropertyType::UInt32:
					return readArray.template operator()<uint32_t>();
				case PropertyType::Float:
					return readArray.template operator()<float>();
				case PropertyType::Vector2:
					return readArray.template operator()<Math::Vector2>();
				case PropertyType::Vector3:
					return readArray.template operator()<Math::Vector3>();
				case PropertyType::Vector4:
					return readArray.template operator()<Math::Vector4>();
				case PropertyType::Quaternion:
					return readArray.template operator()<Math::Quaternion>();
				case PropertyType::String:
					return readArray.template operator()<std::string>();
				case PropertyType::Pointer:
				case PropertyType::Array:
					assert(false && "arrays hold the types before Pointer");
					break;
				}
				break;
			case PropertyType::Pointer:
				if (value.IsNull())
				{
					property.writePointer(part, nullptr);
					return true;
				}
				if (const std::optional<Reference> reference = AsReference(value))
				{
					pointers.push_back({ &property, part, *reference, path });
					return true;
				}
				break;
			}
			return false;
		}

#pragma warning(pop)

		// Reads the member of the node named `member`, which the list wrote (WriteProperties). Skips the classes and the members
		// that the target does not have and the values that a member cannot hold, and calls onSkip for each with a line of text that
		// says where it is and why.
		template <typename TOnSkip>
		void ReadProperties(const Node& node, std::string_view member, MemberList list, const Target& target,
			std::vector<PendingPointer>& pointers, TOnSkip onSkip)
		{
			const auto skip = [&](std::string_view where, std::string_view reason)
			{
				onSkip(std::format("{}, {}: skipped, {}.", node.Source(), where, reason));
			};
			const Node properties = node.Child(member);
			for (const Json::Member& classMember : properties.Members())
			{
				const Json::Object* const values = classMember.value.AsObject();
				if (values == nullptr)
				{
					properties.Fail(std::format("\"{}\" is not an object", classMember.name));
				}
				const std::string classPath = std::format("{}.{}[\"{}\"]", node.Path(), member, classMember.name);
				const TypeInfo* const declaring = FindClass(*target.type, classMember.name);
				if (declaring == nullptr)
				{
					skip(classPath, std::format("{} has no class of this name, itself or a parent", target.type->name));
					continue;
				}
				for (const Json::Member& valueMember : *values)
				{
					const std::string path = std::format("{}.{}", classPath, valueMember.name);
					const PropertyInfo* const property = FindProperty(*declaring, list, valueMember.name);
					if (property == nullptr)
					{
						skip(path, std::format("{} has no property of this name", declaring->name));
					}
					else if (!ReadValue(valueMember.value, *property, Reflection::Upcast(target.object, *target.type, *declaring), pointers, path))
					{
						const bool isArray = property->type == PropertyType::Array;
						skip(path, std::format("the value is not {}{}", isArray ? "an array with every element " : "",
							KindOf(isArray ? property->element : property->type)));
					}
				}
			}
		}

		constexpr size_t c_root = std::numeric_limits<size_t>::max();	// The parent of a root.

		// Throws if the parents form a cycle. Every parent is the index of a game object or c_root. pathOf(index) gives the path in
		// the data of the game object at the index.
		template <typename TPathOf>
		void CheckParents(const std::vector<size_t>& parents, TPathOf pathOf, std::string_view source)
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
					Fail(source, pathOf(current), "the game object is its own ancestor");
				}
				for (const size_t visited : path)
				{
					visits[visited] = Visit::Done;
				}
				path.clear();
			}
		}

		inline Json::Value Parse(std::span<const std::byte> data, std::string_view source)
		{
			return Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), source);
		}

		inline void CheckFormat(const Node& file, std::string_view format, uint32_t version)
		{
			if (file.GetString("format") != format)
			{
				file.Fail(std::format("the format is not \"{}\"", format));
			}
			const std::optional<uint32_t> found = file.Get("version").AsNumber<uint32_t>();
			if (found != version)
			{
				file.Fail(found ? std::format("the version is {} instead of {}", *found, version) : std::format("the version is not {}", version));
			}
		}
	}
}
