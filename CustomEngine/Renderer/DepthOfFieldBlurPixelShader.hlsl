#include "DepthOfField.hlsli"

// Gathers the colors whose circles reach the texel from samples along a spiral by the golden angle, which spreads any number of them
// evenly (Gustafsson, Bokeh depth of field in a single pass, https://blog.voxagon.se/2018/05/04/bokeh-depth-of-field-in-single-pass.html).
// Lengths are in pixels of the scene, 2 to a texel.
static const uint c_samples = 96;
static const float c_goldenAngle = 2.39996323f;
// The power of the part of the samples so far that gives the distance of a sample: 0.5 spreads them evenly over the area, 1 evenly
// over the radius. Between them small circles get more than the few samples that their share of the area is.
static const float c_spread = 0.6f;

// How much of a circle of this radius reaches a point at the distance, over an edge of a texel.
float Reaches(float circle, float distance)
{
	return saturate(0.5f * (circle - distance) + 0.5f);
}

// How much the circle belongs to something in front of the focus that shows blurred, and so over what is sharp.
float InFront(float circle)
{
	return circle < 0.0f ? Blurredness(circle) : 0.0f;
}

// In red, green and blue the light, in alpha how much of it shows over what is in focus.
float4 main(BackgroundVertexOutput input) : SV_Target
{
	Texture2D<float4> source = ResourceDescriptorHeap[g_draw.source];
	const float4 center = source.Load(int3(input.pos.xy, 0));
	const float centerCircle = abs(center.a);

	// Nothing behind may reach the texel if the texel is in front: then the texel itself is all there is.
	static const float c_leastWeight = 1e-3f;
	float3 lightBehind = c_leastWeight * center.rgb;
	float weightBehind = c_leastWeight;
	// Over a blurred surface what lies behind it spreads only as far as twice its own circle, else its outline would dissolve in a
	// background that is much more blurred. A sharp texel shows nothing of itself here, so the background fills it, for the pixels
	// next to the outline that blend with it. In front of the focus the texel hides what is behind it, which is taken from around
	// it, as far as its own circle.
	const float largestBehind = centerCircle > 1.0f ? 2.0f * centerCircle : g_draw.largestCircle;
	const float leastBehind = center.a > 1.0f ? 0.0f : centerCircle;
	float3 lightInFront = 0.0f;
	float weightInFront = 0.0f;
	[unroll]	// So that the compiler computes the directions and the powers: about half the time of the pass.
	for (uint index = 0; index < c_samples; index++)
	{
		const float part = (index + 0.5f) / c_samples;
		const float distance = g_draw.largestCircle * pow(part, c_spread);
		// The part of the area around the texel that the sample stands for, as the square of a radius.
		const float area = g_draw.largestCircle * g_draw.largestCircle * 2.0f * c_spread * pow(part, 2.0f * c_spread - 1.0f) / c_samples;
		float2 direction;
		sincos(index * c_goldenAngle, direction.y, direction.x);
		const int2 texel = clamp(int2(floor(input.pos.xy + 0.5f * distance * direction)), 0, int2(g_draw.sourceSize) - 1);
		const float4 color = source.Load(int3(texel, 0));

		// Each spreads its light evenly over its circle, so what reaches the texel of all of them adds up to the part that they cover.
		const float inFront = InFront(color.a);
		const float covered = inFront * Reaches(-color.a, distance) * area / max(color.a * color.a, 1.0f);
		lightInFront += covered * color.rgb;
		weightInFront += covered;

		const float weight = (1.0f - inFront) * Reaches(clamp(color.a, leastBehind, largestBehind), distance) * area;
		lightBehind += weight * color.rgb;
		weightBehind += weight;
	}

	// The pixel shows this picture as much as it is blurred itself or covered by what is in front (ToneMap.hlsli), so of the lights
	// here it needs that behind as much as the part left uncovered is blurred.
	const float cover = saturate(weightInFront);
	const float blurred = Blurredness(center.a);
	// Toward the outline of what is in front, where that covers half, a sharp texel gives its own light too. So both the light and how
	// much of it shows are the same on the two sides of the outline, which would be a line in the picture else.
	const float own = max(saturate(2.0f * cover) - blurred, 0.0f);
	const float behind = (1.0f - cover) * max(blurred, c_leastWeight);
	const float uncovered = (1.0f - cover) * own;
	const float3 light = (behind * lightBehind / weightBehind + uncovered * center.rgb + cover * lightInFront / max(weightInFront, c_leastWeight)) /
		(behind + uncovered + cover);
	// Over what is in focus shows what covers it, the own light with it, and all that this texel shows itself if it is in front.
	return float4(light, cover + (1.0f - cover) * max(InFront(center.a), own));
}
