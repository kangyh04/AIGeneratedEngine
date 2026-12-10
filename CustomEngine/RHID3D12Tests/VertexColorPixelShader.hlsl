// Matches ColorVertex in BufferQuadMeshShader.hlsl.
struct ColorVertex
{
	float4 pos : SV_Position;
	nointerpolation float4 color : COLOR0;
};

float4 main(ColorVertex input) : SV_Target
{
	return input.color;
}
