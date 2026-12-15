#include "DrawConstants.hlsli"

// Matches ClearCountConstants in MeshPass.cpp.
struct ClearCountConstants
{
	uint count;	// Writable index of a RWStructuredBuffer<uint>.
};

DRAW_CONSTANTS(ClearCountConstants, g_constants);

// Sets the first element to 0.
[numthreads(1, 1, 1)]
void main()
{
	RWStructuredBuffer<uint> count = ResourceDescriptorHeap[g_constants.count];
	count[0] = 0;
}
