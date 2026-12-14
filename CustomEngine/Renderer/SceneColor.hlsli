#pragma once

// The scene texture, R16G16B16A16Float, which the world draws into and ToneMap.hlsli reads: red, green and blue are linear light
// times the exposure, and alpha is the part of them that shows as it is, without tone mapping. Lit surfaces and the environment
// write alpha 0; the clear color and opaque sprites write 1, their colors being those to show. Translucent draws blend both
// alike (BlendMode::PremultipliedAlpha), so alpha stays the part of the pixel that came from such colors.

// The largest finite 16-bit float (IEEE 754 binary16).
static const float c_maxSceneColor = 65504.0f;
// The linear luminance in the middle between black and white for the eye: the 18 percent gray card of photography.
static const float c_middleGray = 0.18f;
static const uint c_noAutoExposure = 0xffffffff;	// Matches c_noAutoExposure in AutoExposurePass.h.

// Keeps a color that is too bright for the texture from becoming infinite there, and one that is not a number from spreading to
// other pixels when they are averaged: max returns its other argument for that, here 0.
float3 ClampSceneColor(float3 color)
{
	return min(max(color, 0.0f), c_maxSceneColor);
}

// What the light of a frame is multiplied by: the exposure of Scene::PostProcessComponent and the factor of its auto exposure, 2 to
// the power of the one element of the StructuredBuffer<float> with this bindless index, or 1 for c_noAutoExposure.
float TotalExposure(float exposure, uint autoExposure)
{
	if (autoExposure == c_noAutoExposure)
	{
		return exposure;
	}
	StructuredBuffer<float> stops = ResourceDescriptorHeap[autoExposure];
	return exposure * exp2(stops[0]);
}
