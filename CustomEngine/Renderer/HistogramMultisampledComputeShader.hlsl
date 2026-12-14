#include "AutoExposure.hlsli"

DRAW_CONSTANTS(HistogramConstants, g_constants);

// The first sample of a pixel stands for the others.
[numthreads(c_histogramGroupSize, c_histogramGroupSize, 1)]
void main(uint2 block : SV_DispatchThreadID)
{
	if (all(block * c_pixelStep < g_constants.sceneSize))
	{
		Texture2DMS<float4> scene = ResourceDescriptorHeap[g_constants.scene];
		AddToHistogram(scene.Load(int2(HistogramPixel(block, g_constants.sceneSize)), 0), g_constants);
	}
}
