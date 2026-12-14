#include "Sprite.hlsli"

float4 main(SpriteVertex input) : SV_Target
{
	// With several samples in a pixel, the center of a pixel at a side of the quad can lie outside it, where the coordinates reach
	// into the next frame of the image. Those of a covered sample do not.
	const bool inFrame = all(input.uv >= g_draw.uvRect.xy) && all(input.uv <= g_draw.uvRect.xy + g_draw.uvRect.zw);
	return SpriteColor(inFrame ? input.uv : EvaluateAttributeCentroid(input.uv));
}
