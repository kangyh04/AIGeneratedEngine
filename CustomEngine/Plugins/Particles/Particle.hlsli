#pragma once

#include "..\..\Renderer\DrawConstants.hlsli"

// Matches GpuParticle in ParticleSimulation.cpp: a particle in world space, dead once its age reaches its lifetime.
struct Particle
{
	float3 position;
	float age;			// Seconds since it spawned.
	float3 velocity;	// Meters per second.
	float lifetime;		// Seconds.
};

// Matches SortEntry in ParticleSimulation.cpp.
struct SortEntry
{
	float depth;		// Along the view of the camera, c_deadDepth for a dead particle and for one past the ring.
	uint particle;		// Slot in the ring.
};

// Matches c_computeGroupSize in ParticleSimulation.cpp.
static const uint c_computeGroupSize = 128;

// Below the depth of every particle that lives, so that sorting far to near leaves the dead ones last.
static const float c_deadDepth = -3.402823466e+38f;

bool IsAlive(Particle particle)
{
	return particle.age < particle.lifetime;
}

// Matches GpuLifetimeSample in ParticleSimulation.cpp.
struct LifetimeSample
{
	float4 color;
	float size;
	float3 padding;	// Vulkan aligns the elements of storage buffers to 16 bytes, unless scalar block layout is enabled.
};

// Matches c_lifetimeSamples of ParticleEffect.h.
static const uint c_lifetimeSamples = 64;

// The sample of the StructuredBuffer<LifetimeSample> at the fraction of the life, between the two samples around it.
LifetimeSample SampleLifetime(uint lifetimeSamples, float lifeFraction)
{
	StructuredBuffer<LifetimeSample> samples = ResourceDescriptorHeap[lifetimeSamples];
	const float position = lifeFraction * (c_lifetimeSamples - 1);
	const uint before = min(uint(position), c_lifetimeSamples - 1);
	const uint after = min(before + 1, c_lifetimeSamples - 1);
	const float t = position - before;
	LifetimeSample sample;
	sample.color = lerp(samples[before].color, samples[after].color, t);
	sample.size = lerp(samples[before].size, samples[after].size, t);
	sample.padding = 0.0f;
	return sample;
}
