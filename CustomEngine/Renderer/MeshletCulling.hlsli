#pragma once

// What the task shader of static meshes (StaticMeshTaskShader.hlsl) passes to their mesh shader, and what it culls meshlets by. These
// match MeshPass.cpp.

static const uint c_meshletsPerTask = 32;	// Meshlets that a task shader group tests: the bits of one uint.
static const uint c_noCounter = 0xFFFFFFFF;

// Meshes::MeshletBounds: a sphere around the meshlet and a cone of the front normals of its triangles, in the space of the model.
// A cutoff of 1 culls nothing.
struct MeshletBounds
{
	float3 center;
	float radius;
	float3 coneAxis;
	float coneCutoff;
};

// A view of InstanceCulling::Cull: its frustum, Spatial::Frustum, whose planes (x, y, z, w) have the points p with
// dot(xyz, p) + w >= 0 on their inner side, and its eye: a position with w 1, or for a parallel projection the direction toward the
// eye with w 0.
struct MeshletView
{
	float4 planes[6];
	float4 eye;
};

// What a task shader group passes to the mesh shader groups that it launches, one for each meshlet that it keeps: the place of the
// instance for LoadInstance and the meshlets, counted from the first one of the draw.
struct MeshletPayload
{
	uint place;
	uint meshlets[c_meshletsPerTask];
};
