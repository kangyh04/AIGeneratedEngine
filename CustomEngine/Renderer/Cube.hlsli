#pragma once

#include "DrawConstants.hlsli"
#include "Instancing.hlsli"

// The structure matches the one in WorldRenderer.cpp.
struct DrawConstants
{
	InstanceDraw instances;
	uint frameConstants;
	uint vertices;
	uint meshlets;
	uint triangles;
};

DRAW_CONSTANTS(DrawConstants, g_draw);

struct VertexOutput
{
	float4 pos : SV_Position;
	float3 worldPosition : POSITION0;
	float3 normal : NORMAL0;	// In world space, not normalized.
	float3 color : COLOR0;		// Linear.
	nointerpolation float3 emissive : COLOR1;	// Of the instance.
};
