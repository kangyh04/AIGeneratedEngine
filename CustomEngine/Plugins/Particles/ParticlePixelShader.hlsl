#include "ParticlePixel.hlsli"

float4 main(ParticleVertex input) : SV_Target
{
	float fade = 1.0f;
	if (g_draw.depthBuffer != c_noDepthFade)
	{
		Texture2D<float> depths = ResourceDescriptorHeap[g_draw.depthBuffer];
		fade = DepthFade(input, depths.Load(int3(input.pos.xy, 0)));
	}
	return ParticleColor(input, fade);
}
