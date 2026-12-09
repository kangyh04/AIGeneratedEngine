#pragma once

#include "..\Math\Matrix4x4.h"

#include <cmath>

namespace Sprites
{
	// The world matrix of a billboard: its quad turned by the rotation, at the world position and with the scale along the axes of
	// the world matrix of its game object, whose rotation it drops.
	inline Math::Matrix4x4 Billboard(const Math::Matrix4x4& world, const Math::Matrix4x4& rotation)
	{
		const auto row = [&](int index) { return Math::Vector3{ world.m[index][0], world.m[index][1], world.m[index][2] }; };
		const Math::Vector3 scale = { Math::Length(row(0)), Math::Length(row(1)), Math::Length(row(2)) };
		return Math::Scaling(scale) * rotation * Math::Translation(row(3));
	}

	// The rotation of a billboard at the position in a shadow map, the same for every camera and so for every face of the map of a
	// point light: upright, its front, +z, turned about the vertical axis toward the light, a direction toward it with w 0 or its
	// position with w 1. Upright, a figure that stands on the ground casts a shadow that grows as the light sinks, and a light above
	// it does not lay it flat on that ground. A light straight above or below sees it edge on whatever its turn.
	inline Math::Matrix4x4 ShadowBillboardRotation(const Math::Vector3& position, const Math::Vector4& light)
	{
		return Math::RotationY(std::atan2(light.x - light.w * position.x, light.z - light.w * position.z));
	}
}
