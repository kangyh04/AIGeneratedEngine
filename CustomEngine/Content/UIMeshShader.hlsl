#include "UI.hlsli"

static const uint c_cornerCount = 4;
static const uint c_triangleCount = 2;

// One group draws one quad, a glyph or a button, each thread writes one of its corners.
[outputtopology("triangle")]
[numthreads(c_cornerCount, 1, 1)]
void main(uint thread : SV_GroupThreadID, uint group : SV_GroupID, out vertices UIVertex outVertices[c_cornerCount],
	out indices uint3 outTriangles[c_triangleCount])
{
	SetMeshOutputCounts(c_cornerCount, c_triangleCount);

	StructuredBuffer<UIQuad> quads = ResourceDescriptorHeap[g_draw.quads];
	const UIQuad quad = quads[g_draw.firstQuad + group];
	const float2 corner = float2(thread & 1, thread >> 1);
	const float2 pixel = quad.rect.xy + corner * quad.rect.zw;
	outVertices[thread].pos = float4(pixel.x * g_draw.toClip.x - 1.0f, 1.0f - pixel.y * g_draw.toClip.y, 0.0f, 1.0f);
	outVertices[thread].uv = quad.uvRect.xy + corner * quad.uvRect.zw;

	if (thread < c_triangleCount)
	{
		outTriangles[thread] = thread == 0 ? uint3(0, 1, 2) : uint3(2, 1, 3);
	}
}
