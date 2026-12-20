#include "Cube.hlsli"
#include "Lighting.hlsli"

// The cube is a plastic with its vertex colors as its base color: a dielectric (metallic 0) whose roughness halfway between
// mirror and matte shows both its colors and a soft highlight.
static const float c_cubeMetallic = 0.0f;
static const float c_cubeRoughness = 0.5f;

float4 main(VertexOutput input) : SV_Target
{
	StructuredBuffer<FrameConstants> frameConstants = ResourceDescriptorHeap[g_draw.frameConstants];
	Surface surface;
	surface.position = input.worldPosition;
	surface.normal = normalize(input.normal);
	surface.geometricNormal = surface.normal;
	surface.baseColor = input.color;
	surface.metallic = c_cubeMetallic;
	surface.roughness = c_cubeRoughness;
	const FrameConstants frame = frameConstants[0];
	return SceneLight(DirectLight(surface, frame) + EnvironmentLight(surface, frame, AmbientOcclusion(input.pos, frame)) + input.emissive, frame);
}
