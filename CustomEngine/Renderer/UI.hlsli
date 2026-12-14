#pragma once

#include "DrawConstants.hlsli"

// What a draw of UIPass draws. Matches UIKind in UIPass.cpp.
static const uint c_uiGlyphs = 0;	// Text, from the signed distance fields of an atlas.
static const uint c_uiSolid = 1;	// A rectangle of the color.
static const uint c_uiImage = 2;	// A frame of a sprite sheet times the color.

// Matches UIDrawConstants in UIPass.cpp.
struct UIDrawConstants
{
	uint quads;			// StructuredBuffer<UIQuad>.
	uint firstQuad;		// The quad of the first group of the draw.
	uint texture;		// Texture2D<float> of signed distance fields for glyphs, Texture2DArray<float4> of a sprite sheet for images.
	uint textureSampler;
	float4 color;		// Linear, alpha not premultiplied.
	float2 toClip;		// 2 / the width and 2 / the height of the window in pixels.
	float edgeValue;	// Glyphs: the value of the atlas on the outline, more inside.
	float valuePerTexel;	// Glyphs: how much the value of the atlas changes over a texel of distance.
	float2 atlasSize;	// Glyphs: in texels.
	uint kind;			// One of c_ui*.
	uint slice;			// Images: that has the frame.
};

DRAW_CONSTANTS(UIDrawConstants, g_draw);

// Matches UIQuad in UIPass.h.
struct UIQuad
{
	float4 rect;	// The top left corner and the size in pixels of the window, y down.
	float4 uvRect;	// The top left corner and the size in texture coordinates.
};

struct UIVertex
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
};
