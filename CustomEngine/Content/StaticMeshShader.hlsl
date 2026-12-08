#include "Mesh.hlsli"

// The vertices of a static mesh are in the space of its model already.
float3 ModelPosition(uint vertex, float3 position)
{
	return position;
}

#include "MeshShader.hlsli"
