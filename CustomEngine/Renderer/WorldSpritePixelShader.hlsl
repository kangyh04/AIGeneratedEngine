#include "WorldSprite.hlsli"

// The translucent world sprites.
float4 main(WorldSpriteVertex input) : SV_Target
{
	return InterpolatedSpriteColor(LoadSpriteValues(input.sprite), input.uv);
}
