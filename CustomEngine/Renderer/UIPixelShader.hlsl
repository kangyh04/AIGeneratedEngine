#include "UI.hlsli"

// Keeps the division finite where the texture coordinates do not change across pixels.
static const float c_minTexelsPerPixel = 1.0f / 1024.0f;

// Covers a pixel by how far its center is inside the outline of the glyph, so that the edge blends over about one pixel of the
// render target at any size: the screen derivatives of the texture coordinates give the texels of the atlas per pixel, and so the
// change of the value per pixel.
float GlyphCoverage(float2 uv)
{
	Texture2D<float> atlas = ResourceDescriptorHeap[g_draw.texture];
	SamplerState atlasSampler = SamplerDescriptorHeap[g_draw.textureSampler];
	const float value = atlas.Sample(atlasSampler, uv);
	const float2 texelsPerPixel = fwidth(uv) * g_draw.atlasSize;
	const float valuePerPixel = g_draw.valuePerTexel * max(0.5f * (texelsPerPixel.x + texelsPerPixel.y), c_minTexelsPerPixel);
	return saturate((value - g_draw.edgeValue) / valuePerPixel + 0.5f);
}

// The result has its color multiplied by alpha, which premultiplied alpha blending takes. So has a sprite sheet image (Sprites\Png.h),
// which the color multiplies. The kind is the same for the whole draw.
float4 main(UIVertex input) : SV_Target
{
	const float4 color = float4(g_draw.color.rgb * g_draw.color.a, g_draw.color.a);
	if (g_draw.kind == c_uiSolid)
	{
		return color;
	}
	if (g_draw.kind == c_uiImage)
	{
		Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
		SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];
		return image.Sample(imageSampler, float3(input.uv, g_draw.slice)) * color;
	}
	return color * GlyphCoverage(input.uv);
}
