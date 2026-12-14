#include "ParticlePixel.hlsli"

static const uint c_sampleCount = 4;	// Matches RHI::c_multisampleCount.

// As ParticlePixelShader, from the farthest of the samples of the pixel: where a nearer object covers some of them, the depth test
// already takes the particle away from those, and fading by their depth too would leave a faint band along the edge of the object.
float4 main(ParticleVertex input) : SV_Target
{
	float fade = 1.0f;
	if (g_draw.depthBuffer != c_noDepthFade)
	{
		Texture2DMS<float> depths = ResourceDescriptorHeap[g_draw.depthBuffer];
		float depth = 0.0f;
		for (uint index = 0; index < c_sampleCount; index++)
		{
			depth = max(depth, depths.Load(int2(input.pos.xy), index));
		}
		fade = DepthFade(input, depth);
	}
	return ParticleColor(input, fade);
}
