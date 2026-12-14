#pragma once

#include "Background.hlsli"
#include "CircleOfConfusion.hlsli"
#include "DrawConstants.hlsli"
#include "ShownColor.hlsli"

// The passes of DepthOfFieldPass (DepthOfFieldPass.h), which both draw the triangle of BackgroundMeshShader into a texture half as
// large as the scene: the first one from the scene texture, its depth and the bloom, DepthOfFieldFirstPixelShader for one sample and
// DepthOfFieldFirstMultisampledPixelShader for several, and DepthOfFieldBlurPixelShader from the result of the first one. A texel
// covers 2 x 2 pixels of the scene from its top left corner on.

// Matches DepthOfFieldDrawConstants in DepthOfFieldPass.cpp.
struct DepthOfFieldDrawConstants
{
	uint source;		// Bindless index of the texture that the pass reads,
	uint depth;			// of the depth buffer of the scene
	uint2 sourceSize;	// and the size of the source in texels.
	float nearZ;		// Of the camera, as farZ.
	float farZ;
	float focusDistance;	// As the blur and the largest circle an argument of CircleOfConfusion.
	float blur;
	float largestCircle;
	uint bloom;			// Bindless index of the first level of the bloom (BloomPass.h), of the size of the result. Only the first pass takes it.
	float bloomIntensity;	// 0 without bloom.
};

DRAW_CONSTANTS(DepthOfFieldDrawConstants, g_draw);

static const uint c_blockPixels = 4;	// Of the scene in a texel.

// The pixel of the scene that is one of the 2 x 2 of the position.
int2 BlockPixel(float2 position, uint index)
{
	return min(2 * int2(position) + int2(index & 1, index >> 1), int2(g_draw.sourceSize) - 1);
}

// The light that the bloom adds to every sample of a texel of the first pass, 0 without it.
float4 TexelBloom(float2 position)
{
	if (g_draw.bloomIntensity == 0.0f)
	{
		return 0.0f;
	}
	Texture2D<float4> bloom = ResourceDescriptorHeap[g_draw.bloom];
	return float4(bloom.Load(int3(position, 0)).rgb * g_draw.bloomIntensity, 0.0f);
}

// The average of the samples of a texel of the first pass. Each weighs as much as its circle is large, so that at a sharp edge in the
// texel the blurred surface behind it keeps its color. The texel has the largest circle, in front of the focus or behind it: a
// smaller one, or 0 between the two sides, would leave a sharp line around what is blurred.
struct BlockSamples
{
	float3 light;
	float weights;
	float largest;

	void Add(float4 scene, float depth)
	{
		static const float c_leastCircle = 1e-4f;	// Pixels. Keeps a texel without any circle from dividing 0 by 0.
		const float3 color = LightOfShown(ToneMapSample(scene), scene.a);
		const float circle = CircleOfConfusion(depth, g_draw.nearZ, g_draw.farZ, g_draw.focusDistance, g_draw.blur, g_draw.largestCircle);
		// As in the first pass of the bloom (Bloom.hlsli), so that one very bright pixel does not flicker as it moves.
		const float weight = max(abs(circle), c_leastCircle) / (1.0f + max(color.r, max(color.g, color.b)));
		light += weight * color;
		weights += weight;
		largest = abs(circle) > abs(largest) ? circle : largest;
	}

	// The light of the texel and its circle in alpha.
	float4 Result()
	{
		return float4(light / weights, largest);
	}
};
