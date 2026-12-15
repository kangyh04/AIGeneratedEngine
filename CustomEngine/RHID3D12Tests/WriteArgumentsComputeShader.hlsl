#include "..\Renderer\DrawConstants.hlsli"

// Matches WriteArgumentsConstants in main.cpp.
struct WriteArgumentsConstants
{
	uint source;		// A StructuredBuffer<Arguments>.
	uint destination;	// A RWStructuredBuffer<Arguments>.
	uint count;
	uint reversed;		// Nonzero writes them from the last to the first.
};

DRAW_CONSTANTS(WriteArgumentsConstants, g_constants);

// RHI::DispatchMeshArguments.
struct Arguments
{
	uint x;
	uint y;
	uint z;
};

[numthreads(1, 1, 1)]
void main(uint thread : SV_DispatchThreadID)
{
	StructuredBuffer<Arguments> source = ResourceDescriptorHeap[g_constants.source];
	RWStructuredBuffer<Arguments> destination = ResourceDescriptorHeap[g_constants.destination];
	destination[g_constants.reversed != 0 ? g_constants.count - 1 - thread : thread] = source[thread];
}
