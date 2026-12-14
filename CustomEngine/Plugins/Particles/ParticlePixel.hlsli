#pragma once

#include "ParticleDraw.hlsli"

// The distance along the view of the depth of a perspective projection that maps nearZ to 0 and farZ to 1 (Math::PerspectiveFovRH).
float LinearDepth(float depth)
{
	return g_draw.nearZ * g_draw.farZ / (g_draw.farZ - depth * (g_draw.farZ - g_draw.nearZ));
}

// What is left of the particle in front of the scene of this depth: less and less to 0 as the particle nears the scene behind it.
float DepthFade(ParticleVertex input, float depth)
{
	return saturate((LinearDepth(depth) - input.viewDepth) / g_draw.fadeDistance);
}

// The texel, with its color multiplied by its alpha, times the color of the life and the fade, as premultiplied alpha blending takes
// it: with the alpha 0 it only adds.
float4 ParticleColor(ParticleVertex input, float fade)
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	const float4 texel = image.Sample(imageSampler, float3(input.uv, input.slice));
	const float coverage = input.color.a * fade;
	const float alpha = GetSettings().additive != 0 ? 0.0f : texel.a * coverage;
	return float4(texel.rgb * input.color.rgb * coverage, alpha);
}
