#include "DrawConstants.hlsli"

// Matches ResolveDrawConstants in WorldRenderer.cpp.
struct ResolveDrawConstants
{
	uint texture;	// Texture2DMS<float4> of the size of the render target.
};

DRAW_CONSTANTS(ResolveDrawConstants, g_draw);

static const uint c_sampleCount = 4;	// Matches RHI::c_multisampleCount.

// The average of the samples of the pixel. It is linear, as reading an Srgb texture decodes each sample and writing to an Srgb render
// target encodes the average.
float4 main(float4 pos : SV_Position) : SV_Target
{
	Texture2DMS<float4> samples = ResourceDescriptorHeap[g_draw.texture];
	float4 sum = 0.0f;
	for (uint index = 0; index < c_sampleCount; index++)
	{
		sum += samples.Load(int2(pos.xy), index);
	}
	return sum / c_sampleCount;
}
