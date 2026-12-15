#include "WorldSprite.hlsli"

// Only depth, of the pixels that the opaque sprite pipeline draws, with no render target to write a color to.
void main(WorldSpriteVertex input)
{
	const SpriteValues sprite = LoadSpriteValues(input.sprite);
	if (IsCutOut(SampleSprite(sprite, input.uv).a * sprite.color.a, sprite.alphaCutoff))
	{
		discard;
	}
}
