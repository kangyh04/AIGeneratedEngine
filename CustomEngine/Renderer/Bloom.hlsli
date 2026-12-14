#pragma once

#include "Background.hlsli"
#include "DrawConstants.hlsli"
#include "SceneColor.hlsli"

// The passes of BloomPass (BloomPass.h), which all draw the triangle of BackgroundMeshShader into a level: the first one from the
// scene texture, BloomFirstPixelShader for one sample and BloomFirstMultisampledPixelShader for several, BloomDownPixelShader from
// the level that is twice as large and BloomUpPixelShader from the one that is half as large. A texel of a level covers 2 x 2
// texels of the one before it, from the top left corner on, so positions in texels double and halve exactly between them, also
// where an odd size leaves part of the last texels uncovered.

// Matches BloomDrawConstants in BloomPass.cpp.
struct BloomDrawConstants
{
	uint source;		// Bindless index of the texture that the pass reads,
	uint sourceSampler;	// index into SamplerDescriptorHeap of its sampler, linear and clamped to the edges,
	uint2 sourceSize;	// and its size in texels.
	float threshold;	// Of Scene::PostProcessComponent. Only the first pass takes it and the scale.
	float scale;		// One over the number of levels, which BloomUpPixelShader adds together.
};

DRAW_CONSTANTS(BloomDrawConstants, g_draw);

static const uint c_blockPixels = 4;	// Of the scene texture in a texel of the first level.

// The pixel of the scene texture that is one of the 2 x 2 of the position in the first level.
int2 BlockPixel(float2 position, uint index)
{
	return min(2 * int2(position) + int2(index & 1, index >> 1), int2(g_draw.sourceSize) - 1);
}

// An average of colors that weighs each by 1 / (1 + its largest channel): one very bright pixel among dark ones would otherwise
// flicker as it moves from one block to the next (Karis average, https://learnopengl.com/Guest-Articles/2022/Phys.-Based-Bloom).
struct WeightedColors
{
	float3 sum;
	float weight;

	void Add(float3 sceneColor)
	{
		const float3 color = ClampSceneColor(sceneColor);
		const float colorWeight = 1.0f / (1.0f + max(color.r, max(color.g, color.b)));
		sum += colorWeight * color;
		weight += colorWeight;
	}
};

// What of the average glows: as much of it as its largest channel is above the threshold. The scale is here and not after the
// levels are added, so that their sum never exceeds the largest color of their format.
float4 FirstLevel(WeightedColors colors)
{
	static const float c_leastBrightness = 1e-6f;	// Keeps black from dividing 0 by 0.
	const float3 color = colors.sum / colors.weight;
	const float brightness = max(color.r, max(color.g, color.b));
	const float glow = max(brightness - g_draw.threshold, 0.0f) / max(brightness, c_leastBrightness);
	return float4(color * glow * g_draw.scale, 1.0f);
}

// The source at a position in its texels, moved by an offset in them.
float3 SampleSource(float2 position, float2 offset)
{
	Texture2D<float4> source = ResourceDescriptorHeap[g_draw.source];
	SamplerState sourceSampler = SamplerDescriptorHeap[g_draw.sourceSampler];
	return source.SampleLevel(sourceSampler, (position + offset) / g_draw.sourceSize, 0.0f).rgb;
}
