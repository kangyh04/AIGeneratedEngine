#pragma once

#include "Camera.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>

namespace Scene
{
	// Cascaded shadow maps of a directional light: the view of the camera up to a distance is cut into slices along the view
	// direction, the near ones short, and each slice gets a map of its own. A map covers a sphere around its slice, so its size stays
	// the same as the camera turns, and it moves by whole texels, so that its texels stay where they are in the world as the camera
	// moves and the edges of shadows do not shimmer.

	struct ShadowCascadeSettings
	{
		float distance;			// View depth up to which the cascades reach, unless the far plane of the camera is nearer.
		float splitWeight;		// From 0 to 1: how far the ends of the slices follow the logarithmic split (1) from the even one (0).
		float blendFraction;	// From 0 to below 1: the part at the end of each slice in which it blends into the next.
		float casterDistance;	// Meters toward the light before the sphere of a cascade from which casters still reach its map.
		uint32_t mapSize;		// Texels along each side of the map of a cascade.
		uint32_t borderTexels;	// Texels along each edge of a map that the slice does not reach, so that filters stay inside.
	};

	struct ShadowCascade
	{
		// From world space to x and y from -1 to 1 across the map, y up, and depth from 0 on the side toward the light to 1.
		Math::Matrix4x4 viewProjection;
		float end;			// View depth, the distance from the camera along its direction of view, at which the slice ends.
		float blendStart;	// View depth from which the slice blends into the next one, or fades out if it is the last.
		float texelSize;	// Meters across a texel of the map.
	};

	// Fills the cascades, at least one, for the camera with the aspect ratio and a light that travels in the unit direction. Slice i
	// ends at the practical split (Zhang et al. 2006) of the view depths from the near plane to the distance, the last at the
	// distance. The map of a slice also covers the part of the slice before it in which that one blends into it.
	inline void ComputeShadowCascades(const Camera& camera, float aspectRatio, const Math::Vector3& lightDirection,
		const ShadowCascadeSettings& settings, std::span<ShadowCascade> cascades)
	{
		constexpr float c_unitTolerance = 1e-3f;
		// Up for the view of the light, unless the light travels within 8 degrees of it.
		constexpr float c_maxUpCosine = 0.99f;
		constexpr Math::Vector3 c_origin = { 0.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_yAxis = { 0.0f, 1.0f, 0.0f };
		constexpr Math::Vector3 c_zAxis = { 0.0f, 0.0f, 1.0f };
		constexpr Math::Vector3 c_viewDirection = { 0.0f, 0.0f, -1.0f };

		assert(!cascades.empty());
		assert(aspectRatio > 0.0f && aspectRatio <= FLT_MAX);
		assert(camera.fovAngleY > 0.0f && camera.fovAngleY < std::numbers::pi_v<float>);
		assert(camera.nearZ > 0.0f && camera.farZ > camera.nearZ && settings.distance > camera.nearZ);
		assert(std::abs(Math::Length(lightDirection) - 1.0f) <= c_unitTolerance);
		assert(settings.splitWeight >= 0.0f && settings.splitWeight <= 1.0f);
		assert(settings.blendFraction >= 0.0f && settings.blendFraction < 1.0f);
		assert(settings.casterDistance >= 0.0f && settings.casterDistance <= FLT_MAX);
		assert(settings.mapSize > 2 * settings.borderTexels + 1);

		const float nearZ = camera.nearZ;
		const float farZ = std::min(settings.distance, camera.farZ);
		const float tangent = std::tan(camera.fovAngleY * 0.5f);
		// The square of the distance of a corner of the view from its axis, per meter of view depth.
		const float spreadSquared = tangent * tangent * (1.0f + aspectRatio * aspectRatio);
		const Math::Vector3 forward = Math::Rotate(c_viewDirection, camera.rotation);

		// The view of the light has its origin at the world origin, so the texels of a map of a given size stay on one grid in
		// the world for as long as the light keeps its direction.
		const Math::Vector3 up = std::abs(lightDirection.y) > c_maxUpCosine ? c_zAxis : c_yAxis;
		const Math::Matrix4x4 lightView = Math::LookAtRH(c_origin, lightDirection, up);

		// The part of half a map that the sphere fills: snapping moves the map by up to half a texel, and the border stays clear.
		const float coverage = 1.0f - (2.0f * static_cast<float>(settings.borderTexels) + 1.0f) / static_cast<float>(settings.mapSize);

		const size_t count = cascades.size();
		float sliceStart = nearZ;
		float coverStart = nearZ;
		for (size_t i = 0; i < count; i++)
		{
			const float t = static_cast<float>(i + 1) / static_cast<float>(count);
			const float evenSplit = nearZ + (farZ - nearZ) * t;
			const float logarithmicSplit = nearZ * std::pow(farZ / nearZ, t);
			const float end = i + 1 == count ? farZ : std::lerp(evenSplit, logarithmicSplit, settings.splitWeight);
			const float blendStart = end - (end - sliceStart) * settings.blendFraction;

			// The smallest sphere around the frustum from coverStart to end has its center on the axis, where the corners at both
			// depths are equally far, or at the far end if that is nearer: then the far corners are on it and the near ones inside.
			const float centerDepth = std::min(end, 0.5f * (coverStart + end) * (1.0f + spreadSquared));
			const float radius = std::sqrt((end - centerDepth) * (end - centerDepth) + end * end * spreadSquared);

			const float halfSize = radius / coverage;
			const float texelSize = 2.0f * halfSize / static_cast<float>(settings.mapSize);
			Math::Vector3 center = Math::TransformPoint(camera.position + forward * centerDepth, lightView);
			center.x = std::round(center.x / texelSize) * texelSize;
			center.y = std::round(center.y / texelSize) * texelSize;

			// The light looks along -z, so the side toward it has the larger z.
			const Math::Matrix4x4 projection = Math::OrthographicOffCenterRH(center.x - halfSize, center.x + halfSize, center.y - halfSize,
				center.y + halfSize, -(center.z + radius + settings.casterDistance), -(center.z - radius));
			cascades[i] = { lightView * projection, end, blendStart, texelSize };

			sliceStart = end;
			coverStart = blendStart;
		}
	}
}
