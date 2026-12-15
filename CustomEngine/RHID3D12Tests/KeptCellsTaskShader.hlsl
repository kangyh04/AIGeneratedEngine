#include "KeptCells.hlsli"

groupshared KeptCellsPayload g_payload;

// Each group launches a mesh shader group for each cell of its row that draws, which reads the cell from the payload.
[numthreads(c_cellsPerRow, 1, 1)]
void main(uint thread : SV_GroupThreadID, uint row : SV_GroupID)
{
	const uint keep = g_constants.keep[row];
	if ((keep >> thread) & 1)
	{
		g_payload.cells[countbits(keep & ((1u << thread) - 1))] = thread;
	}
	if (thread == 0)
	{
		g_payload.row = row;
		if (g_constants.counter != c_noCounter)
		{
			RWStructuredBuffer<uint> counter = ResourceDescriptorHeap[g_constants.counter];
			InterlockedAdd(counter[0], countbits(keep));
		}
	}
	DispatchMesh(countbits(keep), 1, 1, g_payload);
}
