#include "AutoExposure.hlsli"

DRAW_CONSTANTS(AdaptConstants, g_constants);

// The average leaves out the darker half of the light in the picture, whose shadows may stay dark, and its brightest twentieth, the
// lamps and highlights that would darken everything else. They are the defaults of the filtering of Auto Exposure in Unity Post
// Processing (AutoExposure.cs of Unity-Technologies/PostProcessing).
static const float c_darkShare = 0.5f;
static const float c_brightShare = 0.05f;

// Moves the stops toward those that bring the average luminance to middle gray, or keeps them if nothing counted, and empties the
// histogram for the next frame.
[numthreads(1, 1, 1)]
void main()
{
	RWStructuredBuffer<uint> histogram = ResourceDescriptorHeap[g_constants.histogram];
	RWStructuredBuffer<float> stops = ResourceDescriptorHeap[g_constants.stops];
	uint total = 0;
	for (uint i = 0; i < c_bins; i++)
	{
		total += histogram[i];
	}

	const float first = c_darkShare * total;
	const float last = (1.0f - c_brightShare) * total;
	float before = 0.0f;	// The weight of the bins below this one.
	float counted = 0.0f;
	float sum = 0.0f;
	for (uint bin = 0; bin < c_bins; bin++)
	{
		const float after = before + histogram[bin];
		const float part = max(min(after, last) - max(before, first), 0.0f);
		counted += part;
		sum += part * (bin + 0.5f);
		before = after;
		histogram[bin] = 0;
	}

	const float current = g_constants.restart != 0 ? 0.0f : stops[0];
	float next = current;
	if (counted > 0.0f)
	{
		const float average = c_leastStops + sum / counted / c_binsPerStop;
		const float needed = clamp(log2(c_middleGray) - average, g_constants.minStops, g_constants.maxStops);
		next += (needed - current) * g_constants.rate;
	}
	stops[0] = next;
}
