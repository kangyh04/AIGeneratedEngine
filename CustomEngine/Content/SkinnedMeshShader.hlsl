#include "Mesh.hlsli"

// The structure and the limits match SkinVertex in Meshes\MeshFile.h and c_maxJoints in Meshes\Skeleton.h.
struct SkinVertex
{
	uint joints;	// Four 8-bit joint indices, the first in the lowest bits.
	float4 weights;	// They add up to 1.
};

static const uint c_jointsPerVertex = 4;
static const uint c_jointIndexBits = 8;
static const uint c_maxJoints = 256;
static const uint c_jointIndexMask = c_maxJoints - 1;	// An 8-bit index reaches each of the c_maxJoints matrices.

// Linear blend skinning: the vertex moves with the joint matrices of its four joints, weighted.
float3 ModelPosition(uint vertex, float3 position)
{
	StructuredBuffer<SkinVertex> skin = ResourceDescriptorHeap[g_draw.skin];
	// c_maxJoints matrices that MeshPass writes, one for each joint: its inverse bind matrix, then its global transform, transposed.
	StructuredBuffer<float4x4> jointMatrices = ResourceDescriptorHeap[g_draw.jointMatrices];
	const SkinVertex skinVertex = skin[vertex];
	float4x4 skinning = (float4x4)0;
	[unroll]
	for (uint k = 0; k < c_jointsPerVertex; k++)
	{
		const uint joint = (skinVertex.joints >> (k * c_jointIndexBits)) & c_jointIndexMask;
		skinning += skinVertex.weights[k] * jointMatrices[joint];
	}
	return mul(float4(position, 1.0f), skinning).xyz;
}

#include "MeshShader.hlsli"
