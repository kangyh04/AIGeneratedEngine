#pragma once

#include "DrawConstants.hlsli"

// Matches BackgroundDrawConstants in EnvironmentPass.cpp.
struct BackgroundDrawConstants
{
	uint frameConstants;
};

DRAW_CONSTANTS(BackgroundDrawConstants, g_draw);

struct BackgroundVertexOutput
{
	float4 pos : SV_Position;
	float2 ndc : TEXCOORD0;	// x and y of the position in normalized device coordinates.
};
