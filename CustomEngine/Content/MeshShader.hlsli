// The mesh shader of the meshes of MeshPass, which a mesh shader file includes after Mesh.hlsli and a definition of
// float3 ModelPosition(uint vertex, float3 position): where the vertex at that index of the vertex buffer is in the space of the model.

struct FrameConstants
{
	float4x4 view;
	float4x4 projection;
};

// The structures and limits match the ones in Meshes\MeshFile.h.
struct MeshVertex
{
	float3 position;
	float2 uv;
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

// Each group draws one meshlet, each thread writes one vertex and one triangle of it.
[outputtopology("triangle")]
[numthreads(c_maxTriangles, 1, 1)]
void main(uint group : SV_GroupID, uint thread : SV_GroupThreadID,
	out vertices MeshVertexOutput outVertices[c_maxVertices], out indices uint3 outTriangles[c_maxTriangles])
{
	StructuredBuffer<FrameConstants> frameConstants = ResourceDescriptorHeap[g_draw.frameConstants];
	StructuredBuffer<MeshVertex> vertexBuffer = ResourceDescriptorHeap[g_draw.vertices];
	StructuredBuffer<uint> meshletVertices = ResourceDescriptorHeap[g_draw.meshletVertices];
	StructuredBuffer<Meshlet> meshlets = ResourceDescriptorHeap[g_draw.meshlets];
	StructuredBuffer<uint> triangles = ResourceDescriptorHeap[g_draw.triangles];

	const Meshlet meshlet = meshlets[g_draw.firstMeshlet + group];
	SetMeshOutputCounts(meshlet.vertexCount, meshlet.triangleCount);

	if (thread < meshlet.vertexCount)
	{
		const uint index = meshletVertices[meshlet.firstVertex + thread];
		const MeshVertex vertex = vertexBuffer[index];
		const FrameConstants constants = frameConstants[0];

		float4 pos = float4(ModelPosition(index, vertex.position), 1.0f);
		pos = mul(pos, g_draw.model);
		pos = mul(pos, constants.view);
		pos = mul(pos, constants.projection);

		outVertices[thread].pos = pos;
		outVertices[thread].uv = vertex.uv;
	}

	if (thread < meshlet.triangleCount)
	{
		// Three 8-bit vertex indices, counted from the first vertex of the meshlet.
		const uint packed = triangles[meshlet.firstTriangle + thread];
		outTriangles[thread] = uint3(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF);
	}
}
