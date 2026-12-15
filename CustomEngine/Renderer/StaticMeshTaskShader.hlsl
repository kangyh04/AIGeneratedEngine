#include "Mesh.hlsli"
#include "MeshletCulling.hlsli"

// How far outside a plane or how far into facing away a sphere still counts as shown, as a part of the sum of the sizes of what the
// distance adds up, as in CullInstancesComputeShader.hlsl.
static const float c_roundingMargin = 1.0f / (1 << 20);
// The rasterizer culls the faces of triangles after it snaps their corners to 1/256 of a pixel (D3D11.3 functional specification
// 3.4.1), so a triangle seen almost edge on can turn to the eye: cones within this cosine of facing away are kept.
// shortcut: a fixed cosine does not cover a triangle a few snapping steps wide, which snapping can turn by more; scale the margin
// with the projected size of the meshlet if culling on and off ever draw different pictures.
static const float c_coneMargin = 1.0f / 256.0f;
// How far the lengths and the dot products of the axes of a model matrix, as a part of the squared length of the first, may differ
// from those of a rotation with a uniform scale for the cone to be turned with it.
static const float c_uniformTolerance = 1.0f / 4096.0f;

// False only for a meshlet wholly outside the view, or whose triangles all face away from its eye.
bool MayShow(MeshletBounds bounds, float4x4 model, MeshletView view)
{
	const float3 axes[3] = { model[0].xyz, model[1].xyz, model[2].xyz };
	const float3 squaredLengths = float3(dot(axes[0], axes[0]), dot(axes[1], axes[1]), dot(axes[2], axes[2]));
	const float reference = squaredLengths.x;
	const float tolerance = c_uniformTolerance * reference;
	const bool similar = reference > 0.0f && all(abs(squaredLengths.yz - reference) <= tolerance) && abs(dot(axes[0], axes[1])) <= tolerance &&
		abs(dot(axes[0], axes[2])) <= tolerance && abs(dot(axes[1], axes[2])) <= tolerance && dot(cross(axes[0], axes[1]), axes[2]) > 0.0f;
	// The largest factor by which the matrix lengthens a vector: within the tolerance of the scale of a uniform one, else at most the
	// root of the sum of the squared lengths of the axes.
	const float scale = similar ? sqrt(reference * (1.0f + 3.0f * c_uniformTolerance)) :
		sqrt(squaredLengths.x + squaredLengths.y + squaredLengths.z);

	precise const float3 center = mul(float4(bounds.center, 1.0f), model).xyz;
	// The transform is off by a few units in the last place of the magnitudes that it sums.
	precise const float radius = bounds.radius * scale + c_roundingMargin * (dot(abs(bounds.center), sqrt(squaredLengths)) + length(model[3].xyz));
	if (!all(isfinite(center)) || !isfinite(radius))
	{
		return true;
	}

	for (uint i = 0; i < 6; i++)
	{
		const float4 plane = view.planes[i];
		precise const float3 products = plane.xyz * center;
		precise const float distance = products.x + products.y + products.z + plane.w;
		precise const float reach = radius * length(plane.xyz);
		precise const float size = abs(products.x) + abs(products.y) + abs(products.z) + abs(plane.w) + reach;
		if (distance + reach < -c_roundingMargin * size)
		{
			return false;
		}
	}

	if (bounds.coneCutoff >= 1.0f || !similar)
	{
		return true;
	}
	// From the eye toward the meshlet: every triangle faces away if the cone is at least its half angle away from facing that way.
	const float3 axis = normalize(mul(bounds.coneAxis, (float3x3)model));
	const float3 toward = view.eye.w * center - view.eye.xyz;
	const float eyeDistance = length(toward);
	return dot(toward, axis) < (bounds.coneCutoff + c_coneMargin) * eyeDistance + radius * view.eye.w;
}

groupshared MeshletPayload g_payload;
groupshared uint g_kept;	// A bit for each thread whose meshlet the group keeps.

// Each group tests c_meshletsPerTask meshlets of the draw for one instance, and launches a mesh shader group for each that may show,
// or for each with meshlet culling off. Along x the groups go over the meshlets, along y over the instances.
[numthreads(c_meshletsPerTask, 1, 1)]
void main(uint2 group : SV_GroupID, uint thread : SV_GroupThreadID)
{
	if (thread == 0)
	{
		g_kept = 0;
	}
	GroupMemoryBarrierWithGroupSync();
	const uint meshlet = group.x * c_meshletsPerTask + thread;
	if (meshlet < g_draw.meshletCount)
	{
		bool kept = true;
		if (g_draw.cullMeshlets != 0)
		{
			StructuredBuffer<MeshletBounds> bounds = ResourceDescriptorHeap[g_draw.meshletBounds];
			StructuredBuffer<MeshletView> views = ResourceDescriptorHeap[g_draw.views];
			kept = MayShow(bounds[g_draw.firstMeshlet + meshlet], LoadInstance(g_draw.instances, group.y).model, views[g_draw.view]);
		}
		if (kept)
		{
			InterlockedOr(g_kept, 1u << thread);
		}
	}
	GroupMemoryBarrierWithGroupSync();

	const uint kept = g_kept;
	if ((kept >> thread) & 1)
	{
		g_payload.meshlets[countbits(kept & ((1u << thread) - 1))] = meshlet;
	}
	if (thread == 0)
	{
		g_payload.place = group.y;
		if (g_draw.drawnMeshlets != c_noCounter)
		{
			RWStructuredBuffer<uint> drawn = ResourceDescriptorHeap[g_draw.drawnMeshlets];
			InterlockedAdd(drawn[0], countbits(kept));
		}
	}
	DispatchMesh(countbits(kept), 1, 1, g_payload);
}
