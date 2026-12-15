#include "Sprite.hlsli"

DRAW_CONSTANTS(SpriteDrawConstants, g_draw);

float4 main(SpriteVertex input) : SV_Target
{
	const SpriteValues sprite = { g_draw.uvRect, g_draw.color, g_draw.texture, g_draw.textureSampler, g_draw.alphaCutoff, g_draw.cutout,
		g_draw.slice };
	return InterpolatedSpriteColor(sprite, input.uv);
}
