#include "MeshFile.h"

#include "..\Scene\AssetPath.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string_view>

// A mesh file is little-endian binary, the fields one after another without padding:
//   header: the magic "CEMS", the version (uint32), and the counts (uint32 each) of vertices, meshlet vertex indices, triangles,
//     meshlets and submeshes, each at least 1, and of joints, 0 for a static mesh
//   vertices: position x, y, z, texture coordinates u, v, normal x, y, z and tangent x, y, z, w (float each)
//   meshlet vertex indices (uint32 each)
//   triangles (uint32 each, packed by PackTriangle)
//   meshlets: first vertex, vertex count, first triangle, triangle count (uint32 each)
//   meshlet bounds, one for each meshlet: center x, y, z, radius, cone axis x, y, z, cone cutoff (float each)
//   only for a skinned mesh:
//     skin vertices, one for each vertex: the joints (uint32, packed by PackJoints) and their weights (float each)
//     the root parent matrix (16 floats, row by row)
//     joints: the byte length of the name (uint32) and its UTF-8 bytes, the parent (uint32, UINT32_MAX for none), the bind pose
//       (translation x, y, z, rotation x, y, z, w, scale x, y, z) and the inverse bind matrix (16 floats, row by row) (float each)
//   submeshes: first meshlet, meshlet count (uint32 each), base color red, green, blue, alpha, metallic, roughness, normal scale,
//     occlusion strength, emissive red, green, blue (float each), and for each texture, in the order base color,
//     metallic-roughness, normal, occlusion, emissive, its wraps along u and v (uint32 each, RHI::TextureWrap) and the byte length
//     of its path (uint32, 0 for none) and its UTF-8 bytes
// Nothing follows the last submesh.

namespace Meshes
{
	namespace
	{
		static_assert(std::endian::native == std::endian::little, "Mesh files are little-endian and copied to and from memory as they are.");
		static_assert(sizeof(MeshVertex) == 12 * sizeof(float) && sizeof(Meshlet) == 4 * sizeof(uint32_t) && sizeof(MeshletBounds) == 8 * sizeof(float) &&
			sizeof(SkinVertex) == sizeof(uint32_t) + c_jointsPerVertex * sizeof(float) && sizeof(Math::Matrix4x4) == 16 * sizeof(float) &&
			sizeof(Math::Vector3) == 3 * sizeof(float) && sizeof(Math::Quaternion) == 4 * sizeof(float) &&
			sizeof(TextureWraps) == 2 * sizeof(uint32_t), "The structures have no padding.");
		static_assert(static_cast<uint32_t>(RHI::TextureWrap::Repeat) == 0 && static_cast<uint32_t>(RHI::TextureWrap::Clamp) == 1 &&
			static_cast<uint32_t>(RHI::TextureWrap::Mirror) == 2 && RHI::c_textureWrapCount == 3, "Mesh files hold the numbers of the wraps.");

		constexpr std::array<char, 4> c_magic = { 'C', 'E', 'M', 'S' };
		constexpr uint32_t c_version = 4;
		constexpr uint32_t c_headerCounts = 6;
		constexpr size_t c_headerBytes = c_magic.size() + (1 + c_headerCounts) * sizeof(uint32_t);

		// The textures of a submesh in the order of the file, with the names that errors give them.
		struct SubmeshTexture
		{
			std::string Submesh::* path;
			TextureWraps Submesh::* wraps;
			std::string_view name;
		};
		constexpr std::array<SubmeshTexture, 5> c_textures = { {
			{ &Submesh::texture, &Submesh::textureWraps, "texture" },
			{ &Submesh::metallicRoughnessTexture, &Submesh::metallicRoughnessWraps, "metallic-roughness texture" },
			{ &Submesh::normalTexture, &Submesh::normalWraps, "normal texture" },
			{ &Submesh::occlusionTexture, &Submesh::occlusionWraps, "occlusion texture" },
			{ &Submesh::emissiveTexture, &Submesh::emissiveWraps, "emissive texture" } } };

		constexpr size_t c_submeshFloats = 4 + 4 + 3;	// Base color, the four scalars and emissive.
		constexpr size_t c_submeshFixedBytes = 2 * sizeof(uint32_t) + c_submeshFloats * sizeof(float) +
			c_textures.size() * (sizeof(TextureWraps) + sizeof(uint32_t));
		constexpr size_t c_poseFloats = 3 + 4 + 3;
		constexpr size_t c_jointFixedBytes = 2 * sizeof(uint32_t) + c_poseFloats * sizeof(float) + sizeof(Math::Matrix4x4);

		constexpr std::string_view c_dataSource = "Mesh data";
		constexpr std::string_view c_saveSource = "Mesh to save";

		[[noreturn]] void Fail(std::string_view source, std::string_view message)
		{
			throw std::runtime_error(std::format("{}: {}.", source, message));
		}

		[[noreturn]] void Fail(std::string_view source, std::string_view where, std::string_view message)
		{
			throw std::runtime_error(std::format("{}, {}: {}.", source, where, message));
		}

		// Reads fields one after another from the start of the data.
		class Reader
		{
		public:
			Reader(std::span<const std::byte> data, std::string_view source) : m_data(data), m_source(source) {}

			// `what` names the field in the error if the data ends before it.
			void Read(void* destination, size_t size, std::string_view what)
			{
				if (size > GetLeft())
				{
					Fail(m_source, std::format("it is cut short in {} at byte {}", what, m_offset));
				}
				std::memcpy(destination, m_data.data() + m_offset, size);
				m_offset += size;
			}

			template <typename T>
			T Read(std::string_view what)
			{
				T value;
				Read(&value, sizeof(value), what);
				return value;
			}

			// Checks that the data holds the array before it allocates the memory.
			template <typename T>
			std::vector<T> ReadArray(size_t count, std::string_view what)
			{
				if (count > GetLeft() / sizeof(T))
				{
					Fail(m_source, std::format("it is cut short in {} at byte {}", what, m_offset));
				}
				std::vector<T> values(count);
				Read(values.data(), count * sizeof(T), what);
				return values;
			}

			size_t GetLeft() const { return m_data.size() - m_offset; }

		private:
			std::span<const std::byte> m_data;
			std::string_view m_source;
			size_t m_offset = 0;
		};

		template <typename T>
		void Append(std::vector<std::byte>& data, const T& value)
		{
			const auto bytes = std::as_bytes(std::span(&value, 1));
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		template <typename T>
		void AppendArray(std::vector<std::byte>& data, const std::vector<T>& values)
		{
			const auto bytes = std::as_bytes(std::span(values));
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		// False for NaN.
		bool IsUnit(float value)
		{
			return value >= 0.0f && value <= 1.0f;
		}

		void CheckCount(size_t count, uint64_t limit, std::string_view name, std::string_view source)
		{
			if (count == 0)
			{
				Fail(source, std::format("it has no {}", name));
			}
			if (count > limit)
			{
				Fail(source, std::format("it has {} {}, more than the limit of {}", count, name, limit));
			}
		}

		// The ranges of the elements follow one another from 0 to `total` without gaps or overlaps.
		void CheckRange(uint64_t first, uint64_t count, uint64_t& next, std::string_view name, std::string_view where, std::string_view source)
		{
			if (first != next)
			{
				Fail(source, where, std::format("its {} start at {} instead of {}, where the ones before end", name, first, next));
			}
			next = first + count;
		}

		void CheckTriangles(const MeshData& mesh, const Meshlet& meshlet, size_t meshletIndex, std::string_view source)
		{
			for (uint32_t i = 0; i < meshlet.triangleCount; i++)
			{
				const uint32_t packed = mesh.triangles[size_t{ meshlet.firstTriangle } + i];
				bool inside = packed >> (c_cornersPerTriangle * c_triangleIndexBits) == 0;
				for (uint32_t corner = 0; corner < c_cornersPerTriangle; corner++)
				{
					inside = inside && ((packed >> (corner * c_triangleIndexBits)) & c_triangleIndexMask) < meshlet.vertexCount;
				}
				if (!inside)
				{
					Fail(source, std::format("meshlets[{}]", meshletIndex), std::format("its triangle {} (0x{:08X}) has an index outside its {} "
						"vertices or a top byte that is not 0", i, packed, meshlet.vertexCount));
				}
			}
		}

		bool IsFinite(const Math::Vector3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		// False for vectors that are not finite.
		bool HasUnitLength(float x, float y, float z)
		{
			return std::abs(std::sqrt(x * x + y * y + z * z) - 1.0f) <= c_unitLengthTolerance;
		}

		// Finite, with the fourth column 0, 0, 0, 1, so that it moves points without a projection.
		void CheckMatrix(const Math::Matrix4x4& matrix, std::string_view where, std::string_view name, std::string_view source)
		{
			for (const auto& row : matrix.m)
			{
				if (!std::isfinite(row[0]) || !std::isfinite(row[1]) || !std::isfinite(row[2]) || !std::isfinite(row[3]))
				{
					Fail(source, where, std::format("the {} is not finite", name));
				}
			}
			if (matrix.m[0][3] != 0.0f || matrix.m[1][3] != 0.0f || matrix.m[2][3] != 0.0f || matrix.m[3][3] != 1.0f)
			{
				Fail(source, where, std::format("the fourth column of the {} is not 0, 0, 0, 1", name));
			}
		}

		void CheckSkeleton(const Skeleton& skeleton, std::string_view source)
		{
			CheckMatrix(skeleton.rootParent, "the skeleton", "root parent matrix", source);
			for (size_t i = 0; i < skeleton.joints.size(); i++)
			{
				const Joint& joint = skeleton.joints[i];
				const std::string where = std::format("joints[{}]", i);
				if (joint.name.empty() || joint.name.size() > c_maxJointNameBytes)
				{
					Fail(source, where, std::format("the name has {} bytes instead of 1 to {}", joint.name.size(), c_maxJointNameBytes));
				}
				for (size_t k = 0; k < i; k++)
				{
					if (skeleton.joints[k].name == joint.name)
					{
						Fail(source, where, std::format("joints[{}] has the name \"{}\" too", k, joint.name));
					}
				}
				if (joint.parent != c_noParent && joint.parent >= i)
				{
					Fail(source, where, std::format("the parent {} is not a joint before it", joint.parent));
				}
				const Math::Quaternion& rotation = joint.bind.rotation;
				const float squaredLength = rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z + rotation.w * rotation.w;
				if (!IsFinite(joint.bind.translation) || !IsFinite(joint.bind.scale) || !(std::abs(squaredLength - 1.0f) <= c_unitRotationTolerance))
				{
					Fail(source, where, "the bind pose is not finite or its rotation does not have the length 1");
				}
				CheckMatrix(joint.inverseBind, where, "inverse bind matrix", source);
			}
		}

		void CheckSkin(const MeshData& mesh, std::string_view source)
		{
			for (size_t i = 0; i < mesh.skin.size(); i++)
			{
				const SkinVertex& vertex = mesh.skin[i];
				double sum = 0.0;
				for (uint32_t k = 0; k < c_jointsPerVertex; k++)
				{
					const uint32_t joint = (vertex.joints >> (k * c_jointIndexBits)) & c_jointIndexMask;
					if (joint >= mesh.skeleton.joints.size())
					{
						Fail(source, std::format("skin vertices[{}]", i), std::format("the joint {} is not below the {} joints", joint,
							mesh.skeleton.joints.size()));
					}
					if (!IsUnit(vertex.weights[k]))
					{
						Fail(source, std::format("skin vertices[{}]", i), std::format("the weight {} is not from 0 to 1", vertex.weights[k]));
					}
					sum += vertex.weights[k];
				}
				if (!(std::abs(sum - 1.0) <= c_weightSumTolerance))
				{
					Fail(source, std::format("skin vertices[{}]", i), std::format("the weights add up to {} instead of 1", sum));
				}
			}
		}

		// Everything LoadMesh promises beyond the layout of the data.
		void Validate(const MeshData& mesh, std::string_view source)
		{
			CheckCount(mesh.vertices.size(), c_maxVertices, "vertices", source);
			CheckCount(mesh.meshletVertices.size(), c_maxMeshletVertexIndices, "meshlet vertex indices", source);
			CheckCount(mesh.triangles.size(), c_maxTriangles, "triangles", source);
			CheckCount(mesh.meshlets.size(), c_maxMeshlets, "meshlets", source);
			CheckCount(mesh.submeshes.size(), c_maxSubmeshes, "submeshes", source);

			for (size_t i = 0; i < mesh.vertices.size(); i++)
			{
				const MeshVertex& vertex = mesh.vertices[i];
				if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) || !std::isfinite(vertex.position.z))
				{
					Fail(source, std::format("vertices[{}]", i), "the position is not finite");
				}
				if (!std::isfinite(vertex.uv.x) || !std::isfinite(vertex.uv.y))
				{
					Fail(source, std::format("vertices[{}]", i), "the texture coordinates are not finite");
				}
				const Math::Vector3& normal = vertex.normal;
				if (!HasUnitLength(normal.x, normal.y, normal.z))
				{
					Fail(source, std::format("vertices[{}]", i), std::format("the normal ({}, {}, {}) does not have the length 1", normal.x, normal.y,
						normal.z));
				}
				const Math::Vector4& tangent = vertex.tangent;
				if (!HasUnitLength(tangent.x, tangent.y, tangent.z) || (tangent.w != 1.0f && tangent.w != -1.0f))
				{
					Fail(source, std::format("vertices[{}]", i), std::format("the tangent ({}, {}, {}, {}) does not have x, y, z of the length 1 "
						"and w 1 or -1", tangent.x, tangent.y, tangent.z, tangent.w));
				}
			}
			for (size_t i = 0; i < mesh.meshletVertices.size(); i++)
			{
				if (mesh.meshletVertices[i] >= mesh.vertices.size())
				{
					Fail(source, std::format("meshlet vertex indices[{}]", i), std::format("the index {} is not below the {} vertices",
						mesh.meshletVertices[i], mesh.vertices.size()));
				}
			}

			uint64_t nextVertex = 0;
			uint64_t nextTriangle = 0;
			for (size_t i = 0; i < mesh.meshlets.size(); i++)
			{
				const Meshlet& meshlet = mesh.meshlets[i];
				const std::string where = std::format("meshlets[{}]", i);
				if (meshlet.vertexCount > c_maxMeshletVertices || meshlet.triangleCount > c_maxMeshletTriangles)
				{
					Fail(source, where, std::format("it has {} vertices and {} triangles, more than the limits of {} and {}", meshlet.vertexCount,
						meshlet.triangleCount, c_maxMeshletVertices, c_maxMeshletTriangles));
				}
				CheckRange(meshlet.firstVertex, meshlet.vertexCount, nextVertex, "vertices", where, source);
				CheckRange(meshlet.firstTriangle, meshlet.triangleCount, nextTriangle, "triangles", where, source);
				if (nextVertex > mesh.meshletVertices.size() || nextTriangle > mesh.triangles.size())
				{
					Fail(source, where, "its vertices or triangles reach past the end of their arrays");
				}
				CheckTriangles(mesh, meshlet, i, source);
			}
			if (nextVertex != mesh.meshletVertices.size() || nextTriangle != mesh.triangles.size())
			{
				Fail(source, "the meshlets leave meshlet vertex indices or triangles at the end unused");
			}
			if (mesh.meshletBounds.size() != mesh.meshlets.size())
			{
				Fail(source, std::format("it has {} meshlet bounds for {} meshlets", mesh.meshletBounds.size(), mesh.meshlets.size()));
			}
			for (size_t i = 0; i < mesh.meshletBounds.size(); i++)
			{
				const MeshletBounds& bounds = mesh.meshletBounds[i];
				const std::string where = std::format("meshlet bounds[{}]", i);
				if (!IsFinite(bounds.center) || !(bounds.radius >= 0.0f && bounds.radius <= FLT_MAX))
				{
					Fail(source, where, std::format("the center is not finite or the radius {} is not from 0", bounds.radius));
				}
				const Math::Vector3& axis = bounds.coneAxis;
				if (!IsUnit(bounds.coneCutoff) || !IsFinite(axis) || (bounds.coneCutoff < 1.0f && !HasUnitLength(axis.x, axis.y, axis.z)))
				{
					Fail(source, where, std::format("the cone cutoff {} is not from 0 to 1, or the axis ({}, {}, {}) is not finite or does not "
						"have the length 1 below a cutoff of 1", bounds.coneCutoff, axis.x, axis.y, axis.z));
				}
			}

			uint64_t nextMeshlet = 0;
			for (size_t i = 0; i < mesh.submeshes.size(); i++)
			{
				const Submesh& submesh = mesh.submeshes[i];
				const std::string where = std::format("submeshes[{}]", i);
				CheckRange(submesh.firstMeshlet, submesh.meshletCount, nextMeshlet, "meshlets", where, source);
				if (submesh.meshletCount == 0 || nextMeshlet > mesh.meshlets.size())
				{
					Fail(source, where, "its meshlets are none or reach past the last meshlet");
				}
				const Math::Vector4& color = submesh.baseColor;
				if (!IsUnit(color.x) || !IsUnit(color.y) || !IsUnit(color.z) || !IsUnit(color.w))
				{
					Fail(source, where, std::format("the base color ({}, {}, {}, {}) is not from 0 to 1", color.x, color.y, color.z, color.w));
				}
				if (!IsUnit(submesh.metallic) || !IsUnit(submesh.roughness) || !IsUnit(submesh.occlusionStrength))
				{
					Fail(source, where, std::format("the metallic {}, roughness {} or occlusion strength {} is not from 0 to 1", submesh.metallic,
						submesh.roughness, submesh.occlusionStrength));
				}
				if (!std::isfinite(submesh.normalScale))
				{
					Fail(source, where, std::format("the normal scale {} is not finite", submesh.normalScale));
				}
				const Math::Vector3& emissive = submesh.emissive;
				if (!IsUnit(emissive.x) || !IsUnit(emissive.y) || !IsUnit(emissive.z))
				{
					Fail(source, where, std::format("the emissive color ({}, {}, {}) is not from 0 to 1", emissive.x, emissive.y, emissive.z));
				}
				for (const SubmeshTexture& texture : c_textures)
				{
					const TextureWraps& wraps = submesh.*texture.wraps;
					if (static_cast<uint32_t>(wraps.u) >= RHI::c_textureWrapCount || static_cast<uint32_t>(wraps.v) >= RHI::c_textureWrapCount)
					{
						Fail(source, where, std::format("the {} has the wraps {} and {} instead of 0 to {}", texture.name, static_cast<uint32_t>(wraps.u),
							static_cast<uint32_t>(wraps.v), RHI::c_textureWrapCount - 1));
					}
					const std::string& path = submesh.*texture.path;
					if (path.size() > c_maxTexturePathBytes)
					{
						Fail(source, where, std::format("the {} path has {} bytes, more than the limit of {}", texture.name, path.size(),
							c_maxTexturePathBytes));
					}
					if (!path.empty())
					{
						if (const std::optional<std::string> error = Scene::FindAssetPathError(path))
						{
							Fail(source, where, std::format("the {} path \"{}\" {}", texture.name, path, *error));
						}
					}
				}
			}
			if (nextMeshlet != mesh.meshlets.size())
			{
				Fail(source, "the submeshes leave meshlets at the end unused");
			}

			if (mesh.skeleton.joints.size() > c_maxJoints)
			{
				Fail(source, std::format("it has {} joints, more than the limit of {}", mesh.skeleton.joints.size(), c_maxJoints));
			}
			if (mesh.skin.size() != (mesh.skeleton.joints.empty() ? 0 : mesh.vertices.size()))
			{
				Fail(source, std::format("it has {} skin vertices for {} vertices and {} joints, instead of one for each vertex with joints and "
					"none without", mesh.skin.size(), mesh.vertices.size(), mesh.skeleton.joints.size()));
			}
			CheckSkeleton(mesh.skeleton, source);
			CheckSkin(mesh, source);
		}

		uint32_t ReadCount(Reader& reader, uint64_t limit, std::string_view name, std::string_view source)
		{
			const uint32_t count = reader.Read<uint32_t>("the header");
			CheckCount(count, limit, name, source);
			return count;
		}

		MeshData Load(std::span<const std::byte> data, std::string_view source)
		{
			Reader reader(data, source);
			std::array<char, c_magic.size()> magic;
			reader.Read(magic.data(), magic.size(), "the header");
			if (magic != c_magic)
			{
				Fail(source, "it does not start with \"CEMS\", so it is not a mesh file");
			}
			const uint32_t version = reader.Read<uint32_t>("the header");
			if (version != c_version)
			{
				Fail(source, std::format("the version is {} instead of {}", version, c_version));
			}
			const uint32_t vertexCount = ReadCount(reader, c_maxVertices, "vertices", source);
			const uint32_t meshletVertexCount = ReadCount(reader, c_maxMeshletVertexIndices, "meshlet vertex indices", source);
			const uint32_t triangleCount = ReadCount(reader, c_maxTriangles, "triangles", source);
			const uint32_t meshletCount = ReadCount(reader, c_maxMeshlets, "meshlets", source);
			const uint32_t submeshCount = ReadCount(reader, c_maxSubmeshes, "submeshes", source);
			const uint32_t jointCount = reader.Read<uint32_t>("the header");
			if (jointCount > c_maxJoints)
			{
				Fail(source, std::format("it has {} joints, more than the limit of {}", jointCount, c_maxJoints));
			}

			MeshData mesh;
			mesh.vertices = reader.ReadArray<MeshVertex>(vertexCount, "the vertices");
			mesh.meshletVertices = reader.ReadArray<uint32_t>(meshletVertexCount, "the meshlet vertex indices");
			mesh.triangles = reader.ReadArray<uint32_t>(triangleCount, "the triangles");
			mesh.meshlets = reader.ReadArray<Meshlet>(meshletCount, "the meshlets");
			mesh.meshletBounds = reader.ReadArray<MeshletBounds>(meshletCount, "the meshlet bounds");
			if (jointCount > 0)
			{
				mesh.skin = reader.ReadArray<SkinVertex>(vertexCount, "the skin vertices");
				reader.Read(&mesh.skeleton.rootParent, sizeof(mesh.skeleton.rootParent), "the root parent matrix");
				if (jointCount > reader.GetLeft() / c_jointFixedBytes)
				{
					Fail(source, "it is cut short in the joints");
				}
				mesh.skeleton.joints.resize(jointCount);
				for (Joint& joint : mesh.skeleton.joints)
				{
					const uint32_t nameBytes = reader.Read<uint32_t>("the joints");
					if (nameBytes > c_maxJointNameBytes)
					{
						Fail(source, std::format("joints[{}]", &joint - mesh.skeleton.joints.data()), std::format("the name has {} bytes, more than "
							"the limit of {}", nameBytes, c_maxJointNameBytes));
					}
					joint.name.resize(nameBytes);
					reader.Read(joint.name.data(), nameBytes, "the joints");
					joint.parent = reader.Read<uint32_t>("the joints");
					reader.Read(&joint.bind.translation, sizeof(joint.bind.translation), "the joints");
					reader.Read(&joint.bind.rotation, sizeof(joint.bind.rotation), "the joints");
					reader.Read(&joint.bind.scale, sizeof(joint.bind.scale), "the joints");
					reader.Read(&joint.inverseBind, sizeof(joint.inverseBind), "the joints");
				}
			}
			if (submeshCount > reader.GetLeft() / c_submeshFixedBytes)
			{
				Fail(source, "it is cut short in the submeshes");
			}
			mesh.submeshes.resize(submeshCount);
			for (Submesh& submesh : mesh.submeshes)
			{
				submesh.firstMeshlet = reader.Read<uint32_t>("the submeshes");
				submesh.meshletCount = reader.Read<uint32_t>("the submeshes");
				reader.Read(&submesh.baseColor, sizeof(submesh.baseColor), "the submeshes");
				submesh.metallic = reader.Read<float>("the submeshes");
				submesh.roughness = reader.Read<float>("the submeshes");
				submesh.normalScale = reader.Read<float>("the submeshes");
				submesh.occlusionStrength = reader.Read<float>("the submeshes");
				reader.Read(&submesh.emissive, sizeof(submesh.emissive), "the submeshes");
				for (const SubmeshTexture& texture : c_textures)
				{
					reader.Read(&(submesh.*texture.wraps), sizeof(TextureWraps), "the submeshes");
					const uint32_t pathBytes = reader.Read<uint32_t>("the submeshes");
					if (pathBytes > c_maxTexturePathBytes)
					{
						Fail(source, std::format("submeshes[{}]", &submesh - mesh.submeshes.data()), std::format("the {} path has {} bytes, more "
							"than the limit of {}", texture.name, pathBytes, c_maxTexturePathBytes));
					}
					std::string& path = submesh.*texture.path;
					path.resize(pathBytes);
					reader.Read(path.data(), pathBytes, "the submeshes");
				}
			}
			if (reader.GetLeft() != 0)
			{
				Fail(source, std::format("{} bytes follow the last submesh", reader.GetLeft()));
			}
			Validate(mesh, source);
			return mesh;
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	extern const uint64_t c_maxMeshFileBytes = c_headerBytes + uint64_t{ c_maxVertices } * sizeof(MeshVertex) +
		uint64_t{ c_maxMeshletVertexIndices } * sizeof(uint32_t) + uint64_t{ c_maxTriangles } * sizeof(uint32_t) +
		uint64_t{ c_maxMeshlets } * (sizeof(Meshlet) + sizeof(MeshletBounds)) + uint64_t{ c_maxVertices } * sizeof(SkinVertex) + sizeof(Math::Matrix4x4) +
		uint64_t{ c_maxJoints } * (c_jointFixedBytes + c_maxJointNameBytes) + uint64_t{ c_maxSubmeshes } * (c_submeshFixedBytes + c_textures.size() * c_maxTexturePathBytes);

	MeshletBounds EncloseMeshlet(const MeshData& mesh, const Meshlet& meshlet)
	{
		const std::span<const uint32_t> indices = std::span(mesh.meshletVertices).subspan(meshlet.firstVertex, meshlet.vertexCount);
		assert(!indices.empty());
		Math::Vector3 low = mesh.vertices[indices.front()].position;
		Math::Vector3 high = low;
		for (const uint32_t index : indices)
		{
			const Math::Vector3& position = mesh.vertices[index].position;
			low = { std::min(low.x, position.x), std::min(low.y, position.y), std::min(low.z, position.z) };
			high = { std::max(high.x, position.x), std::max(high.y, position.y), std::max(high.z, position.z) };
		}
		const Math::Vector3 center = (low + high) * 0.5f;
		float radius = 0.0f;
		for (const uint32_t index : indices)
		{
			radius = std::max(radius, Math::Length(mesh.vertices[index].position - center));
		}
		return { center, radius, { 0.0f, 0.0f, 0.0f }, 1.0f };
	}

	std::vector<std::byte> SaveMesh(const MeshData& mesh)
	{
		Validate(mesh, c_saveSource);
		std::vector<std::byte> data;
		Append(data, c_magic);
		Append(data, c_version);
		for (const size_t count : { mesh.vertices.size(), mesh.meshletVertices.size(), mesh.triangles.size(), mesh.meshlets.size(), mesh.submeshes.size(),
			mesh.skeleton.joints.size() })
		{
			Append(data, static_cast<uint32_t>(count));
		}
		AppendArray(data, mesh.vertices);
		AppendArray(data, mesh.meshletVertices);
		AppendArray(data, mesh.triangles);
		AppendArray(data, mesh.meshlets);
		AppendArray(data, mesh.meshletBounds);
		if (!mesh.skeleton.joints.empty())
		{
			AppendArray(data, mesh.skin);
			Append(data, mesh.skeleton.rootParent);
			for (const Joint& joint : mesh.skeleton.joints)
			{
				Append(data, static_cast<uint32_t>(joint.name.size()));
				const auto name = std::as_bytes(std::span(joint.name));
				data.insert(data.end(), name.begin(), name.end());
				Append(data, joint.parent);
				Append(data, joint.bind.translation);
				Append(data, joint.bind.rotation);
				Append(data, joint.bind.scale);
				Append(data, joint.inverseBind);
			}
		}
		for (const Submesh& submesh : mesh.submeshes)
		{
			Append(data, submesh.firstMeshlet);
			Append(data, submesh.meshletCount);
			for (const float value : { submesh.baseColor.x, submesh.baseColor.y, submesh.baseColor.z, submesh.baseColor.w, submesh.metallic,
				submesh.roughness, submesh.normalScale, submesh.occlusionStrength, submesh.emissive.x, submesh.emissive.y, submesh.emissive.z })
			{
				Append(data, value);
			}
			for (const SubmeshTexture& texture : c_textures)
			{
				Append(data, submesh.*texture.wraps);
				const std::string& path = submesh.*texture.path;
				Append(data, static_cast<uint32_t>(path.size()));
				const auto bytes = std::as_bytes(std::span(path));
				data.insert(data.end(), bytes.begin(), bytes.end());
			}
		}
		return data;
	}

	MeshData LoadMesh(std::span<const std::byte> data)
	{
		return Load(data, c_dataSource);
	}

	MeshData LoadMeshFile(const std::filesystem::path& path)
	{
		const std::string source = std::format("Mesh file {}", Utf8(path));

		// Each step does nothing on a stream that failed before, so one check at the end covers them all.
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		if (size > static_cast<std::streamoff>(c_maxMeshFileBytes))
		{
			Fail(source, std::format("it has {} bytes, more than the {} of the largest mesh", size, c_maxMeshFileBytes));
		}
		std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
		file.seekg(0);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			Fail(source, "cannot read it");
		}
		return Load(data, source);
	}
}
