#pragma once

#include "Background.hlsli"
#include "CircleOfConfusion.hlsli"
#include "DrawConstants.hlsli"
#include "ShownColor.hlsli"

// The last pass over the world: from the scene texture (SceneColor.hlsli) to the render target, still linear, as its sRGB view
// encodes it. Both pixel shaders draw the triangle of BackgroundMeshShader: ToneMapPixelShader for a scene texture of one sample,
// ToneMapMultisampledPixelShader for one of several.

// Matches ToneMapDrawConstants in WorldRenderer.cpp.
struct ToneMapDrawConstants
{
	float3 redRow;		// What the red, green and blue of a color each add to its red,
	uint scene;			// Bindless index of the scene texture.
	float3 greenRow;	// to its green,
	float contrast;
	float3 blueRow;		// and to its blue.
	float vignette;
	uint bloom;			// Bindless index of the first level of the bloom (BloomPass.h), which is half as large as the scene,
	uint linearSampler;	// index into SamplerDescriptorHeap of its sampler
	uint2 bloomSize;	// and its size in texels.
	float bloomIntensity;	// 0 without bloom.
	uint depth;			// From here on DepthOfFieldPass::Result: bindless index of the depth buffer of the scene,
	uint2 blurredSize;	// the size in texels of the picture out of focus, which is half as large as the scene,
	uint blurred;		// its bindless index
	float nearZ;		// and the arguments of CircleOfConfusion.
	float farZ;
	float focusDistance;
	float blur;			// 0 without depth of field.
	float largestCircle;
};

DRAW_CONSTANTS(ToneMapDrawConstants, g_draw);

// The least ratio to middle gray that contrast takes, which leaves middle gray as it is: pow(0, 0) is not defined, and saturation
// above 1 can make colors negative.
static const float c_minContrastRatio = 1e-6f;

// The light that the bloom adds to every sample of the pixel, 0 without it.
float4 Bloom(float2 position)
{
	if (g_draw.bloomIntensity == 0.0f)
	{
		return 0.0f;
	}
	Texture2D<float4> bloom = ResourceDescriptorHeap[g_draw.bloom];
	SamplerState bloomSampler = SamplerDescriptorHeap[g_draw.linearSampler];
	const float3 glow = bloom.SampleLevel(bloomSampler, 0.5f * position / g_draw.bloomSize, 0.0f).rgb;
	return float4(glow * g_draw.bloomIntensity, 0.0f);
}

// The light of the picture out of focus at the pixel (DepthOfFieldPass.h), and in alpha how much of it shows over what is in focus.
float4 Blurred(float2 position)
{
	if (g_draw.blur == 0.0f)
	{
		return 0.0f;
	}
	Texture2D<float4> blurred = ResourceDescriptorHeap[g_draw.blurred];
	SamplerState blurredSampler = SamplerDescriptorHeap[g_draw.linearSampler];
	// The average over a texel more each way than the sampler takes fills the gaps between the samples that the picture is made of.
	float4 sum = 0.0f;
	for (uint corner = 0; corner < 4; corner++)
	{
		const float2 offset = float2(corner & 1, corner >> 1) - 0.5f;
		sum += blurred.SampleLevel(blurredSampler, (0.5f * position + offset) / g_draw.blurredSize, 0.0f);
	}
	return 0.25f * sum;
}

// A sample of the scene texture with the bloom as linear color from 0 to 1: from the scene where it is in focus, and from the blurred
// picture, which has the bloom in it, as much as the sample is out of focus itself or something in front of the focus covers it. The
// depth of the sample counts only with depth of field.
float3 ShownSample(float4 scene, float depth, float4 bloom, float4 blurred)
{
	const float3 sharp = ToneMapSample(scene + bloom);
	if (g_draw.blur == 0.0f)
	{
		return sharp;
	}
	const float share = Blurredness(CircleOfConfusion(depth, g_draw.nearZ, g_draw.farZ, g_draw.focusDistance, g_draw.blur, g_draw.largestCircle));
	return lerp(sharp, ShownOfLight(blurred.rgb), share + (1.0f - share) * blurred.a);
}

// The properties of Scene::PostProcessComponent after tone mapping. Their neutral values leave the color exactly as it is.
float3 Grade(float3 color, float2 ndc)
{
	float3 graded = float3(dot(g_draw.redRow, color), dot(g_draw.greenRow, color), dot(g_draw.blueRow, color));
	if (g_draw.contrast != 1.0f)
	{
		graded = c_middleGray * pow(max(graded / c_middleGray, c_minContrastRatio), g_draw.contrast);
	}
	// 0 in the center and 1 in the corners, along ellipses that fit the render target. Saturated first, so that a color beyond 1
	// darkens too.
	const float corner = 0.5f * dot(ndc, ndc);
	return saturate(graded) * (1.0f - saturate(g_draw.vignette) * corner);
}
