#pragma once

#include "ParticleModule.h"
#include "ParticlePass.h"

#include "..\..\Plugin.h"

namespace Particles
{
	inline std::unique_ptr<Scene::Module> CreatePluginModule(Scene::World&, const std::filesystem::path& assetRoot)
	{
		return CreateParticleModule(assetRoot);
	}

	// The particle plugin for RunGame: the particle module, which moves the particle systems, and the pass that simulates and
	// draws them.
	inline constexpr CustomEngine::Plugin c_plugin = { nullptr, &CreatePluginModule, &CustomEngine::CreateParticlePass };
}
