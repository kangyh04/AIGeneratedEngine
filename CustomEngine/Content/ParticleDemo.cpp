#include "pch.h"
#include "ParticleDemo.h"

#include "..\Scene\AssetPath.h"
#include "..\Scene\LevelFile.h"

namespace CustomEngine
{
	void CreateParticleDemo(Scene::World& world, const std::filesystem::path& assetRoot)
	{
		Scene::LevelFile::LoadFile(world, Scene::AssetFilePath(assetRoot, "Levels/Campfire.json"), assetRoot);
	}
}
