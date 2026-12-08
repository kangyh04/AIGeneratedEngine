#pragma once

// Matches FrameConstants in WorldRenderer.h: the camera, the lights and the environment of a frame, one element of a StructuredBuffer.
struct FrameConstants
{
	float4x4 view;
	float4x4 projection;
	float3 cameraPosition;		// In world space.
	uint directionalLights;		// Bindless indices of the StructuredBuffers of the lights of each kind (Lighting.hlsli).
	uint pointLights;
	uint spotLights;
	uint directionalLightCount;
	uint pointLightCount;
	uint spotLightCount;
	uint specularEnvironment;	// Bindless indices of the cubes and the BRDF table of the environment (Lighting.hlsli), the cubes
	uint irradianceEnvironment;	// c_noEnvironment without an environment.
	uint environmentBrdf;
	uint environmentSampler;	// Index into SamplerDescriptorHeap for the cubes and the table.
	float environmentIntensity;
	uint specularMipCount;
	uint padding;				// Makes the size the 192 bytes of the C++ structure.
};

// The inverse transpose of the upper 3 x 3 part of a matrix for row vectors, up to a positive factor: its cofactors divided by the
// sign of its determinant. It keeps normals perpendicular to their surfaces and toward their fronts also through a scale that is
// not uniform and through a mirror.
float3x3 NormalMatrix(float4x4 m)
{
	const float3 r0 = m[0].xyz;
	const float3 r1 = m[1].xyz;
	const float3 r2 = m[2].xyz;
	const float3x3 cofactors = float3x3(cross(r1, r2), cross(r2, r0), cross(r0, r1));
	return dot(r0, cross(r1, r2)) < 0.0f ? -cofactors : cofactors;
}

// The sign of the determinant of the upper 3 x 3 part: -1 where the matrix mirrors, which turns the bitangent of a tangent around.
float MirrorSign(float4x4 m)
{
	return dot(m[0].xyz, cross(m[1].xyz, m[2].xyz)) < 0.0f ? -1.0f : 1.0f;
}
