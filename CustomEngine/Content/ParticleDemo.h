#pragma once

#include "Scene\World.h"

#include <filesystem>

namespace CustomEngine
{
	// A campfire at the front left of the cube, away from the way of the fox, as a level of its own from Assets\Levels\Campfire.json: a
	// flame that plays the frames of its sheet, smoke that sorts, and embers that add their light. Effects and images: Assets\Particles.
	void CreateParticleDemo(Scene::World& world, const std::filesystem::path& assetRoot);
}
