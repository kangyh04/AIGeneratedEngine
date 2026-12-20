#include "Mesh.hlsli"
#include "Lighting.hlsli"

// Keeps z above 0 where x and y are as long as 1, so that a normal scale of 0 leaves a direction to normalize.
static const float c_minSquaredZ = 1e-4f;

float4 Sample(uint texture, uint textureSampler, float2 uv)
{
	Texture2DArray<float4> image = ResourceDescriptorHeap[texture];
	SamplerState imageSampler = SamplerDescriptorHeap[textureSampler];
	return image.Sample(imageSampler, float3(uv, 0.0f));
}

// The material of glTF 2.0 (§3.9) lit by the lights and the environment of the frame. Opaque: the alpha of the textures and of
// the base color does not show.
float4 main(MeshVertexOutput input) : SV_Target
{
	StructuredBuffer<FrameConstants> frameConstants = ResourceDescriptorHeap[g_draw.frameConstants];
	StructuredBuffer<Material> materials = ResourceDescriptorHeap[g_draw.materials];
	const Material material = materials[g_draw.material];

	Surface surface;
	surface.position = input.worldPosition;
	surface.baseColor = material.baseColor.rgb;
	surface.metallic = material.metallic;
	surface.roughness = material.roughness;
	float3 emissive = material.emissive + input.emissive;
	if (material.baseColorTexture != c_noTexture)
	{
		surface.baseColor *= Sample(material.baseColorTexture, material.baseColorSampler, input.uv).rgb;
	}
	if (material.metallicRoughnessTexture != c_noTexture)
	{
		// §3.9.2: roughness in green, metallic in blue.
		const float4 texel = Sample(material.metallicRoughnessTexture, material.metallicRoughnessSampler, input.uv);
		surface.roughness *= texel.g;
		surface.metallic *= texel.b;
	}
	if (material.emissiveTexture != c_noTexture)
	{
		emissive *= Sample(material.emissiveTexture, material.emissiveSampler, input.uv).rgb;
	}

	surface.normal = normalize(input.normal);
	surface.geometricNormal = surface.normal;
	if (material.normalTexture != c_noTexture)
	{
		// §3.9.3: scaledNormal = normalize((sampled * 2 - 1) * (scale, scale, 1)) in the space of the tangent, whose bitangent is
		// cross(normal, tangent) * w (§3.7.2.1).
		const float3 tangent = normalize(input.tangent.xyz);
		const float3 bitangent = cross(surface.normal, tangent) * (input.tangent.w < 0.0f ? -1.0f : 1.0f);
		// The normals of a texture have the length 1 and z above 0, so z follows from x and y.
		const float2 sampled = Sample(material.normalTexture, material.normalSampler, input.uv).rg * 2.0f - 1.0f;
		const float z = sqrt(max(1.0f - dot(sampled, sampled), c_minSquaredZ));
		const float3 scaled = normalize(float3(sampled * material.normalScale, z));
		surface.normal = normalize(scaled.x * tangent + scaled.y * bitangent + scaled.z * surface.normal);
	}
	// §3.9.3: occlusion = 1 + strength * (sampled - 1), for the light from the environment only.
	float occlusion = 1.0f;
	if (material.occlusionTexture != c_noTexture)
	{
		occlusion += material.occlusionStrength * (Sample(material.occlusionTexture, material.occlusionSampler, input.uv).r - 1.0f);
	}
	const FrameConstants frame = frameConstants[0];
	occlusion *= AmbientOcclusion(input.pos, frame);
	return SceneLight(DirectLight(surface, frame) + EnvironmentLight(surface, frame, occlusion) + emissive, frame);
}
