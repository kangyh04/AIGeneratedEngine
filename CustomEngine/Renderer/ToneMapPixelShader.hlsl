#include "ToneMap.hlsli"

float4 main(BackgroundVertexOutput input) : SV_Target
{
	Texture2D<float4> scene = ResourceDescriptorHeap[g_draw.scene];
	const int3 pixel = int3(input.pos.xy, 0);
	float depth = 0.0f;
	if (g_draw.blur != 0.0f)
	{
		Texture2D<float> depths = ResourceDescriptorHeap[g_draw.depth];
		depth = depths.Load(pixel);
	}
	const float3 color = ShownSample(scene.Load(pixel), depth, Bloom(input.pos.xy), Blurred(input.pos.xy));
	return float4(Grade(color, input.ndc), 1.0f);
}
