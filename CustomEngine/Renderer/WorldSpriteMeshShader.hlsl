#include "WorldSprite.hlsli"

static const uint c_cornerCount = 4;
static const uint c_triangleCount = 2;

// As Billboard of Sprites\Billboard.h: the rotation, scaled by the lengths of the axes of the world matrix, at its position.
float4x4 Billboard(float4x4 world, float3x3 rotation)
{
	return float4x4(
		float4(length(world[0].xyz) * rotation[0], 0.0f),
		float4(length(world[1].xyz) * rotation[1], 0.0f),
		float4(length(world[2].xyz) * rotation[2], 0.0f),
		float4(world[3].xyz, 1.0f));
}

// As ShadowBillboardRotation of Sprites\Billboard.h: about the vertical axis toward the light.
float3x3 ShadowBillboardRotation(float3 position, float4 light)
{
	const float2 toward = light.xz - light.w * position.xz;
	// atan2 is undefined at (0, 0), a light straight above or below, which sees the quad edge on whatever its turn.
	const float angle = any(toward != 0.0f) ? atan2(toward.x, toward.y) : 0.0f;
	float sine;
	float cosine;
	sincos(angle, sine, cosine);
	return float3x3(cosine, 0.0f, -sine, 0.0f, 1.0f, 0.0f, sine, 0.0f, cosine);
}

// Each group draws one sprite, each thread writes one corner of its quad. Along y the groups go over the instances.
[outputtopology("triangle")]
[numthreads(c_cornerCount, 1, 1)]
void main(uint3 group : SV_GroupID, uint thread : SV_GroupThreadID, out vertices WorldSpriteVertex outVertices[c_cornerCount],
	out indices uint3 outTriangles[c_triangleCount])
{
	SetMeshOutputCounts(c_cornerCount, c_triangleCount);

	StructuredBuffer<FrameConstants> frameConstants = ResourceDescriptorHeap[g_draw.frameConstants];
	const FrameConstants constants = frameConstants[0];
	const Instance instance = LoadInstance(g_draw.instances, group.y);
	const WorldSprite sprite = LoadSprite(instance.data);
	float4x4 world = instance.model;
	if (sprite.billboard != 0)
	{
		// The columns of the view matrix are the axes of the camera in world space, the rows of its rotation.
		const float3x3 cameraRotation = transpose((float3x3)constants.view);
		world = Billboard(world, g_draw.towardLight != 0 ? ShadowBillboardRotation(world[3].xyz, g_draw.light) : cameraRotation);
	}

	const float2 corner = float2(thread & 1, thread >> 1);
	const float4 worldPosition = mul(float4(sprite.quad.xy + corner * sprite.quad.zw, 0.0f, 1.0f), world);
	outVertices[thread].pos = mul(mul(worldPosition, constants.view), constants.projection);
	outVertices[thread].uv = sprite.uvRect.xy + corner * sprite.uvRect.zw;
	outVertices[thread].sprite = instance.data;

	if (thread < c_triangleCount)
	{
		outTriangles[thread] = thread == 0 ? uint3(0, 1, 2) : uint3(2, 1, 3);
	}
}
