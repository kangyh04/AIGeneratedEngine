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

// Matches GpuCollider in ParticleSimulation.h: a box around the center with half its size along each of its axes, a sphere whose
// radius is halfX, or a mesh whose point p is at center + axisX p.x + axisY p.y + axisZ p.z.
struct ParticleCollider
{
	float3 center;
	uint shape;			// Physics::ShapeType.
	float3 axisX;		// Of a box or a sphere unit length and perpendicular.
	float halfX;
	float3 axisY;
	float halfY;
	float3 axisZ;
	float halfZ;
	uint meshNodes;		// StructuredBuffer<MeshNode> of a mesh, the root first.
	uint meshTriangles;	// StructuredBuffer<MeshTriangle> of a mesh, in the order of the leaves.
	uint2 padding;
};

// Matches GpuMeshNode in ParticleSimulation.h: bounds in the space of the mesh.
struct MeshNode
{
	float3 min;
	uint first;		// Of a leaf, its first triangle; of an inner node, its second child.
	float3 max;
	uint count;		// The triangles of a leaf; 0 for an inner node, whose first child follows it.
};

// Matches GpuMeshTriangle in ParticleSimulation.h: counterclockwise seen from the side that it faces, in the space of the mesh.
struct MeshTriangle
{
	float3 a;
	uint innerEdges;	// Bit i: a neighbor covers the edge from corner i to the next, where only the faces push.
	float3 b;
	float paddingB;
	float3 c;
	float paddingC;
};

// In the order of Physics::ShapeType.
static const uint c_box = 0;
static const uint c_mesh = 5;

// Matches Physics::c_maxTreeDepth: walks of the tree keep at most this many nodes to visit.
static const uint c_maxTreeDepth = 64;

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

// Moves the particle out of a collider by the depth along the normal out of it; if it was moving into the collider, it bounces off
// with the restitution and slows along it by the friction times the push, as in Coulomb friction.
void Respond(inout Particle particle, float3 normal, float depth)
{
	particle.position += normal * depth;
	const float normalSpeed = dot(particle.velocity, normal);
	if (normalSpeed >= 0.0f)
	{
		return;
	}
	const float3 slide = particle.velocity - normal * normalSpeed;
	const float slideSpeed = length(slide);
	const float slowdown = min(g_constants.friction * (1.0f + g_constants.restitution) * -normalSpeed, slideSpeed);
	const float3 kept = slideSpeed > 0.0f ? slide * (1.0f - slowdown / slideSpeed) : float3(0.0f, 0.0f, 0.0f);
	particle.velocity = kept - normal * (normalSpeed * g_constants.restitution);
}

// The point of the triangle nearest to the point (Ericson, Real-Time Collision Detection, 5.1.5). `kept` gets a bit for each corner
// that the point needs: one for a corner, two for an edge, all three inside the face.
float3 ClosestOnTriangle(float3 p, float3 a, float3 b, float3 c, out uint kept)
{
	const float3 ab = b - a;
	const float3 ac = c - a;
	const float3 ap = p - a;
	const float d1 = dot(ab, ap);
	const float d2 = dot(ac, ap);
	kept = 1;
	if (d1 <= 0.0f && d2 <= 0.0f)
	{
		return a;
	}
	const float3 bp = p - b;
	const float d3 = dot(ab, bp);
	const float d4 = dot(ac, bp);
	kept = 2;
	if (d3 >= 0.0f && d4 <= d3)
	{
		return b;
	}
	const float vc = d1 * d4 - d3 * d2;
	kept = 3;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
	{
		return a + ab * (d1 / (d1 - d3));
	}
	const float3 cp = p - c;
	const float d5 = dot(ab, cp);
	const float d6 = dot(ac, cp);
	kept = 4;
	if (d6 >= 0.0f && d5 <= d6)
	{
		return c;
	}
	const float vb = d5 * d2 - d1 * d6;
	kept = 5;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
	{
		return a + ac * (d2 / (d2 - d6));
	}
	const float va = d3 * d6 - d5 * d4;
	kept = 6;
	if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f)
	{
		return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
	}
	kept = 7;
	const float sum = va + vb + vc;
	return a + ab * (vb / sum) + ac * (vc / sum);
}

// For each value of `kept` of ClosestOnTriangle, the edges at the point, bit i for the edge from corner i to the next.
static const uint c_edgesAtPoint[8] = { 0, 5, 3, 1, 6, 4, 2, 0 };

// Whether the point of the plane of the triangle lies inside it or on its edges.
bool IsOverTriangle(float3 p, float3 a, float3 b, float3 c, float3 normal)
{
	return dot(cross(b - a, p - a), normal) >= 0.0f && dot(cross(c - b, p - b), normal) >= 0.0f && dot(cross(a - c, p - c), normal) >= 0.0f;
}

// A triangle in the world collides on the side that it faces, as in physics: a particle behind it passes through. A particle whose
// center ends the frame in front of it and within the radius of it moves out from the nearest point, but where that point is on an
// edge that a neighbor covers only the face pushes, as in physics, so that particles roll over the seams of a smooth surface. One
// whose center crosses it from the front during the frame hits it where it crossed and moves back out along its normal.
void CollideTriangle(inout Particle particle, float3 start, float radius, float3 a, float3 b, float3 c, uint innerEdges)
{
	const float3 front = cross(b - a, c - a);
	const float area = length(front);
	if (area == 0.0f)
	{
		return;
	}
	const float3 normal = front / area;
	const float endHeight = dot(particle.position - a, normal);
	if (endHeight >= 0.0f)
	{
		uint kept;
		const float3 toCenter = particle.position - ClosestOnTriangle(particle.position, a, b, c, kept);
		const float distance = length(toCenter);
		if (distance >= radius)
		{
			return;
		}
		if ((c_edgesAtPoint[kept] & innerEdges) == 0)
		{
			Respond(particle, distance > 0.0f ? toCenter / distance : normal, radius - distance);
		}
		else if (IsOverTriangle(particle.position - normal * endHeight, a, b, c, normal))
		{
			Respond(particle, normal, radius - endHeight);
		}
		return;
	}
	const float startHeight = dot(start - a, normal);
	if (startHeight < 0.0f)
	{
		return;
	}
	const float3 crossing = lerp(start, particle.position, startHeight / (startHeight - endHeight));
	if (IsOverTriangle(crossing, a, b, c, normal))
	{
		Respond(particle, normal, radius - endHeight);
	}
}

float3 MeshToWorld(ParticleCollider collider, float3 meshPoint)
{
	return collider.center + collider.axisX * meshPoint.x + collider.axisY * meshPoint.y + collider.axisZ * meshPoint.z;
}

// Tests the triangles of the mesh whose bounds the path of the particle in the frame, widened by its radius, can touch.
void CollideMesh(inout Particle particle, float3 start, float radius, ParticleCollider collider)
{
	const float determinant = dot(collider.axisX, cross(collider.axisY, collider.axisZ));
	// The rows of the inverse of the map, which take a point of the world to the space of the mesh.
	const float3 rowX = cross(collider.axisY, collider.axisZ) / determinant;
	const float3 rowY = cross(collider.axisZ, collider.axisX) / determinant;
	const float3 rowZ = cross(collider.axisX, collider.axisY) / determinant;
	const float3 low = min(start, particle.position) - radius;
	const float3 high = max(start, particle.position) + radius;
	const float3 middle = (low + high) * 0.5f - collider.center;
	const float3 reach = (high - low) * 0.5f;
	const float3 localMiddle = float3(dot(rowX, middle), dot(rowY, middle), dot(rowZ, middle));
	const float3 localReach = float3(dot(abs(rowX), reach), dot(abs(rowY), reach), dot(abs(rowZ), reach));
	const float3 boundsMin = localMiddle - localReach;
	const float3 boundsMax = localMiddle + localReach;

	StructuredBuffer<MeshNode> nodes = ResourceDescriptorHeap[collider.meshNodes];
	StructuredBuffer<MeshTriangle> triangles = ResourceDescriptorHeap[collider.meshTriangles];
	// A tree of at most c_maxParticleMeshTriangles triangles split at the median needs far fewer.
	uint stack[c_maxTreeDepth];
	uint size = 0;
	stack[size++] = 0;
	while (size > 0)
	{
		const uint index = stack[--size];
		const MeshNode node = nodes[index];
		if (any(node.max < boundsMin) || any(node.min > boundsMax))
		{
			continue;
		}
		if (node.count == 0)
		{
			stack[size++] = node.first;
			stack[size++] = index + 1;
			continue;
		}
		for (uint i = node.first; i < node.first + node.count; i++)
		{
			const MeshTriangle corners = triangles[i];
			const float3 a = MeshToWorld(collider, corners.a);
			const float3 b = MeshToWorld(collider, corners.b);
			const float3 c = MeshToWorld(collider, corners.c);
			// A map that mirrors the mesh turns its triangles around; physics faces them the way their normals did. The corners a, c and
			// b have the edges a to c, c to b and b to a: the third, the second and the first of the triangle.
			if (determinant < 0.0f)
			{
				const uint inner = corners.innerEdges;
				CollideTriangle(particle, start, radius, a, c, b, ((inner >> 2) & 1) | (inner & 2) | ((inner & 1) << 2));
			}
			else
			{
				CollideTriangle(particle, start, radius, a, b, c, corners.innerEdges);
			}
		}
	}
}

// Each living particle takes the gravity into its velocity and then moves with it, and ages. With colliders, a particle that then
// overlaps a box or a sphere, as a sphere of half its size, moves out along the normal and bounces off (Respond); one that touches
// or crossed a triangle of a mesh does the same (CollideTriangle).
// shortcut: the test of boxes and spheres is at the end of each frame, so a particle that moves farther than its radius plus half a
// collider in a frame can pass through it; sweep the path when effects throw small particles fast at thin colliders.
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
	const float3 start = particle.position;
	particle.position += particle.velocity * g_constants.deltaSeconds;
	particle.age += g_constants.deltaSeconds;

	if (g_constants.colliderCount > 0 && IsAlive(particle))
	{
		StructuredBuffer<ParticleCollider> colliders = ResourceDescriptorHeap[g_constants.colliders];
		const float radius = 0.5f * SampleLifetime(g_constants.lifetimeSamples, particle.age / particle.lifetime).size;
		for (uint i = 0; i < g_constants.colliderCount; i++)
		{
			const ParticleCollider collider = colliders[i];
			if (collider.shape == c_mesh)
			{
				CollideMesh(particle, start, radius, collider);
				continue;
			}
			float3 normal;
			const float depth = Penetration(collider, particle.position, radius, normal);
			if (depth > 0.0f)
			{
				Respond(particle, normal, depth);
			}
		}
	}
	particles[thread] = particle;
}
