#include "Particle.hlsli"

// Matches SimulateConstants in ParticleSimulation.cpp.
struct SimulateConstants
{
	uint particles;			// RWStructuredBuffer<Particle> of `capacity` slots.
	uint capacity;
	float deltaSeconds;
	float gravity;			// Meters per second squared along +y.
	uint lifetimeSamples;	// StructuredBuffer<LifetimeSample>, of the sizes.
	uint colliders;			// StructuredBuffer<ParticleCollider> of colliderCount.
	uint colliderCount;		// 0 for an effect without collision.
	float restitution;
	float friction;
};

DRAW_CONSTANTS(SimulateConstants, g_constants);

// Matches GpuCollider in ParticleSimulation.cpp: a box around the center with half its size along each of its axes, or a sphere
// whose radius is halfX.
struct ParticleCollider
{
	float3 center;
	uint shape;			// Physics::ShapeType.
	float3 axisX;		// Unit length and perpendicular.
	float halfX;
	float3 axisY;
	float halfY;
	float3 axisZ;
	float halfZ;
};

// In the order of Physics::ShapeType.
static const uint c_box = 0;

// How deep the sphere of the radius at the position is in the collider along the normal out of it, positive while they overlap.
float Penetration(ParticleCollider collider, float3 position, float radius, out float3 normal)
{
	const float3 offset = position - collider.center;
	if (collider.shape != c_box)
	{
		const float distance = length(offset);
		normal = distance > 0.0f ? offset / distance : float3(0.0f, 1.0f, 0.0f);
		return collider.halfX + radius - distance;
	}

	const float3 local = float3(dot(offset, collider.axisX), dot(offset, collider.axisY), dot(offset, collider.axisZ));
	const float3 halfSize = float3(collider.halfX, collider.halfY, collider.halfZ);
	const float3 outside = abs(local) - halfSize;
	if (all(outside <= 0.0f))
	{
		// The center is inside the box: out through the nearest face.
		if (outside.x >= outside.y && outside.x >= outside.z)
		{
			normal = local.x < 0.0f ? -collider.axisX : collider.axisX;
			return radius - outside.x;
		}
		if (outside.y >= outside.z)
		{
			normal = local.y < 0.0f ? -collider.axisY : collider.axisY;
			return radius - outside.y;
		}
		normal = local.z < 0.0f ? -collider.axisZ : collider.axisZ;
		return radius - outside.z;
	}
	const float3 toSurface = local - clamp(local, -halfSize, halfSize);
	const float distance = length(toSurface);
	normal = (toSurface.x * collider.axisX + toSurface.y * collider.axisY + toSurface.z * collider.axisZ) / distance;
	return radius - distance;
}

// Each living particle takes the gravity into its velocity and then moves with it, and ages. With colliders, a particle that then
// overlaps one, as a sphere of half its size, moves out along the normal; if it was moving into the collider it bounces off with the
// restitution and slows along it by the friction times the push, as in Coulomb friction.
// shortcut: the test is at the end of each frame, so a particle that moves farther than its radius plus half a collider in a frame
// can pass through it; sweep the path when effects throw small particles fast at thin colliders.
// shortcut: a particle moves out along the normal, so one at rest on a slope creeps down it by the gravity of a frame along the
// slope (about 1 mm a frame at 30 degrees and 60 frames per second); move it back along its path when particles must rest on slopes.
[numthreads(c_computeGroupSize, 1, 1)]
void main(uint thread : SV_DispatchThreadID)
{
	if (thread >= g_constants.capacity)
	{
		return;
	}
	RWStructuredBuffer<Particle> particles = ResourceDescriptorHeap[g_constants.particles];
	Particle particle = particles[thread];
	if (!IsAlive(particle))
	{
		return;
	}
	particle.velocity.y += g_constants.gravity * g_constants.deltaSeconds;
	particle.position += particle.velocity * g_constants.deltaSeconds;
	particle.age += g_constants.deltaSeconds;

	if (g_constants.colliderCount > 0 && IsAlive(particle))
	{
		StructuredBuffer<ParticleCollider> colliders = ResourceDescriptorHeap[g_constants.colliders];
		const float radius = 0.5f * SampleLifetime(g_constants.lifetimeSamples, particle.age / particle.lifetime).size;
		for (uint i = 0; i < g_constants.colliderCount; i++)
		{
			float3 normal;
			const float depth = Penetration(colliders[i], particle.position, radius, normal);
			if (depth <= 0.0f)
			{
				continue;
			}
			particle.position += normal * depth;
			const float normalSpeed = dot(particle.velocity, normal);
			if (normalSpeed >= 0.0f)
			{
				continue;
			}
			const float3 slide = particle.velocity - normal * normalSpeed;
			const float slideSpeed = length(slide);
			const float slowdown = min(g_constants.friction * (1.0f + g_constants.restitution) * -normalSpeed, slideSpeed);
			const float3 kept = slideSpeed > 0.0f ? slide * (1.0f - slowdown / slideSpeed) : float3(0.0f, 0.0f, 0.0f);
			particle.velocity = kept - normal * (normalSpeed * g_constants.restitution);
		}
	}
	particles[thread] = particle;
}
