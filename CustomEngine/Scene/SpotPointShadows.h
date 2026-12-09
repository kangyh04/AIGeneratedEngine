#pragma once

#include "Light.h"

#include "..\Math\Matrix4x4.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace Scene
{
	// Shadow maps of spot and point lights: square perspective views from the light, for a spot light one along its axis around its
	// cone, for a point light six along the axes that together see all around it. The views stay where the light is, so unlike the
	// cascades of a directional light they need no snapping to texels.

	struct SpotPointShadowSettings
	{
		float nearZ;			// Meters from the light at which the maps start; nothing nearer casts shadows.
		uint32_t mapSize;		// Texels along each side of a map.
		uint32_t borderTexels;	// Texels along each edge of a map that the light does not reach, so that filters stay inside.
	};

	// Matrices from world space to x and y from -1 to 1 across a map, y up, and, after the division by w, depth from 0 at the near
	// plane to 1 at the range of the light, with w the depth along the direction of view. The size of a texel grows with that depth.

	struct SpotShadow
	{
		Math::Matrix4x4 viewProjection;
		float texelScale;	// Meters across a texel per meter of depth.
	};

	// Face 2a looks along +axis a and face 2a + 1 along -axis a, for x, y and z: the order of the faces of a cube texture. A direction
	// from the light belongs to the face of its largest component.
	constexpr uint32_t c_pointShadowFaces = 6;

	struct PointShadow
	{
		std::array<Math::Matrix4x4, c_pointShadowFaces> viewProjections;
		float texelScale;	// Meters across a texel per meter of depth.
	};

	namespace Detail
	{
		// The part of half a map inside its border.
		inline float ShadowCoverage(const SpotPointShadowSettings& settings)
		{
			assert(settings.nearZ > 0.0f && settings.mapSize > 2 * settings.borderTexels);
			return 1.0f - 2.0f * static_cast<float>(settings.borderTexels) / static_cast<float>(settings.mapSize);
		}

		// A square view from the light that reaches the light up to halfWidth meters from its axis per meter of depth.
		inline Math::Matrix4x4 ShadowProjection(float halfWidth, float range, const SpotPointShadowSettings& settings)
		{
			assert(range > settings.nearZ && range <= FLT_MAX);
			return Math::PerspectiveFovRH(2.0f * std::atan(halfWidth), 1.0f, settings.nearZ, range);
		}

		// Up for a view along the unit direction, unless the direction is within 8 degrees of it.
		inline Math::Vector3 ShadowUp(const Math::Vector3& direction)
		{
			constexpr float c_maxUpCosine = 0.99f;
			return std::abs(direction.y) > c_maxUpCosine ? Math::Vector3{ 0.0f, 0.0f, 1.0f } : Math::Vector3{ 0.0f, 1.0f, 0.0f };
		}
	}

	// The cone of the light fills the map up to its border. The outer cone angle must be below pi / 2 and the range beyond the near
	// plane.
	inline SpotShadow ComputeSpotShadow(const SpotLight& light, const SpotPointShadowSettings& settings)
	{
		constexpr float c_unitTolerance = 1e-3f;
		assert(light.outerConeAngle > 0.0f && light.outerConeAngle < std::numbers::pi_v<float> / 2.0f);
		assert(std::abs(Math::Length(light.direction) - 1.0f) <= c_unitTolerance);

		const float halfWidth = std::tan(light.outerConeAngle) / Detail::ShadowCoverage(settings);
		const Math::Matrix4x4 view = Math::LookAtRH(light.position, light.position + light.direction, Detail::ShadowUp(light.direction));
		return { view * Detail::ShadowProjection(halfWidth, light.range, settings), 2.0f * halfWidth / static_cast<float>(settings.mapSize) };
	}

	// Each face reaches its side of the cube around the light up to the border of its map. The range must be beyond the near plane.
	inline PointShadow ComputePointShadow(const PointLight& light, const SpotPointShadowSettings& settings)
	{
		constexpr Math::Vector3 c_axes[c_pointShadowFaces] = {
			{ 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f } };

		const float halfWidth = 1.0f / Detail::ShadowCoverage(settings);
		const Math::Matrix4x4 projection = Detail::ShadowProjection(halfWidth, light.range, settings);
		PointShadow shadow = { {}, 2.0f * halfWidth / static_cast<float>(settings.mapSize) };
		for (uint32_t face = 0; face < c_pointShadowFaces; face++)
		{
			const Math::Vector3& axis = c_axes[face];
			shadow.viewProjections[face] = Math::LookAtRH(light.position, light.position + axis, Detail::ShadowUp(axis)) * projection;
		}
		return shadow;
	}
}
