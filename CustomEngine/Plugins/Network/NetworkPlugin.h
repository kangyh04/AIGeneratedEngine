#pragma once

#include "NetworkModule.h"

#include "..\..\Plugin.h"

namespace Network
{
	inline std::unique_ptr<Scene::Module> CreatePluginModule(Scene::World&, const std::filesystem::path&)
	{
		return CreateNullNetworkModule();
	}

	// The network plugin for RunGame: the null network module.
	inline constexpr CustomEngine::Plugin c_plugin = { nullptr, &CreatePluginModule, nullptr };
}
