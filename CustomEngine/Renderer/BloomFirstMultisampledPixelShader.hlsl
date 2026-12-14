#include "Bloom.hlsli"

static const uint c_sampleCount = 4;	// Matches RHI::c_multisampleCount.

float4 main(BackgroundVertexOutput input) : SV_Target
{
	Texture2DMS<float4> scene = ResourceDescriptorHeap[g_draw.source];
	WeightedColors colors = { float3(0.0f, 0.0f, 0.0f), 0.0f };
	for (uint pixel = 0; pixel < c_blockPixels; pixel++)
	{
		for (uint index = 0; index < c_sampleCount; index++)
		{
			colors.Add(scene.Load(BlockPixel(input.pos.xy, pixel), index).rgb);
		}
	}
	return FirstLevel(colors);
}
