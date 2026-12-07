#include "Cube.hlsli"

float4 main(VertexOutput input) : SV_Target
{
	return float4(input.color, 1.0f);
}
