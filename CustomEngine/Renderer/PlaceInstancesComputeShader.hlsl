#include "InstanceCulling.hlsli"

DRAW_CONSTANTS(CullConstants, g_constants);

// Along x a thread for each part of the batch, along y the views.
[numthreads(c_placeGroupSize, 1, 1)]
void main(uint2 thread : SV_DispatchThreadID)
{
	const uint first = thread.x * c_partSize;
	if (first >= g_constants.instanceCount)
	{
		return;
	}
	RWStructuredBuffer<uint> marks = ResourceDescriptorHeap[g_constants.marks];
	RWStructuredBuffer<uint> visible = ResourceDescriptorHeap[g_constants.visible];
	const uint start = thread.y * g_constants.instancesPerView + g_constants.firstInstance;

	// The instances stay in their order, so that those that draw at the same depth look the same in every frame. A batch has few enough
	// parts that adding up those before takes less time than the culling.
	uint place = 0;
	for (uint before = 0; before < thread.x; before++)
	{
		place += countbits(marks[start + before]);
	}
	for (uint mark = marks[start + thread.x]; mark != 0; mark &= mark - 1)
	{
		visible[start + place] = g_constants.firstInstance + first + firstbitlow(mark);
		place++;
	}

	// Every draw of the batch shows the same instances.
	if (first + c_partSize >= g_constants.instanceCount)
	{
		StructuredBuffer<uint> groupCounts = ResourceDescriptorHeap[g_constants.groupCounts];
		RWStructuredBuffer<DrawArguments> arguments = ResourceDescriptorHeap[g_constants.arguments];
		for (uint i = 0; i < g_constants.drawCount; i++)
		{
			const uint draw = g_constants.firstDraw + i;
			const DrawArguments drawArguments = { groupCounts[draw], place, 1 };
			arguments[thread.y * g_constants.drawsPerView + draw] = drawArguments;
		}
	}
}
