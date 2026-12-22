#pragma once

#include "..\Math\Vector.h"

#include <cstddef>
#include <cstdint>

// Shaders read these as StructuredBuffer elements, which align every member to 4 bytes like C++ does. Every Vector3 shares 16
// bytes with the float after it, so that no member crosses a multiple of 16 bytes.
namespace Scene
{
	// GPUs read structured buffers fastest when the size of an element is a multiple of a float4.
	constexpr size_t c_float4Size = 16;

	struct DirectionalLight
	{
		Math::Vector3 color;		// Linear RGB.
		float intensity;			// Unitless factor of the color.
		Math::Vector3 direction;	// Unit vector in which the light travels.
		float padding;				// Makes the size a multiple of 16 bytes.
	};
	static_assert(sizeof(DirectionalLight) == 32 && sizeof(DirectionalLight) % c_float4Size == 0);

	struct PointLight
	{
		Math::Vector3 color;		// Linear RGB.
		float intensity;			// Unitless factor of the color.
		Math::Vector3 position;		// In world space.
		float range;				// Distance beyond which the light has no effect.
	};
	static_assert(sizeof(PointLight) == 32 && sizeof(PointLight) % c_float4Size == 0);

	struct SpotLight
	{
		Math::Vector3 color;		// Linear RGB.
		float intensity;			// Unitless factor of the color.
		Math::Vector3 position;		// In world space.
		float range;				// Distance beyond which the light has no effect.
		Math::Vector3 direction;	// Unit vector along the axis of the cone, in which the light travels.
		float innerConeAngle;		// Radians between the direction and the edge of the cone that gets the full intensity.
		float outerConeAngle;		// Radians between the direction and the edge of the cone outside of which there is no light.
		uint32_t shadowMap;			// Which of the shadow maps for spot lights is its own, or c_noShadowLight (LightComponents.h).
		float padding[2];			// Makes the size a multiple of 16 bytes.
	};
	static_assert(sizeof(SpotLight) == 64 && sizeof(SpotLight) % c_float4Size == 0);
}
