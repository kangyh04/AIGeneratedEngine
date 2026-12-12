// JSON of reflected scene objects, shared by LevelFile and WorldSnapshot: the members of a list (PROPERTY() or STATE()) under the
// class that declares them and their names, references between objects by id, and a reader of the data whose errors name where
// in it they are.
#pragma once

#include "GameObject.h"

#include "..\Json\Json.h"

#include <array>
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

		// The member with this name in the list of the class named className, which is `type` or one of its parents, and that
		// class. nullptr for both if there is none.
		inline std::pair<const PropertyInfo*, const TypeInfo*> FindProperty(const TypeInfo& type, MemberList list, std::string_view className,
			std::string_view name)
		{
			for (const TypeInfo* declaring = &type; declaring != nullptr; declaring = declaring->parent)
			{
				if (declaring->name != className)
				{
					continue;
				}
				for (const PropertyInfo& property : declaring->*list)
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

		template <typename T>
		void SetIfPresent(T& property, const std::optional<T>& value)
		{
			if (value)
			{
				property = *value;
			}
		}

#pragma warning(push)
#pragma warning(error : 4062)

		// Sets the member to the value if the value can be one of its type. path: of the value in the data, for errors.
		inline void ReadValue(const Json::Value& value, const PropertyInfo& property, void* part, std::vector<PendingPointer>& pointers,
			std::string path)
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
					pointers.push_back({ &property, part, *reference, std::move(path) });
				}
				break;
			}
		}

#pragma warning(pop)

		// Reads the member of the node named `member`, which the list wrote (WriteProperties).
		inline void ReadProperties(const Node& node, std::string_view member, MemberList list, const Target& target,
			std::vector<PendingPointer>& pointers)
		{
			const Node properties = node.Child(member);
			for (const Json::Member& classMember : properties.Members())
			{
				const Json::Object* const values = classMember.value.AsObject();
				if (values == nullptr)
				{
					properties.Fail(std::format("\"{}\" is not an object", classMember.name));
				}
				for (const Json::Member& valueMember : *values)
				{
					const auto [property, declaring] = FindProperty(*target.type, list, classMember.name, valueMember.name);
					if (property != nullptr)
					{
						ReadValue(valueMember.value, *property, Reflection::Upcast(target.object, *target.type, *declaring), pointers,
							std::format("{}.{}[\"{}\"].{}", node.Path(), member, classMember.name, property->name));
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
