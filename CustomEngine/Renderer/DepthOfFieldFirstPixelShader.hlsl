#include "DepthOfField.hlsli"

float4 main(BackgroundVertexOutput input) : SV_Target
{
	Texture2D<float4> scene = ResourceDescriptorHeap[g_draw.source];
	Texture2D<float> depth = ResourceDescriptorHeap[g_draw.depth];
	const float4 bloom = TexelBloom(input.pos.xy);
	BlockSamples samples = (BlockSamples)0;
	for (uint index = 0; index < c_blockPixels; index++)
	{
		const int3 pixel = int3(BlockPixel(input.pos.xy, index), 0);
		samples.Add(scene.Load(pixel) + bloom, depth.Load(pixel));
	}
	return samples.Result();
}
