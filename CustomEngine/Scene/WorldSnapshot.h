#pragma once

#include "SceneJson.h"
#include "World.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Scene
{
	// Names the game objects, transforms and components of the world for the state that components and modules save
	// (Component::SaveState, Module::SaveState), and writes values as the snapshot writes members of their type.
	class StateWriter
	{
	public:
		StateWriter(const World& world, const Data::ObjectIds& objects) : m_world(world), m_objects(objects) {}

		const World& GetWorld() const { return m_world; }

		// The id of the object in the snapshot, or null for nullptr. Throws std::runtime_error for an object of another world.
		template <typename T>
		Json::Value Reference(const T* object) const
		{
			if (object == nullptr)
			{
				return {};
			}
			const auto found = m_objects.find(dynamic_cast<const void*>(object));
			if (found == m_objects.end())
			{
				throw std::runtime_error("Cannot save the world: the state of a component or a module names an object that is not in it.");
			}
			return found->second;
		}

		// The index of the level in the world, which StateReader::GetLevel turns back into the level of the snapshot. Throws
		// std::runtime_error for a level of another world.
		Json::Value Reference(const Level& level) const
		{
			const std::span<const std::unique_ptr<Level>> levels = m_world.GetLevels();
			for (size_t i = 0; i < levels.size(); i++)
			{
				if (levels[i].get() == &level)
				{
					return i;
				}
			}
			throw std::runtime_error("Cannot save the world: the state of a module names a level that is not in it.");
		}

		// Arrays of numbers, x first. Json::Value throws std::runtime_error for a float that is not finite.
		static Json::Value Write(const Math::Vector3& vector)
		{
			return Json::Array{ vector.x, vector.y, vector.z };
		}

		static Json::Value Write(const Math::Quaternion& quaternion)
		{
			return Json::Array{ quaternion.x, quaternion.y, quaternion.z, quaternion.w };
		}

	private:
		const World& m_world;
		const Data::ObjectIds& m_objects;
	};

	// The objects of a snapshot that loads, before they join the world.
	struct LoadedObjects
	{
		std::map<Data::Id, Data::Target> objects;	// By id.
		std::set<Data::Id> skipped;					// Ids of components of types that this program lacks, to which pointers become null.
		std::vector<Component*> components;			// Of every game object of every level, in order.
		std::vector<Level*> levels;					// In order.
	};

	// Reads the state that components and modules saved (Component::LoadState, Module::LoadState). Every error is a
	// std::runtime_error that names the snapshot and where in it the state is.
	class StateReader
	{
	public:
		StateReader(World& world, const LoadedObjects& loaded, std::string_view source, std::string path) :
			m_world(world),
			m_loaded(loaded),
			m_source(source),
			m_path(std::move(path))
		{
		}

		World& GetWorld() const { return m_world; }

		// A reader of the state under `member`, which errors name.
		StateReader At(std::string_view member) const
		{
			return StateReader(m_world, m_loaded, m_source, std::format("{}.{}", m_path, member));
		}

		[[noreturn]] void Fail(std::string_view message) const
		{
			Data::Fail(m_source, m_path, message);
		}

		// The member of the name, which has to be there.
		const Json::Value& Get(const Json::Object& object, std::string_view name) const
		{
			if (const Json::Value* const value = Find(object, name))
			{
				return *value;
			}
			Fail(std::format("\"{}\" is missing", name));
		}

		// nullptr if the object has no member of the name.
		static const Json::Value* Find(const Json::Object& object, std::string_view name)
		{
			for (const Json::Member& member : object)
			{
				if (member.name == name)
				{
					return &member.value;
				}
			}
			return nullptr;
		}

		// Members of the kind, which have to be there.
		bool GetBool(const Json::Object& object, std::string_view name) const { return Bool(Get(object, name), name); }
		const std::string& GetString(const Json::Object& object, std::string_view name) const { return String(Get(object, name), name); }
		const Json::Array& GetArray(const Json::Object& object, std::string_view name) const { return Array(Get(object, name), name); }
		const Json::Object& GetChild(const Json::Object& object, std::string_view name) const { return Object(Get(object, name), name); }
		Math::Vector3 GetVector3(const Json::Object& object, std::string_view name) const { return Vector3(Get(object, name), name); }
		Math::Quaternion GetQuaternion(const Json::Object& object, std::string_view name) const { return Quaternion(Get(object, name), name); }

		template <Json::Number T>
		T GetNumber(const Json::Object& object, std::string_view name) const
		{
			return Number<T>(Get(object, name), name);
		}

		template <typename T>
		T* GetReference(const Json::Object& object, std::string_view name) const
		{
			return Resolve<T>(Get(object, name), name);
		}

		// Values of the kind; `what` names the value in errors.
		const Json::Object& Object(const Json::Value& value, std::string_view what) const
		{
			return Expect(value.AsObject(), what, "an object");
		}

		const Json::Array& Array(const Json::Value& value, std::string_view what) const
		{
			return Expect(value.AsArray(), what, "an array");
		}

		// An array of exactly `size` elements.
		const Json::Array& Array(const Json::Value& value, size_t size, std::string_view what) const
		{
			const Json::Array& array = Array(value, what);
			if (array.size() != size)
			{
				Fail(std::format("\"{}\" has {} elements instead of {}", what, array.size(), size));
			}
			return array;
		}

		bool Bool(const Json::Value& value, std::string_view what) const
		{
			return Expect(value.AsBool(), what, "true or false");
		}

		const std::string& String(const Json::Value& value, std::string_view what) const
		{
			return Expect(value.AsString(), what, "a string");
		}

		// A number of the type (Json::Value::AsNumber): an integer in its range, or a finite float.
		template <Json::Number T>
		T Number(const Json::Value& value, std::string_view what) const
		{
			const std::optional<T> number = value.AsNumber<T>();
			if (!number)
			{
				Fail(std::format("\"{}\" is not a number that its type holds", what));
			}
			return *number;
		}

		Math::Vector3 Vector3(const Json::Value& value, std::string_view what) const
		{
			const Json::Array& array = Array(value, c_vector3Numbers, what);
			return { Number<float>(array[0], what), Number<float>(array[1], what), Number<float>(array[2], what) };
		}

		Math::Quaternion Quaternion(const Json::Value& value, std::string_view what) const
		{
			const Json::Array& array = Array(value, c_quaternionNumbers, what);
			return { Number<float>(array[0], what), Number<float>(array[1], what), Number<float>(array[2], what), Number<float>(array[3], what) };
		}

		// The object that StateWriter::Reference named, as a T, or nullptr for null and for a component of a type that this program
		// lacks. Fails for another value, an id that the snapshot lacks, or an object that is not a T.
		template <typename T>
		T* Resolve(const Json::Value& reference, std::string_view what) const
		{
			if (reference.IsNull())
			{
				return nullptr;
			}
			const std::optional<Data::Id> id = reference.AsNumber<Data::Id>();
			if (!id)
			{
				Fail(std::format("\"{}\" is not an id nor null", what));
			}
			if (m_loaded.skipped.contains(*id))
			{
				return nullptr;
			}
			const auto found = m_loaded.objects.find(*id);
			if (found == m_loaded.objects.end())
			{
				Fail(std::format("\"{}\" is {}, which is not an id in the snapshot", what, *id));
			}
			const Data::Target& target = found->second;
			if (!target.type->IsA(T::StaticType()))
			{
				Fail(std::format("\"{}\" is {}, the id of a {}, which is not a {}", what, *id, target.type->name, T::StaticType().name));
			}
			return static_cast<T*>(Reflection::Upcast(target.object, *target.type, T::StaticType()));
		}

		// The level of the snapshot whose index StateWriter::Reference wrote.
		Level& GetLevel(const Json::Value& reference, std::string_view what) const
		{
			const size_t index = Number<size_t>(reference, what);
			if (index >= m_loaded.levels.size())
			{
				Fail(std::format("\"{}\" is {}, which is not the index of one of the {} levels", what, index, m_loaded.levels.size()));
			}
			return *m_loaded.levels[index];
		}

		// The started components of the snapshot that are a T, in the order of the levels, their game objects and their components:
		// those that a module that keeps lists of them has to name.
		template <typename T>
		std::vector<T*> GetStarted() const
		{
			std::vector<T*> started;
			for (Component* const component : m_loaded.components)
			{
				if (T* const found = dynamic_cast<T*>(component); found != nullptr && component->HasStarted())
				{
					started.push_back(found);
				}
			}
			return started;
		}

		// The list that a module keeps of the started components that are a T, as StateWriter::Reference wrote it in the member of
		// the name, or none if the object lacks it: each of them once, in that order. A reference to a component of a type that this
		// program lacks drops out. Fails for a list that leaves out a started T or names something else.
		template <typename T>
		std::vector<T*> GetStartedList(const Json::Object& object, std::string_view name) const
		{
			return GetStartedList<T>(object, name, [](const T&) { return false; });
		}

		// As above, but a started T that the list leaves out and `mayLeaveOut` accepts comes after the others, in the order of
		// GetStarted, as a component that starts joins the list.
		template <typename T, typename LeaveOut>
		std::vector<T*> GetStartedList(const Json::Object& object, std::string_view name, const LeaveOut& mayLeaveOut) const
		{
			std::vector<T*> list;
			if (const Json::Value* const value = Find(object, name))
			{
				const Json::Array& references = Array(*value, name);
				for (size_t i = 0; i < references.size(); i++)
				{
					T* const component = Resolve<T>(references[i], std::format("{}[{}]", name, i));
					if (component == nullptr)
					{
						continue;
					}
					if (!component->HasStarted() || std::ranges::find(list, component) != list.end())
					{
						Fail(std::format("\"{}[{}]\" names a component that did not start or is in the list before", name, i));
					}
					list.push_back(component);
				}
			}
			for (T* const component : GetStarted<T>())
			{
				if (std::ranges::find(list, component) != list.end())
				{
					continue;
				}
				if (!mayLeaveOut(*component))
				{
					Fail(std::format("\"{}\" leaves out the started component of the game object \"{}\"", name, component->GetGameObject().name));
				}
				list.push_back(component);
			}
			return list;
		}

	private:
		static constexpr size_t c_vector3Numbers = 3;
		static constexpr size_t c_quaternionNumbers = 4;

		template <typename T>
		const T& Expect(const T* value, std::string_view what, std::string_view kind) const
		{
			if (value == nullptr)
			{
				Fail(std::format("\"{}\" is not {}", what, kind));
			}
			return *value;
		}

		World& m_world;
		const LoadedObjects& m_loaded;
		std::string_view m_source;
		std::string m_path;
	};

	// Saves every level of a world with the run-time state of its objects and its modules, and loads it back in place of the levels
	// of a world, so that the frames after a load run as they would have run after the save: in each level its game objects with
	// their parents in the order of their children, their transforms and their components, with the properties, the STATE()
	// members (Reflection.h), what SaveState wrote, whether each component started, and the prefab instances that they belong to;
	// then what each module saved (Module::SaveState). Pointers name objects of any level. A class of static functions, so that
	// the scene classes can let it reach their private members.
	//
	// Loading reads the members by name as LevelFile does: it skips members of other names and values of another shape, leaves
	// those that the data lacks at their initial values, and skips components of types that this program lacks, to which pointers
	// become null. Data that is not a snapshot of this format and version, or whose objects or state do not fit, is rejected.
	class WorldSnapshot
	{
	public:
		WorldSnapshot() = delete;

		// UTF-8 JSON text of at most Json::c_maxTextBytes. Between frames: throws std::logic_error during World::Update and for a
		// level, a game object or a component that waits to be deleted, which a frame ends before saving can happen. Throws
		// std::runtime_error, as LevelFile::Save does, for a component without a public default constructor, which loading needs,
		// a pointer to something outside the world, a float that is not finite, and for more text than the limit.
		static std::vector<std::byte> Save(const World& world);
		// The JSON value that Save writes, for files that hold it with other data.
		static Json::Value SaveValue(const World& world);

		// Replaces the levels of the world with those of the snapshot and gives the modules their state back. First it reads all of
		// it into levels outside the world and the modules check their state; only then OnDestroy runs for the started components
		// of the levels that the world had, those levels are deleted, the levels of the snapshot join the world and the modules put
		// their state in place. The started components of the snapshot get no Start; those that had not started get it in the next
		// frame. Between frames: throws std::logic_error during World::Update. Throws std::runtime_error, and leaves the world as it
		// was, for data that is not JSON (Json::Parse), is not a snapshot of this format and version, lacks a member or has one of
		// another kind, gives two objects the same id, has children or pointers that do not fit, or state that the components and
		// the modules reject. Assets that the state needs and that cannot be read throw as their modules throw.
		static void Load(World& world, std::span<const std::byte> data);
		// Load of the value that SaveValue wrote, whose errors name the source.
		static void LoadValue(World& world, const Json::Value& snapshot, std::string_view source);

	private:
		class Reader;
		class Writer;
	};
}
