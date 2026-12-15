#pragma once

#include "DrawConstants.hlsli"
#include "Frame.hlsli"
#include "Instancing.hlsli"
#include "Sprite.hlsli"

// Matches SpritePass::WorldSprite: what a world sprite of the frame draws, which its instance names by Instance::data.
struct WorldSprite
{
	float4 quad;		// The frame around its pivot in units, y up: its top left corner and its size, the height below 0.
	float4 uvRect;		// As in SpriteValues.
	float4 color;
	uint texture;
	uint textureSampler;
	float alphaCutoff;
	uint cutout;
	uint slice;
	uint billboard;		// Nonzero: the quad faces the camera, or turns toward the light of a shadow map (Sprites\Billboard.h).
	uint2 padding;
};

// Matches WorldSpriteDrawConstants in SpritePass.cpp.
struct WorldSpriteDrawConstants
{
	float4 light;			// With towardLight: a direction toward the light with w 0 or its position with w 1.
	InstanceDraw instances;
	uint frameConstants;	// Bindless index of the StructuredBuffer<FrameConstants> with the view and the projection.
	uint sprites;			// Bindless index of the StructuredBuffer<WorldSprite> of the frame.
	uint towardLight;		// Nonzero: billboards turn toward the light of a shadow map, else they face the camera of the view.
};

DRAW_CONSTANTS(WorldSpriteDrawConstants, g_draw);

// Each corner has the index of its sprite among those of the frame.
struct WorldSpriteVertex
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
	nointerpolation uint sprite : SPRITE;
};

WorldSprite LoadSprite(uint index)
{
	StructuredBuffer<WorldSprite> sprites = ResourceDescriptorHeap[g_draw.sprites];
	return sprites[index];
}

SpriteValues LoadSpriteValues(uint index)
{
	const WorldSprite sprite = LoadSprite(index);
	const SpriteValues values = { sprite.uvRect, sprite.color, sprite.texture, sprite.textureSampler, sprite.alphaCutoff, sprite.cutout,
		sprite.slice };
	return values;
}
