#pragma once

struct BackgroundVertexOutput
{
	float4 pos : SV_Position;
	float2 ndc : TEXCOORD0;	// x and y of the position in normalized device coordinates.
};
