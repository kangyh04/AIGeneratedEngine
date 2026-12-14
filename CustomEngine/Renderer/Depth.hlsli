#pragma once

// The distance along the view of the depth of a perspective projection that maps nearZ to 0 and farZ to 1 (Math::PerspectiveFovRH).
float LinearDepth(float depth, float nearZ, float farZ)
{
	return nearZ * farZ / (farZ - depth * (farZ - nearZ));
}
