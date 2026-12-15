#include "InstanceCulling.hlsli"

DRAW_CONSTANTS(CullConstants, g_constants);

// How far outside a plane a box still counts as inside, as a part of the sum of the sizes of what the distance adds up. A product and
// the three sums after it are each off by at most 2^-23 of their result (half of that in Direct3D, where rounding is to nearest), so
// the distance is off by less than 2^-20 of that sum and no box that reaches the plane falls below the margin.
static const float c_roundingMargin = 1.0f / (1 << 20);

// Spatial::OverlapFrustum in float: false only for a box wholly on the outer side of a plane.
bool MayMeet(Frustum frustum, float3 boundsMin, float3 boundsMax)
{
	if (!all(isfinite(boundsMin)) || !all(isfinite(boundsMax)))
	{
		return true;
	}
	for (uint i = 0; i < 6; i++)
	{
		// The corner furthest along the normal of the plane.
		const float4 plane = frustum.planes[i];
		const float3 corner = select(plane.xyz >= 0.0f, boundsMax, boundsMin);
		precise const float3 products = plane.xyz * corner;
		precise const float distance = products.x + products.y + products.z + plane.w;
		precise const float size = abs(products.x) + abs(products.y) + abs(products.z) + abs(plane.w);
		if (distance < -c_roundingMargin * size)
		{
			return false;
		}
	}
	return true;
}

groupshared uint g_mark;

// Along x a group for each part of the batch, along y the views.
[numthreads(c_partSize, 1, 1)]
void main(uint2 thread : SV_DispatchThreadID, uint2 group : SV_GroupID, uint bit : SV_GroupThreadID)
{
	if (bit == 0)
	{
		g_mark = 0;
	}
	GroupMemoryBarrierWithGroupSync();
	if (thread.x < g_constants.instanceCount)
	{
		StructuredBuffer<Instance> instances = ResourceDescriptorHeap[g_constants.instances];
		StructuredBuffer<Frustum> frustums = ResourceDescriptorHeap[g_constants.frustums];
		const uint index = g_constants.firstInstance + thread.x;
		if (MayMeet(frustums[thread.y], instances[index].boundsMin, instances[index].boundsMax))
		{
			InterlockedOr(g_mark, 1u << bit);
		}
	}
	GroupMemoryBarrierWithGroupSync();
	if (bit == 0)
	{
		RWStructuredBuffer<uint> marks = ResourceDescriptorHeap[g_constants.marks];
		marks[thread.y * g_constants.instancesPerView + g_constants.firstInstance + group.x] = g_mark;
	}
}
