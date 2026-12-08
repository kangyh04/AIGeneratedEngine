#pragma once

#include "Component.h"

#include <string>

namespace Scene
{
	class World;

	// The light that the scene gets from all around it and the background behind everything: the environment file
	// (Environments\EnvironmentFile.h) at the asset path `environment`, times `intensity`. It takes no rotation from its game object.
	// The graphics module uses the one that FindEnvironment returns and throws std::runtime_error for an environment file that
	// cannot be loaded.
	CLASS()
	class EnvironmentComponent : public Component
	{
		GENERATED_BODY()
	public:
		// Like "Environments/aarfontein_dirt_road_1k.environment", which the build converts from
		// Assets\Environments\aarfontein_dirt_road_1k.hdr.
		PROPERTY() std::string environment;
		PROPERTY() float intensity = 1.0f;	// Unitless factor of the light, finite and at least 0.
	};

	// The environment component of the first active game object that has one, in the order of the levels and their game objects, or
	// null if there is none. Throws std::runtime_error, naming the game object, for an intensity that is not finite or is below 0.
	const EnvironmentComponent* FindEnvironment(const World& world);
}
