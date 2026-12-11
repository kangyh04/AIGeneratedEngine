#include "..\Renderer\DrawConstants.hlsli"

// The first two members match SpriteDrawConstants, which SpriteMeshShader reads to place the quad. Matches DepthSampleDrawConstants
// in main.cpp.
struct DepthSampleDrawConstants
{
	float4x4 transform;
	float4 uvRect;
	float4 coordinates;	// The texture coordinates in xy, the slice in z and the depth to compare with in w.
	uint texture;		// A Texture2DArray<float> of depths.
	uint textureSampler;	// A comparison sampler.
};

DRAW_CONSTANTS(DepthSampleDrawConstants, g_draw);

// Writes the comparison of the depth of the draw with the depth texture at the coordinates and slice of the draw into red.
float4 main() : SV_Target
{
	Texture2DArray<float> depths = ResourceDescriptorHeap[g_draw.texture];
	SamplerComparisonState comparison = SamplerDescriptorHeap[g_draw.textureSampler];
	return float4(depths.SampleCmpLevelZero(comparison, g_draw.coordinates.xyz, g_draw.coordinates.w), 0.0f, 0.0f, 1.0f);
}
