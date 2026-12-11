#pragma once

#include "Scene\World.h"

#include <filesystem>

namespace CustomEngine
{
	// Two campfires away from the way of the fox, at the front left and the back left of the cube, as a level of its own from
	// Assets\Levels\Campfire.json that places Assets\Prefabs\Campfire.json twice: a flame that plays the frames of its sheet, smoke that
	// sorts, and embers that add their light. Effects and images: Assets\Particles.
	void CreateParticleDemo(Scene::World& world, const std::filesystem::path& assetRoot);
}
