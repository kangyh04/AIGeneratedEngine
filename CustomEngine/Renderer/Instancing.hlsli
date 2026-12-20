#pragma once

// The structures that InstanceCulling shares with the shaders. They match the ones in InstanceCulling.h.

struct Instance
{
	float4x4 model;
	float3 boundsMin;	// The box along the world axes that holds what the instance draws.
	// Where the values of the instance start in a buffer of the frame: the joint matrices of a skinned mesh, the values of a sprite.
	uint data;
	float3 boundsMax;
	uint emissive;		// Of static meshes and cubes, for UnpackEmissive.
};

// The linear color that adds to the emissive color of the material, from what PackEmissive of InstanceCulling.h packs.
float3 UnpackEmissive(uint packed)
{
	return float3(packed & 0x1FF, (packed >> 9) & 0x1FF, (packed >> 18) & 0x1FF) * exp2(float(packed >> 27) - 24.0f);
}

// Where the mesh shader groups of a draw find the instances that they show.
struct InstanceDraw
{
	uint instances;		// Bindless index of a StructuredBuffer<Instance>,
	uint visible;		// and of a StructuredBuffer<uint> of indices into it, those of the draw
	uint firstVisible;	// from this one on.
};

// The instance at that place among those that the draw shows, which is the y of SV_GroupID.
Instance LoadInstance(InstanceDraw draw, uint place)
{
	StructuredBuffer<uint> visible = ResourceDescriptorHeap[draw.visible];
	StructuredBuffer<Instance> instances = ResourceDescriptorHeap[draw.instances];
	return instances[visible[draw.firstVisible + place]];
}
