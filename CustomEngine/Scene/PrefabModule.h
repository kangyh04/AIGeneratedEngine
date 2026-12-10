#pragma once

#include "Module.h"

#include <filesystem>
#include <memory>
#include <string_view>

namespace Scene
{
	class GameObject;
	class Level;
	class Transform;

	// The prefabs of a world, as its components see them: World::GetModule<Scene::PrefabModule>(). A component that copies prefabs
	// finds their asset root here, so it keeps a public default constructor and a level that holds it can be saved and loaded.
	class PrefabModule : public Module
	{
	public:
		// LevelFile::Instantiate with the asset root of the module: copies the prefab at the asset path into the level under the
		// parent and returns its root, which joins the updates with the next frame. Throws std::runtime_error, and leaves the level
		// as it was, as LevelFile::Instantiate does. The level has to be one of the world of the module (asserted).
		virtual GameObject& Instantiate(Level& level, std::string_view prefab, Transform* parent) = 0;

	protected:
		PrefabModule() = default;
	};

	// The prefabs of a world, whose files are below the folder assetRoot. It does nothing at any point of a frame.
	std::unique_ptr<PrefabModule> CreatePrefabModule(std::filesystem::path assetRoot);
}
