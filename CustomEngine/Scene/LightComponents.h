#pragma once

#include "Component.h"
#include "Light.h"

#include <array>
#include <cstdint>
#include <numbers>

namespace Scene
{
	class World;

	// The lights of KHR_lights_punctual. A light shines from the position of its game object (point and spot lights) along the
	// local -z axis of its game object (directional and spot lights); the scale of the game object changes neither its intensity
	// nor its range. CollectLights checks the values.

	CLASS()
	class DirectionalLightComponent : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector3 color = { 1.0f, 1.0f, 1.0f };	// Linear, each from 0 to 1.
		PROPERTY() float intensity = 1.0f;						// Unitless factor of the color, finite and at least 0.
		PROPERTY() bool castShadows = false;					// At most c_maxShadowDirectionalLights in a world.
	};

	CLASS()
	class PointLightComponent : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector3 color = { 1.0f, 1.0f, 1.0f };	// Linear, each from 0 to 1.
		PROPERTY() float intensity = 1.0f;						// Unitless factor of the color, finite and at least 0.
		PROPERTY() float range = 10.0f;							// Meters beyond which the light has no effect, finite and above 0.
		// At most c_maxShadowPointLights in a world; then the range must reach beyond c_shadowNearZ.
		PROPERTY() bool castShadows = false;
	};

	CLASS()
	class SpotLightComponent : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector3 color = { 1.0f, 1.0f, 1.0f };	// Linear, each from 0 to 1.
		PROPERTY() float intensity = 1.0f;						// Unitless factor of the color, finite and at least 0.
		PROPERTY() float range = 10.0f;							// Meters beyond which the light has no effect, finite and above 0.
		// Radians from the axis: 0 <= innerConeAngle < outerConeAngle <= pi / 2. The light falls off between the two.
		PROPERTY() float innerConeAngle = 0.0f;
		PROPERTY() float outerConeAngle = std::numbers::pi_v<float> / 4.0f;
		// At most c_maxShadowSpotLights in a world; then the range must reach beyond c_shadowNearZ and the outer cone angle must be
		// below pi / 2, as a perspective map covers the cone.
		PROPERTY() bool castShadows = false;
	};

	// The most lights of each kind in a frame. Every pixel of a lit surface goes through every light, so these bound the cost of
	// the shaders; they are far above what the demo uses.
	constexpr uint32_t c_maxDirectionalLights = 4;
	constexpr uint32_t c_maxPointLights = 16;
	constexpr uint32_t c_maxSpotLights = 16;
	// The renderer has one shadow map for directional light, one for point light and these for spot lights, each of which takes memory
	// in every world and a pass over its casters in every frame with its light.
	constexpr uint32_t c_maxShadowDirectionalLights = 1;
	constexpr uint32_t c_maxShadowSpotLights = 8;
	constexpr uint32_t c_maxShadowPointLights = 1;
	constexpr uint32_t c_noShadowLight = UINT32_MAX;
	// Meters from a point or spot light within which nothing casts its shadow, the near plane of its shadow map, beyond which the
	// range of such a light that casts shadows must reach.
	constexpr float c_shadowNearZ = 0.05f;

	// The lights of a world as the shaders read them, the first `count` of each array.
	struct Lights
	{
		std::array<DirectionalLight, c_maxDirectionalLights> directional;
		std::array<PointLight, c_maxPointLights> point;
		std::array<SpotLight, c_maxSpotLights> spot;
		uint32_t directionalCount;
		uint32_t pointCount;
		uint32_t spotCount;
		uint32_t shadowLight;		// The index in `directional` of the light that casts shadows, or c_noShadowLight,
		uint32_t spotShadowLight;	// of the first such light in `spot`, each of which has its SpotLight::shadowMap,
		uint32_t pointShadowLight;	// and in `point`.
	};

	// Fills `lights` with the light components of the active game objects of the world, in the order of the levels and their game
	// objects. Throws std::runtime_error, naming the game object, for more lights of a kind than its limit, more lights of a kind that
	// cast shadows than its c_maxShadow*Lights, a value outside its range, a point or spot light that casts shadows with a range
	// within c_shadowNearZ, a spot light that casts shadows with an outer cone angle of pi / 2, or a game object whose world matrix
	// takes the -z axis to no direction.
	void CollectLights(const World& world, Lights& lights);
}
