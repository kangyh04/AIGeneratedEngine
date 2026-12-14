#include "DepthOfField.hlsli"

// Of each of the 4 pixels another one of its RHI::c_multisampleCount = 4 samples. Those spread over a pixel without two in a row or a
// column, so these do over the texel, at a quarter of the time of reading all 16.
float4 main(BackgroundVertexOutput input) : SV_Target
{
	Texture2DMS<float4> scene = ResourceDescriptorHeap[g_draw.source];
	Texture2DMS<float> depth = ResourceDescriptorHeap[g_draw.depth];
	const float4 bloom = TexelBloom(input.pos.xy);
	BlockSamples samples = (BlockSamples)0;
	for (uint index = 0; index < c_blockPixels; index++)
	{
		const int2 pixel = BlockPixel(input.pos.xy, index);
		samples.Add(scene.Load(pixel, index) + bloom, depth.Load(pixel, index));
	}
	return samples.Result();
}
