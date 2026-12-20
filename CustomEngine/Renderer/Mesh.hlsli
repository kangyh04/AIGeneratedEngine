#pragma once

#include "DrawConstants.hlsli"
#include "Instancing.hlsli"

// Matches MeshDrawConstants in MeshPass.cpp.
struct MeshDrawConstants
{
	InstanceDraw instances;
	uint frameConstants;
	uint vertices;
	uint meshletVertices;
	uint meshlets;
	uint triangles;
	uint firstMeshlet;		// The groups of an instance draw the meshlets from this one on.
	uint materials;			// The materials of the submeshes of the mesh,
	uint material;			// of which the one of this draw.
	uint skin;				// Only SkinnedMeshShader reads the skin vertices and the joint matrices of the frame.
	uint jointMatrices;
	// Only StaticMeshTaskShader reads these (MeshletCulling.hlsli): the meshlets of the draw for one instance, the bindless index of
	// their bounds, of the views and which of them the draw is of, whether it culls meshlets, and the writable index of the count of
	// the meshlets that it draws, or c_noCounter.
	uint meshletCount;
	uint meshletBounds;
	uint views;
	uint view;
	uint cullMeshlets;
	uint drawnMeshlets;
};

DRAW_CONSTANTS(MeshDrawConstants, g_draw);

static const uint c_noTexture = 0xFFFFFFFF;

// Matches MeshMaterial in MeshPass.cpp: the material of a submesh (Meshes\MeshFile.h) with the bindless indices of its textures,
// each a Texture2DArray<float4> of one slice, or c_noTexture for those it does not have, and of their samplers.
struct Material
{
	float4 baseColor;		// Linear; alpha does not show.
	float3 emissive;		// Linear.
	float metallic;
	float roughness;
	float normalScale;
	uint baseColorTexture;	// sRGB.
	uint metallicRoughnessTexture;
	uint normalTexture;		// x and y of the normal in red and green.
	uint emissiveTexture;	// sRGB.
	uint occlusionTexture;	// Occlusion in red.
	float occlusionStrength;
	uint baseColorSampler;
	uint metallicRoughnessSampler;
	uint normalSampler;
	uint emissiveSampler;
	uint occlusionSampler;
	uint3 padding;			// Makes the size the 96 bytes of the C++ structure.
};

struct MeshVertexOutput
{
	float4 pos : SV_Position;
	float3 worldPosition : POSITION0;
	float3 normal : NORMAL0;	// In world space, not normalized.
	float4 tangent : TANGENT0;	// x, y, z in world space, not normalized, and the sign of the bitangent.
	float2 uv : TEXCOORD0;
	nointerpolation float3 emissive : COLOR0;	// Of the instance.
};
