#include "AmbientOcclusion.hlsli"

static const int c_reach = 3;	// Pixels to each side.
static const float c_weights[c_reach + 1] = { 1.0f, 0.8825f, 0.6065f, 0.3247f };	// exp(-i * i / 8) of a pixel i away.
// How far a pixel may be before or behind the surface, in widths of a pixel there, to count as a part of it.
static const float c_tolerance = 8.0f;

// The reciprocal of the distance grows evenly across the picture on a plane, so the pixels of the surface are those that continue its
// slope in the pixel, also where it is seen at a low angle and they are far apart.
float4 main(BackgroundVertexOutput input) : SV_Target
{
	const int2 pixel = int2(input.pos.xy);
	Texture2D<float4> occlusion = ResourceDescriptorHeap[g_draw.occlusion];
	float values[2 * c_reach + 1];
	float reciprocals[2 * c_reach + 1];
	float shares[2 * c_reach + 1];
	float2 packed = 0.0f;
	for (int i = -c_reach; i <= c_reach; i++)
	{
		const int2 other = pixel + i * g_draw.blurStep;
		const float4 texel = occlusion.Load(int3(other, 0));
		values[i + c_reach] = texel.r;
		// Nothing is outside the picture.
		reciprocals[i + c_reach] = IsInPicture(other) ? 1.0f / UnpackDistance(texel.gb) : 0.0f;
		shares[i + c_reach] = IsInPicture(other) ? c_weights[abs(i)] : 0.0f;
		packed = i == 0 ? texel.gb : packed;
	}
	const float center = reciprocals[c_reach];
	const float before = center - reciprocals[c_reach - 1];
	const float after = reciprocals[c_reach + 1] - center;
	const float slope = abs(after) < abs(before) ? after : before;

	float sum = 0.0f;
	float weights = 0.0f;
	for (int j = -c_reach; j <= c_reach; j++)
	{
		// The difference of the distances over the width of a pixel, distance / pixelsPerMeter.
		const float away = abs(reciprocals[j + c_reach] - (center + j * slope)) / center * g_draw.pixelsPerMeter;
		const float weight = shares[j + c_reach] * saturate(1.0f - away / c_tolerance);
		sum += weight * values[j + c_reach];
		weights += weight;
	}
	return float4(sum / weights, packed, 1.0f);
}
