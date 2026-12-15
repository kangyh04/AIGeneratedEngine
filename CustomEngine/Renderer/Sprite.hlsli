#pragma once

#include "DrawConstants.hlsli"

// Matches SpriteDrawConstants in SpritePass.cpp: what the screen sprite shaders draw.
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

struct SpriteVertex
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
};

// What the pixel shaders of sprites draw a sprite with, from SpriteDrawConstants or from a WorldSprite.
struct SpriteValues
{
	float4 uvRect;		// As in SpriteDrawConstants.
	float4 color;
	uint texture;
	uint textureSampler;
	float alphaCutoff;
	uint cutout;
	uint slice;
};

// Whether a sprite that cuts out leaves out a pixel of the alpha: below the cutoff, or 0.
bool IsCutOut(float alpha, float cutoff)
{
	return !(alpha >= cutoff && alpha > 0.0f);
}

// The image of the sprite at texture coordinates. The pixels that one draw shades together can be of sprites with different
// textures and samplers, so their indices into the heaps are nonuniform.
float4 SampleSprite(SpriteValues sprite, float2 uv)
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[NonUniformResourceIndex(sprite.texture)];
	SamplerState imageSampler = SamplerDescriptorHeap[NonUniformResourceIndex(sprite.textureSampler)];
	return image.Sample(imageSampler, float3(uv, sprite.slice));
}

// The color that a pixel shader draws at texture coordinates. The image has its color multiplied by alpha, and so has the result,
// which premultiplied alpha blending takes.
float4 SpriteColor(SpriteValues sprite, float2 uv)
{
	const float4 color = SampleSprite(sprite, uv) * float4(sprite.color.rgb * sprite.color.a, sprite.color.a);
	if (sprite.cutout != 0)
	{
		if (IsCutOut(color.a, sprite.alphaCutoff))
		{
			discard;
		}
		return float4(color.rgb / color.a, 1.0f);
	}
	return color;
}

// SpriteColor at the texture coordinates that a pixel shader input interpolates at the center of the pixel. With several samples in a
// pixel, that center at a side of the quad can lie outside it, where the coordinates reach into the next frame of the image. Those of
// a covered sample do not.
float4 InterpolatedSpriteColor(SpriteValues sprite, float2 uv)
{
	const bool inFrame = all(uv >= sprite.uvRect.xy) && all(uv <= sprite.uvRect.xy + sprite.uvRect.zw);
	return SpriteColor(sprite, inFrame ? uv : EvaluateAttributeCentroid(uv));
}
