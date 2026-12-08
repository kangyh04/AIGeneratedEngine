#include "Background.hlsli"

static const uint c_corners = 3;

// One triangle that covers the viewport: its corners (-1, -1), (3, -1) and (-1, 3) put the viewport, from -1 to 1, inside it. At
// w = 1 the coordinates are already normalized, and z = 1 is the far plane.
[outputtopology("triangle")]
[numthreads(c_corners, 1, 1)]
void main(uint thread : SV_GroupThreadID, out vertices BackgroundVertexOutput outVertices[c_corners], out indices uint3 outTriangles[1])
{
	SetMeshOutputCounts(c_corners, 1);
	const float2 ndc = float2(thread == 1 ? 3.0f : -1.0f, thread == 2 ? 3.0f : -1.0f);
	outVertices[thread].pos = float4(ndc, 1.0f, 1.0f);
	outVertices[thread].ndc = ndc;
	if (thread == 0)
	{
		outTriangles[0] = uint3(0, 1, 2);
	}
}
