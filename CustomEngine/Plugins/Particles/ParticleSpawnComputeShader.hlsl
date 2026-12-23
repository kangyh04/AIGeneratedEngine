#include "Particle.hlsli"

// Matches SpawnConstants in ParticleSimulation.cpp.
struct SpawnConstants
{
	float4x3 emitter;	// World matrix of the emitter without its last column, which is 0, 0, 0, 1.
	float3 emitterMove;	// From where the emitter was in the last frame to where it is, in world space.
	uint particles;		// RWStructuredBuffer<Particle> of `capacity` slots.
	uint capacity;
	uint first;			// The slot of the first particle that spawns.
	uint count;
	uint sequence;		// The spawn sequence number of the first particle that spawns.
	uint seed;
	uint shape;			// Particles::EmitterShape.
	float radius;
	float coneCos;		// Cosine of the cone angle.
	float3 boxSize;
	float lifetimeMin;
	float lifetimeMax;
	float speedMin;
	float speedMax;
};

DRAW_CONSTANTS(SpawnConstants, g_constants);

// In the order of Particles::EmitterShape.
static const uint c_point = 0;
static const uint c_sphere = 1;
static const uint c_cone = 2;
static const float c_twoPi = 6.28318530718f;
static const float c_unitScale = 1.0f / 16777216.0f;	// From the top 24 bits of a hash to [0, 1).

// Random values for one particle, one stream for each.
static const uint c_lifetimeStream = 0;
static const uint c_speedStream = 1;
static const uint c_directionStream = 2;	// And the one after it.
static const uint c_positionStream = 4;		// And the two after it.

// PCG hash (Jarzynski and Olano, "Hash Functions for GPU Rendering", 2020).
uint Hash(uint value)
{
	const uint state = value * 747796405u + 2891336453u;
	const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

// From 0 up to 1, the same for the same slot, spawn sequence number, seed and stream.
float Random(uint slot, uint sequence, uint stream)
{
	return (Hash(g_constants.seed ^ Hash(sequence ^ Hash(slot ^ Hash(stream)))) >> 8) * c_unitScale;
}

// A direction that is evenly spread over the cap of the unit sphere around +y down to the cosine.
float3 CapDirection(float u, float v, float minCos)
{
	const float cosTheta = 1.0f - u * (1.0f - minCos);
	const float sinTheta = sqrt(saturate(1.0f - cosTheta * cosTheta));
	const float phi = c_twoPi * v;
	return float3(sinTheta * cos(phi), cosTheta, sinTheta * sin(phi));
}

[numthreads(c_computeGroupSize, 1, 1)]
void main(uint thread : SV_DispatchThreadID)
{
	if (thread >= g_constants.count)
	{
		return;
	}
	const uint slot = (g_constants.first + thread) % g_constants.capacity;
	const uint sequence = g_constants.sequence + thread;
	const float3 random = float3(Random(slot, sequence, c_positionStream), Random(slot, sequence, c_positionStream + 1),
		Random(slot, sequence, c_positionStream + 2));

	float3 position = float3(0.0f, 0.0f, 0.0f);
	float3 direction = float3(0.0f, 1.0f, 0.0f);
	const float u = Random(slot, sequence, c_directionStream);
	const float v = Random(slot, sequence, c_directionStream + 1);
	if (g_constants.shape == c_point || g_constants.shape == c_sphere)
	{
		direction = CapDirection(u, v, -1.0f);
		position = direction * (g_constants.radius * pow(random.x, 1.0f / 3.0f));
	}
	else if (g_constants.shape == c_cone)
	{
		direction = CapDirection(u, v, g_constants.coneCos);
		const float distance = g_constants.radius * sqrt(random.x);
		const float angle = c_twoPi * random.y;
		position = float3(distance * cos(angle), 0.0f, distance * sin(angle));
	}
	else
	{
		position = (random - 0.5f) * g_constants.boxSize;
	}

	// A direction that the emitter scales to 0 stays 0.
	float3 worldDirection = mul(float4(direction, 0.0f), g_constants.emitter);
	const float length = sqrt(dot(worldDirection, worldDirection));
	worldDirection = length > 0.0f ? worldDirection / length : worldDirection;

	Particle particle;
	// Evenly along the way of the emitter in the frame, the last particle where the emitter is.
	particle.position = mul(float4(position, 1.0f), g_constants.emitter) +
		g_constants.emitterMove * (float(thread + 1) / g_constants.count - 1.0f);
	particle.age = 0.0f;
	particle.velocity = worldDirection * lerp(g_constants.speedMin, g_constants.speedMax, Random(slot, sequence, c_speedStream));
	particle.lifetime = lerp(g_constants.lifetimeMin, g_constants.lifetimeMax, Random(slot, sequence, c_lifetimeStream));

	RWStructuredBuffer<Particle> particles = ResourceDescriptorHeap[g_constants.particles];
	particles[slot] = particle;
}
