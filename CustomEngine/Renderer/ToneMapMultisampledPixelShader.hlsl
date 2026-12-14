#include "ToneMap.hlsli"

static const uint c_sampleCount = 4;	// Matches RHI::c_multisampleCount.

// Each sample is tone mapped before they are averaged: the average of the light itself would leave an edge next to a very bright
// surface as bright as that surface, so without the colors between.
float4 main(BackgroundVertexOutput input) : SV_Target
{
	Texture2DMS<float4> scene = ResourceDescriptorHeap[g_draw.scene];
	const int2 pixel = int2(input.pos.xy);
	const float4 bloom = Bloom(input.pos.xy);
	const float4 blurred = Blurred(input.pos.xy);
	float3 sum = 0.0f;
	for (uint index = 0; index < c_sampleCount; index++)
	{
		float depth = 0.0f;
		if (g_draw.blur != 0.0f)
		{
			Texture2DMS<float> depths = ResourceDescriptorHeap[g_draw.depth];
			depth = depths.Load(pixel, index);
		}
		sum += ShownSample(scene.Load(pixel, index), depth, bloom, blurred);
	}
	return float4(Grade(sum / c_sampleCount, input.ndc), 1.0f);
}
