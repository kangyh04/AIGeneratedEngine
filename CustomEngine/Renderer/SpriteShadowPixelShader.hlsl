#include "Sprite.hlsli"

// Only depth, of the pixels that the opaque sprite pipeline draws, with no render target to write a color to.
void main(SpriteVertex input)
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	if (IsCutOut(image.Sample(imageSampler, float3(input.uv, g_draw.slice)).a * g_draw.color.a))
	{
		discard;
	}
}
