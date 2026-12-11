#include "..\Renderer\DrawConstants.hlsli"

// Matches ReverseAddConstants in main.cpp.
struct ReverseAddConstants
{
	uint source;			// A StructuredBuffer<uint>, or a RWStructuredBuffer<uint> if sourceWritable is nonzero.
	uint sourceWritable;
	uint destination;		// A RWStructuredBuffer<uint>.
	uint count;
	uint add;
};

DRAW_CONSTANTS(ReverseAddConstants, g_constants);

static const uint c_groupSize = 64;

uint ReadSource(uint index)
{
	if (g_constants.sourceWritable != 0)
	{
		RWStructuredBuffer<uint> source = ResourceDescriptorHeap[g_constants.source];
		return source[index];
	}
	StructuredBuffer<uint> source = ResourceDescriptorHeap[g_constants.source];
	return source[index];
}

// Element i of the first `count` elements of the destination becomes element count - 1 - i of the source plus `add`, so each group
// reads what other groups of an earlier dispatch wrote.
[numthreads(c_groupSize, 1, 1)]
void main(uint thread : SV_DispatchThreadID)
{
	if (thread < g_constants.count)
	{
		RWStructuredBuffer<uint> destination = ResourceDescriptorHeap[g_constants.destination];
		destination[thread] = ReadSource(g_constants.count - 1 - thread) + g_constants.add;
	}
}
