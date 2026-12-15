#include "KeptCells.hlsli"

// Matches ColorVertex in VertexColorPixelShader.hlsl.
struct ColorVertex
{
	float4 pos : SV_Position;
	nointerpolation float4 color : COLOR0;
};

static const uint c_cornerCount = 4;
static const uint c_triangleCount = 2;
static const float c_colorStep = 4.0f / 255.0f;	// Matches main.cpp.

// Each group covers the cell of the payload at its place, in a color that says the cell and the row, each thread writes one corner.
[outputtopology("triangle")]
[numthreads(c_cornerCount, 1, 1)]
void main(uint thread : SV_GroupThreadID, uint group : SV_GroupID, in payload KeptCellsPayload input,
	out vertices ColorVertex outVertices[c_cornerCount], out indices uint3 outTriangles[c_triangleCount])
{
	SetMeshOutputCounts(c_cornerCount, c_triangleCount);

	const uint cell = input.cells[group];
	const float2 corner = float2(thread & 1, thread >> 1);
	const float2 place = (float2(cell, input.row) + corner) / float2(c_cellsPerRow, g_constants.rows);
	outVertices[thread].pos = float4(place.x * 2.0f - 1.0f, 1.0f - place.y * 2.0f, 0.0f, 1.0f);
	outVertices[thread].color = float4((cell + 1) * c_colorStep, (input.row + 1) * c_colorStep, 0.0f, 1.0f);

	if (thread < c_triangleCount)
	{
		outTriangles[thread] = thread == 0 ? uint3(0, 1, 2) : uint3(2, 1, 3);
	}
}
