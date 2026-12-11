#include "..\Renderer\DrawConstants.hlsli"

// Matches BufferQuadConstants in main.cpp.
struct BufferQuadConstants
{
	uint colors;	// A StructuredBuffer<uint> of RGBA8 colors, red in the lowest byte, one for each column.
	uint columns;	// Of the viewport.
};

DRAW_CONSTANTS(BufferQuadConstants, g_constants);

// Matches ColorVertex in VertexColorPixelShader.hlsl.
struct ColorVertex
{
	float4 pos : SV_Position;
	nointerpolation float4 color : COLOR0;
};

static const uint c_cornerCount = 4;
static const uint c_triangleCount = 2;
static const uint4 c_byteShifts = uint4(0, 8, 16, 24);
static const float c_byteMax = 255.0f;

// Group i covers column i of the viewport in the color of element i, each thread writes one corner.
[outputtopology("triangle")]
[numthreads(c_cornerCount, 1, 1)]
void main(uint thread : SV_GroupThreadID, uint group : SV_GroupID, out vertices ColorVertex outVertices[c_cornerCount],
	out indices uint3 outTriangles[c_triangleCount])
{
	SetMeshOutputCounts(c_cornerCount, c_triangleCount);

	StructuredBuffer<uint> colors = ResourceDescriptorHeap[g_constants.colors];
	const float2 corner = float2(thread & 1, thread >> 1);
	outVertices[thread].pos = float4((group + corner.x) / g_constants.columns * 2.0f - 1.0f, 1.0f - corner.y * 2.0f, 0.0f, 1.0f);
	outVertices[thread].color = float4((colors[group] >> c_byteShifts) & 0xFF) / c_byteMax;

	if (thread < c_triangleCount)
	{
		outTriangles[thread] = thread == 0 ? uint3(0, 1, 2) : uint3(2, 1, 3);
	}
}
