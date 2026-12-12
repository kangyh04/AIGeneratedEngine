#pragma once

#include "Scene\Module.h"

#include <cstdint>

namespace CustomEngine
{
	// The game objects that draw in the world, the active ones with a Scene::MeshRenderer, a Scene::SkinnedMeshRenderer with a
	// mesh or a Sprites::SpriteRenderer with a sheet, and how many of them the camera pass of the last frame drew: those whose
	// bounds (Spatial::SpatialModule) may meet the view of the camera.
	struct DrawStats
	{
		uint32_t drawnGameObjects;
		uint32_t gameObjects;
	};

	// The graphics module of a world, as its components see it: World::GetModule<CustomEngine::GraphicsModule>().
	class GraphicsModule : public Scene::Module
	{
	public:
		// All 0 before the first frame that a camera draws and under a module that draws nothing.
		virtual DrawStats GetDrawStats() const = 0;
	};
}
