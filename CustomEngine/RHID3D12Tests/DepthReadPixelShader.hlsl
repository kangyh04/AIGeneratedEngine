#include "..\Renderer\DrawConstants.hlsli"

// The first two members match SpriteDrawConstants, which SpriteMeshShader reads to place the quad. Matches DepthReadDrawConstants
// in main.cpp.
struct DepthReadDrawConstants
{
	float4x4 transform;
	float4 uvRect;
	uint depthBuffer;	// A Texture2D<float> of depths.
};

DRAW_CONSTANTS(DepthReadDrawConstants, g_draw);

// Matches SpriteVertex in Sprite.hlsli.
struct SpriteVertex
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
};

// Writes the depth of the depth buffer at the pixel into red and the depth of the draw into green.
float4 main(SpriteVertex input) : SV_Target
{
	Texture2D<float> depths = ResourceDescriptorHeap[g_draw.depthBuffer];
	return float4(depths.Load(int3(input.pos.xy, 0)), input.pos.z, 0.0f, 1.0f);
}
