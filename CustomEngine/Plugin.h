#pragma once

#include "Renderer\WorldPass.h"
#include "Scene\Module.h"

#include <filesystem>
#include <memory>

namespace CustomEngine
{
	// What a plugin library adds to the app of a game, which gives RunGame its plugins in an order (App.h). A null function adds
	// nothing.
	struct Plugin
	{
		// Once per process, before the app and its world exist: what the whole program has to know, like a track kind of clips.
		void (*registerGlobals)();
		// The module of the plugin. The app adds the modules of the plugins in their order, after the graphics module and before
		// the physics module.
		std::unique_ptr<Scene::Module> (*createModule)(Scene::World& world, const std::filesystem::path& assetRoot);
		// A pass of the renderer of the graphics module, created with each renderer, so again for a new device (WorldPass.h).
		CreateWorldPassFunction createWorldPass;
	};
}
