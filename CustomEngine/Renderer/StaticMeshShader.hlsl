#include "Mesh.hlsli"

// The vertices of a static mesh are in the space of its model already.
float4x4 VertexMatrix(uint vertex)
{
	return float4x4(1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f);
}

#include "MeshShader.hlsli"
