#pragma once

#include "DrawConstants.hlsli"
#include "Instancing.hlsli"

// The two dispatches of InstanceCulling (InstanceCulling.h) for each batch: the first marks the instances that each view may show, the
// second lists them in their order and gives the draws their count.

// These match InstanceCulling.cpp.
static const uint c_partSize = 32;			// Instances of a batch whose marks are the bits of one uint.
static const uint c_placeGroupSize = 32;	// Parts that a group of the second dispatch takes.

// RHI::DispatchMeshArguments: the mesh shader groups of one instance, then the instances.
struct DrawArguments
{
	uint groups;
	uint instances;
	uint one;
};

// Matches CullConstants in InstanceCulling.cpp.
struct CullConstants
{
	uint instances;			// Bindless index of the StructuredBuffer<Instance>, of which the batch has
	uint firstInstance;
	uint instanceCount;
	uint frustums;			// Bindless index of the StructuredBuffer<Frustum> with the frustum of each view.
	uint marks;				// Writable indices of the RWStructuredBuffer<uint> of the marks of the parts
	uint visible;			// and of the visible instances, of view after view,
	uint instancesPerView;	// which are this far apart. Those of the batch start at its first instance.
	uint groupCounts;		// Bindless index of the StructuredBuffer<uint> of the mesh shader groups of each draw for one instance.
	uint arguments;			// Writable index of the RWStructuredBuffer<DrawArguments> of view after view,
	uint drawsPerView;		// which are this far apart. Of the draws the batch has
	uint firstDraw;
	uint drawCount;
};

// Spatial::Frustum: a plane (x, y, z, w) has the points p with dot(xyz, p) + w >= 0 on its inner side.
struct Frustum
{
	float4 planes[6];
};
