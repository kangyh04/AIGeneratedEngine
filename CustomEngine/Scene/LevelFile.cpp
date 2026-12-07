#include "LevelFile.h"

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstdint>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

// A type added to PropertyType then fails to build here until WriteValue, ReadValue and the type check in ReadProperties take it.
#pragma warning(error : 4062)

// The data, little endian:
//   identifier "CELV", version (uint32)
//   game object count (uint32), and for every game object:
//     parent (uint32): the index of a game object, or c_none for a root
//     properties of the game object, properties of its transform
//     component count (uint32), and for every component: type name (string), properties
//   properties: count (uint32), and for every property: class name (string), property name (string),
//     type (uint8, Reflection::PropertyType), value size in bytes (uint32), value
//   string: byte count (uint32), UTF-8 bytes
//   value: Bool 1 byte, 0 or 1. Int32, UInt32 and Float 4 bytes. Vector2/3/4 and Quaternion their floats, x first. String a
//     string. Pointer (uint32) the index of an object, or c_none for nullptr
// The objects are numbered in order: every game object, then its transform, then its components.

namespace Scene
{
	namespace
	{
		using Reflection::PropertyInfo;
		using Reflection::PropertyType;
		using Reflection::TypeInfo;

		constexpr std::array c_identifier = { std::byte{ 'C' }, std::byte{ 'E' }, std::byte{ 'L' }, std::byte{ 'V' } };
		constexpr size_t c_versionOffset = c_identifier.size();
		constexpr uint32_t c_version = 1;
		constexpr uint32_t c_none = std::numeric_limits<uint32_t>::max();

		[[noreturn]] void Fail(size_t offset, std::string_view message)
		{
			throw std::runtime_error(std::format("Level data, byte {}: {}.", offset, message));
		}

		// Reads the data, and throws instead of reading past its end.
		class Reader
		{
		public:
			Reader(std::span<const std::byte> data, size_t offset) : m_data(data), m_offset(offset) {}

			size_t Offset() const { return m_offset; }
			bool AtEnd() const { return m_data.empty(); }

			std::span<const std::byte> Take(size_t count, std::string_view what)
			{
				if (count > m_data.size())
				{
					Fail(m_offset, std::format("{} needs {} bytes, but {} are left", what, count, m_data.size()));
				}
				const std::span<const std::byte> taken = m_data.first(count);
				m_data = m_data.subspan(count);
				m_offset += count;
				return taken;
			}

			// The next count bytes, to be read on their own.
			Reader Part(size_t count, std::string_view what)
			{
				const size_t offset = m_offset;
				return Reader(Take(count, what), offset);
			}

			uint8_t UInt8() { return std::to_integer<uint8_t>(Take(1, "a byte")[0]); }

			uint32_t UInt32()
			{
				uint32_t value = 0;
				const std::span<const std::byte> bytes = Take(sizeof(value), "a number");
				for (size_t i = 0; i < bytes.size(); i++)
				{
					value |= std::to_integer<uint32_t>(bytes[i]) << (CHAR_BIT * i);
				}
				return value;
			}

			float Float() { return std::bit_cast<float>(UInt32()); }

			std::string String()
			{
				const std::span<const std::byte> bytes = Take(UInt32(), "a string");
				return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
			}

		private:
			std::span<const std::byte> m_data;	// What is left.
			size_t m_offset;					// Of the first byte of m_data in the whole data.
		};

		// Also keeps counts and indices below c_none, which stands for no object.
		uint32_t ToUInt32(size_t count, std::string_view what)
		{
			if (count >= c_none)
			{
				throw std::runtime_error(std::format("Cannot save the level: {} {} are too many.", count, what));
			}
			return static_cast<uint32_t>(count);
		}

		class Writer
		{
		public:
			void Bytes(std::span<const std::byte> bytes) { m_bytes.insert(m_bytes.end(), bytes.begin(), bytes.end()); }
			void UInt8(uint8_t value) { m_bytes.push_back(std::byte{ value }); }
			void UInt32(uint32_t value) { Bytes(LittleEndian(value)); }

			void Floats(std::initializer_list<float> values)
			{
				for (const float value : values)
				{
					UInt32(std::bit_cast<uint32_t>(value));
				}
			}

			void String(std::string_view text)
			{
				UInt32(ToUInt32(text.size(), "bytes of a string"));
				Bytes(std::as_bytes(std::span(text)));
			}

			// Writes a size that EndSize sets to the number of bytes written after it.
			size_t BeginSize()
			{
				UInt32(0);
				return m_bytes.size();
			}

			void EndSize(size_t start)
			{
				std::ranges::copy(LittleEndian(ToUInt32(m_bytes.size() - start, "bytes of a value")), m_bytes.begin() + (start - sizeof(uint32_t)));
			}

			std::vector<std::byte> Take() { return std::move(m_bytes); }

		private:
			static std::array<std::byte, sizeof(uint32_t)> LittleEndian(uint32_t value)
			{
				std::array<std::byte, sizeof(uint32_t)> bytes;
				for (size_t i = 0; i < bytes.size(); i++)
				{
					bytes[i] = static_cast<std::byte>(value >> (CHAR_BIT * i));
				}
				return bytes;
			}

			std::vector<std::byte> m_bytes;
		};

		// ------------------------------------------------------------------------------------------------------------ Save

		// The index of every object of the level by its complete object, which readPointer returns. c_none for a destroyed one.
		using ObjectIndices = std::unordered_map<const void*, uint32_t>;

		void WriteValue(Writer& writer, const PropertyInfo& property, void* part, const ObjectIndices& objects, const TypeInfo& declaring,
			const GameObject& owner)
		{
			switch (property.type)
			{
			case PropertyType::Bool:
				writer.UInt8(property.Value<bool>(part) ? 1 : 0);
				break;
			case PropertyType::Int32:
				writer.UInt32(std::bit_cast<uint32_t>(property.Value<int32_t>(part)));
				break;
			case PropertyType::UInt32:
				writer.UInt32(property.Value<uint32_t>(part));
				break;
			case PropertyType::Float:
				writer.Floats({ property.Value<float>(part) });
				break;
			case PropertyType::Vector2:
			{
				const Math::Vector2& value = property.Value<Math::Vector2>(part);
				writer.Floats({ value.x, value.y });
				break;
			}
			case PropertyType::Vector3:
			{
				const Math::Vector3& value = property.Value<Math::Vector3>(part);
				writer.Floats({ value.x, value.y, value.z });
				break;
			}
			case PropertyType::Vector4:
			{
				const Math::Vector4& value = property.Value<Math::Vector4>(part);
				writer.Floats({ value.x, value.y, value.z, value.w });
				break;
			}
			case PropertyType::Quaternion:
			{
				const Math::Quaternion& value = property.Value<Math::Quaternion>(part);
				writer.Floats({ value.x, value.y, value.z, value.w });
				break;
			}
			case PropertyType::String:
				writer.String(property.Value<std::string>(part));
				break;
			case PropertyType::Pointer:
			{
				const void* const pointee = property.readPointer(part);
				uint32_t index = c_none;
				if (pointee != nullptr)
				{
					const auto found = objects.find(pointee);
					if (found == objects.end())
					{
						throw std::runtime_error(std::format("Cannot save the level: the pointer {}::{} of the game object \"{}\" points to "
							"something that is not in the level.", declaring.name, property.name, owner.name));
					}
					index = found->second;
				}
				writer.UInt32(index);
				break;
			}
			}
		}

		template <typename T>
		void WriteProperties(Writer& writer, T& object, const ObjectIndices& objects, const GameObject& owner)
		{
			const TypeInfo& type = object.GetType();
			size_t count = 0;
			for (const TypeInfo* declaring = &type; declaring != nullptr; declaring = declaring->parent)
			{
				count += declaring->properties.size();
			}
			writer.UInt32(ToUInt32(count, "properties"));

			for (const TypeInfo* declaring = &type; declaring != nullptr; declaring = declaring->parent)
			{
				void* const part = Reflection::PartOf(object, *declaring);
				for (const PropertyInfo& property : declaring->properties)
				{
					writer.String(declaring->name);
					writer.String(property.name);
					writer.UInt8(static_cast<uint8_t>(property.type));
					const size_t start = writer.BeginSize();
					WriteValue(writer, property, part, objects, *declaring, owner);
					writer.EndSize(start);
				}
			}
		}

		// ------------------------------------------------------------------------------------------------------------ Load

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
			size_t offset;	// Of the index in the data.
			uint32_t index;
		};

		struct Parent
		{
			uint32_t index;	// Of a game object, or c_none.
			size_t offset;	// Of the index in the data.
		};

		// Reads a value of the type of the property into it. The value has to take all of `value`.
		void ReadValue(Reader& value, const PropertyInfo& property, void* part, std::vector<PendingPointer>& pointers)
		{
			switch (property.type)
			{
			case PropertyType::Bool:
			{
				const size_t offset = value.Offset();
				const uint8_t byte = value.UInt8();
				if (byte > 1)
				{
					Fail(offset, std::format("the bool {} is {} instead of 0 or 1", property.name, byte));
				}
				property.Value<bool>(part) = byte == 1;
				break;
			}
			case PropertyType::Int32:
				property.Value<int32_t>(part) = std::bit_cast<int32_t>(value.UInt32());
				break;
			case PropertyType::UInt32:
				property.Value<uint32_t>(part) = value.UInt32();
				break;
			case PropertyType::Float:
				property.Value<float>(part) = value.Float();
				break;
			// The elements of a braced list are read in order.
			case PropertyType::Vector2:
				property.Value<Math::Vector2>(part) = { value.Float(), value.Float() };
				break;
			case PropertyType::Vector3:
				property.Value<Math::Vector3>(part) = { value.Float(), value.Float(), value.Float() };
				break;
			case PropertyType::Vector4:
				property.Value<Math::Vector4>(part) = { value.Float(), value.Float(), value.Float(), value.Float() };
				break;
			case PropertyType::Quaternion:
				property.Value<Math::Quaternion>(part) = { value.Float(), value.Float(), value.Float(), value.Float() };
				break;
			case PropertyType::String:
				property.Value<std::string>(part) = value.String();
				break;
			case PropertyType::Pointer:
				pointers.push_back({ &property, part, value.Offset(), value.UInt32() });
				break;
			}
			if (!value.AtEnd())
			{
				Fail(value.Offset(), std::format("the value of {} is longer than its type", property.name));
			}
		}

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

		void ReadProperties(Reader& reader, const Target& target, std::vector<PendingPointer>& pointers)
		{
			const uint32_t count = reader.UInt32();
			for (uint32_t i = 0; i < count; i++)
			{
				const std::string className = reader.String();
				const std::string name = reader.String();
				const size_t typeOffset = reader.Offset();
				const uint8_t type = reader.UInt8();
				// Pointer is the last PropertyType.
				if (type > static_cast<uint8_t>(PropertyType::Pointer))
				{
					Fail(typeOffset, std::format("the property {}::{} has the unknown type {}", className, name, type));
				}
				Reader value = reader.Part(reader.UInt32(), "a value");
				const auto [property, declaring] = FindProperty(*target.type, className, name);
				if (property != nullptr && property->type == static_cast<PropertyType>(type))
				{
					ReadValue(value, *property, Reflection::Upcast(target.object, *target.type, *declaring), pointers);
				}
			}
		}

		// Throws if the parents form a cycle. Every index is a game object or c_none.
		void CheckParents(const std::vector<Parent>& parents)
		{
			enum class Visit : uint8_t
			{
				NotYet,
				OnPath,	// An ancestor of the game object that the walk started from.
				Done,	// Reaches a root.
			};
			std::vector<Visit> visits(parents.size(), Visit::NotYet);
			std::vector<uint32_t> path;
			for (uint32_t start = 0; start < parents.size(); start++)
			{
				uint32_t current = start;
				while (current != c_none && visits[current] == Visit::NotYet)
				{
					visits[current] = Visit::OnPath;
					path.push_back(current);
					current = parents[current].index;
				}
				if (current != c_none && visits[current] == Visit::OnPath)
				{
					Fail(parents[current].offset, std::format("the game object {} is its own ancestor", current));
				}
				for (const uint32_t visited : path)
				{
					visits[visited] = Visit::Done;
				}
				path.clear();
			}
		}

		void ResolvePointers(const std::vector<PendingPointer>& pointers, const std::vector<Target>& objects)
		{
			for (const PendingPointer& pointer : pointers)
			{
				void* pointee = nullptr;
				if (pointer.index != c_none)
				{
					if (pointer.index >= objects.size())
					{
						Fail(pointer.offset, std::format("the pointer {} points to the object {}, but the level has {} objects",
							pointer.property->name, pointer.index, objects.size()));
					}
					const Target& target = objects[pointer.index];
					const TypeInfo& pointeeType = pointer.property->pointeeType();
					if (!target.type->IsA(pointeeType))
					{
						Fail(pointer.offset, std::format("the pointer {} points to the object {}, a {}, which is not a {}",
							pointer.property->name, pointer.index, target.type->name, pointeeType.name));
					}
					pointee = Reflection::Upcast(target.object, *target.type, pointeeType);
				}
				pointer.property->writePointer(pointer.part, pointee);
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
		// Numbered as Load creates them. The destroyed ones get c_none, so that pointers to them are saved as nullptr.
		ObjectIndices objects;
		std::unordered_map<const GameObject*, uint32_t> gameObjects;
		std::vector<GameObject*> saved;
		size_t objectCount = 0;
		const auto number = [&](const void* object, bool destroyed)
		{
			objects.emplace(object, destroyed ? c_none : ToUInt32(objectCount++, "objects"));
		};
		for (const std::unique_ptr<GameObject>& gameObject : level.m_gameObjects)
		{
			const bool destroyed = World::IsDestroyRequestedInHierarchy(*gameObject);
			if (!destroyed)
			{
				gameObjects.emplace(gameObject.get(), ToUInt32(saved.size(), "game objects"));
				saved.push_back(gameObject.get());
			}
			number(dynamic_cast<const void*>(gameObject.get()), destroyed);
			number(dynamic_cast<const void*>(&gameObject->transform), destroyed);
			for (const std::unique_ptr<Component>& component : gameObject->m_components)
			{
				number(dynamic_cast<const void*>(component.get()), destroyed || component->m_destroyRequested);
			}
		}

		Writer writer;
		writer.Bytes(c_identifier);
		writer.UInt32(c_version);
		writer.UInt32(ToUInt32(saved.size(), "game objects"));
		for (GameObject* const gameObject : saved)
		{
			uint32_t parent = c_none;
			if (const Transform* const parentTransform = gameObject->transform.GetParent())
			{
				const auto found = gameObjects.find(&parentTransform->GetGameObject());
				if (found == gameObjects.end())
				{
					throw std::runtime_error(std::format("Cannot save the level: the parent of the game object \"{}\" is not in the level.",
						gameObject->name));
				}
				parent = found->second;
			}
			writer.UInt32(parent);
			WriteProperties(writer, *gameObject, objects, *gameObject);
			WriteProperties(writer, gameObject->transform, objects, *gameObject);

			const auto isKept = [](const std::unique_ptr<Component>& component) { return !component->m_destroyRequested; };
			writer.UInt32(ToUInt32(static_cast<size_t>(std::ranges::count_if(gameObject->m_components, isKept)), "components"));
			for (const std::unique_ptr<Component>& component : gameObject->m_components)
			{
				if (!isKept(component))
				{
					continue;
				}
				const TypeInfo& type = component->GetType();
				if (type.create == nullptr)
				{
					throw std::runtime_error(std::format("Cannot save the level: the component {} of the game object \"{}\" has no public "
						"default constructor, which loading needs.", type.name, gameObject->name));
				}
				writer.String(type.name);
				WriteProperties(writer, *component, objects, *gameObject);
			}
		}
		return writer.Take();
	}

	Level& LevelFile::Load(World& world, std::span<const std::byte> data)
	{
		Reader reader(data, 0);
		if (!std::ranges::equal(reader.Take(c_identifier.size(), "the identifier"), c_identifier))
		{
			Fail(0, "the data does not start with the identifier of a level");
		}
		const uint32_t version = reader.UInt32();
		if (version != c_version)
		{
			Fail(c_versionOffset, std::format("the version is {} instead of {}", version, c_version));
		}

		// The world gets the level once all of it is read. Until then an exception deletes the level and what it holds.
		std::unique_ptr<Level> level(new Level(world));
		std::vector<Parent> parents;
		std::vector<Target> objects;
		std::vector<PendingPointer> pointers;
		const uint32_t gameObjectCount = reader.UInt32();
		for (uint32_t i = 0; i < gameObjectCount; i++)
		{
			const size_t parentOffset = reader.Offset();
			const uint32_t parent = reader.UInt32();
			if (parent != c_none && parent >= gameObjectCount)
			{
				Fail(parentOffset, std::format("the parent of the game object {} is {}, but the level has {} game objects", i, parent,
					gameObjectCount));
			}
			parents.push_back({ parent, parentOffset });

			GameObject* const gameObject = level->CreateGameObject({});
			objects.push_back(TargetOf(*gameObject));
			ReadProperties(reader, objects.back(), pointers);
			objects.push_back(TargetOf(gameObject->transform));
			ReadProperties(reader, objects.back(), pointers);

			const uint32_t componentCount = reader.UInt32();
			for (uint32_t j = 0; j < componentCount; j++)
			{
				const size_t typeOffset = reader.Offset();
				const std::string typeName = reader.String();
				const TypeInfo* const type = Reflection::FindType(typeName);
				if (type == nullptr)
				{
					Fail(typeOffset, std::format("there is no type {}", typeName));
				}
				if (!type->IsA(Component::StaticType()))
				{
					Fail(typeOffset, std::format("{} is not a component", typeName));
				}
				if (type->create == nullptr)
				{
					Fail(typeOffset, std::format("the component {} has no public default constructor", typeName));
				}
				std::unique_ptr<Component> component = type->Create<Component>();
				component->m_gameObject = gameObject;
				objects.push_back(TargetOf(*component));
				gameObject->m_components.push_back(std::move(component));
				ReadProperties(reader, objects.back(), pointers);
			}
		}

		CheckParents(parents);
		for (size_t i = 0; i < parents.size(); i++)
		{
			if (parents[i].index != c_none)
			{
				level->m_gameObjects[i]->transform.SetParent(&level->m_gameObjects[parents[i].index]->transform);
			}
		}
		ResolvePointers(pointers, objects);
		if (!reader.AtEnd())
		{
			Fail(reader.Offset(), "the level ends before the data");
		}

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
		std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
		file.seekg(0);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error(std::format("Cannot read the level file {}.", Utf8(path)));
		}
		return Load(world, data);
	}
}
