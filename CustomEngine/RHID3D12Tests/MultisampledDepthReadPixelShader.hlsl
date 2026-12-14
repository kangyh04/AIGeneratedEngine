#include "..\Renderer\DrawConstants.hlsli"

// The first two members match SpriteDrawConstants, which SpriteMeshShader reads to place the quad. Matches DepthReadDrawConstants
// in main.cpp.
struct DepthReadDrawConstants
{
	float4x4 transform;
	float4 uvRect;
	uint depthBuffer;	// A Texture2DMS<float> of depths.
};

DRAW_CONSTANTS(DepthReadDrawConstants, g_draw);

static const uint c_sampleCount = 4;	// Matches RHI::c_multisampleCount.

// Matches SpriteVertex in Sprite.hlsli.
struct SpriteVertex
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
};

// Writes the smallest depth of the samples of the pixel into red and the largest into green.
float4 main(SpriteVertex input) : SV_Target
{
	Texture2DMS<float> depths = ResourceDescriptorHeap[g_draw.depthBuffer];
	float smallest = 1.0f;
	float largest = 0.0f;
	for (uint index = 0; index < c_sampleCount; index++)
	{
		const float depth = depths.Load(int2(input.pos.xy), index);
		smallest = min(smallest, depth);
		largest = max(largest, depth);
	}
	return float4(smallest, largest, 0.0f, 1.0f);
}
