#include "..\Renderer\DrawConstants.hlsli"

// Matches GroupGridConstants in main.cpp.
struct GroupGridConstants
{
	uint columns;		// Of cells in the viewport.
	uint rows;
	uint rowsPerLayer;	// The groups with z 1 start this many rows below those with z 0, and so on.
};

DRAW_CONSTANTS(GroupGridConstants, g_constants);

// Matches ColorVertex in VertexColorPixelShader.hlsl.
struct ColorVertex
{
	float4 pos : SV_Position;
	nointerpolation float4 color : COLOR0;
};

static const uint c_cornerCount = 4;
static const uint c_triangleCount = 2;
static const float c_colorStep = 50.0f / 255.0f;	// Matches main.cpp.

// Each group covers the cell of its place in the dispatch, in a color that says the place, each thread writes one corner.
[outputtopology("triangle")]
[numthreads(c_cornerCount, 1, 1)]
void main(uint thread : SV_GroupThreadID, uint3 group : SV_GroupID, out vertices ColorVertex outVertices[c_cornerCount],
	out indices uint3 outTriangles[c_triangleCount])
{
	SetMeshOutputCounts(c_cornerCount, c_triangleCount);

	const float2 corner = float2(thread & 1, thread >> 1);
	const float2 cell = float2(group.x, group.y + group.z * g_constants.rowsPerLayer);
	const float2 place = (cell + corner) / float2(g_constants.columns, g_constants.rows);
	outVertices[thread].pos = float4(place.x * 2.0f - 1.0f, 1.0f - place.y * 2.0f, 0.0f, 1.0f);
	outVertices[thread].color = float4((group + 1) * c_colorStep, 1.0f);

	if (thread < c_triangleCount)
	{
		outTriangles[thread] = thread == 0 ? uint3(0, 1, 2) : uint3(2, 1, 3);
	}
}
