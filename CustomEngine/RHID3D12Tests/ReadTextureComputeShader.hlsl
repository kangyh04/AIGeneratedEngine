#include "..\Renderer\DrawConstants.hlsli"

// Matches ReadTextureConstants in main.cpp.
struct ReadTextureConstants
{
	uint texture;		// A Texture2D<float4>, or a Texture2DMS<float4> if sampleCount is above 1, of one row.
	uint sampleCount;
	uint destination;	// A RWStructuredBuffer<float4>.
	uint count;			// Of the samples of the row.
};

DRAW_CONSTANTS(ReadTextureConstants, g_constants);

static const uint c_groupSize = 64;

float4 ReadSample(uint index)
{
	if (g_constants.sampleCount > 1)
	{
		Texture2DMS<float4> samples = ResourceDescriptorHeap[g_constants.texture];
		return samples.Load(int2(index / g_constants.sampleCount, 0), index % g_constants.sampleCount);
	}
	Texture2D<float4> image = ResourceDescriptorHeap[g_constants.texture];
	return image.Load(int3(index, 0, 0));
}

// The samples of the row, pixel after pixel.
[numthreads(c_groupSize, 1, 1)]
void main(uint thread : SV_DispatchThreadID)
{
	if (thread < g_constants.count)
	{
		RWStructuredBuffer<float4> destination = ResourceDescriptorHeap[g_constants.destination];
		destination[thread] = ReadSample(thread);
	}
}
