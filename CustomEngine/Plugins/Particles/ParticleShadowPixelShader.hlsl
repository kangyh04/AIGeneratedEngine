#include "ParticleDraw.hlsli"

// Only depth, of the pixels of a particle whose alpha is at least the cutoff, with no render target to write a color to.
void main(ParticleVertex input)
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	const float alpha = image.Sample(imageSampler, float3(input.uv, input.slice)).a * input.color.a;
	if (!(alpha >= GetSettings().shadowAlphaCutoff && alpha > 0.0f))
	{
		discard;
	}
}
