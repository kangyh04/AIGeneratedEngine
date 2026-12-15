#include "Sprite.hlsli"

DRAW_CONSTANTS(SpriteDrawConstants, g_draw);

static const uint c_cornerCount = 4;
static const uint c_triangleCount = 2;

// One group draws one sprite, each thread writes one corner of its quad.
[outputtopology("triangle")]
[numthreads(c_cornerCount, 1, 1)]
void main(uint thread : SV_GroupThreadID, out vertices SpriteVertex outVertices[c_cornerCount],
	out indices uint3 outTriangles[c_triangleCount])
{
	SetMeshOutputCounts(c_cornerCount, c_triangleCount);

	const float2 corner = float2(thread & 1, thread >> 1);
	outVertices[thread].pos = mul(float4(corner, 0.0f, 1.0f), g_draw.transform);
	outVertices[thread].uv = g_draw.uvRect.xy + corner * g_draw.uvRect.zw;

	if (thread < c_triangleCount)
	{
		outTriangles[thread] = thread == 0 ? uint3(0, 1, 2) : uint3(2, 1, 3);
	}
}
