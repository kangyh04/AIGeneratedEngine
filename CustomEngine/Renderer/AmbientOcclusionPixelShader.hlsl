#include "AmbientOcclusion.hlsli"

// Scalable Ambient Obscurance (McGuire, Mara, Luebke 2012): samples on a spiral around the pixel, with as many turns as hide its arms
// best for their number, turned by another angle in each pixel. Their equation 1 sums for the point C of the pixel with the normal n
// over the points Q of the samples, v = Q - C: max(0, v . n - bias) / (v . v + epsilon).
static const uint c_samples = 9;
static const float c_turns = 7.0f;
static const float c_twoPi = 6.28318531f;
// Keeps the rounding of depth from darkening a flat surface: meters that v . n needs per meter of distance from the camera.
static const float c_bias = 0.0005f;
static const float c_epsilon = 0.0001f;	// Times the radius squared, for samples next to the point.
// Of the height of the picture: the radius shrinks where it is longer, so that the few samples do not spread over the whole picture.
// 0.5 m fits in from 1 m away in a view of 70 degrees.
static const float c_maxRadius = 0.35f;
// With this factor and the intensity 1 a surface loses half its light at a right angle with another one, which hides half of the
// light from it there.
static const float c_scale = 0.5f;
static const float c_clearDepth = 1.0f;	// Matches RHI::c_clearDepth: nothing is there.

// The depth of a pixel of the scene; outside the picture nothing is there.
float DepthAt(int2 pixel)
{
	if (!IsInPicture(pixel))
	{
		return c_clearDepth;
	}
	Texture2DArray<float> depth = ResourceDescriptorHeap[g_draw.depth];
	return depth.Load(int4(pixel, 0, 0));
}

float DistanceOf(float depth)
{
	return LinearDepth(depth, g_draw.nearZ, g_draw.farZ);
}

// The point of the surface in the pixel in view space, where x points right, y up and z against the view.
float3 ViewPosition(int2 pixel, float depth)
{
	const float distance = DistanceOf(depth);
	const float2 fromCenter = (pixel + 0.5f - 0.5f * g_draw.size) * float2(1.0f, -1.0f);
	return float3(fromCenter * distance / g_draw.pixelsPerMeter, -distance);
}

// The way along the surface from the pixel to the next one along the axis, or from the one before it, whichever is nearer to it in
// depth: across the edge of the surface the other one lies on another surface.
float3 SurfaceStep(int2 pixel, float depth, int2 axis)
{
	const float before = DepthAt(pixel - axis);
	const float after = DepthAt(pixel + axis);
	const float3 position = ViewPosition(pixel, depth);
	return abs(after - depth) < abs(before - depth) ? ViewPosition(pixel + axis, after) - position : position - ViewPosition(pixel - axis, before);
}

float4 main(BackgroundVertexOutput input) : SV_Target
{
	const int2 pixel = int2(input.pos.xy);
	const float depth = DepthAt(pixel);
	const float distance = DistanceOf(depth);
	const float2 packed = PackDistance(distance);
	const float pixelsPerMeter = g_draw.pixelsPerMeter / distance;
	const float radius = min(g_draw.radius, c_maxRadius * g_draw.size.y / pixelsPerMeter);
	const float pixelRadius = radius * pixelsPerMeter;
	if (depth == c_clearDepth || pixelRadius < 1.0f)
	{
		return float4(1.0f, packed, 1.0f);
	}
	const float3 position = ViewPosition(pixel, depth);
	const float3 normal = normalize(cross(SurfaceStep(pixel, depth, int2(1, 0)), SurfaceStep(pixel, depth, int2(0, -1))));
	// Interleaved gradient noise (Jimenez, Next Generation Post Processing in Call of Duty: Advanced Warfare, 2014): any 3 x 3 pixels
	// have about evenly spread values, so the blur leaves less of it than of the hash of their equation 8.
	const float turn = c_twoPi * frac(52.9829189f * frac(dot(float2(pixel), float2(0.06711056f, 0.00583715f))));

	float occlusion = 0.0f;
	for (uint i = 0; i < c_samples; i++)
	{
		const float share = (i + 0.5f) / c_samples;
		float2 direction;
		sincos(c_twoPi * c_turns * share + turn, direction.y, direction.x);
		const int2 samplePixel = int2(floor(input.pos.xy + share * pixelRadius * direction));
		const float3 offset = ViewPosition(samplePixel, DepthAt(samplePixel)) - position;
		const float squared = dot(offset, offset);
		// Less and less to nothing at the radius, so that what is far before or behind the surface does not count.
		const float nearness = max(1.0f - squared / (radius * radius), 0.0f);
		occlusion += nearness * max(dot(offset, normal) + c_bias * position.z, 0.0f) / (squared + c_epsilon * radius * radius);
	}
	return float4(saturate(1.0f - c_scale * radius * occlusion / c_samples * g_draw.intensity), packed, 1.0f);
}
