#include "Background.hlsli"
#include "DrawConstants.hlsli"
#include "Lighting.hlsli"

// Matches BackgroundDrawConstants in EnvironmentPass.cpp.
struct BackgroundDrawConstants
{
	uint frameConstants;
};

DRAW_CONSTANTS(BackgroundDrawConstants, g_draw);

// The environment in the direction of the pixel, as light like that of the surfaces.
float4 main(BackgroundVertexOutput input) : SV_Target
{
	StructuredBuffer<FrameConstants> frameConstants = ResourceDescriptorHeap[g_draw.frameConstants];
	const FrameConstants frame = frameConstants[0];
	// The perspective projection takes a view direction (x, y, -1) to the normalized coordinates (x P[0][0], y P[1][1]). The view
	// matrix turns world directions by the transpose of the rotation of the camera, so the rotation turns them back.
	const float3 viewDirection = float3(input.ndc.x / frame.projection[0][0], input.ndc.y / frame.projection[1][1], -1.0f);
	const float3 direction = mul((float3x3)frame.view, viewDirection);
	TextureCube<float4> environment = ResourceDescriptorHeap[frame.specularEnvironment];
	SamplerState environmentSampler = SamplerDescriptorHeap[frame.environmentSampler];
	const float3 light = environment.SampleLevel(environmentSampler, direction, 0.0f).rgb * frame.environmentIntensity;
	return SceneLight(light, frame);
}
