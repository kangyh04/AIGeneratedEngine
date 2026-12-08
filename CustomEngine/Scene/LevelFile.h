#pragma once

#include "World.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace Scene
{
	// Saves the game objects of a level as JSON text and loads them into a new level, through reflection only: the properties of
	// every game object, of its transform and of its components, the parent of every game object and the type of every component.
	// Game objects that are destroyed or have a destroyed ancestor, and destroyed components, are left out.
	// Every property is saved under the class that declares it and its name, so that a parent and a child can have properties of
	// the same name. Loading sets the properties whose class and name match and whose value can be one of their type, skips the
	// other ones, and leaves those that the data lacks at their initial values.
	// A pointer property can point to a game object, a transform or a component of the same level, or be nullptr.
	// A class of static functions, so that the scene classes can let it reach their private members.
	class LevelFile
	{
	public:
		LevelFile() = delete;

		// UTF-8 JSON text. Throws std::runtime_error if a component has no public default constructor, which loading needs, a
		// pointer property points to something that is not in the level, or a float is not finite or a string is not UTF-8,
		// which JSON cannot hold. A pointer to something destroyed is saved as null.
		static std::vector<std::byte> Save(const Level& level);

		// Adds a level to the world, whose game objects join the updates with the next frame, as with World::AddLevel. Throws
		// std::runtime_error, and leaves the world as it was, for data that is not JSON (Json::Parse), is not a level of this
		// format and version, lacks a member of the format or has one of another kind, names a type that is not a component with
		// a public default constructor, gives two objects the same id, or has a parent or a pointer that does not fit.
		static Level& Load(World& world, std::span<const std::byte> data);

		// Save and Load with a file. They also throw std::runtime_error if the file cannot be written or read.
		static void SaveFile(const Level& level, const std::filesystem::path& path);
		static Level& LoadFile(World& world, const std::filesystem::path& path);

	private:
		// `source` names the data in its errors.
		static Level& Load(World& world, std::span<const std::byte> data, std::string_view source);
	};
}
