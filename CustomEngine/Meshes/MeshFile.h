#pragma once

#include "Skeleton.h"

#include "..\Math\Vector.h"
#include "..\RHI\Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace Meshes
{
	// A meshlet has at most this many vertices and triangles. They match c_maxVertices and c_maxTriangles of MeshShader.hlsli,
	// which writes one vertex and one triangle per thread in a group of at most 128 threads, below the 256 vertices and triangles
	// that both APIs allow a mesh shader group (rhi-design.md §4); they are the sizes that the meshoptimizer README recommends for
	// NVIDIA GPUs, within the meshopt_buildMeshlets limits of 256 vertices and 512 triangles.
	constexpr uint32_t c_maxMeshletVertices = 64;
	constexpr uint32_t c_maxMeshletTriangles = 126;

	// Limits of a mesh, so that an untrusted file takes bounded memory (c_maxMeshFileBytes) and every count fits in 32 bits.
	constexpr uint32_t c_maxVertices = 1u << 22;
	constexpr uint32_t c_maxTriangles = 1u << 22;
	constexpr uint32_t c_maxMeshletVertexIndices = 3 * c_maxTriangles;	// A triangle brings at most three vertices to its meshlet.
	constexpr uint32_t c_maxMeshlets = c_maxTriangles;						// A meshlet has at least one triangle.
	constexpr uint32_t c_maxSubmeshes = 1024;
	constexpr uint32_t c_maxTexturePathBytes = 1024;

	// Normals and tangents have the length 1 up to this.
	constexpr float c_unitLengthTolerance = 1e-3f;

	// Each triangle of a meshlet packs three 8-bit indices into the vertices of its meshlet, the first in the lowest byte and the top
	// byte 0.
	constexpr uint32_t c_triangleIndexBits = 8;
	constexpr uint32_t c_triangleIndexMask = (1u << c_triangleIndexBits) - 1;
	constexpr uint32_t c_cornersPerTriangle = 3;

	constexpr uint32_t PackTriangle(uint32_t a, uint32_t b, uint32_t c)
	{
		return a | (b << c_triangleIndexBits) | (c << (2 * c_triangleIndexBits));
	}

	// Matches the vertex structure of MeshShader.hlsli.
	struct MeshVertex
	{
		Math::Vector3 position;	// In meters in the space of the model: right-handed, +y up.
		// (0, 0) is the top left corner of the texture and (1, 1) the bottom right; outside of them the wraps of the texture apply.
		Math::Vector2 uv;
		Math::Vector3 normal;	// Length 1, toward the front of the surface.
		// x, y, z of length 1 along +u of the normal texture, and w = 1 or -1: the bitangent, cross(normal, xyz) * w, points up the
		// image (-v), as glTF 2.0 tangents do (§3.7.2.1).
		Math::Vector4 tangent;
	};

	// Each vertex of a skinned mesh moves with four joints, whose weights add up to 1 up to this.
	constexpr uint32_t c_jointsPerVertex = 4;
	constexpr float c_weightSumTolerance = 1e-5f;

	// The joints of a vertex pack four 8-bit indices, the first in the lowest byte, which hold every index below c_maxJoints.
	constexpr uint32_t c_jointIndexBits = 8;
	constexpr uint32_t c_jointIndexMask = (1u << c_jointIndexBits) - 1;
	static_assert(c_maxJoints <= c_jointIndexMask + 1, "8 bits hold every joint index.");

	constexpr uint32_t PackJoints(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
	{
		return a | (b << c_jointIndexBits) | (c << (2 * c_jointIndexBits)) | (d << (3 * c_jointIndexBits));
	}

	// The joints that move a vertex of a skinned mesh. Matches the skin vertex structure of SkinnedMeshShader.hlsl.
	struct SkinVertex
	{
		uint32_t joints;	// Indices into Skeleton::joints (PackJoints).
		std::array<float, c_jointsPerVertex> weights;	// Of the joints in their order, from 0 to 1, adding up to 1.
	};

	// Matches the meshlet structure of MeshShader.hlsli.
	struct Meshlet
	{
		uint32_t firstVertex;	// Into MeshData::meshletVertices.
		uint32_t vertexCount;
		uint32_t firstTriangle;	// Into MeshData::triangles.
		uint32_t triangleCount;
	};

	// Matches the meshlet bounds structure of MeshletCulling.hlsli: the sphere that holds the vertices of a meshlet and the cone of the
	// normals of its triangles, toward their front, in the space of the model (meshopt_computeMeshletBounds). An eye at e sees only the
	// backs of the triangles if dot(center - e, coneAxis) >= coneCutoff * length(center - e) + radius, and so does an eye far away along
	// a direction v if dot(v, coneAxis) >= coneCutoff. A cutoff of 1 culls nothing, as the normals spread too far.
	struct MeshletBounds
	{
		Math::Vector3 center;
		float radius;			// From 0.
		Math::Vector3 coneAxis;	// Length 1, unless the cutoff is 1.
		float coneCutoff;		// From 0 to 1: the sine of the largest angle between the axis and a normal.
	};

	// How a texture goes on past its edges along u and v.
	struct TextureWraps
	{
		RHI::TextureWrap u = RHI::TextureWrap::Repeat;
		RHI::TextureWrap v = RHI::TextureWrap::Repeat;
	};

	// Meshlets that share a material and take one draw. The material is the glTF 2.0 metallic-roughness material (§3.9): each factor
	// multiplies its texture, or stands alone without one, and the surface is opaque. Each texture is the asset path of a texture
	// file of one slice (Textures\TextureFile.h), or empty if there is none, sampled at the texture coordinates of the vertices with
	// the anisotropic sampler of its wraps.
	struct Submesh
	{
		uint32_t firstMeshlet;
		uint32_t meshletCount;
		Math::Vector4 baseColor;	// Linear red, green, blue and alpha from 0 to 1, as glTF baseColorFactor.
		std::string texture;		// The base color, of an Srgb format.
		float metallic;				// From 0 to 1.
		float roughness;			// From 0 to 1.
		std::string metallicRoughnessTexture;	// Linear: roughness in green, metallic in blue.
		// Linear: x and y of the normal in the space of the tangent, mapped from -1..1 to 0..1, in red and green; z comes from them.
		std::string normalTexture;
		float normalScale;			// Finite: scales x and y of the normal from normalTexture.
		std::string occlusionTexture;	// Linear: occlusion in red.
		float occlusionStrength;	// From 0 to 1.
		Math::Vector3 emissive;		// Linear red, green and blue from 0 to 1.
		std::string emissiveTexture;	// Of an Srgb format.
		TextureWraps textureWraps;
		TextureWraps metallicRoughnessWraps;
		TextureWraps normalWraps;
		TextureWraps occlusionWraps;
		TextureWraps emissiveWraps;
	};

	// A model for mesh shaders: its vertices and triangles, split into meshlets. Meshlets follow one another in meshletVertices and
	// triangles without gaps or overlaps, and so do submeshes in meshlets, so every triangle belongs to one meshlet and one submesh.
	struct MeshData
	{
		std::vector<MeshVertex> vertices;
		std::vector<uint32_t> meshletVertices;	// The index into vertices of each vertex of each meshlet.
		// Each triangle of each meshlet (PackTriangle). Triangles whose vertices turn clockwise on the screen face the viewer, as
		// GraphicsPipeline wants.
		std::vector<uint32_t> triangles;
		std::vector<Meshlet> meshlets;
		std::vector<MeshletBounds> meshletBounds;	// Of each meshlet.
		std::vector<Submesh> submeshes;
		// A skinned mesh has joints in its skeleton and a skin vertex for each vertex, whose position is in the space that the joint
		// matrices take it from (ComputeJointMatrices); a static mesh has neither.
		Skeleton skeleton;
		std::vector<SkinVertex> skin;
	};

	// Bounds of the vertices of the meshlet of the mesh that cull nothing by the normals: for a meshlet whose triangles have no area,
	// and so no normals, and for meshes made in code. The meshlet needs a vertex, and its vertices have to be within those of the mesh.
	MeshletBounds EncloseMeshlet(const MeshData& mesh, const Meshlet& meshlet);

	// Largest mesh file within the limits above.
	extern const uint64_t c_maxMeshFileBytes;

	// The bytes of a mesh file (format in MeshFile.cpp). Throws std::runtime_error, naming the mesh and where in it, for a mesh that
	// LoadMesh would reject, so that every saved mesh loads.
	std::vector<std::byte> SaveMesh(const MeshData& mesh);

	// Reads mesh data, treating it as untrusted. Throws std::runtime_error, naming the data and where in it, for data that is not a
	// mesh of this format and version, is cut short or longer, or breaks a limit or a rule of MeshData: an empty array, a count
	// above its limit, an index or a range outside its array, a meshlet triangle with an index outside its meshlet, meshlet bounds
	// that are not one for each meshlet, not finite, of a negative radius, a cutoff outside 0 to 1 or an axis that does not have the
	// length 1 up to c_unitLengthTolerance below a cutoff of 1, a position or texture coordinate that is not finite, a normal or
	// tangent that is not finite or does not have the length 1 up to c_unitLengthTolerance, a tangent w that is not 1 or -1, a color,
	// metallic, roughness or occlusion strength outside 0 to 1, a normal scale that is not finite, a texture path that
	// Scene::FindAssetPathError rejects, a wrap that is not a RHI::TextureWrap, or for a skinned mesh a joint index outside the
	// skeleton, weights that are not from 0 to 1 or do not add up to 1, a joint name that is empty, too long or taken, a parent that
	// is not an earlier joint, a pose that is not finite or whose rotation does not have the length 1, or a matrix that is not finite
	// or whose fourth column is not 0, 0, 0, 1.
	MeshData LoadMesh(std::span<const std::byte> data);

	// LoadMesh for a file, whose path the errors name ("Mesh file <path>"). Also throws std::runtime_error if the file cannot be read
	// or has more than c_maxMeshFileBytes.
	MeshData LoadMeshFile(const std::filesystem::path& path);
}
