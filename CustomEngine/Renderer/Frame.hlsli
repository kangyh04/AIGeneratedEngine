#pragma once

// Match the constants of WorldRenderer.h and c_pointShadowFaces of Scene\SpotPointShadows.h.
static const uint c_shadowCascades = 4;
static const uint c_pointShadowFaces = 6;
static const uint c_spotShadowSlice = 0;
static const uint c_pointShadowFirstSlice = 1;

// Matches FrameConstants in WorldRenderer.h: the camera, the lights, the environment and the shadow maps of a frame, one element of
// a StructuredBuffer.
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
	uint shadowLight;			// The index of the directional light that casts shadows, c_noShadowLight for none (Lighting.hlsli).
	float4x4 shadowMatrices[c_shadowCascades];	// From world space to each cascade of the shadow map (Scene\ShadowCascades.h).
	float4 shadowCascadeEnds;	// View depth at which each cascade ends,
	float4 shadowBlendStarts;	// and from which it blends into the next one or, the last one, fades out.
	float4 shadowTexelSizes;	// Meters across a texel of each cascade.
	uint shadowMap;				// Bindless index of the Texture2DArray<float> with a slice for each cascade.
	uint shadowSampler;			// Index into SamplerDescriptorHeap of the comparison sampler for the shadow maps.
	uint spotShadowLight;		// The index of the spot light that casts shadows, c_noShadowLight for none,
	uint pointShadowLight;		// and of the point light.
	float4x4 spotShadowMatrix;	// From world space to the map of the spot light (Scene\SpotPointShadows.h),
	float4x4 pointShadowMatrices[c_pointShadowFaces];	// and to each face of the map of the point light, along +x, -x, +y, -y, +z, -z.
	uint spotPointShadowMap;	// Bindless index of the Texture2DArray<float> with the slice of the spot light, then the faces.
	float spotShadowTexelScale;	// Meters across a texel of the map of the spot light per meter of depth from it,
	float pointShadowTexelScale;	// and of a face of the point light.
	float exposure;				// These two scale the light before tone mapping (TotalExposure in SceneColor.hlsli).
	uint autoExposure;
	uint ambientOcclusion;		// Bindless index of the texture of AmbientOcclusion (Lighting.hlsli), or c_noAmbientOcclusion.
	uint padding[2];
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
