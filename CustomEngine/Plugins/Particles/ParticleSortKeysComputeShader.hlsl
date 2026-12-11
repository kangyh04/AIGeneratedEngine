#include "Particle.hlsli"

// Matches SortKeysConstants in ParticleSimulation.cpp.
struct SortKeysConstants
{
	float3 cameraPosition;
	uint particles;		// StructuredBuffer<Particle> of `capacity` slots.
	float3 cameraForward;
	uint sortList;		// RWStructuredBuffer<SortEntry> of `sortSize` entries.
	uint capacity;
	uint sortSize;		// A power of two from `capacity` on.
};

DRAW_CONSTANTS(SortKeysConstants, g_constants);

// Entry i of the list becomes slot i of the ring with its depth.
[numthreads(c_computeGroupSize, 1, 1)]
void main(uint thread : SV_DispatchThreadID)
{
	if (thread >= g_constants.sortSize)
	{
		return;
	}
	SortEntry entry;
	entry.particle = thread;
	entry.depth = c_deadDepth;
	if (thread < g_constants.capacity)
	{
		StructuredBuffer<Particle> particles = ResourceDescriptorHeap[g_constants.particles];
		const Particle particle = particles[thread];
		if (IsAlive(particle))
		{
			entry.depth = dot(particle.position - g_constants.cameraPosition, g_constants.cameraForward);
		}
	}
	RWStructuredBuffer<SortEntry> sortList = ResourceDescriptorHeap[g_constants.sortList];
	sortList[thread] = entry;
}
