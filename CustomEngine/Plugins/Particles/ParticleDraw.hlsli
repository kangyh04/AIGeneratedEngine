#pragma once

#include "Particle.hlsli"

// Matches ParticleDrawConstants in ParticleSimulation.cpp.
struct ParticleDrawConstants
{
	float4x4 viewProjection;
	float3 cameraRight;		// In world space.
	uint particles;			// StructuredBuffer<Particle>, the ring.
	float3 cameraUp;
	uint sortList;			// StructuredBuffer<SortEntry>, far to near, or c_unsorted to draw the ring in its order.
	uint lifetimeSamples;	// StructuredBuffer<LifetimeSample>.
	uint settings;			// StructuredBuffer<ParticleSettings> of one element.
	uint texture;			// Texture2DArray<float4>, premultiplied alpha: a slice for each frame of the sheet, or all frames in one.
	uint textureSampler;
	// The depths of the scene behind the particles, Texture2D<float> in ParticlePixelShader and Texture2DMS<float> in
	// ParticleMultisampledPixelShader, or c_noDepthFade.
	uint depthBuffer;
	float nearZ;			// Of the perspective projection of the view, which drew the depth buffer.
	float farZ;
	float fadeDistance;		// Meters before the scene at which the particles start to fade.
};

DRAW_CONSTANTS(ParticleDrawConstants, g_draw);

// Matches GpuSettings in ParticleSimulation.cpp: what the effect fixes about drawing.
struct ParticleSettings
{
	uint additive;				// Nonzero: the particles add their light instead of covering what is behind.
	uint sheetColumns;
	uint sheetRows;
	uint animation;				// Particles::SheetAnimation.
	float framesPerSecond;
	float shadowAlphaCutoff;	// The alpha below which a pixel casts no shadow.
};

ParticleSettings GetSettings()
{
	StructuredBuffer<ParticleSettings> settings = ResourceDescriptorHeap[g_draw.settings];
	return settings[0];
}

static const uint c_unsorted = 0xFFFFFFFFu;
static const uint c_noDepthFade = 0xFFFFFFFFu;

struct ParticleVertex
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
	nointerpolation uint slice : TEXCOORD2;
	float4 color : COLOR0;		// Linear, alpha not premultiplied.
	float viewDepth : TEXCOORD1;	// Distance along the view, the w of the clip position.
};
