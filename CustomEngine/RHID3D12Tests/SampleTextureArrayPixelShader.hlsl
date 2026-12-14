#include "..\Renderer\DrawConstants.hlsli"

// The first two members match SpriteDrawConstants, which SpriteMeshShader reads to place the quad. Matches ArraySampleDrawConstants
// in main.cpp.
struct ArraySampleDrawConstants
{
	float4x4 transform;
	float4 uvRect;
	float4 coordinates;	// The texture coordinates in xy, the slice in z and the mip level in w.
	float4 gradients;	// How much the texture coordinates change from a pixel to the next, to the right in xy and down in zw.
	uint texture;		// A Texture2DArray<float4>.
	uint textureSampler;
	uint useGradients;	// Nonzero to take the mips and the anisotropy from the gradients instead of the mip level.
};

DRAW_CONSTANTS(ArraySampleDrawConstants, g_draw);

// Writes one sample of the texture at the coordinates of the draw.
float4 main() : SV_Target
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	SamplerState textureSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	if (g_draw.useGradients != 0)
	{
		return image.SampleGrad(textureSampler, g_draw.coordinates.xyz, g_draw.gradients.xy, g_draw.gradients.zw);
	}
	return image.SampleLevel(textureSampler, g_draw.coordinates.xyz, g_draw.coordinates.w);
}
