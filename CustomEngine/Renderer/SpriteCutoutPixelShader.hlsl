#include "Sprite.hlsli"

// The mesh shader writes a SpriteVertex. `sample` runs this shader once for each sample at the place of the sample, so that each
// sample is cut out on its own.
struct SpriteSample
{
	float4 pos : SV_Position;
	sample float2 uv : TEXCOORD0;
};

float4 main(SpriteSample input) : SV_Target
{
	return SpriteColor(input.uv);
}
