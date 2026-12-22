#pragma once

// Direct light from the lights of KHR_lights_punctual on the metallic-roughness material of glTF 2.0, with the sample BRDF of its
// appendix B, and light from the environment all around (image-based light, ibl-design.md), as the color of the scene texture.
// Without an environment a surface that no light reaches is black, apart from its emissive color. The shadow maps of the frame
// darken the direct light of the directional light, the spot lights and the point light that cast shadows, and only that.

#include "Frame.hlsli"
#include "SceneColor.hlsli"

// The lights match Scene\Light.h.
struct DirectionalLight
{
	float3 color;
	float intensity;
	float3 direction;
	float padding;
};

struct PointLight
{
	float3 color;
	float intensity;
	float3 position;
	float range;
};

struct SpotLight
{
	float3 color;
	float intensity;
	float3 position;
	float range;
	float3 direction;
	float innerConeAngle;
	float outerConeAngle;
	uint shadowMap;	// The index of its SpotShadow and of its slice, or c_noShadowLight.
	float2 padding;
};

// The shadow map of a spot light, not in FrameConstants so that a pixel reads only those of the lights that reach it. Matches
// SpotShadowConstants in WorldRenderer.h.
struct SpotShadow
{
	float4x4 worldToMap;	// Scene\SpotPointShadows.h.
	float texelScale;		// Meters across a texel per meter of depth from the light.
	float3 padding;
};

// A point of a surface, in world space.
struct Surface
{
	float3 position;
	float3 normal;			// Unit length.
	float3 geometricNormal;	// The interpolated normal of the vertices, without a normal texture, unit length.
	float3 baseColor;		// Linear.
	float metallic;
	float roughness;
};

static const float c_pi = 3.14159265f;
// α = 0 makes D of B.3.2 0 / 0 where N = H; this least α keeps the highlight of a smooth surface finite.
static const float c_minAlpha = 0.002f;
// B.3.5: the f0 of a dielectric with the index of refraction 1.5.
static const float c_dielectricF0 = 0.04f;
// The half vector of light from straight behind the eye has no direction; below this squared length it is 0.
static const float c_minSquaredLength = 1e-12f;
// The least distance from a point or spot light: 1 mm is far below the size of what it lights and keeps 1 / distance² finite (1e6);
// a surface at the light itself has no direction to it and gets none of its light.
static const float c_minLightDistance = 0.001f;
// KHR_lights_punctual: the least difference of the cosines of the cone angles that the falloff of a spot light divides by.
static const float c_minConeCosineDifference = 0.001f;
// Matches c_noEnvironment in EnvironmentPass.h.
static const uint c_noEnvironment = 0xFFFFFFFF;
// Matches Scene::c_noShadowLight.
static const uint c_noShadowLight = 0xFFFFFFFF;
// Matches c_noAmbientOcclusion in AmbientOcclusionPass.h.
static const uint c_noAmbientOcclusion = 0xFFFFFFFF;
// Texels of a shadow map by which a point moves along its geometric normal, times the sine of the angle to the light, before it
// is compared with the map: as many texels of the depth slope of its surface farther from that surface in the map, which with the
// depth bias of the map (WorldRenderer.cpp) keeps a surface from shadowing itself, and only so far that small gaps between
// casters and receivers stay closed. In the perspective maps of spot and point lights the texels grow with the depth.
static const float c_shadowNormalOffset = 1.5f;
// The filter compares the point with 3 x 3 places of the shadow map a texel apart, each with the 2 x 2 texels around it.
static const int c_shadowFilterRadius = 1;
static const float c_shadowFilterTaps = (2 * c_shadowFilterRadius + 1) * (2 * c_shadowFilterRadius + 1);

// B.3.2: the Trowbridge-Reitz/GGX distribution D = α² χ⁺(N·H) / (π ((N·H)² (α² - 1) + 1)²).
float DistributionGgx(float nDotH, float alphaSquared)
{
	const float d = nDotH * nDotH * (alphaSquared - 1.0f) + 1.0f;
	return nDotH > 0.0f ? alphaSquared / (c_pi * d * d) : 0.0f;
}

// B.3.2: the visibility V = G / (4 |N·L| |N·V|) of the separable Smith joint masking-shadowing function G:
// χ⁺(H·L) / (|N·L| + sqrt(α² + (1 - α²) (N·L)²)) χ⁺(H·V) / (|N·V| + sqrt(α² + (1 - α²) (N·V)²)).
float VisibilitySmith(float nDotL, float nDotV, float hDotL, float hDotV, float alphaSquared)
{
	const float light = abs(nDotL) + sqrt(alphaSquared + (1.0f - alphaSquared) * nDotL * nDotL);
	const float view = abs(nDotV) + sqrt(alphaSquared + (1.0f - alphaSquared) * nDotV * nDotV);
	return hDotL > 0.0f && hDotV > 0.0f ? 1.0f / (light * view) : 0.0f;
}

// B.3.5: the BRDF of the material for light from toLight that leaves toward toEye, both unit vectors.
float3 Brdf(Surface surface, float3 toLight, float3 toEye)
{
	const float3 sum = toLight + toEye;
	const float3 h = sum * rsqrt(max(dot(sum, sum), c_minSquaredLength));
	const float vDotH = dot(toEye, h);
	const float alpha = max(surface.roughness * surface.roughness, c_minAlpha);	// B.2.3: α = roughness².
	const float alphaSquared = alpha * alpha;
	// B.3.2: specular_brdf(α) = V D.
	const float specular = VisibilitySmith(dot(surface.normal, toLight), dot(surface.normal, toEye), dot(h, toLight), vDotH, alphaSquared) *
		DistributionGgx(dot(surface.normal, h), alphaSquared);
	const float3 diffuse = surface.baseColor / c_pi;	// B.3.3: diffuse_brdf(color) = (1 / π) color.
	const float fresnelWeight = pow(1.0f - abs(vDotH), 5.0f);	// B.3.4: Schlick, F = f0 + (1 - f0) (1 - |V·H|)⁵.
	// B.3.5: metal_brdf = specular_brdf (baseColor + (1 - baseColor) (1 - |V·H|)⁵),
	// dielectric_brdf = mix(diffuse_brdf(baseColor), specular_brdf, 0.04 + (1 - 0.04) (1 - |V·H|)⁵),
	// material = mix(dielectric_brdf, metal_brdf, metallic).
	const float3 metal = specular * (surface.baseColor + (1.0f - surface.baseColor) * fresnelWeight);
	const float3 dielectric = lerp(diffuse, specular.xxx, c_dielectricF0 + (1.0f - c_dielectricF0) * fresnelWeight);
	return lerp(dielectric, metal, surface.metallic);
}

// The light that leaves toward the eye for light of this color times intensity arriving from toLight: the BRDF times the light
// on the surface, which falls with the cosine of its angle to the normal.
float3 Reflect(Surface surface, float3 toEye, float3 toLight, float3 light)
{
	const float nDotL = dot(surface.normal, toLight);
	return nDotL > 0.0f ? Brdf(surface, toLight, toEye) * light * nDotL : float3(0.0f, 0.0f, 0.0f);
}

// KHR_lights_punctual, range property: the inverse square law with a smooth cutoff at the range,
// max(min(1 - (distance / range)⁴, 1), 0) / distance².
float RangeAttenuation(float distance, float range)
{
	const float ratio = distance / range;
	const float ratioSquared = ratio * ratio;
	return max(min(1.0f - ratioSquared * ratioSquared, 1.0f), 0.0f) / (distance * distance);
}

// KHR_lights_punctual, inner and outer cone angles: the reference falloff between the cosines of the two angles, squared.
float SpotAttenuation(SpotLight light, float3 toLight)
{
	const float innerCosine = cos(light.innerConeAngle);
	const float outerCosine = cos(light.outerConeAngle);
	const float scale = 1.0f / max(c_minConeCosineDifference, innerCosine - outerCosine);
	const float offset = -outerCosine * scale;
	const float attenuation = saturate(dot(light.direction, -toLight) * scale + offset);
	return attenuation * attenuation;
}

// The position of the surface moved by the normal offset for light from toLight and texels of the size in meters.
float3 ShadowPosition(Surface surface, float3 toLight, float texelSize)
{
	const float cosine = dot(surface.geometricNormal, toLight);
	const float sine = sqrt(saturate(1.0f - cosine * cosine));
	return surface.position + surface.geometricNormal * (c_shadowNormalOffset * texelSize * sine);
}

// The part of the places of the filter around the position, x and y from -1 to 1 across a slice of a shadow map with y up, at which
// the map lets light reach the depth, from 0 to 1.
float FilterShadow(Texture2DArray<float> shadowMap, SamplerComparisonState shadowSampler, float2 position, uint slice, float depth)
{
	// Texture coordinates run down from the top, where y is 1.
	const float3 coordinates = float3(position * float2(0.5f, -0.5f) + 0.5f, slice);
	float lit = 0.0f;
	[unroll]
	for (int y = -c_shadowFilterRadius; y <= c_shadowFilterRadius; y++)
	{
		[unroll]
		for (int x = -c_shadowFilterRadius; x <= c_shadowFilterRadius; x++)
		{
			lit += shadowMap.SampleCmpLevelZero(shadowSampler, coordinates, depth, int2(x, y));
		}
	}
	return lit / c_shadowFilterTaps;
}

// The part of the light from toLight that one cascade of the shadow map lets reach the surface, from 0 to 1.
float CascadeShadow(Surface surface, float3 toLight, FrameConstants frame, uint cascade)
{
	Texture2DArray<float> shadowMap = ResourceDescriptorHeap[frame.shadowMap];
	SamplerComparisonState shadowSampler = SamplerDescriptorHeap[frame.shadowSampler];

	const float3 position = ShadowPosition(surface, toLight, frame.shadowTexelSizes[cascade]);
	// A parallel projection, so w is 1.
	const float3 projected = mul(float4(position, 1.0f), frame.shadowMatrices[cascade]).xyz;
	return FilterShadow(shadowMap, shadowSampler, projected.xy, cascade, projected.z);
}

// The part of the light from toLight that the shadow map lets reach the surface, from 0 to 1: the cascade of its view depth,
// blended into the next one at its end, and full light beyond the last one, into which the last one fades.
float DirectionalShadow(Surface surface, float3 toLight, FrameConstants frame)
{
	const float viewDepth = -mul(float4(surface.position, 1.0f), frame.view).z;
	uint cascade = 0;
	while (cascade < c_shadowCascades && viewDepth >= frame.shadowCascadeEnds[cascade])
	{
		cascade++;
	}
	if (cascade == c_shadowCascades)
	{
		return 1.0f;
	}
	float lit = CascadeShadow(surface, toLight, frame, cascade);
	const float blendStart = frame.shadowBlendStarts[cascade];
	if (viewDepth > blendStart)
	{
		const float next = cascade + 1 < c_shadowCascades ? CascadeShadow(surface, toLight, frame, cascade + 1) : 1.0f;
		lit = lerp(lit, next, (viewDepth - blendStart) / (frame.shadowCascadeEnds[cascade] - blendStart));
	}
	return lit;
}

// The part of the light from toLight that the slice of the spot and point shadow map with the matrix lets reach the surface, from 0
// to 1. Its texels are texelScale meters wide per meter of depth, which is w of the matrix.
float PerspectiveShadow(Surface surface, float3 toLight, FrameConstants frame, float4x4 matrix, uint slice, float texelScale)
{
	Texture2DArray<float> shadowMap = ResourceDescriptorHeap[frame.spotPointShadowMap];
	SamplerComparisonState shadowSampler = SamplerDescriptorHeap[frame.shadowSampler];

	const float depth = mul(float4(surface.position, 1.0f), matrix).w;
	const float4 projected = mul(float4(ShadowPosition(surface, toLight, texelScale * depth), 1.0f), matrix);
	return FilterShadow(shadowMap, shadowSampler, projected.xy / projected.w, slice, projected.z / projected.w);
}

// The face of the shadow map of a point light that sees the offset from the light: the one along its largest component, in the
// order of Scene::c_pointShadowFaces. Where components are equal both faces see it, inside their borders.
uint PointShadowFace(float3 offset)
{
	const float3 size = abs(offset);
	if (size.x >= size.y && size.x >= size.z)
	{
		return offset.x >= 0.0f ? 0 : 1;
	}
	if (size.y >= size.z)
	{
		return offset.y >= 0.0f ? 2 : 3;
	}
	return offset.z >= 0.0f ? 4 : 5;
}

// The light of every light of the frame that leaves the surface toward the camera.
float3 DirectLight(Surface surface, FrameConstants frame)
{
	const float3 toEye = normalize(frame.cameraPosition - surface.position);
	float3 color = float3(0.0f, 0.0f, 0.0f);

	StructuredBuffer<DirectionalLight> directionalLights = ResourceDescriptorHeap[frame.directionalLights];
	for (uint i = 0; i < frame.directionalLightCount; i++)
	{
		const DirectionalLight light = directionalLights[i];
		const float3 toLight = -light.direction;
		float3 arriving = light.color * light.intensity;
		// A surface that faces away gets none of the light anyway.
		if (i == frame.shadowLight && dot(surface.normal, toLight) > 0.0f)
		{
			arriving *= DirectionalShadow(surface, toLight, frame);
		}
		color += Reflect(surface, toEye, toLight, arriving);
	}

	StructuredBuffer<PointLight> pointLights = ResourceDescriptorHeap[frame.pointLights];
	for (uint p = 0; p < frame.pointLightCount; p++)
	{
		const PointLight light = pointLights[p];
		const float3 offset = light.position - surface.position;
		const float distance = max(length(offset), c_minLightDistance);
		const float3 toLight = offset / distance;
		float3 arriving = light.color * light.intensity * RangeAttenuation(distance, light.range);
		if (p == frame.pointShadowLight && distance < light.range && dot(surface.normal, toLight) > 0.0f)
		{
			const uint face = PointShadowFace(-offset);
			arriving *= PerspectiveShadow(surface, toLight, frame, frame.pointShadowMatrices[face], frame.pointShadowFirstSlice + face,
				frame.pointShadowTexelScale);
		}
		color += Reflect(surface, toEye, toLight, arriving);
	}

	StructuredBuffer<SpotLight> spotLights = ResourceDescriptorHeap[frame.spotLights];
	for (uint s = 0; s < frame.spotLightCount; s++)
	{
		const SpotLight light = spotLights[s];
		const float3 offset = light.position - surface.position;
		const float distance = max(length(offset), c_minLightDistance);
		const float3 toLight = offset / distance;
		const float attenuation = RangeAttenuation(distance, light.range) * SpotAttenuation(light, toLight);
		float3 arriving = light.color * light.intensity * attenuation;
		// Light only reaches the surface inside the cone, which the map covers.
		if (light.shadowMap != c_noShadowLight && attenuation > 0.0f && dot(surface.normal, toLight) > 0.0f)
		{
			StructuredBuffer<SpotShadow> spotShadows = ResourceDescriptorHeap[frame.spotShadows];
			const SpotShadow shadow = spotShadows[light.shadowMap];
			arriving *= PerspectiveShadow(surface, toLight, frame, shadow.worldToMap, light.shadowMap, shadow.texelScale);
		}
		color += Reflect(surface, toEye, toLight, arriving);
	}
	return color;
}

// The light of the environment of the frame that leaves the surface toward the camera, scaled by the occlusion of the surface,
// which glTF 2.0 applies to indirect light only (§3.9.3). The split sum of Karis 2013: the specular cube filtered for the roughness
// in the reflected direction times f0 scale + bias of the BRDF table, where f0 is 0.04 for a dielectric and the base color for a
// metal (B.3.5), and the irradiance times the base color for the diffuse part of a dielectric, which mixes with the specular part
// by that same weight as dielectric_brdf mixes them by the Fresnel term.
float3 EnvironmentLight(Surface surface, FrameConstants frame, float occlusion)
{
	if (frame.specularEnvironment == c_noEnvironment)
	{
		return float3(0.0f, 0.0f, 0.0f);
	}
	TextureCube<float4> specularCube = ResourceDescriptorHeap[frame.specularEnvironment];
	TextureCube<float4> irradianceCube = ResourceDescriptorHeap[frame.irradianceEnvironment];
	Texture2D<float4> brdfTable = ResourceDescriptorHeap[frame.environmentBrdf];
	SamplerState environmentSampler = SamplerDescriptorHeap[frame.environmentSampler];

	const float3 toEye = normalize(frame.cameraPosition - surface.position);
	// The table has n·v along x and the roughness along y (Environments\EnvironmentBrdf.h), the specular cube one mip per step of
	// roughness from 0 in mip 0 to 1 in the last (Environments\EnvironmentFile.h).
	const float2 brdf = brdfTable.SampleLevel(environmentSampler, float2(saturate(dot(surface.normal, toEye)), surface.roughness), 0.0f).rg;
	const float3 prefiltered = specularCube.SampleLevel(environmentSampler, reflect(-toEye, surface.normal),
		surface.roughness * (frame.specularMipCount - 1)).rgb;
	const float3 irradiance = irradianceCube.SampleLevel(environmentSampler, surface.normal, 0.0f).rgb;
	const float3 dielectric = lerp(irradiance * surface.baseColor, prefiltered, c_dielectricF0 * brdf.x + brdf.y);
	const float3 metal = (surface.baseColor * brdf.x + brdf.y) * prefiltered;
	return lerp(dielectric, metal, surface.metallic) * frame.environmentIntensity * occlusion;
}

// How much of the light from all around reaches the surface in the pixel of the SV_Position past the surfaces near it, as the camera
// sees them (AmbientOcclusion.hlsli); 1 without ambient occlusion.
float AmbientOcclusion(float4 position, FrameConstants frame)
{
	if (frame.ambientOcclusion == c_noAmbientOcclusion)
	{
		return 1.0f;
	}
	Texture2D<float4> occlusion = ResourceDescriptorHeap[frame.ambientOcclusion];
	return occlusion.Load(int3(position.xy, 0)).r;
}

// The light from a point of the scene with the exposure of the frame, all of it to tone map, as the color of the scene texture.
float4 SceneLight(float3 light, FrameConstants frame)
{
	return float4(ClampSceneColor(light * TotalExposure(frame.exposure, frame.autoExposure)), 0.0f);
}
