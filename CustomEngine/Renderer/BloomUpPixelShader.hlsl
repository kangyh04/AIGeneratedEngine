#include "Bloom.hlsli"

// The smaller level through a tent of 3 x 3 samples a texel apart, 1 2 1, 2 4 2, 1 2 1 sixteenths. BlendMode::PremultipliedAlpha
// adds it to the level, as its alpha is 0.
float4 main(BackgroundVertexOutput input) : SV_Target
{
	const float2 position = 0.5f * input.pos.xy;
	const float3 corners = SampleSource(position, float2(-1.0f, -1.0f)) + SampleSource(position, float2(1.0f, -1.0f)) +
		SampleSource(position, float2(-1.0f, 1.0f)) + SampleSource(position, float2(1.0f, 1.0f));
	const float3 sides = SampleSource(position, float2(0.0f, -1.0f)) + SampleSource(position, float2(-1.0f, 0.0f)) +
		SampleSource(position, float2(1.0f, 0.0f)) + SampleSource(position, float2(0.0f, 1.0f));
	return float4(0.0625f * corners + 0.125f * sides + 0.25f * SampleSource(position, float2(0.0f, 0.0f)), 0.0f);
}
