#include "Mesh.hlsli"

// Opaque: the alpha of the texture and of the base color does not show.
float4 main(MeshVertexOutput input) : SV_Target
{
	float3 color = g_draw.baseColor.rgb;
	if (g_draw.texture != c_noTexture)
	{
		Texture2D<float4> image = ResourceDescriptorHeap[g_draw.texture];
		SamplerState imageSampler = SamplerDescriptorHeap[g_draw.textureSampler];

		// The image has its color multiplied by alpha.
		// shortcut: pixels with the alpha 0 have lost their color and show black; keep the color in the images of opaque meshes when
		// such images come.
		const float4 texel = image.Sample(imageSampler, input.uv);
		color *= texel.a > 0.0f ? texel.rgb / texel.a : float3(0.0f, 0.0f, 0.0f);
	}
	return float4(color, 1.0f);
}
