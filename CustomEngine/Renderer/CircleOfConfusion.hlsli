#pragma once

#include "Depth.hlsli"

// The radius in pixels of the circle that a lens spreads a point at this depth over, negative in front of the focus. It is 0 at the
// focus distance and the blur infinitely far away, as of a thin lens, but never more than the largest.
float CircleOfConfusion(float depth, float nearZ, float farZ, float focusDistance, float blur, float largest)
{
	return clamp(blur * (1.0f - focusDistance / LinearDepth(depth, nearZ, farZ)), -largest, largest);
}

// How much of a point with this circle shows blurred: nothing up to a radius of 1 pixel, which hardly shows and which a picture of
// half the size cannot have, and all of it from 2 pixels on.
float Blurredness(float circle)
{
	return saturate(abs(circle) - 1.0f);
}
