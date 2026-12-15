#include "WorldSprite.hlsli"

// The mesh shader writes a WorldSpriteVertex. `sample` runs this shader once for each sample at the place of the sample, so that
// each sample is cut out on its own.
struct SpriteSample
{
	float4 pos : SV_Position;
	sample float2 uv : TEXCOORD0;
	nointerpolation uint sprite : SPRITE;
};

float4 main(SpriteSample input) : SV_Target
{
	return SpriteColor(LoadSpriteValues(input.sprite), input.uv);
}
