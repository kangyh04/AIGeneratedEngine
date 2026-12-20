// The mesh shader of the meshes of MeshPass, which a mesh shader file includes after Mesh.hlsli and a definition of
// float4x4 VertexMatrix(uint vertex, Instance instance): the matrix that takes the vertex at that index of the vertex buffer to the
// space of the model of the instance. With TASK_PAYLOAD defined it runs after StaticMeshTaskShader and draws the meshlets of its
// payload.

#include "Frame.hlsli"
#ifdef TASK_PAYLOAD
#include "MeshletCulling.hlsli"
#endif

// The structures and limits match the ones in Meshes\MeshFile.h.
struct MeshVertex
{
	float3 position;
	float2 uv;
	float3 normal;
	float4 tangent;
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
// meshlets, along y over the instances, or along x over those of the payload.
[outputtopology("triangle")]
[numthreads(c_maxTriangles, 1, 1)]
void main(uint3 group : SV_GroupID, uint thread : SV_GroupThreadID,
#ifdef TASK_PAYLOAD
	in payload MeshletPayload input,
#endif
	out vertices MeshVertexOutput outVertices[c_maxVertices], out indices uint3 outTriangles[c_maxTriangles])
{
#ifdef TASK_PAYLOAD
	const uint drawn = input.meshlets[group.x];
	const uint place = input.place;
#else
	const uint drawn = group.x;
	const uint place = group.y;
#endif
	StructuredBuffer<FrameConstants> frameConstants = ResourceDescriptorHeap[g_draw.frameConstants];
	StructuredBuffer<MeshVertex> vertexBuffer = ResourceDescriptorHeap[g_draw.vertices];
	StructuredBuffer<uint> meshletVertices = ResourceDescriptorHeap[g_draw.meshletVertices];
	StructuredBuffer<Meshlet> meshlets = ResourceDescriptorHeap[g_draw.meshlets];
	StructuredBuffer<uint> triangles = ResourceDescriptorHeap[g_draw.triangles];

	const Meshlet meshlet = meshlets[g_draw.firstMeshlet + drawn];
	SetMeshOutputCounts(meshlet.vertexCount, meshlet.triangleCount);

	if (thread < meshlet.vertexCount)
	{
		const uint index = meshletVertices[meshlet.firstVertex + thread];
		const MeshVertex vertex = vertexBuffer[index];
		const FrameConstants constants = frameConstants[0];
		const Instance instance = LoadInstance(g_draw.instances, place);

		const float4x4 world = mul(VertexMatrix(index, instance), instance.model);
		const float4 worldPosition = mul(float4(vertex.position, 1.0f), world);
		outVertices[thread].pos = mul(mul(worldPosition, constants.view), constants.projection);
		outVertices[thread].worldPosition = worldPosition.xyz;
		outVertices[thread].normal = mul(vertex.normal, NormalMatrix(world));
		outVertices[thread].tangent = float4(mul(vertex.tangent.xyz, (float3x3)world), vertex.tangent.w * MirrorSign(world));
		outVertices[thread].uv = vertex.uv;
		outVertices[thread].emissive = UnpackEmissive(instance.emissive);
	}

	if (thread < meshlet.triangleCount)
	{
		// Three 8-bit vertex indices, counted from the first vertex of the meshlet.
		const uint packed = triangles[meshlet.firstTriangle + thread];
		outTriangles[thread] = uint3(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF);
	}
}
