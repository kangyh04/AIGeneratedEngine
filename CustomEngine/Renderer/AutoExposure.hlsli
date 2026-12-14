#pragma once

#include "DrawConstants.hlsli"
#include "SceneColor.hlsli"

// The two dispatches of AutoExposurePass (AutoExposurePass.h). The histogram counts the logarithm to base 2, in stops, of the
// luminance before the exposure, and weighs it by how much of the pixel takes the exposure.

static const uint c_bins = 256;					// Matches AutoExposurePass.cpp.
static const float c_leastStops = -10.0f;		// From a luminance of 0.001
static const float c_binsPerStop = 16.0f;		// to 64; what is brighter counts as that.
static const uint c_fullWeight = 255;			// Of a pixel that all takes the exposure: 2^24 of them, of a scene of 16384 x 16384
												// pixels, still fit a uint.
static const uint c_pixelStep = 4;				// Every fourth pixel along x and y counts.
static const uint c_histogramGroupSize = 8;		// Along x and y. Both match AutoExposurePass.cpp.
static const float3 c_luminance = { 0.2126f, 0.7152f, 0.0722f };	// Of linear Rec. 709 red, green and blue (ITU-R BT.709).

// Matches HistogramConstants in AutoExposurePass.cpp.
struct HistogramConstants
{
	uint scene;			// Bindless index of the scene texture,
	uint histogram;		// and writable index of the RWStructuredBuffer<uint> of c_bins.
	uint2 sceneSize;	// In pixels.
	float exposure;		// The two parts of the TotalExposure that the scene was drawn with.
	uint autoExposure;
};

// Matches AdaptConstants in AutoExposurePass.cpp.
struct AdaptConstants
{
	uint histogram;		// Writable indices of the RWStructuredBuffer<uint> of c_bins,
	uint stops;			// and of the RWStructuredBuffer<float> of one element that TotalExposure reads.
	float minStops;		// The least and the largest stops.
	float maxStops;
	float rate;			// The part of the way to the stops that the picture needs, from 0 to 1.
	uint restart;		// Nonzero if the scene was drawn without the stops of the buffer.
};

// The pixel that stands for the block of c_pixelStep x c_pixelStep of this index.
uint2 HistogramPixel(uint2 block, uint2 sceneSize)
{
	return min(block * c_pixelStep + c_pixelStep / 2, sceneSize - 1);
}

// Counts a sample of the scene texture. Black and what is nearly black, below the first bin, does not count: no exposure makes it
// brighter, and a picture of it alone then keeps the exposure that it has, rather than greet the next light with the largest one.
void AddToHistogram(float4 scene, HistogramConstants constants)
{
	const float luminance = dot(ClampSceneColor(scene.rgb), c_luminance) / TotalExposure(constants.exposure, constants.autoExposure);
	const uint weight = uint(round((1.0f - saturate(scene.a)) * c_fullWeight));
	if (luminance >= exp2(c_leastStops) && weight > 0)
	{
		const float bin = (log2(luminance) - c_leastStops) * c_binsPerStop;
		RWStructuredBuffer<uint> histogram = ResourceDescriptorHeap[constants.histogram];
		InterlockedAdd(histogram[uint(clamp(bin, 0.0f, c_bins - 1.0f))], weight);
	}
}
