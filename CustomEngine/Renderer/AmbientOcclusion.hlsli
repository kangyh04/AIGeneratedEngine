#pragma once

#include "Background.hlsli"
#include "Depth.hlsli"
#include "DrawConstants.hlsli"

// The passes of AmbientOcclusionPass (AmbientOcclusionPass.h), which all draw the triangle of BackgroundMeshShader into a texture of
// the size of the scene: AmbientOcclusionPixelShader what of the light from all around reaches the surface in each pixel past the
// surfaces near it, and AmbientOcclusionBlurPixelShader, along the rows and then along the columns, the average of that with the
// pixels of the same surface. Both write it to red, and the distance of the surface to green and blue (PackDistance).

// Matches AmbientOcclusionDrawConstants in AmbientOcclusionPass.cpp.
struct AmbientOcclusionDrawConstants
{
	uint depth;				// Bindless index of the Texture2DArray<float> whose only slice is the depth of the scene, one sample each pixel,
	uint occlusion;			// and of the Texture2D<float4> that the blur reads instead.
	uint2 size;				// Of both in pixels.
	float nearZ;			// Of the perspective projection of the view, which drew the depth.
	float farZ;
	float pixelsPerMeter;	// Of what is 1 m before the camera.
	float radius;			// Of Scene::PostProcessComponent, above 0.
	int2 blurStep;			// From a pixel to the next one that the blur averages.
	float intensity;		// Of Scene::PostProcessComponent, above 0.
};

DRAW_CONSTANTS(AmbientOcclusionDrawConstants, g_draw);

bool IsInPicture(int2 pixel)
{
	return all(pixel >= 0) && all(pixel < int2(g_draw.size));
}

// The logarithm of a distance from the near plane to the far plane as 16 bits, the high ones first, in two channels of 8 bits:
// then they are equally fine beside the width of a pixel, which grows with the distance, at every distance.
float2 PackDistance(float distance)
{
	const float value = round(saturate(log2(distance / g_draw.nearZ) / log2(g_draw.farZ / g_draw.nearZ)) * 65535.0f);
	const float high = floor(value / 256.0f);
	return float2(high, value - 256.0f * high) / 255.0f;
}

float UnpackDistance(float2 packed)
{
	return g_draw.nearZ * exp2(dot(packed, float2(256.0f, 1.0f)) * 255.0f / 65535.0f * log2(g_draw.farZ / g_draw.nearZ));
}
