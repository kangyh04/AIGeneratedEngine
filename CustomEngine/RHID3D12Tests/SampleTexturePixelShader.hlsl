#include "..\Renderer\DrawConstants.hlsli"

// The first two members match SpriteDrawConstants, which SpriteMeshShader reads to place the quad. Matches SampleDrawConstants in
// main.cpp.
struct SampleDrawConstants
{
	float4x4 transform;
	float4 uvRect;
	float4 coordinates;	// The direction into a cube in xyz, or the texture coordinates of a 2D texture in xy.
	uint texture;
	uint textureSampler;
	float mipLevel;
	uint cube;			// Nonzero for a cube.
};

DRAW_CONSTANTS(SampleDrawConstants, g_draw);

// Writes one sample of the texture at the coordinates and mip level of the draw.
float4 main() : SV_Target
{
	SamplerState textureSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	if (g_draw.cube != 0)
	{
		TextureCube<float4> cube = ResourceDescriptorHeap[g_draw.texture];
		return cube.SampleLevel(textureSampler, g_draw.coordinates.xyz, g_draw.mipLevel);
	}
	Texture2D<float4> image = ResourceDescriptorHeap[g_draw.texture];
	return image.SampleLevel(textureSampler, g_draw.coordinates.xy, g_draw.mipLevel);
}
