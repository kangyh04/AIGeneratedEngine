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
	// the same name. STATE() members are run-time state, which only a snapshot of the world (WorldSnapshot.h) saves. Loading sets the properties whose class and name match and whose value can be one of their type, skips the
	// other ones, and leaves those that the data lacks at their initial values.
	// A pointer property can point to a game object, a transform or a component of the same level, or be nullptr.
	//
	// Prefabs: a game object and its descendants saved alone (SavePrefab) in the same way, which Instantiate copies into a level as
	// a prefab instance. A level saves an instance as a placement of its prefab: the asset path of the prefab, and the parent, the
	// name, the active flag and the transform of the root of the instance; loading reads the prefab again and applies them. What
	// else changes in an instance (properties, components added or destroyed, game objects destroyed) is not saved. A pointer and a
	// parent can name an object of an instance, which the level saves by the placement and the id of the object in the prefab.
	// A class of static functions, so that the scene classes can let it reach their private members.
	class LevelFile
	{
	public:
		LevelFile() = delete;

		// UTF-8 JSON text. Throws std::runtime_error if a component has no public default constructor, which loading needs, a
		// pointer property points to something that is not in the level, or a float is not finite or a string is not UTF-8,
		// which JSON cannot hold. A pointer to something destroyed, or to a component added to a prefab instance after it was
		// made, is saved as null.
		static std::vector<std::byte> Save(const Level& level);

		// Adds a level to the world, whose game objects join the updates with the next frame, as with World::AddLevel. Throws
		// std::runtime_error, and leaves the world as it was, for data that is not JSON (Json::Parse), is not a level of this
		// format and version, lacks a member of the format or has one of another kind, names a type that is not a component with
		// a public default constructor, gives two objects the same id, has a parent or a pointer that does not fit, or places
		// prefabs, which need an asset root.
		static Level& Load(World& world, std::span<const std::byte> data);

		// Also loads the prefabs that the level places, from their files under the asset root, each time anew. Throws as Load does
		// and also if a prefab path is not an asset path (AssetFilePath), a prefab file cannot be read or is not a prefab
		// (Instantiate), or a parent or a pointer names an object that the placed prefab lacks.
		static Level& Load(World& world, std::span<const std::byte> data, const std::filesystem::path& assetRoot);

		// Save and Load with a file. They also throw std::runtime_error if the file cannot be written or read.
		static void SaveFile(const Level& level, const std::filesystem::path& path);
		static Level& LoadFile(World& world, const std::filesystem::path& path);
		static Level& LoadFile(World& world, const std::filesystem::path& path, const std::filesystem::path& assetRoot);

		// The root and its descendants as UTF-8 JSON text, with the root as the one game object without a parent. Throws
		// std::runtime_error as Save does, with "the prefab" in place of "the level", and also if the root is destroyed, or a
		// game object to save belongs to a prefab instance, as prefabs do not hold prefabs.
		static std::vector<std::byte> SavePrefab(const GameObject& root);
		// Also throws std::runtime_error if the file cannot be written.
		static void SavePrefabFile(const GameObject& root, const std::filesystem::path& path);

		// Copies the prefab at the asset path under the asset root into the level, reading its file each time, puts the root of the
		// copy under the parent (nullptr for none, as with Transform::SetParent) and returns it, with the transform that the prefab
		// gives it. The game objects join the updates with the next frame, as with Level::CreateGameObject. Throws
		// std::runtime_error, and leaves the level as it was, if the path is not an asset path (AssetFilePath), the file cannot be
		// read, or its data is not JSON, is not a prefab of this format and version, does not have exactly one game object without
		// a parent, or fails as level data does in Load.
		static GameObject& Instantiate(Level& level, const std::filesystem::path& assetRoot, std::string_view prefab, Transform* parent);

	private:
		class Reader;
		class Writer;

		// `source` names the data in its errors. A level that places prefabs needs the asset root.
		static Level& Load(World& world, std::span<const std::byte> data, std::string_view source, const std::filesystem::path* assetRoot);
	};
}
