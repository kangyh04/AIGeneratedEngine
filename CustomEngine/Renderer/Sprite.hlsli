#pragma once

#include "DrawConstants.hlsli"

// Matches SpriteDrawConstants in SpritePass.cpp.
struct SpriteDrawConstants
{
	float4x4 transform;	// From a corner of the quad, x to the right and y down from 0 to 1, to clip space.
	float4 uvRect;		// The top left corner of the frame and its size, in texture coordinates of its slice.
	float4 color;		// Linear, multiplies the image, alpha not premultiplied.
	uint texture;		// Texture2DArray<float4>, premultiplied alpha.
	uint textureSampler;
	float alphaCutoff;
	uint cutout;		// Nonzero: discards pixels below the cutoff and writes the others opaque.
	uint slice;			// That has the frame.
};

DRAW_CONSTANTS(SpriteDrawConstants, g_draw);

struct SpriteVertex
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
};

// Whether a sprite that cuts out leaves out a pixel of the alpha: below the cutoff, or 0.
bool IsCutOut(float alpha)
{
	return !(alpha >= g_draw.alphaCutoff && alpha > 0.0f);
}

// The color that a pixel shader draws at texture coordinates. The image has its color multiplied by alpha, and so has the result,
// which premultiplied alpha blending takes.
float4 SpriteColor(float2 uv)
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	const float4 color = image.Sample(imageSampler, float3(uv, g_draw.slice)) * float4(g_draw.color.rgb * g_draw.color.a, g_draw.color.a);
	if (g_draw.cutout != 0)
	{
		if (IsCutOut(color.a))
		{
			discard;
		}
		return float4(color.rgb / color.a, 1.0f);
	}
	return color;
}
