#include "Sprite.hlsli"

// The image has its color multiplied by alpha, and so has the result, which premultiplied alpha blending takes.
float4 main(SpriteVertex input) : SV_Target
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	const float4 color = image.Sample(imageSampler, float3(input.uv, g_draw.slice)) * float4(g_draw.color.rgb * g_draw.color.a, g_draw.color.a);
	if (g_draw.cutout != 0)
	{
		if (IsCutOut(color.a))
		{
			discard;
		}
		return float4(color.rgb / color.a, 1.0f);
	}
	return color;
}
