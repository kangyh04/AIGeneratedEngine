#include "Bloom.hlsli"

float4 main(BackgroundVertexOutput input) : SV_Target
{
	Texture2D<float4> scene = ResourceDescriptorHeap[g_draw.source];
	WeightedColors colors = { float3(0.0f, 0.0f, 0.0f), 0.0f };
	for (uint pixel = 0; pixel < c_blockPixels; pixel++)
	{
		colors.Add(scene.Load(int3(BlockPixel(input.pos.xy, pixel), 0)).rgb);
	}
	return FirstLevel(colors);
}
