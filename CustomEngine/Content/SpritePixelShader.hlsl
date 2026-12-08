#include "Sprite.hlsli"

// The image has its color multiplied by alpha, and so has the result, which premultiplied alpha blending takes.
float4 main(SpriteVertex input) : SV_Target
{
	Texture2D<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	const float4 color = image.Sample(imageSampler, input.uv) * float4(g_draw.color.rgb * g_draw.color.a, g_draw.color.a);
	if (g_draw.cutout != 0)
	{
		if (!(color.a >= g_draw.alphaCutoff && color.a > 0.0f))
		{
			discard;
		}
		return float4(color.rgb / color.a, 1.0f);
	}
	return color;
}
