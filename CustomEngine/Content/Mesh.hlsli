#pragma once

#include "DrawConstants.hlsli"

// Matches MeshDrawConstants in MeshPass.cpp.
struct MeshDrawConstants
{
	float4x4 model;
	float4 baseColor;		// Encoded like the render target; alpha does not show.
	uint frameConstants;
	uint vertices;
	uint meshletVertices;
	uint meshlets;
	uint triangles;
	uint firstMeshlet;		// The groups of a dispatch draw the meshlets from this one on.
	uint texture;			// c_noTexture if there is none.
	uint textureSampler;
	uint skin;				// Only SkinnedMeshShader reads the skin vertices and the joint matrices.
	uint jointMatrices;
};

DRAW_CONSTANTS(MeshDrawConstants, g_draw);

static const uint c_noTexture = 0xFFFFFFFF;

struct MeshVertexOutput
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
};
