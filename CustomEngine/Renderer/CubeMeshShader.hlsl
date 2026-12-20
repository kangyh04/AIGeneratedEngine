#include "Cube.hlsli"
#include "Frame.hlsli"

// The structures match the ones in WorldRenderer.cpp.
struct Vertex
{
	float3 position;
	float3 normal;
	float3 color;
};

struct Meshlet
{
	uint firstVertex;
	uint vertexCount;
	uint firstTriangle;
	uint triangleCount;
};

static const uint c_maxVertices = 64;
static const uint c_maxTriangles = 126;

// Each group draws one meshlet of one instance, each thread writes one vertex and one triangle of it. Along x the groups go over the
// meshlets, along y over the instances.
[outputtopology("triangle")]
[numthreads(c_maxTriangles, 1, 1)]
void main(uint3 group : SV_GroupID, uint thread : SV_GroupThreadID,
	out vertices VertexOutput outVertices[c_maxVertices], out indices uint3 outTriangles[c_maxTriangles])
{
	StructuredBuffer<FrameConstants> frameConstants = ResourceDescriptorHeap[g_draw.frameConstants];
	StructuredBuffer<Vertex> vertexBuffer = ResourceDescriptorHeap[g_draw.vertices];
	StructuredBuffer<Meshlet> meshlets = ResourceDescriptorHeap[g_draw.meshlets];
	StructuredBuffer<uint> triangles = ResourceDescriptorHeap[g_draw.triangles];

	const Meshlet meshlet = meshlets[group.x];
	SetMeshOutputCounts(meshlet.vertexCount, meshlet.triangleCount);

	if (thread < meshlet.vertexCount)
	{
		const Vertex vertex = vertexBuffer[meshlet.firstVertex + thread];
		const FrameConstants constants = frameConstants[0];
		const Instance instance = LoadInstance(g_draw.instances, group.y);

		const float4 worldPosition = mul(float4(vertex.position, 1.0f), instance.model);
		outVertices[thread].pos = mul(mul(worldPosition, constants.view), constants.projection);
		outVertices[thread].worldPosition = worldPosition.xyz;
		outVertices[thread].normal = mul(vertex.normal, NormalMatrix(instance.model));
		outVertices[thread].color = vertex.color;
		outVertices[thread].emissive = UnpackEmissive(instance.emissive);
	}

	if (thread < meshlet.triangleCount)
	{
		// Three 8-bit vertex indices, counted from the first vertex of the meshlet.
		const uint packed = triangles[meshlet.firstTriangle + thread];
		outTriangles[thread] = uint3(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF);
	}
}
