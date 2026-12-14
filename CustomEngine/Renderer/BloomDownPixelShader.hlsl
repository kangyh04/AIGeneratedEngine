#include "Bloom.hlsli"

// The 13 samples of the half-size filter of Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", as
// https://learnopengl.com/Guest-Articles/2022/Phys.-Based-Bloom gives their weights: the position is a corner of four texels, so
// each sample is the average of four and together they cover 6 x 6, which keeps what moves from flickering.
float4 main(BackgroundVertexOutput input) : SV_Target
{
	const float2 position = 2.0f * input.pos.xy;
	const float3 corners = SampleSource(position, float2(-2.0f, -2.0f)) + SampleSource(position, float2(2.0f, -2.0f)) +
		SampleSource(position, float2(-2.0f, 2.0f)) + SampleSource(position, float2(2.0f, 2.0f));
	const float3 sides = SampleSource(position, float2(0.0f, -2.0f)) + SampleSource(position, float2(-2.0f, 0.0f)) +
		SampleSource(position, float2(2.0f, 0.0f)) + SampleSource(position, float2(0.0f, 2.0f));
	const float3 inner = SampleSource(position, float2(-1.0f, -1.0f)) + SampleSource(position, float2(1.0f, -1.0f)) +
		SampleSource(position, float2(-1.0f, 1.0f)) + SampleSource(position, float2(1.0f, 1.0f)) + SampleSource(position, float2(0.0f, 0.0f));
	return float4(0.03125f * corners + 0.0625f * sides + 0.125f * inner, 1.0f);
}
