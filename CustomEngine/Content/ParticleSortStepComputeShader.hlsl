#include "Particle.hlsli"

// Matches SortStepConstants in ParticleSimulation.cpp.
struct SortStepConstants
{
	uint sortList;		// RWStructuredBuffer<SortEntry> of `sortSize` entries.
	uint sortSize;		// A power of two.
	uint blockSize;		// Of the bitonic merge: 2, 4, ... up to sortSize.
	uint distance;		// Between the entries that a thread compares: blockSize / 2, ... down to 1.
};

DRAW_CONSTANTS(SortStepConstants, g_constants);

// One compare and exchange step of a bitonic sort: each thread orders two entries. Blocks alternate the direction, so that the
// last merge, of the whole list, ends with the largest depth first.
[numthreads(c_computeGroupSize, 1, 1)]
void main(uint thread : SV_DispatchThreadID)
{
	if (thread >= g_constants.sortSize / 2)
	{
		return;
	}
	const uint distance = g_constants.distance;
	const uint low = (thread / distance) * 2 * distance + thread % distance;
	const uint high = low + distance;
	const bool farFirst = (low & g_constants.blockSize) == 0;

	RWStructuredBuffer<SortEntry> sortList = ResourceDescriptorHeap[g_constants.sortList];
	const SortEntry a = sortList[low];
	const SortEntry b = sortList[high];
	if (farFirst ? a.depth < b.depth : a.depth > b.depth)
	{
		sortList[low] = b;
		sortList[high] = a;
	}
}
