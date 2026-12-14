#include "ParticleDraw.hlsli"

// The distance along the view of the depth of a perspective projection that maps nearZ to 0 and farZ to 1 (Math::PerspectiveFovRH).
float LinearDepth(float depth)
{
	return g_draw.nearZ * g_draw.farZ / (g_draw.farZ - depth * (g_draw.farZ - g_draw.nearZ));
}

// The texel, with its color multiplied by its alpha, times the color of the life, as premultiplied alpha blending takes it: with
// the alpha 0 it only adds. With depth fade, both shrink to nothing as the particle nears the scene behind it.
float4 main(ParticleVertex input) : SV_Target
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	const float4 texel = image.Sample(imageSampler, float3(input.uv, input.slice));
	float coverage = input.color.a;
	if (g_draw.depthBuffer != c_noDepthFade)
	{
		Texture2D<float> depths = ResourceDescriptorHeap[g_draw.depthBuffer];
		const float sceneDepth = LinearDepth(depths.Load(int3(input.pos.xy, 0)));
		coverage *= saturate((sceneDepth - input.viewDepth) / g_draw.fadeDistance);
	}
	const float alpha = GetSettings().additive != 0 ? 0.0f : texel.a * coverage;
	return float4(texel.rgb * input.color.rgb * coverage, alpha);
}
