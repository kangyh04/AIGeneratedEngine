#pragma once

#include "DrawConstants.hlsli"

// Matches MeshDrawConstants in MeshPass.cpp.
struct MeshDrawConstants
{
	float4x4 model;
	uint frameConstants;
	uint vertices;
	uint meshletVertices;
	uint meshlets;
	uint triangles;
	uint firstMeshlet;		// The groups of a dispatch draw the meshlets from this one on.
	uint materials;			// The materials of the submeshes of the mesh,
	uint material;			// of which the one of this draw.
	uint textureSampler;
	uint skin;				// Only SkinnedMeshShader reads the skin vertices and the joint matrices.
	uint jointMatrices;
};

DRAW_CONSTANTS(MeshDrawConstants, g_draw);

static const uint c_noTexture = 0xFFFFFFFF;

// Matches MeshMaterial in MeshPass.cpp: the material of a submesh (Meshes\MeshFile.h) with the bindless indices of its textures,
// c_noTexture for those it does not have.
struct Material
{
	float4 baseColor;		// Linear; alpha does not show.
	float3 emissive;		// Linear.
	float metallic;
	float roughness;
	float normalScale;
	uint baseColorTexture;	// sRGB.
	uint metallicRoughnessTexture;
	uint normalTexture;
	uint emissiveTexture;	// sRGB.
	uint occlusionTexture;	// Occlusion in red.
	float occlusionStrength;
};

struct MeshVertexOutput
{
	float4 pos : SV_Position;
	float3 worldPosition : POSITION0;
	float3 normal : NORMAL0;	// In world space, not normalized.
	float4 tangent : TANGENT0;	// x, y, z in world space, not normalized, and the sign of the bitangent.
	float2 uv : TEXCOORD0;
};
