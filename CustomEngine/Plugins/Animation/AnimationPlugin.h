#pragma once

#include "AnimationModule.h"
#include "Clip.h"
#include "SpriteTrack.h"

#include "..\..\Plugin.h"

#include <string>

namespace Animation
{
	inline void RegisterPluginGlobals()
	{
		RegisterTrackKind(std::string(Sprites::SpriteTrack::c_kind), &Sprites::SpriteTrack::Read);
	}

	inline std::unique_ptr<Scene::Module> CreatePluginModule(Scene::World&, const std::filesystem::path& assetRoot)
	{
		return CreateKeyframeAnimationModule(assetRoot);
	}

	// The animation plugin for RunGame: the "sprite" track kind of clips (SpriteTrack.h) and the animation module.
	inline constexpr CustomEngine::Plugin c_plugin = { &RegisterPluginGlobals, &CreatePluginModule, nullptr };
}
