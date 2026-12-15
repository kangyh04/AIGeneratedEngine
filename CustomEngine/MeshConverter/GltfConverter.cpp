#include "GltfConverter.h"

#include "..\..\ThirdParty\meshoptimizer\src\meshoptimizer.h"
#include "..\..\ThirdParty\mikktspace\mikktspace.h"
#include "..\Animation\Keys.h"
#include "..\Json\Json.h"
#include "..\Math\Quaternion.h"
#include "..\RHI\Types.h"
#include "..\Scene\AssetPath.h"
#include "..\Sprites\Png.h"
#include "..\Textures\TextureBuilder.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

// Converts glTF 2.0 (https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html, its sections in brackets) into one mesh file.
// - Files: a .gltf file whose buffers and images are files that relative URIs name [2.8], below the folder of the glTF file. GLB
//   files, data URIs, images in buffer views and sparse accessors are rejected, and so is a file with extensionsRequired.
// - Geometry: the meshes of the nodes of the default scene ("scene"), each in the space of the scene through the transforms of its
//   node and the ancestors of the node [3.5]; only triangles. Primitives without indices get them. Of the attributes only POSITION,
//   NORMAL, TANGENT and TEXCOORD_0 are read, and JOINTS_0 and WEIGHTS_0 of a skinned mesh; the other texture coordinates, COLOR_n
//   and morph targets are ignored, so the base shape is drawn.
// - Normals and tangents [3.7.2.1]: NORMAL and TANGENT have the length 1 and a tangent w of 1 or -1. A primitive without NORMAL
//   gets flat normals, the normal of each triangle at its corners, and its TANGENT is ignored. A primitive whose material has a
//   normal texture but which has no TANGENT gets the tangents of MikkTSpace, from the positions, normals and TEXCOORD_0. Vertices
//   whose corners get different normals or tangents are split; a vertex that no triangle uses gets c_undrawnNormal. Normals go
//   to the space of the scene by the inverse transpose of the global transform, tangents by the global transform, and w changes
//   sign where it mirrors. Without a normal texture the tangent that the primitive does not have is c_unusedTangent, which the
//   shaders do not read.
// - Skins [3.7.3]: a scene whose mesh node has a skin has no other mesh node. Its mesh stays in its own space, as the transform of
//   the node is ignored, and becomes a skinned mesh: its skeleton has the joints of the skin, parents first, each with its name,
//   which has to be there and be unique, its translation, rotation and scale, which animations change, so a joint has no matrix,
//   and its inverse bind matrix (identity without inverseBindMatrices). The joints are in the default scene with no other nodes
//   between them, and those whose parent is not a joint have the same parent or none: the global transform of that node is the
//   root parent matrix of the skeleton. Each primitive has JOINTS_0 and WEIGHTS_0, so four joints per vertex, and no other set;
//   the weights are scaled to add up to 1 and cannot all be 0. A skin has at most Meshes::c_maxJoints joints. Its triangles turn as
//   in the bind pose, where the joint matrices do not mirror.
// - Animations [3.11]: each becomes a skeleton clip file (Animation\SkeletonClipFile.h) named after the glTF file and the
//   animation (ConvertedMesh::Clip), so an animation has a name that makes a file name, unique apart from letter case and
//   without '.', so that the clips of two glTF files in a folder cannot have the same name. Its channels target the translation,
//   rotation or scale of joints of the skin; channels of other nodes and of morph target weights are rejected, channels without a
//   node are ignored. The keys are floats and stay as they are, with their interpolation. The clip is as long as its last key and
//   loops unless that is 0, as glTF does not say how animations play.
// - Materials [3.9]: per primitive the metallic-roughness material: of pbrMetallicRoughness baseColorFactor, baseColorTexture,
//   metallicFactor, roughnessFactor and metallicRoughnessTexture, and normalTexture with its scale, occlusionTexture with its
//   strength, emissiveFactor and emissiveTexture, each texture with TEXCOORD_0; without a material, the default material
//   [3.9.6]. Factors are from 0 to 1, apart from the scale, which is any number. The rest of the material (alphaMode,
//   alphaCutoff, doubleSided and extensions) is ignored: the mesh is drawn opaque with back faces culled. Images are .png files of
//   at most RHI::c_maxTextureSize pixels a side, whose alpha nothing uses.
// - Textures [3.8]: each image becomes a texture file with its mips (Textures\TextureBuilder.h) for each use that it has: colors,
//   data and normals. Of the samplers wrapS and wrapT are kept, which are to repeat where nothing says otherwise; magFilter and
//   minFilter are ignored, as every texture is read with an anisotropic sampler. Texture coordinates are any finite numbers.
// - Coordinates [3.4]: glTF and the engine are both right-handed with +y up and in meters, so positions stay as they are. A glTF
//   matrix is column-major for column vectors, which is the memory layout of the engine's row-major matrix for row vectors. Front
//   faces turn counterclockwise in glTF where the determinant of the global transform is positive and clockwise where it is not
//   [3.7.4]; in the engine they turn clockwise, so the first case reverses the triangles. Texture coordinates start at the top left
//   corner of the image in both [3.8.1].

namespace MeshConverter
{
	namespace
	{
		constexpr std::string_view c_gltfExtension = ".gltf";
		constexpr std::string_view c_glbExtension = ".glb";
		constexpr std::string_view c_meshExtension = ".mesh";
		constexpr std::string_view c_dataUriScheme = "data:";
		constexpr std::string_view c_pngMimeType = "image/png";
		constexpr std::string_view c_pngExtension = ".png";
		constexpr std::byte c_opaque{ 255 };
		constexpr char c_assetPathSeparator = '/';
		constexpr char c_percent = '%';

		// [3.6.2.2]
		constexpr uint32_t c_unsignedByte = 5121;
		constexpr uint32_t c_unsignedShort = 5123;
		constexpr uint32_t c_unsignedInt = 5125;
		constexpr uint32_t c_float = 5126;

		constexpr uint32_t c_trianglesMode = 4;	// mesh.primitive.mode

		// sampler.wrapS and wrapT [5.26].
		constexpr uint64_t c_repeat = 10497;
		constexpr uint64_t c_clampToEdge = 33071;
		constexpr uint64_t c_mirroredRepeat = 33648;

		constexpr uint64_t c_minByteStride = 4;
		constexpr uint64_t c_maxByteStride = 252;
		constexpr uint64_t c_vertexAttributeAlignment = 4;	// [3.6.2.4]

		// glTF integers are JSON numbers, which are exact in a double up to this.
		constexpr uint64_t c_maxInteger = (uint64_t{ 1 } << std::numeric_limits<double>::digits) - 1;

		constexpr size_t c_matrixElements = 16;
		constexpr Math::Vector4 c_white = { 1.0f, 1.0f, 1.0f, 1.0f };	// The base color of the default material [3.9.6].
		constexpr Math::Vector4 c_unusedTangent = { 1.0f, 0.0f, 0.0f, 1.0f };
		// The normal of what covers no pixels: a triangle without area and a vertex that no triangle uses.
		constexpr Math::Vector3 c_undrawnNormal = { 0.0f, 0.0f, 1.0f };
		// MikkTSpace takes the corners of a triangle counterclockwise around its normal, the opposite of the engine.
		constexpr std::array<uint32_t, Meshes::c_cornersPerTriangle> c_counterclockwiseCorners = { 0, 2, 1 };
		constexpr int64_t c_defaultMaterial = -1;
		constexpr Math::Matrix4x4 c_identity = { {
			{ 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };

		// Groups triangles only by where they are; the cone weight matters only to cone culling, which the engine does not do.
		constexpr float c_meshletConeWeight = 0.0f;

		constexpr uint32_t c_noNode = UINT32_MAX;
		constexpr std::string_view c_clipExtension = ".clip";
		constexpr uint32_t c_cubicValuesPerKey = 3;	// In-tangent, value, out-tangent [3.11].
		constexpr uint32_t c_cubicValue = 1;

		// The names of [3.11] in the order of Animation::TransformChannel and Animation::Interpolation.
		constexpr std::array<std::string_view, 3> c_channelPaths = { "translation", "rotation", "scale" };
		constexpr std::array<std::string_view, 3> c_interpolationNames = { "STEP", "LINEAR", "CUBICSPLINE" };

		// What an accessor holds, which decides the rules of [3.6.2] that apply to it.
		enum class AccessorUse
		{
			VertexAttribute,	// In a buffer view that can have a stride, aligned to 4 bytes; integers are normalized.
			JointIndices,		// JOINTS_n, a vertex attribute of integers that are not normalized.
			Data,				// Indices, matrices and the keys of animations: tightly packed and not normalized.
		};

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		bool EqualIgnoringCase(char a, char b)
		{
			return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
		}

		bool EndsWithIgnoringCase(std::string_view text, std::string_view ending)
		{
			return text.size() >= ending.size() && std::ranges::equal(text.substr(text.size() - ending.size()), ending, EqualIgnoringCase);
		}

		std::string_view TextureExtension(Textures::TextureUse use)
		{
			switch (use)
			{
			case Textures::TextureUse::Color:	return ".color.texture";
			case Textures::TextureUse::Data:	return ".data.texture";
			default:							return ".normal.texture";
			}
		}

		int HexDigit(char c)
		{
			constexpr int c_digitsBelowA = 10;
			if (c >= '0' && c <= '9')
			{
				return c - '0';
			}
			if (c >= 'A' && c <= 'F')
			{
				return c - 'A' + c_digitsBelowA;
			}
			if (c >= 'a' && c <= 'f')
			{
				return c - 'a' + c_digitsBelowA;
			}
			return -1;
		}

		uint32_t ComponentSize(uint32_t componentType)
		{
			switch (componentType)
			{
			case c_unsignedByte:	return sizeof(uint8_t);
			case c_unsignedShort:	return sizeof(uint16_t);
			default:				return sizeof(uint32_t);	// c_unsignedInt and c_float, the only other types that GetAccessor takes.
			}
		}

		bool IsFinite(const Math::Vector3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		bool IsUnit(float value)
		{
			return value >= 0.0f && value <= 1.0f;	// False for NaN.
		}

		Math::Vector3 Row(const Math::Matrix4x4& matrix, int index)
		{
			return { matrix.m[index][0], matrix.m[index][1], matrix.m[index][2] };
		}

		// Of the upper 3 x 3 part, whose sign tells whether the matrix mirrors.
		float Determinant(const Math::Matrix4x4& matrix)
		{
			return Math::Dot(Row(matrix, 0), Math::Cross(Row(matrix, 1), Row(matrix, 2)));
		}

		// The normal through the inverse transpose of the upper 3 x 3 part, up to a positive factor: its cofactors divided by the
		// sign of the determinant, which keep the normal perpendicular to the surface and toward its front. Not normalized.
		Math::Vector3 TransformNormal(const Math::Vector3& normal, const Math::Matrix4x4& matrix)
		{
			const Math::Vector3 r0 = Row(matrix, 0);
			const Math::Vector3 r1 = Row(matrix, 1);
			const Math::Vector3 r2 = Row(matrix, 2);
			const Math::Vector3 cofactors = Math::Cross(r1, r2) * normal.x + Math::Cross(r2, r0) * normal.y + Math::Cross(r0, r1) * normal.z;
			return Determinant(matrix) < 0.0f ? cofactors * -1.0f : cofactors;
		}

		bool HasUnitLength(const Math::Vector3& vector)
		{
			return std::abs(Math::Length(vector) - 1.0f) <= Meshes::c_unitLengthTolerance;	// False for NaN.
		}

		// Normalized, or nothing for a vector without length or one whose length does not fit a float.
		std::optional<Math::Vector3> Normalized(const Math::Vector3& vector)
		{
			const double length = std::sqrt(double{ vector.x } * vector.x + double{ vector.y } * vector.y + double{ vector.z } * vector.z);
			if (!(length > 0.0) || !std::isfinite(length))
			{
				return std::nullopt;
			}
			return Math::Vector3{ static_cast<float>(vector.x / length), static_cast<float>(vector.y / length), static_cast<float>(vector.z / length) };
		}

		// The elements of an accessor in its buffer, after the checks of [3.6.2].
		struct Accessor
		{
			std::string where;		// Names the reference and the accessor in errors.
			const std::byte* data;	// nullptr: an accessor without a buffer view, whose elements are 0.
			uint64_t stride;
			uint32_t count;
			uint32_t componentType;
			uint32_t components;
			bool normalized;
		};

		// The triangles of the primitives with one material, which become one submesh.
		struct Group
		{
			Meshes::Submesh material;	// Without its meshlets.
			std::vector<uint32_t> indices;	// Into MeshData::vertices.
		};

		// A node of the default scene with a mesh.
		struct MeshNode
		{
			uint32_t node;
			uint32_t mesh;
			Math::Matrix4x4 global;
		};

		class Converter
		{
		public:
			Converter(const std::filesystem::path& sourceRoot, std::string_view gltfAssetPath) :
				m_sourceRoot(sourceRoot),
				m_source(std::format("glTF file {}", gltfAssetPath))
			{
				if (const std::optional<std::string> error = Scene::FindAssetPathError(gltfAssetPath))
				{
					throw std::runtime_error(std::format("{}: the asset path {}.", m_source, *error));
				}
				if (EndsWithIgnoringCase(gltfAssetPath, c_glbExtension))
				{
					throw std::runtime_error(std::format("{}: GLB files are not supported, only .gltf files with their buffers and images in "
						"files.", m_source));
				}
				if (!EndsWithIgnoringCase(gltfAssetPath, c_gltfExtension))
				{
					throw std::runtime_error(std::format("{}: it does not have the extension .gltf.", m_source));
				}
				const size_t folderEnd = gltfAssetPath.rfind(c_assetPathSeparator);
				m_folder = folderEnd == std::string_view::npos ? std::string() : std::string(gltfAssetPath.substr(0, folderEnd));
				m_stem = std::string(gltfAssetPath.substr(0, gltfAssetPath.size() - c_gltfExtension.size()));

				const std::filesystem::path path = Scene::AssetFilePath(sourceRoot, gltfAssetPath);
				m_source = std::format("glTF file {}", Utf8(path));
				const std::vector<char> text = ReadFile(path, std::nullopt, "the file");
				m_root = Json::Parse(std::string_view(text.data(), text.size()), m_source);
			}

			ConvertedMesh Convert()
			{
				CheckObject(m_root, "the file");
				CheckAsset();
				const uint32_t sceneIndex = GetSceneIndex();
				AddScene(sceneIndex);
				const auto skinned = std::ranges::find_if(m_meshNodes, [&](const MeshNode& node) { return GetElement("nodes", node.node).Find("skin") != nullptr; });
				if (skinned == m_meshNodes.end())
				{
					for (const MeshNode& node : m_meshNodes)
					{
						AddMesh(node.mesh, node.node, node.global, false);
					}
				}
				else
				{
					const std::string nodeWhere = std::format("nodes[{}]", skinned->node);
					if (m_meshNodes.size() != 1)
					{
						Fail(nodeWhere, std::format("it has a skin, so it has to be the only node of the scene with a mesh, but there are {}",
							m_meshNodes.size()));
					}
					AddSkin(GetIndex(GetElement("nodes", skinned->node), "skin", nodeWhere, "skins"));
					// The transform of the node of a skinned mesh is ignored [3.7.3].
					AddMesh(skinned->mesh, skinned->node, c_identity, true);
				}
				if (m_groups.empty())
				{
					Fail(std::format("scenes[{}]", sceneIndex), "it has no triangles");
				}
				for (Group& group : m_groups)
				{
					const uint32_t firstMeshlet = static_cast<uint32_t>(m_result.mesh.meshlets.size());
					AppendMeshlets(group.indices);
					Meshes::Submesh& submesh = m_result.mesh.submeshes.emplace_back(group.material);
					submesh.firstMeshlet = firstMeshlet;
					submesh.meshletCount = static_cast<uint32_t>(m_result.mesh.meshlets.size()) - firstMeshlet;
				}
				AddAnimations();
				return std::move(m_result);
			}

		private:
			[[noreturn]] void Fail(std::string_view where, std::string_view message) const
			{
				throw std::runtime_error(std::format("{}, {}: {}.", m_source, where, message));
			}

			// The first `length` bytes of the file, which has to have at least as many, or without a length the whole file, which as
			// glTF text has at most Json::c_maxTextBytes.
			std::vector<char> ReadFile(const std::filesystem::path& path, std::optional<uint64_t> length, std::string_view where) const
			{
				// Each step does nothing on a stream that failed before, so one check at the end covers them all.
				std::ifstream file(path, std::ios::binary | std::ios::ate);
				const std::streamoff fileSize = file.tellg();
				if (!file || fileSize < 0)
				{
					Fail(where, std::format("cannot read the file {}", Utf8(path)));
				}
				const uint64_t size = static_cast<uint64_t>(fileSize);
				if (length && size < *length)
				{
					Fail(where, std::format("the file {} has {} bytes, fewer than the {} of byteLength", Utf8(path), size, *length));
				}
				if (!length && size > Json::c_maxTextBytes)
				{
					Fail(where, std::format("the file {} has {} bytes, more than the limit of {}", Utf8(path), size, Json::c_maxTextBytes));
				}
				std::vector<char> data(static_cast<size_t>(length.value_or(size)));
				file.seekg(0);
				file.read(data.data(), static_cast<std::streamsize>(data.size()));
				if (!file)
				{
					Fail(where, std::format("cannot read the file {}", Utf8(path)));
				}
				return data;
			}

			// ------------------------------------------------------------------------------------------------------- JSON

			void CheckObject(const Json::Value& value, std::string_view where) const
			{
				if (value.AsObject() == nullptr)
				{
					Fail(where, "it is not a JSON object");
				}
			}

			const Json::Value& GetMember(const Json::Value& object, std::string_view name, std::string_view where) const
			{
				const Json::Value* const member = object.Find(name);
				if (member == nullptr)
				{
					Fail(where, std::format("it has no \"{}\"", name));
				}
				return *member;
			}

			const Json::Value& GetObjectMember(const Json::Value& object, std::string_view name, std::string_view where) const
			{
				const Json::Value& member = GetMember(object, name, where);
				CheckObject(member, std::format("{}.{}", where, name));
				return member;
			}

			const Json::Array* FindArray(const Json::Value& object, std::string_view name, std::string_view where) const
			{
				const Json::Value* const member = object.Find(name);
				if (member != nullptr && member->AsArray() == nullptr)
				{
					Fail(std::format("{}.{}", where, name), "it is not an array");
				}
				return member == nullptr ? nullptr : member->AsArray();
			}

			std::optional<std::string_view> FindString(const Json::Value& object, std::string_view name, std::string_view where) const
			{
				const Json::Value* const member = object.Find(name);
				if (member == nullptr)
				{
					return std::nullopt;
				}
				if (member->AsString() == nullptr)
				{
					Fail(std::format("{}.{}", where, name), "it is not a string");
				}
				return *member->AsString();
			}

			std::string_view GetString(const Json::Value& object, std::string_view name, std::string_view where) const
			{
				const std::optional<std::string_view> text = FindString(object, name, where);
				if (!text)
				{
					Fail(where, std::format("it has no \"{}\"", name));
				}
				return *text;
			}

			bool FindBool(const Json::Value& object, std::string_view name, std::string_view where, bool initial) const
			{
				const Json::Value* const member = object.Find(name);
				if (member != nullptr && member->AsBool() == nullptr)
				{
					Fail(std::format("{}.{}", where, name), "it is not true or false");
				}
				return member == nullptr ? initial : *member->AsBool();
			}

			// An integer is any number without a fraction, like 4, 4.0 or 4e0.
			uint64_t ToInteger(const Json::Value& value, uint64_t min, uint64_t max, std::string_view where) const
			{
				const std::optional<double> number = value.AsNumber<double>();
				if (!number || *number != std::floor(*number) || *number < static_cast<double>(min) || *number > static_cast<double>(max))
				{
					Fail(where, std::format("it is not an integer from {} to {}", min, max));
				}
				return static_cast<uint64_t>(*number);
			}

			std::optional<uint64_t> FindInteger(const Json::Value& object, std::string_view name, std::string_view where, uint64_t min,
				uint64_t max) const
			{
				const Json::Value* const member = object.Find(name);
				if (member == nullptr)
				{
					return std::nullopt;
				}
				return ToInteger(*member, min, max, std::format("{}.{}", where, name));
			}

			uint64_t GetInteger(const Json::Value& object, std::string_view name, std::string_view where, uint64_t min, uint64_t max) const
			{
				const std::optional<uint64_t> value = FindInteger(object, name, where, min, max);
				if (!value)
				{
					Fail(where, std::format("it has no \"{}\"", name));
				}
				return *value;
			}

			// The elements of an array of the root, like "nodes"; none if the root has no such array.
			const Json::Array& GetRootArray(std::string_view name) const
			{
				static const Json::Array c_empty;
				const Json::Array* const array = FindArray(m_root, name, "the file");
				return array == nullptr ? c_empty : *array;
			}

			// An index into an array of the root.
			std::optional<uint32_t> FindIndex(const Json::Value& object, std::string_view name, std::string_view where,
				std::string_view arrayName) const
			{
				const Json::Value* const member = object.Find(name);
				if (member == nullptr)
				{
					return std::nullopt;
				}
				const size_t count = GetRootArray(arrayName).size();
				const std::string memberWhere = std::format("{}.{}", where, name);
				const uint64_t index = ToInteger(*member, 0, c_maxInteger, memberWhere);
				if (index >= count)
				{
					Fail(memberWhere, std::format("it is {}, but there are {} {}", index, count, arrayName));
				}
				return static_cast<uint32_t>(index);
			}

			uint32_t GetIndex(const Json::Value& object, std::string_view name, std::string_view where, std::string_view arrayName) const
			{
				const std::optional<uint32_t> index = FindIndex(object, name, where, arrayName);
				if (!index)
				{
					Fail(where, std::format("it has no \"{}\"", name));
				}
				return *index;
			}

			// An object of an array of the root at an index that FindIndex checked.
			const Json::Value& GetElement(std::string_view arrayName, uint32_t index) const
			{
				const Json::Value& element = GetRootArray(arrayName)[index];
				CheckObject(element, std::format("{}[{}]", arrayName, index));
				return element;
			}

			template <size_t N>
			std::optional<std::array<float, N>> FindFloats(const Json::Value& object, std::string_view name, std::string_view where) const
			{
				const Json::Array* const array = FindArray(object, name, where);
				if (array == nullptr)
				{
					return std::nullopt;
				}
				const std::string arrayWhere = std::format("{}.{}", where, name);
				if (array->size() != N)
				{
					Fail(arrayWhere, std::format("it does not have {} numbers", N));
				}
				std::array<float, N> values;
				for (size_t i = 0; i < N; i++)
				{
					// Nothing for a number outside the range of a float, so the value is finite.
					const std::optional<float> value = (*array)[i].AsNumber<float>();
					if (!value)
					{
						Fail(arrayWhere, std::format("element {} is not a number that a float holds", i));
					}
					values[i] = *value;
				}
				return values;
			}

			// ------------------------------------------------------------------------------------------------------- Files

			// The asset path of the file that a URI of the glTF file names: a relative path without scheme, query or fragment, below
			// the folder of the glTF file, after percent-decoding [2.8].
			std::string ResolveUri(std::string_view uri, std::string_view where) const
			{
				if (uri.starts_with(c_dataUriScheme))
				{
					Fail(where, "data URIs are not supported; keep the data in a file next to the glTF file");
				}
				if (uri.find(':') != std::string_view::npos)
				{
					Fail(where, std::format("the URI \"{}\" is not a relative path", uri));
				}
				if (uri.find_first_of("?#") != std::string_view::npos)
				{
					Fail(where, std::format("the URI \"{}\" has a query or a fragment", uri));
				}
				std::string decoded;
				for (size_t i = 0; i < uri.size(); i++)
				{
					if (uri[i] != c_percent)
					{
						decoded += uri[i];
						continue;
					}
					constexpr int c_bitsPerHexDigit = 4;
					const int high = i + 2 < uri.size() ? HexDigit(uri[i + 1]) : -1;
					const int low = i + 2 < uri.size() ? HexDigit(uri[i + 2]) : -1;
					if (high < 0 || low < 0)
					{
						Fail(where, std::format("the URI \"{}\" has a '%' without two hexadecimal digits after it", uri));
					}
					decoded += static_cast<char>((high << c_bitsPerHexDigit) | low);
					i += 2;
				}
				const std::string path = m_folder.empty() ? decoded : m_folder + c_assetPathSeparator + decoded;
				if (const std::optional<std::string> error = Scene::FindAssetPathError(path))
				{
					Fail(where, std::format("the URI \"{}\" names the asset path \"{}\", which {}", uri, path, *error));
				}
				return path;
			}

			const std::vector<char>& GetBuffer(uint32_t index)
			{
				if (const auto found = m_buffers.find(index); found != m_buffers.end())
				{
					return found->second;
				}
				const std::string where = std::format("buffers[{}]", index);
				const Json::Value& buffer = GetElement("buffers", index);
				const uint64_t byteLength = GetInteger(buffer, "byteLength", where, 1, c_maxInteger);
				const std::optional<std::string_view> uri = FindString(buffer, "uri", where);
				if (!uri)
				{
					Fail(where, "it has no uri, so its data is in a GLB file, which is not supported");
				}
				if (byteLength > c_maxBufferBytes - m_bufferBytes)
				{
					Fail(where, std::format("the buffers that the default scene uses have more than the limit of {} bytes", c_maxBufferBytes));
				}
				const std::filesystem::path file = Scene::AssetFilePath(m_sourceRoot, ResolveUri(*uri, where + ".uri"));
				m_bufferBytes += byteLength;
				if (std::ranges::find(m_result.buffers, file) == m_result.buffers.end())
				{
					m_result.buffers.push_back(file);
				}
				return m_buffers.emplace(index, ReadFile(file, byteLength, where)).first->second;
			}

			// The asset path of the texture file for the use of the image of a texture, which is made once.
			std::string GetTextureFile(uint32_t textureIndex, Textures::TextureUse use)
			{
				const std::string textureWhere = std::format("textures[{}]", textureIndex);
				const std::optional<uint32_t> source = FindIndex(GetElement("textures", textureIndex), "source", textureWhere, "images");
				if (!source)
				{
					Fail(textureWhere, "it has no source image");
				}
				const std::string where = std::format("images[{}]", *source);
				const Json::Value& image = GetElement("images", *source);
				if (image.Find("bufferView") != nullptr)
				{
					Fail(where, "images in buffer views, as in GLB files, are not supported");
				}
				if (const std::optional<std::string_view> mimeType = FindString(image, "mimeType", where); mimeType && *mimeType != c_pngMimeType)
				{
					Fail(where, std::format("the mimeType is \"{}\", but only PNG images are supported", *mimeType));
				}
				const std::string imagePath = ResolveUri(GetString(image, "uri", where), where + ".uri");
				// The texture file takes the name without the extension, so images with other extensions could have the same one.
				if (!EndsWithIgnoringCase(imagePath, c_pngExtension))
				{
					Fail(where, std::format("\"{}\" does not have the extension .png", imagePath));
				}
				const std::string path = imagePath.substr(0, imagePath.size() - c_pngExtension.size()) + std::string(TextureExtension(use));
				if (path.size() > Meshes::c_maxTexturePathBytes)
				{
					Fail(where, std::format("the asset path has {} bytes, more than the limit of {}", path.size(), Meshes::c_maxTexturePathBytes));
				}
				if (std::ranges::find(m_result.textures, path, &ConvertedMesh::Texture::assetPath) == m_result.textures.end())
				{
					const std::filesystem::path file = Scene::AssetFilePath(m_sourceRoot, imagePath);
					Sprites::Image pixels;
					try
					{
						pixels = Sprites::LoadPngFile(file, RHI::c_maxTextureSize, Sprites::PngAlpha::Straight);
					}
					catch (const std::runtime_error& error)
					{
						throw std::runtime_error(std::format("{}, {}: {}", m_source, where, error.what()));
					}
					// Nothing reads the alpha of a material texture, and blocks without it keep the colors better.
					constexpr size_t c_bytesPerPixel = 4;
					for (size_t alpha = c_bytesPerPixel - 1; alpha < pixels.pixels.size(); alpha += c_bytesPerPixel)
					{
						pixels.pixels[alpha] = c_opaque;
					}
					m_result.textures.push_back({ file, path, Textures::BuildTexture(std::span(&pixels, 1), use) });
				}
				return path;
			}

			RHI::TextureWrap GetWrap(const Json::Value& sampler, std::string_view name, std::string_view where) const
			{
				const uint64_t wrap = FindInteger(sampler, name, where, 0, c_maxInteger).value_or(c_repeat);
				switch (wrap)
				{
				case c_repeat:			return RHI::TextureWrap::Repeat;
				case c_clampToEdge:		return RHI::TextureWrap::Clamp;
				case c_mirroredRepeat:	return RHI::TextureWrap::Mirror;
				default:
					Fail(std::format("{}.{}", where, name), std::format("it is {} instead of {} (CLAMP_TO_EDGE), {} (MIRRORED_REPEAT) or {} (REPEAT)",
						wrap, c_clampToEdge, c_mirroredRepeat, c_repeat));
				}
			}

			// The wraps of the sampler of a texture, which repeats without one [3.8.2].
			Meshes::TextureWraps GetWraps(uint32_t textureIndex) const
			{
				const std::optional<uint32_t> index = FindIndex(GetElement("textures", textureIndex), "sampler", std::format("textures[{}]", textureIndex),
					"samplers");
				if (!index)
				{
					return {};
				}
				const Json::Value& sampler = GetElement("samplers", *index);
				const std::string where = std::format("samplers[{}]", *index);
				return { GetWrap(sampler, "wrapS", where), GetWrap(sampler, "wrapT", where) };
			}

			// ------------------------------------------------------------------------------------------------------- Accessors

			// The accessor at the index, of the type and one of the component types, with at most maxCount elements [3.6.2].
			Accessor GetAccessor(uint32_t index, std::string_view reference, std::string_view type, uint32_t components,
				std::initializer_list<uint32_t> componentTypes, AccessorUse use, uint64_t maxCount)
			{
				const bool vertexAttribute = use != AccessorUse::Data;
				const std::string where = std::format("{} (accessors[{}])", reference, index);
				const Json::Value& accessor = GetElement("accessors", index);
				if (accessor.Find("sparse") != nullptr)
				{
					Fail(where, "sparse accessors are not supported");
				}
				const std::string_view typeName = GetString(accessor, "type", where);
				if (typeName != type)
				{
					Fail(where, std::format("the type is {} instead of {}", typeName, type));
				}
				const uint64_t componentType = GetInteger(accessor, "componentType", where, 0, c_maxInteger);
				if (std::ranges::find(componentTypes, componentType) == componentTypes.end())
				{
					Fail(where, std::format("the componentType {} is not one that it can have", componentType));
				}
				const bool normalized = FindBool(accessor, "normalized", where, false);
				if (normalized != (use == AccessorUse::VertexAttribute && componentType != c_float))
				{
					Fail(where, normalized ? "it is normalized, which it cannot be" : "it is not normalized, which it has to be");
				}
				const uint64_t count = GetInteger(accessor, "count", where, 1, maxCount);
				const uint64_t componentSize = ComponentSize(static_cast<uint32_t>(componentType));
				const uint64_t elementSize = componentSize * components;
				const std::optional<uint64_t> byteOffset = FindInteger(accessor, "byteOffset", where, 0, c_maxInteger);
				const std::optional<uint32_t> viewIndex = FindIndex(accessor, "bufferView", where, "bufferViews");
				Accessor result = { where, nullptr, elementSize, static_cast<uint32_t>(count), static_cast<uint32_t>(componentType),
					components, normalized };
				if (!viewIndex)
				{
					if (byteOffset)
					{
						Fail(where, "it has a byteOffset but no bufferView");
					}
					return result;
				}

				const std::string viewWhere = std::format("bufferViews[{}]", *viewIndex);
				const Json::Value& view = GetElement("bufferViews", *viewIndex);
				const uint32_t bufferIndex = GetIndex(view, "buffer", viewWhere, "buffers");
				const uint64_t viewOffset = FindInteger(view, "byteOffset", viewWhere, 0, c_maxInteger).value_or(0);
				const uint64_t viewLength = GetInteger(view, "byteLength", viewWhere, 1, c_maxInteger);
				const std::optional<uint64_t> byteStride = FindInteger(view, "byteStride", viewWhere, c_minByteStride, c_maxByteStride);
				const uint64_t offset = byteOffset.value_or(0);
				if (byteStride && !vertexAttribute)
				{
					Fail(viewWhere, std::format("it has a byteStride, which only buffer views of vertex attributes can have, but {} uses it",
						where));
				}
				if (byteStride && *byteStride % c_vertexAttributeAlignment != 0)
				{
					Fail(viewWhere, std::format("the byteStride {} is not a multiple of {}", *byteStride, c_vertexAttributeAlignment));
				}
				const uint64_t alignment = vertexAttribute ? c_vertexAttributeAlignment : componentSize;
				if (offset % alignment != 0 || (viewOffset + offset) % componentSize != 0)
				{
					Fail(where, std::format("its data does not start at a multiple of {} bytes", alignment));
				}
				result.stride = byteStride.value_or(elementSize);
				if (offset + result.stride * (count - 1) + elementSize > viewLength)
				{
					Fail(where, std::format("its {} elements reach past the end of {}", count, viewWhere));
				}
				const std::vector<char>& buffer = GetBuffer(bufferIndex);
				if (viewOffset + viewLength > buffer.size())
				{
					Fail(viewWhere, std::format("it reaches past the end of buffers[{}], which has {} bytes", bufferIndex, buffer.size()));
				}
				result.data = reinterpret_cast<const std::byte*>(buffer.data()) + viewOffset + offset;
				return result;
			}

			float ReadFloat(const Accessor& accessor, uint32_t element, uint32_t component) const
			{
				if (accessor.data == nullptr)
				{
					return 0.0f;
				}
				const std::byte* const at = accessor.data + accessor.stride * element + ComponentSize(accessor.componentType) * component;
				switch (accessor.componentType)
				{
				case c_unsignedByte:
				{
					uint8_t value;
					std::memcpy(&value, at, sizeof(value));
					return static_cast<float>(value) / std::numeric_limits<uint8_t>::max();
				}
				case c_unsignedShort:
				{
					uint16_t value;
					std::memcpy(&value, at, sizeof(value));
					return static_cast<float>(value) / std::numeric_limits<uint16_t>::max();
				}
				default:
				{
					float value;
					std::memcpy(&value, at, sizeof(value));
					return value;
				}
				}
			}

			// An element of an accessor of unsigned integers and the largest value of its component type.
			std::pair<uint32_t, uint32_t> ReadIndex(const Accessor& accessor, uint32_t element) const
			{
				const std::byte* const at = accessor.data == nullptr ? nullptr : accessor.data + accessor.stride * element;
				const auto read = [&]<typename T>(T value) -> std::pair<uint32_t, uint32_t>
				{
					if (at != nullptr)
					{
						std::memcpy(&value, at, sizeof(value));
					}
					return { value, std::numeric_limits<T>::max() };
				};
				switch (accessor.componentType)
				{
				case c_unsignedByte:	return read(uint8_t{});
				case c_unsignedShort:	return read(uint16_t{});
				default:				return read(uint32_t{});
				}
			}

			// A component of an element of an accessor of unsigned bytes or shorts.
			uint32_t ReadUnsigned(const Accessor& accessor, uint32_t element, uint32_t component) const
			{
				if (accessor.data == nullptr)
				{
					return 0;
				}
				const std::byte* const at = accessor.data + accessor.stride * element + ComponentSize(accessor.componentType) * component;
				if (accessor.componentType == c_unsignedByte)
				{
					uint8_t value;
					std::memcpy(&value, at, sizeof(value));
					return value;
				}
				uint16_t value;
				std::memcpy(&value, at, sizeof(value));
				return value;
			}

			// ------------------------------------------------------------------------------------------------------- Scene

			void CheckAsset() const
			{
				const Json::Value& asset = GetObjectMember(m_root, "asset", "the file");
				const std::string_view version = GetString(asset, "version", "asset");
				if (!version.starts_with("2."))
				{
					Fail("asset.version", std::format("it is \"{}\", but only glTF 2.0 is supported", version));
				}
				if (const std::optional<std::string_view> minVersion = FindString(asset, "minVersion", "asset"); minVersion && *minVersion != "2.0")
				{
					Fail("asset.minVersion", std::format("it is \"{}\", but only glTF 2.0 is supported", *minVersion));
				}
				const Json::Array* const required = FindArray(m_root, "extensionsRequired", "the file");
				if (required != nullptr && !required->empty())
				{
					const std::string* const name = required->front().AsString();
					Fail("extensionsRequired", std::format("the file needs the extension {}, which is not supported", name ? *name : "(not a string)"));
				}
			}

			uint32_t GetSceneIndex() const
			{
				if (m_root.Find("scene") == nullptr)
				{
					Fail("scene", "the file has no default scene, so it is not known which scene to convert");
				}
				return GetIndex(m_root, "scene", "the file", "scenes");
			}

			Math::Matrix4x4 GetLocalMatrix(const Json::Value& node, std::string_view where) const
			{
				const bool hasTrs = node.Find("translation") != nullptr || node.Find("rotation") != nullptr || node.Find("scale") != nullptr;
				if (const std::optional<std::array<float, c_matrixElements>> elements = FindFloats<c_matrixElements>(node, "matrix", where))
				{
					if (hasTrs)
					{
						Fail(where, "it has both a matrix and translation, rotation or scale");
					}
					Math::Matrix4x4 matrix;
					std::memcpy(matrix.m, elements->data(), sizeof(matrix.m));
					if (matrix.m[0][3] != 0.0f || matrix.m[1][3] != 0.0f || matrix.m[2][3] != 0.0f || matrix.m[3][3] != 1.0f)
					{
						Fail(std::format("{}.matrix", where), "it is not made of translation, rotation and scale, as its fourth row is not 0, 0, 0, 1");
					}
					return matrix;
				}
				// T * R * S for column vectors [3.5.3] is S * R * T for row vectors.
				return Meshes::PoseMatrix(GetPose(node, where));
			}

			// The translation, rotation and scale of a node, which has no matrix.
			Meshes::JointPose GetPose(const Json::Value& node, std::string_view where) const
			{
				const std::array<float, 3> translation = FindFloats<3>(node, "translation", where).value_or(std::array{ 0.0f, 0.0f, 0.0f });
				const std::array<float, 4> rotation = FindFloats<4>(node, "rotation", where).value_or(std::array{ 0.0f, 0.0f, 0.0f, 1.0f });
				const std::array<float, 3> scale = FindFloats<3>(node, "scale", where).value_or(std::array{ 1.0f, 1.0f, 1.0f });
				const Math::Quaternion quaternion = { rotation[0], rotation[1], rotation[2], rotation[3] };
				// The specification wants a unit quaternion; exporters write it rounded, so it is normalized, which needs a length that
				// a float squares exactly.
				const float lengthSquared = rotation[0] * rotation[0] + rotation[1] * rotation[1] + rotation[2] * rotation[2] + rotation[3] * rotation[3];
				if (!(lengthSquared >= FLT_MIN && lengthSquared <= FLT_MAX))
				{
					Fail(std::format("{}.rotation", where), "it is not a rotation");
				}
				return { { translation[0], translation[1], translation[2] }, Math::Normalize(quaternion), { scale[0], scale[1], scale[2] } };
			}

			// The children of every node, after checking that each node has at most one parent [3.5.2], which goes into `parents`
			// (c_noNode for none).
			std::vector<std::vector<uint32_t>> GetChildren(std::vector<uint32_t>& parents) const
			{
				const Json::Array& nodes = GetRootArray("nodes");
				std::vector<std::vector<uint32_t>> children(nodes.size());
				parents.assign(nodes.size(), c_noNode);
				for (uint32_t i = 0; i < nodes.size(); i++)
				{
					const std::string where = std::format("nodes[{}]", i);
					CheckObject(nodes[i], where);
					const Json::Array* const array = FindArray(nodes[i], "children", where);
					for (size_t k = 0; array != nullptr && k < array->size(); k++)
					{
						const std::string childWhere = std::format("{}.children[{}]", where, k);
						const uint64_t child = ToInteger((*array)[k], 0, c_maxInteger, childWhere);
						if (child >= nodes.size())
						{
							Fail(childWhere, std::format("it is {}, but there are {} nodes", child, nodes.size()));
						}
						if (child == i || parents[child] != c_noNode)
						{
							Fail(childWhere, std::format("nodes[{}] is its own child or has another parent", child));
						}
						parents[child] = i;
						children[i].push_back(static_cast<uint32_t>(child));
					}
				}
				return children;
			}

			void AddScene(uint32_t sceneIndex)
			{
				const std::string where = std::format("scenes[{}]", sceneIndex);
				const Json::Value& scene = GetElement("scenes", sceneIndex);
				const std::vector<std::vector<uint32_t>> children = GetChildren(m_parents);
				m_globals.assign(children.size(), std::nullopt);

				// Each node at most once, so with at most one parent each the walk is over trees and ends.
				std::vector<std::pair<uint32_t, Math::Matrix4x4>> stack;
				std::vector<bool> visited(children.size(), false);
				const Json::Array* const roots = FindArray(scene, "nodes", where);
				for (size_t i = roots == nullptr ? 0 : roots->size(); i-- > 0;)
				{
					const std::string rootWhere = std::format("{}.nodes[{}]", where, i);
					const uint64_t root = ToInteger((*roots)[i], 0, c_maxInteger, rootWhere);
					if (root >= children.size())
					{
						Fail(rootWhere, std::format("it is {}, but there are {} nodes", root, children.size()));
					}
					if (m_parents[root] != c_noNode || visited[root])
					{
						Fail(rootWhere, std::format("nodes[{}] is not a root node or is in the scene twice", root));
					}
					visited[root] = true;
					stack.push_back({ static_cast<uint32_t>(root), c_identity });
				}
				while (!stack.empty())
				{
					const auto [index, parent] = stack.back();
					stack.pop_back();
					const std::string nodeWhere = std::format("nodes[{}]", index);
					const Json::Value& node = GetElement("nodes", index);
					// The global transform is the local one, then the one of the parent [3.5.3].
					const Math::Matrix4x4 global = GetLocalMatrix(node, nodeWhere) * parent;
					m_globals[index] = global;
					const std::optional<uint32_t> mesh = FindIndex(node, "mesh", nodeWhere, "meshes");
					if (FindIndex(node, "skin", nodeWhere, "skins") && !mesh)
					{
						Fail(nodeWhere, "it has a skin but no mesh");
					}
					if (mesh)
					{
						m_meshNodes.push_back({ index, *mesh, global });
					}
					for (auto child = children[index].rbegin(); child != children[index].rend(); ++child)
					{
						stack.push_back({ *child, global });
					}
				}
			}

			// The skeleton of the skin, whose joint nodes the scene walk reached.
			void AddSkin(uint32_t skinIndex)
			{
				const std::string where = std::format("skins[{}]", skinIndex);
				const Json::Value& skin = GetElement("skins", skinIndex);
				const Json::Array* const jointArray = FindArray(skin, "joints", where);
				if (jointArray == nullptr || jointArray->empty())
				{
					Fail(where, "it has no joints");
				}
				if (jointArray->size() > Meshes::c_maxJoints)
				{
					Fail(where + ".joints", std::format("it has {} joints, more than the limit of {}", jointArray->size(), Meshes::c_maxJoints));
				}

				// The node of each joint in the order of the skin.
				std::vector<uint32_t> nodes;
				std::map<uint32_t, uint32_t> skinJointOfNode;
				for (size_t k = 0; k < jointArray->size(); k++)
				{
					const std::string jointWhere = std::format("{}.joints[{}]", where, k);
					const uint64_t node = ToInteger((*jointArray)[k], 0, c_maxInteger, jointWhere);
					if (node >= m_globals.size())
					{
						Fail(jointWhere, std::format("it is {}, but there are {} nodes", node, m_globals.size()));
					}
					if (!m_globals[node])
					{
						Fail(jointWhere, std::format("nodes[{}] is not in the default scene", node));
					}
					if (!skinJointOfNode.emplace(static_cast<uint32_t>(node), static_cast<uint32_t>(k)).second)
					{
						Fail(jointWhere, std::format("nodes[{}] is a joint already", node));
					}
					nodes.push_back(static_cast<uint32_t>(node));
				}

				// The joints whose parent is not a joint hang from one node, or from none, which makes the skeleton one tree whose
				// joints have no other nodes between them. Each joint is below as many joints as its depth.
				std::optional<uint32_t> rootParent;
				std::vector<uint32_t> depths(nodes.size(), 0);
				for (size_t k = 0; k < nodes.size(); k++)
				{
					const uint32_t parent = m_parents[nodes[k]];
					if (!skinJointOfNode.contains(parent))
					{
						if (rootParent && *rootParent != parent)
						{
							Fail(where + ".joints", std::format("nodes[{}] is a joint whose parent is not a joint, like an earlier one, but they have "
								"different parents, so the joints are not one tree", nodes[k]));
						}
						rootParent = parent;
					}
					for (uint32_t ancestor = parent; skinJointOfNode.contains(ancestor); ancestor = m_parents[ancestor])
					{
						depths[k]++;
					}
				}

				// Parents before their children: a parent is one joint less deep.
				std::vector<uint32_t> order(nodes.size());
				std::iota(order.begin(), order.end(), 0u);
				std::ranges::stable_sort(order, {}, [&](uint32_t k) { return depths[k]; });
				m_jointOfSkinJoint.assign(nodes.size(), 0);
				for (uint32_t i = 0; i < order.size(); i++)
				{
					m_jointOfSkinJoint[order[i]] = i;
				}

				std::optional<Accessor> inverseBinds;
				if (const std::optional<uint32_t> accessor = FindIndex(skin, "inverseBindMatrices", where, "accessors"))
				{
					inverseBinds = GetAccessor(*accessor, where + ".inverseBindMatrices", "MAT4", static_cast<uint32_t>(c_matrixElements),
						{ c_float }, AccessorUse::Data, std::numeric_limits<uint32_t>::max());
					if (inverseBinds->count < nodes.size())
					{
						Fail(inverseBinds->where, std::format("it has {} matrices for {} joints", inverseBinds->count, nodes.size()));
					}
				}

				Meshes::Skeleton& skeleton = m_result.mesh.skeleton;
				skeleton.rootParent = *rootParent == c_noNode ? c_identity : *m_globals[*rootParent];
				for (const uint32_t k : order)
				{
					const std::string nodeWhere = std::format("nodes[{}]", nodes[k]);
					const Json::Value& node = GetElement("nodes", nodes[k]);
					const std::optional<std::string_view> name = FindString(node, "name", nodeWhere);
					if (!name || name->empty() || name->size() > Meshes::c_maxJointNameBytes)
					{
						Fail(nodeWhere, std::format("it is a joint, which needs a name of 1 to {} bytes, as clips find joints by their names",
							Meshes::c_maxJointNameBytes));
					}
					if (Meshes::FindJoint(skeleton, *name))
					{
						Fail(nodeWhere, std::format("it is a joint, whose name \"{}\" another joint has", *name));
					}
					if (node.Find("matrix") != nullptr)
					{
						Fail(nodeWhere, "it is a joint with a matrix, but joints keep their translation, rotation and scale, which animations change");
					}
					const uint32_t parent = m_parents[nodes[k]];
					Meshes::Joint joint = { std::string(*name), skinJointOfNode.contains(parent) ? m_jointOfSkinJoint[skinJointOfNode[parent]] :
						Meshes::c_noParent, GetPose(node, nodeWhere), c_identity };
					if (inverseBinds)
					{
						float* const elements = &joint.inverseBind.m[0][0];
						for (uint32_t e = 0; e < c_matrixElements; e++)
						{
							elements[e] = ReadFloat(*inverseBinds, k, e);
							if (!std::isfinite(elements[e]))
							{
								Fail(inverseBinds->where, std::format("element {} is not finite", k));
							}
						}
						const Math::Matrix4x4& m = joint.inverseBind;
						if (m.m[0][3] != 0.0f || m.m[1][3] != 0.0f || m.m[2][3] != 0.0f || m.m[3][3] != 1.0f)
						{
							Fail(inverseBinds->where, std::format("element {} has a fourth row that is not 0, 0, 0, 1", k));
						}
					}
					m_jointOfNode.emplace(nodes[k], static_cast<uint32_t>(skeleton.joints.size()));
					skeleton.joints.push_back(std::move(joint));
				}
			}

			void AddMesh(uint32_t meshIndex, uint32_t nodeIndex, const Math::Matrix4x4& global, bool skinned)
			{
				const std::string where = std::format("meshes[{}]", meshIndex);
				const Json::Value& mesh = GetElement("meshes", meshIndex);
				const Json::Array* const primitives = FindArray(mesh, "primitives", where);
				if (primitives == nullptr || primitives->empty())
				{
					Fail(where, "it has no primitives");
				}
				for (size_t i = 0; i < primitives->size(); i++)
				{
					const std::string primitiveWhere = std::format("{}.primitives[{}] of nodes[{}]", where, i, nodeIndex);
					CheckObject((*primitives)[i], primitiveWhere);
					AddPrimitive((*primitives)[i], primitiveWhere, global, skinned);
				}
			}

			// A number of the object, or `initial` without one; `unit` also rejects one outside 0 to 1.
			float FindFactor(const Json::Value& object, std::string_view name, std::string_view where, float initial, bool unit) const
			{
				const Json::Value* const member = object.Find(name);
				if (member == nullptr)
				{
					return initial;
				}
				// Nothing for a number outside the range of a float, so the value is finite.
				const std::optional<float> value = member->AsNumber<float>();
				if (!value || (unit && !IsUnit(*value)))
				{
					Fail(std::format("{}.{}", where, name), unit ? "it is not a number from 0 to 1" : "it is not a number that a float holds");
				}
				return *value;
			}

			// The texture info `name` of the object [3.9.2], or nullptr without one, and in `path` and `wraps` the asset path of its
			// texture file for the use and its wraps.
			const Json::Value* FindTexture(const Json::Value& object, std::string_view name, std::string_view where, Textures::TextureUse use,
				std::string& path, Meshes::TextureWraps& wraps)
			{
				const Json::Value* const info = object.Find(name);
				if (info == nullptr)
				{
					return nullptr;
				}
				const std::string infoWhere = std::format("{}.{}", where, name);
				CheckObject(*info, infoWhere);
				const uint32_t texture = GetIndex(*info, "index", infoWhere, "textures");
				if (FindInteger(*info, "texCoord", infoWhere, 0, c_maxInteger).value_or(0) != 0)
				{
					Fail(infoWhere + ".texCoord", "only TEXCOORD_0 is supported");
				}
				path = GetTextureFile(texture, use);
				wraps = GetWraps(texture);
				return info;
			}

			// The material at the index, or the default material without one [3.9.6], whose properties take their defaults.
			Meshes::Submesh GetMaterial(std::optional<uint32_t> index)
			{
				Meshes::Submesh material = {};
				material.baseColor = c_white;
				material.metallic = 1.0f;
				material.roughness = 1.0f;
				material.normalScale = 1.0f;
				material.occlusionStrength = 1.0f;
				material.emissive = { 0.0f, 0.0f, 0.0f };
				if (!index)
				{
					return material;
				}
				const std::string materialWhere = std::format("materials[{}]", *index);
				const Json::Value& object = GetElement("materials", *index);
				if (const Json::Value* const pbr = object.Find("pbrMetallicRoughness"))
				{
					const std::string where = materialWhere + ".pbrMetallicRoughness";
					CheckObject(*pbr, where);
					if (const std::optional<std::array<float, 4>> factor = FindFloats<4>(*pbr, "baseColorFactor", where))
					{
						material.baseColor = { (*factor)[0], (*factor)[1], (*factor)[2], (*factor)[3] };
						if (!std::ranges::all_of(*factor, IsUnit))
						{
							Fail(where + ".baseColorFactor", "it is not four numbers from 0 to 1");
						}
					}
					FindTexture(*pbr, "baseColorTexture", where, Textures::TextureUse::Color, material.texture, material.textureWraps);
					material.metallic = FindFactor(*pbr, "metallicFactor", where, material.metallic, true);
					material.roughness = FindFactor(*pbr, "roughnessFactor", where, material.roughness, true);
					FindTexture(*pbr, "metallicRoughnessTexture", where, Textures::TextureUse::Data, material.metallicRoughnessTexture,
						material.metallicRoughnessWraps);
				}
				if (const Json::Value* const info = FindTexture(object, "normalTexture", materialWhere, Textures::TextureUse::Normal,
					material.normalTexture, material.normalWraps))
				{
					material.normalScale = FindFactor(*info, "scale", materialWhere + ".normalTexture", material.normalScale, false);
				}
				if (const Json::Value* const info = FindTexture(object, "occlusionTexture", materialWhere, Textures::TextureUse::Data,
					material.occlusionTexture, material.occlusionWraps))
				{
					material.occlusionStrength = FindFactor(*info, "strength", materialWhere + ".occlusionTexture", material.occlusionStrength, true);
				}
				if (const std::optional<std::array<float, 3>> factor = FindFloats<3>(object, "emissiveFactor", materialWhere))
				{
					material.emissive = { (*factor)[0], (*factor)[1], (*factor)[2] };
					if (!std::ranges::all_of(*factor, IsUnit))
					{
						Fail(materialWhere + ".emissiveFactor", "it is not three numbers from 0 to 1");
					}
				}
				FindTexture(object, "emissiveTexture", materialWhere, Textures::TextureUse::Color, material.emissiveTexture, material.emissiveWraps);
				return material;
			}

			Group& GetGroup(std::optional<uint32_t> materialIndex, std::string_view where)
			{
				const int64_t key = materialIndex ? int64_t{ *materialIndex } : c_defaultMaterial;
				if (const auto found = m_groupOfMaterial.find(key); found != m_groupOfMaterial.end())
				{
					return m_groups[found->second];
				}
				if (m_groups.size() == Meshes::c_maxSubmeshes)
				{
					Fail(where, std::format("the mesh would have more than the limit of {} materials", Meshes::c_maxSubmeshes));
				}
				m_groupOfMaterial.emplace(key, m_groups.size());
				return m_groups.emplace_back(Group{ GetMaterial(materialIndex), {} });
			}

			void AddPrimitive(const Json::Value& primitive, const std::string& where, const Math::Matrix4x4& global, bool skinned)
			{
				const uint64_t mode = FindInteger(primitive, "mode", where, 0, c_maxInteger).value_or(c_trianglesMode);
				if (mode != c_trianglesMode)
				{
					Fail(where, std::format("the mode is {}, but only triangles ({}) are supported", mode, c_trianglesMode));
				}
				const std::string attributesWhere = where + ".attributes";
				const Json::Value& attributes = GetObjectMember(primitive, "attributes", where);
				const std::optional<uint32_t> positionIndex = FindIndex(attributes, "POSITION", attributesWhere, "accessors");
				if (!positionIndex)
				{
					return;	// Not drawn [3.7.2.1].
				}
				const std::optional<uint32_t> materialIndex = FindIndex(primitive, "material", where, "materials");
				Group& group = GetGroup(materialIndex, where);

				const Accessor positions = GetAccessor(*positionIndex, attributesWhere + ".POSITION", "VEC3", 3, { c_float },
					AccessorUse::VertexAttribute, Meshes::c_maxVertices);
				if (positions.count > Meshes::c_maxVertices - m_result.mesh.vertices.size())
				{
					Fail(positions.where, std::format("the mesh would have more than the limit of {} vertices", Meshes::c_maxVertices));
				}
				const std::optional<uint32_t> uvIndex = FindIndex(attributes, "TEXCOORD_0", attributesWhere, "accessors");
				const Meshes::Submesh& material = group.material;
				for (const auto& [path, name] : { std::pair{ &material.texture, "base color" }, { &material.metallicRoughnessTexture, "metallic-roughness" },
					{ &material.normalTexture, "normal" }, { &material.occlusionTexture, "occlusion" }, { &material.emissiveTexture, "emissive" } })
				{
					if (!path->empty() && !uvIndex)
					{
						Fail(where, std::format("its material has a {} texture, but it has no TEXCOORD_0", name));
					}
				}
				const std::optional<Accessor> uvs = FindAttribute(attributes, "TEXCOORD_0", attributesWhere, "VEC2", 2,
					{ c_float, c_unsignedByte, c_unsignedShort }, positions.count);
				const std::optional<Accessor> normals = FindAttribute(attributes, "NORMAL", attributesWhere, "VEC3", 3, { c_float }, positions.count);
				// Tangents without normals are ignored [3.7.2.1].
				const std::optional<Accessor> tangents = normals ? FindAttribute(attributes, "TANGENT", attributesWhere, "VEC4", 4, { c_float },
					positions.count) : std::nullopt;
				const bool mirrors = Determinant(global) < 0.0f;

				std::vector<Meshes::MeshVertex> vertices(positions.count);
				for (uint32_t i = 0; i < positions.count; i++)
				{
					const Math::Vector3 local = { ReadFloat(positions, i, 0), ReadFloat(positions, i, 1), ReadFloat(positions, i, 2) };
					if (!IsFinite(local))
					{
						Fail(positions.where, std::format("element {} is not finite", i));
					}
					vertices[i].position = Math::TransformPoint(local, global);
					if (!IsFinite(vertices[i].position))
					{
						Fail(positions.where, std::format("element {} is not finite in the space of the scene", i));
					}
					if (uvs)
					{
						vertices[i].uv = { ReadFloat(*uvs, i, 0), ReadFloat(*uvs, i, 1) };
						if (!std::isfinite(vertices[i].uv.x) || !std::isfinite(vertices[i].uv.y))
						{
							Fail(uvs->where, std::format("element {} is not finite", i));
						}
					}
					else
					{
						vertices[i].uv = { 0.0f, 0.0f };
					}
					if (normals)
					{
						const Math::Vector3 normal = { ReadFloat(*normals, i, 0), ReadFloat(*normals, i, 1), ReadFloat(*normals, i, 2) };
						if (!HasUnitLength(normal))
						{
							Fail(normals->where, std::format("element {} does not have the length 1", i));
						}
						const std::optional<Math::Vector3> transformed = Normalized(TransformNormal(normal, global));
						if (!transformed)
						{
							Fail(normals->where, std::format("element {} has no direction in the space of the scene", i));
						}
						vertices[i].normal = *transformed;
					}
					if (tangents)
					{
						const Math::Vector3 tangent = { ReadFloat(*tangents, i, 0), ReadFloat(*tangents, i, 1), ReadFloat(*tangents, i, 2) };
						const float sign = ReadFloat(*tangents, i, 3);
						if (!HasUnitLength(tangent) || (sign != 1.0f && sign != -1.0f))
						{
							Fail(tangents->where, std::format("element {} does not have x, y, z of the length 1 and w 1 or -1", i));
						}
						const std::optional<Math::Vector3> transformed = Normalized(Math::TransformDirection(tangent, global));
						if (!transformed)
						{
							Fail(tangents->where, std::format("element {} has no direction in the space of the scene", i));
						}
						vertices[i].tangent = { transformed->x, transformed->y, transformed->z, mirrors ? -sign : sign };
					}
					else if (normals && material.normalTexture.empty())
					{
						vertices[i].tangent = c_unusedTangent;
					}
				}

				std::vector<Meshes::SkinVertex> skin;
				if (skinned)
				{
					skin = ReadSkin(attributes, attributesWhere, positions.count);
				}

				std::vector<uint32_t> indices = ReadIndices(primitive, where, vertices, skin);
				if (indices.size() / Meshes::c_cornersPerTriangle > Meshes::c_maxTriangles - m_triangleCount)
				{
					Fail(where, std::format("the mesh would have more than the limit of {} triangles", Meshes::c_maxTriangles));
				}
				m_triangleCount += static_cast<uint32_t>(indices.size() / Meshes::c_cornersPerTriangle);
				if (Determinant(global) > 0.0f)
				{
					for (size_t i = 0; i < indices.size(); i += Meshes::c_cornersPerTriangle)
					{
						std::swap(indices[i + 1], indices[i + 2]);
					}
				}
				const bool mikkTSpace = !material.normalTexture.empty() && !tangents;
				if (!normals || mikkTSpace)
				{
					std::vector<Math::Vector3> cornerNormals = normals ? CornerNormals(vertices, indices) : FlatNormals(vertices, indices);
					std::vector<Math::Vector4> cornerTangents = mikkTSpace ? MikkTSpaceTangents(vertices, indices, cornerNormals, where) :
						std::vector<Math::Vector4>(indices.size(), c_unusedTangent);
					SplitVertices(cornerNormals, cornerTangents, vertices, skin, indices);
					if (vertices.size() > Meshes::c_maxVertices - m_result.mesh.vertices.size())
					{
						Fail(where, std::format("the mesh would have more than the limit of {} vertices with the vertices split for their normals "
							"and tangents", Meshes::c_maxVertices));
					}
				}
				const uint32_t firstVertex = static_cast<uint32_t>(m_result.mesh.vertices.size());
				m_result.mesh.vertices.insert(m_result.mesh.vertices.end(), vertices.begin(), vertices.end());
				m_result.mesh.skin.insert(m_result.mesh.skin.end(), skin.begin(), skin.end());
				for (const uint32_t index : indices)
				{
					group.indices.push_back(firstVertex + index);
				}
			}

			// The vertex attribute `name` of a primitive, with as many elements as it has positions, or nothing without one.
			std::optional<Accessor> FindAttribute(const Json::Value& attributes, std::string_view name, const std::string& where,
				std::string_view type, uint32_t components, std::initializer_list<uint32_t> componentTypes, uint32_t positionCount)
			{
				const std::optional<uint32_t> index = FindIndex(attributes, name, where, "accessors");
				if (!index)
				{
					return std::nullopt;
				}
				const Accessor accessor = GetAccessor(*index, std::format("{}.{}", where, name), type, components, componentTypes,
					AccessorUse::VertexAttribute, Meshes::c_maxVertices);
				if (accessor.count != positionCount)
				{
					Fail(where, std::format("{} has {} elements and POSITION {}, which have to be as many", name, accessor.count, positionCount));
				}
				return accessor;
			}

			// The normal of the vertex at each corner of the triangles.
			static std::vector<Math::Vector3> CornerNormals(const std::vector<Meshes::MeshVertex>& vertices, const std::vector<uint32_t>& indices)
			{
				std::vector<Math::Vector3> normals(indices.size());
				for (size_t i = 0; i < indices.size(); i++)
				{
					normals[i] = vertices[indices[i]].normal;
				}
				return normals;
			}

			// The normal of each triangle at each of its corners [3.7.2.1], toward the side from which its corners turn clockwise.
			static std::vector<Math::Vector3> FlatNormals(const std::vector<Meshes::MeshVertex>& vertices, const std::vector<uint32_t>& indices)
			{
				std::vector<Math::Vector3> normals(indices.size());
				for (size_t i = 0; i < indices.size(); i += Meshes::c_cornersPerTriangle)
				{
					const Math::Vector3& a = vertices[indices[i]].position;
					const Math::Vector3 ab = vertices[indices[i + 1]].position - a;
					const Math::Vector3 ac = vertices[indices[i + 2]].position - a;
					// In double, so that the cross product of the edges of a large triangle does not overflow.
					const double x = double{ ac.y } * ab.z - double{ ac.z } * ab.y;
					const double y = double{ ac.z } * ab.x - double{ ac.x } * ab.z;
					const double z = double{ ac.x } * ab.y - double{ ac.y } * ab.x;
					const double length = std::sqrt(x * x + y * y + z * z);
					const Math::Vector3 normal = length > 0.0 && std::isfinite(length) ? Math::Vector3{ static_cast<float>(x / length),
						static_cast<float>(y / length), static_cast<float>(z / length) } : c_undrawnNormal;
					std::fill_n(normals.begin() + static_cast<ptrdiff_t>(i), Meshes::c_cornersPerTriangle, normal);
				}
				return normals;
			}

			// What MikkTSpace reads and writes through its callbacks.
			struct MikkTSpaceData
			{
				const std::vector<Meshes::MeshVertex>& vertices;
				const std::vector<uint32_t>& indices;
				const std::vector<Math::Vector3>& normals;	// Of each corner.
				std::vector<Math::Vector4>& tangents;		// Of each corner.

				static MikkTSpaceData& Of(const SMikkTSpaceContext* context) { return *static_cast<MikkTSpaceData*>(context->m_pUserData); }

				static size_t Corner(int face, int vertex)
				{
					return size_t{ Meshes::c_cornersPerTriangle } * static_cast<size_t>(face) + c_counterclockwiseCorners[static_cast<size_t>(vertex)];
				}
			};

			// The tangent at each corner of the triangles from MikkTSpace, which glTF asks for [3.7.2.1].
			static std::vector<Math::Vector4> MikkTSpaceTangents(const std::vector<Meshes::MeshVertex>& vertices, const std::vector<uint32_t>& indices,
				const std::vector<Math::Vector3>& normals, const std::string& where)
			{
				std::vector<Math::Vector4> tangents(indices.size());
				MikkTSpaceData data = { vertices, indices, normals, tangents };
				SMikkTSpaceInterface callbacks = {};
				callbacks.m_getNumFaces = [](const SMikkTSpaceContext* context)
				{
					return static_cast<int>(MikkTSpaceData::Of(context).indices.size() / Meshes::c_cornersPerTriangle);
				};
				callbacks.m_getNumVerticesOfFace = [](const SMikkTSpaceContext*, int) { return static_cast<int>(Meshes::c_cornersPerTriangle); };
				callbacks.m_getPosition = [](const SMikkTSpaceContext* context, float position[], int face, int vertex)
				{
					const MikkTSpaceData& data = MikkTSpaceData::Of(context);
					const Math::Vector3& p = data.vertices[data.indices[MikkTSpaceData::Corner(face, vertex)]].position;
					position[0] = p.x;
					position[1] = p.y;
					position[2] = p.z;
				};
				callbacks.m_getNormal = [](const SMikkTSpaceContext* context, float normal[], int face, int vertex)
				{
					const Math::Vector3& n = MikkTSpaceData::Of(context).normals[MikkTSpaceData::Corner(face, vertex)];
					normal[0] = n.x;
					normal[1] = n.y;
					normal[2] = n.z;
				};
				// MikkTSpace takes t up the image, where glTF has v down it, so the bitangent comes out along -v [3.7.2.1].
				callbacks.m_getTexCoord = [](const SMikkTSpaceContext* context, float uv[], int face, int vertex)
				{
					const MikkTSpaceData& data = MikkTSpaceData::Of(context);
					const Math::Vector2& texture = data.vertices[data.indices[MikkTSpaceData::Corner(face, vertex)]].uv;
					uv[0] = texture.x;
					uv[1] = 1.0f - texture.y;
				};
				callbacks.m_setTSpaceBasic = [](const SMikkTSpaceContext* context, const float tangent[], float sign, int face, int vertex)
				{
					MikkTSpaceData::Of(context).tangents[MikkTSpaceData::Corner(face, vertex)] = { tangent[0], tangent[1], tangent[2], sign };
				};
				SMikkTSpaceContext context = { &callbacks, &data };
				if (!genTangSpaceDefault(&context))
				{
					throw std::runtime_error(std::format("{}: MikkTSpace cannot compute the tangents.", where));
				}
				for (Math::Vector4& tangent : tangents)
				{
					// MikkTSpace gives a tangent without length where the texture coordinates have no direction.
					const std::optional<Math::Vector3> direction = Normalized({ tangent.x, tangent.y, tangent.z });
					tangent = direction ? Math::Vector4{ direction->x, direction->y, direction->z, tangent.w < 0.0f ? -1.0f : 1.0f } : c_unusedTangent;
				}
				return tangents;
			}

			// Gives each corner of the triangles its normal and tangent: the corners of a vertex that agree share one copy of it, and
			// each other normal and tangent gets another copy, also of its skin vertex. The copies keep the order of the vertices; a
			// vertex that no triangle uses stays, with c_undrawnNormal and c_unusedTangent.
			static void SplitVertices(const std::vector<Math::Vector3>& normals, const std::vector<Math::Vector4>& tangents,
				std::vector<Meshes::MeshVertex>& vertices, std::vector<Meshes::SkinVertex>& skin, std::vector<uint32_t>& indices)
			{
				std::vector<size_t> corners(indices.size());
				std::iota(corners.begin(), corners.end(), size_t{ 0 });
				std::ranges::stable_sort(corners, {}, [&](size_t corner) { return indices[corner]; });
				std::vector<Meshes::MeshVertex> split;
				std::vector<Meshes::SkinVertex> splitSkin;
				std::vector<uint32_t> splitIndices(indices.size());
				const auto addCopy = [&](uint32_t vertex, const Math::Vector3& normal, const Math::Vector4& tangent)
				{
					split.push_back(vertices[vertex]);
					split.back().normal = normal;
					split.back().tangent = tangent;
					if (!skin.empty())
					{
						splitSkin.push_back(skin[vertex]);
					}
				};
				size_t k = 0;
				for (uint32_t vertex = 0; vertex < vertices.size(); vertex++)
				{
					const size_t firstCopy = split.size();
					if (k == corners.size() || indices[corners[k]] != vertex)
					{
						addCopy(vertex, c_undrawnNormal, c_unusedTangent);
					}
					for (; k < corners.size() && indices[corners[k]] == vertex; k++)
					{
						const size_t corner = corners[k];
						const Math::Vector3& n = normals[corner];
						const Math::Vector4& t = tangents[corner];
						size_t copy = firstCopy;
						while (copy < split.size() && !(split[copy].normal.x == n.x && split[copy].normal.y == n.y && split[copy].normal.z == n.z &&
							split[copy].tangent.x == t.x && split[copy].tangent.y == t.y && split[copy].tangent.z == t.z && split[copy].tangent.w == t.w))
						{
							copy++;
						}
						if (copy == split.size())
						{
							addCopy(vertex, n, t);
						}
						splitIndices[corner] = static_cast<uint32_t>(copy);
					}
				}
				vertices = std::move(split);
				skin = std::move(splitSkin);
				indices = std::move(splitIndices);
			}

			// The joints and weights of each vertex of a primitive of a skinned mesh, with the joints in the order of the skeleton and
			// the weights scaled to add up to 1.
			std::vector<Meshes::SkinVertex> ReadSkin(const Json::Value& attributes, const std::string& where, uint32_t vertexCount)
			{
				const std::optional<uint32_t> jointsIndex = FindIndex(attributes, "JOINTS_0", where, "accessors");
				const std::optional<uint32_t> weightsIndex = FindIndex(attributes, "WEIGHTS_0", where, "accessors");
				if (!jointsIndex || !weightsIndex)
				{
					Fail(where, "the mesh has a skin, but it does not have both JOINTS_0 and WEIGHTS_0");
				}
				if (attributes.Find("JOINTS_1") != nullptr || attributes.Find("WEIGHTS_1") != nullptr)
				{
					Fail(where, std::format("it has JOINTS_1 or WEIGHTS_1, but only {} joints per vertex are supported", Meshes::c_jointsPerVertex));
				}
				const Accessor joints = GetAccessor(*jointsIndex, where + ".JOINTS_0", "VEC4", Meshes::c_jointsPerVertex,
					{ c_unsignedByte, c_unsignedShort }, AccessorUse::JointIndices, Meshes::c_maxVertices);
				const Accessor weights = GetAccessor(*weightsIndex, where + ".WEIGHTS_0", "VEC4", Meshes::c_jointsPerVertex,
					{ c_float, c_unsignedByte, c_unsignedShort }, AccessorUse::VertexAttribute, Meshes::c_maxVertices);
				if (joints.count != vertexCount || weights.count != vertexCount)
				{
					Fail(where, std::format("JOINTS_0 has {} elements and WEIGHTS_0 {} for {} positions, which have to be as many", joints.count,
						weights.count, vertexCount));
				}

				std::vector<Meshes::SkinVertex> skin(vertexCount);
				for (uint32_t i = 0; i < vertexCount; i++)
				{
					std::array<uint32_t, Meshes::c_jointsPerVertex> indices;
					std::array<double, Meshes::c_jointsPerVertex> values;
					double sum = 0.0;
					for (uint32_t k = 0; k < Meshes::c_jointsPerVertex; k++)
					{
						const uint32_t joint = ReadUnsigned(joints, i, k);
						if (joint >= m_jointOfSkinJoint.size())
						{
							Fail(joints.where, std::format("element {} has the joint {}, which is not below the {} joints of the skin", i, joint,
								m_jointOfSkinJoint.size()));
						}
						indices[k] = m_jointOfSkinJoint[joint];
						values[k] = ReadFloat(weights, i, k);
						if (!(values[k] >= 0.0 && values[k] <= FLT_MAX))
						{
							Fail(weights.where, std::format("element {} has the weight {}, which is not a finite number from 0", i, values[k]));
						}
						sum += values[k];
					}
					if (sum == 0.0)
					{
						Fail(weights.where, std::format("the weights of element {} are all 0", i));
					}
					skin[i].joints = Meshes::PackJoints(indices[0], indices[1], indices[2], indices[3]);
					for (uint32_t k = 0; k < Meshes::c_jointsPerVertex; k++)
					{
						skin[i].weights[k] = static_cast<float>(values[k] / sum);
					}
				}
				return skin;
			}

			// The indices of a primitive into its vertices. Without indices the vertices, three for each triangle, repeat the ones that
			// triangles share, and the copies go, also from the skin vertices of a skinned mesh, which are as many.
			std::vector<uint32_t> ReadIndices(const Json::Value& primitive, const std::string& where, std::vector<Meshes::MeshVertex>& vertices,
				std::vector<Meshes::SkinVertex>& skin)
			{
				const std::optional<uint32_t> accessorIndex = FindIndex(primitive, "indices", where, "accessors");
				if (!accessorIndex)
				{
					if (vertices.size() % Meshes::c_cornersPerTriangle != 0)
					{
						Fail(where, std::format("without indices it has {} vertices, which is not a multiple of 3", vertices.size()));
					}
					std::vector<meshopt_Stream> streams = { { vertices.data(), sizeof(Meshes::MeshVertex), sizeof(Meshes::MeshVertex) } };
					if (!skin.empty())
					{
						streams.push_back({ skin.data(), sizeof(Meshes::SkinVertex), sizeof(Meshes::SkinVertex) });
					}
					std::vector<unsigned int> remap(vertices.size());
					const size_t uniqueCount = meshopt_generateVertexRemapMulti(remap.data(), static_cast<const unsigned int*>(nullptr),
						vertices.size(), vertices.size(), streams.data(), streams.size());
					std::vector<Meshes::MeshVertex> unique(uniqueCount);
					meshopt_remapVertexBuffer(unique.data(), vertices.data(), vertices.size(), sizeof(Meshes::MeshVertex), remap.data());
					vertices = std::move(unique);
					if (!skin.empty())
					{
						std::vector<Meshes::SkinVertex> uniqueSkin(uniqueCount);
						meshopt_remapVertexBuffer(uniqueSkin.data(), skin.data(), skin.size(), sizeof(Meshes::SkinVertex), remap.data());
						skin = std::move(uniqueSkin);
					}
					std::vector<uint32_t> indices(remap.size());
					meshopt_remapIndexBuffer(indices.data(), static_cast<const unsigned int*>(nullptr), remap.size(), remap.data());
					return indices;
				}
				const Accessor accessor = GetAccessor(*accessorIndex, where + ".indices", "SCALAR", 1,
					{ c_unsignedByte, c_unsignedShort, c_unsignedInt }, AccessorUse::Data, uint64_t{ Meshes::c_cornersPerTriangle } * Meshes::c_maxTriangles);
				if (accessor.count % Meshes::c_cornersPerTriangle != 0)
				{
					Fail(accessor.where, std::format("it has {} indices, which is not a multiple of 3", accessor.count));
				}
				std::vector<uint32_t> indices(accessor.count);
				for (uint32_t i = 0; i < accessor.count; i++)
				{
					const auto [index, maxValue] = ReadIndex(accessor, i);
					if (index >= vertices.size() || index == maxValue)
					{
						Fail(accessor.where, std::format("element {} is {}, which is not below the {} vertices or is the largest value of its "
							"type", i, index, vertices.size()));
					}
					indices[i] = index;
				}
				return indices;
			}

			// ------------------------------------------------------------------------------------------------------- Animations

			// A clip for each animation, whose channels target joints of the skeleton.
			void AddAnimations()
			{
				const Json::Array* const animations = FindArray(m_root, "animations", "the file");
				if (animations == nullptr)
				{
					return;
				}
				for (uint32_t i = 0; i < animations->size(); i++)
				{
					const std::string where = std::format("animations[{}]", i);
					const Json::Value& animation = GetElement("animations", i);
					const std::optional<std::string_view> name = FindString(animation, "name", where);
					// With '.', "A.gltf" and "A.B.gltf" in one folder could both write "A.B.C.clip".
					if (!name || name->empty() || name->find_first_of("/.") != std::string_view::npos)
					{
						Fail(where, "it needs a name without '/' or '.', which names its clip file");
					}
					ConvertedMesh::Clip clip = { std::format("{}.{}{}", m_stem, *name, c_clipExtension), { 0.0f, false, {} } };
					if (const std::optional<std::string> error = Scene::FindAssetPathError(clip.assetPath))
					{
						Fail(where, std::format("the path of its clip file {} {}", clip.assetPath, *error));
					}
					for (const ConvertedMesh::Clip& other : m_result.clips)
					{
						if (std::ranges::equal(other.assetPath, clip.assetPath, EqualIgnoringCase))
						{
							Fail(where, std::format("its clip file {} is the one of an earlier animation, apart from letter case", clip.assetPath));
						}
					}

					m_keyCount = 0;
					const Json::Array* const channels = FindArray(animation, "channels", where);
					if (channels == nullptr || channels->empty())
					{
						Fail(where, "it has no channels");
					}
					for (uint32_t k = 0; k < channels->size(); k++)
					{
						const std::string channelWhere = std::format("{}.channels[{}]", where, k);
						const Json::Value& channel = (*channels)[k];
						CheckObject(channel, channelWhere);
						const uint64_t sampler = GetInteger(channel, "sampler", channelWhere, 0, c_maxInteger);
						const std::string targetWhere = channelWhere + ".target";
						const Json::Value& target = GetObjectMember(channel, "target", channelWhere);
						const std::string_view path = GetString(target, "path", targetWhere);
						const std::optional<uint32_t> node = FindIndex(target, "node", targetWhere, "nodes");
						if (!node)
						{
							continue;	// An extension would name what it animates [3.11].
						}
						if (path == "weights")
						{
							Fail(targetWhere, "it animates the weights of morph targets, which are not supported");
						}
						const auto jointChannel = std::ranges::find(c_channelPaths, path);
						if (jointChannel == c_channelPaths.end())
						{
							Fail(targetWhere, std::format("the path \"{}\" is not translation, rotation, scale or weights", path));
						}
						const auto joint = m_jointOfNode.find(*node);
						if (joint == m_jointOfNode.end())
						{
							Fail(targetWhere, std::format("nodes[{}] is not a joint of the skin, but clips animate only joints", *node));
						}
						Animation::SkeletonCurve curve = { m_result.mesh.skeleton.joints[joint->second].name,
							static_cast<Animation::TransformChannel>(jointChannel - c_channelPaths.begin()), Animation::Interpolation::Linear, {}, {} };
						if (std::ranges::any_of(clip.data.curves, [&](const Animation::SkeletonCurve& other) { return other.joint == curve.joint && other.channel == curve.channel; }))
						{
							Fail(targetWhere, std::format("nodes[{}] has another channel of {} in this animation", *node, path));
						}
						ReadSampler(animation, std::format("{}.samplers[{}]", where, sampler), sampler, curve);
						clip.data.length = std::max(clip.data.length, curve.times.back());
						clip.data.curves.push_back(std::move(curve));
					}
					// glTF does not say how long an animation plays or whether it loops [3.11].
					clip.data.looping = clip.data.length > 0.0f;
					m_result.clips.push_back(std::move(clip));
				}
			}

			// The keys of the sampler of an animation for the channel of the curve.
			void ReadSampler(const Json::Value& animation, const std::string& where, uint64_t index, Animation::SkeletonCurve& curve)
			{
				const Json::Array* const samplers = FindArray(animation, "samplers", where);
				if (samplers == nullptr || index >= samplers->size())
				{
					Fail(where, "the animation does not have this sampler");
				}
				const Json::Value& sampler = (*samplers)[static_cast<size_t>(index)];
				CheckObject(sampler, where);
				const std::string_view interpolation = FindString(sampler, "interpolation", where).value_or(c_interpolationNames[1]);
				const auto found = std::ranges::find(c_interpolationNames, interpolation);
				if (found == c_interpolationNames.end())
				{
					Fail(where, std::format("the interpolation \"{}\" is not STEP, LINEAR or CUBICSPLINE", interpolation));
				}
				curve.interpolation = static_cast<Animation::Interpolation>(found - c_interpolationNames.begin());
				const bool cubic = curve.interpolation == Animation::Interpolation::CubicSpline;
				const uint32_t valuesPerKey = cubic ? c_cubicValuesPerKey : 1;
				const bool rotation = curve.channel == Animation::TransformChannel::Rotation;
				const uint32_t floats = rotation ? 4 : 3;

				const Accessor input = GetAccessor(GetIndex(sampler, "input", where, "accessors"), where + ".input", "SCALAR", 1, { c_float },
					AccessorUse::Data, Animation::c_maxSkeletonKeys);
				const Accessor output = GetAccessor(GetIndex(sampler, "output", where, "accessors"), where + ".output", rotation ? "VEC4" : "VEC3",
					floats, { c_float }, AccessorUse::Data, uint64_t{ Animation::c_maxSkeletonKeys } * c_cubicValuesPerKey);
				if (cubic && input.count < 2)
				{
					Fail(input.where, "a cubic spline needs at least 2 keys");
				}
				if (output.count != uint64_t{ input.count } * valuesPerKey)
				{
					Fail(output.where, std::format("it has {} elements for {} keys instead of {}", output.count, input.count, uint64_t{ input.count } * valuesPerKey));
				}
				m_keyCount += input.count;
				if (m_keyCount > Animation::c_maxSkeletonKeys)
				{
					Fail(input.where, std::format("the animation has more keys than the limit of {}", Animation::c_maxSkeletonKeys));
				}

				curve.times.resize(input.count);
				for (uint32_t i = 0; i < input.count; i++)
				{
					curve.times[i] = ReadFloat(input, i, 0);
					if (!(curve.times[i] >= 0.0f && curve.times[i] <= FLT_MAX) || (i > 0 && !(curve.times[i] > curve.times[i - 1])))
					{
						Fail(input.where, std::format("element {} is {}, which is not a finite time from 0 after the one before", i, curve.times[i]));
					}
				}
				curve.values.resize(size_t{ output.count } * floats);
				for (uint32_t i = 0; i < output.count; i++)
				{
					float squaredLength = 0.0f;
					for (uint32_t c = 0; c < floats; c++)
					{
						const float value = ReadFloat(output, i, c);
						if (!std::isfinite(value))
						{
							Fail(output.where, std::format("element {} is not finite", i));
						}
						curve.values[size_t{ i } * floats + c] = value;
						squaredLength += value * value;
					}
					const bool tangent = cubic && i % c_cubicValuesPerKey != c_cubicValue;
					if (rotation && !tangent && !(std::abs(squaredLength - 1.0f) <= Animation::c_unitQuaternionTolerance))
					{
						Fail(output.where, std::format("element {} has the squared length {}, which is not 1, so it is not a rotation", i, squaredLength));
					}
				}
			}

			// The meshlets of the triangles of one submesh, after the ones there are.
			void AppendMeshlets(const std::vector<uint32_t>& indices)
			{
				Meshes::MeshData& mesh = m_result.mesh;
				std::vector<meshopt_Meshlet> meshlets(meshopt_buildMeshletsBound(indices.size(), Meshes::c_maxMeshletVertices,
					Meshes::c_maxMeshletTriangles));
				std::vector<unsigned int> meshletVertices(indices.size());
				std::vector<unsigned char> meshletTriangles(indices.size());
				const size_t count = meshopt_buildMeshlets(meshlets.data(), meshletVertices.data(), meshletTriangles.data(), indices.data(),
					indices.size(), &mesh.vertices.front().position.x, mesh.vertices.size(), sizeof(Meshes::MeshVertex),
					Meshes::c_maxMeshletVertices, Meshes::c_maxMeshletTriangles, c_meshletConeWeight);
				std::vector<unsigned char> frontTriangles;
				for (size_t i = 0; i < count; i++)
				{
					const meshopt_Meshlet& meshlet = meshlets[i];
					mesh.meshlets.push_back({ static_cast<uint32_t>(mesh.meshletVertices.size()), meshlet.vertex_count,
						static_cast<uint32_t>(mesh.triangles.size()), meshlet.triangle_count });
					mesh.meshletVertices.insert(mesh.meshletVertices.end(), meshletVertices.begin() + meshlet.vertex_offset,
						meshletVertices.begin() + meshlet.vertex_offset + meshlet.vertex_count);
					frontTriangles.clear();
					for (uint32_t t = 0; t < meshlet.triangle_count; t++)
					{
						const unsigned char* const corners = &meshletTriangles[meshlet.triangle_offset + t * Meshes::c_cornersPerTriangle];
						mesh.triangles.push_back(Meshes::PackTriangle(corners[0], corners[1], corners[2]));
						// meshoptimizer takes counterclockwise triangles as front faces, and the engine clockwise ones.
						frontTriangles.insert(frontTriangles.end(), { corners[0], corners[2], corners[1] });
					}
					const meshopt_Bounds bounds = meshopt_computeMeshletBounds(&meshletVertices[meshlet.vertex_offset], frontTriangles.data(),
						meshlet.triangle_count, &mesh.vertices.front().position.x, mesh.vertices.size(), sizeof(Meshes::MeshVertex));
					// A radius of 0 is a meshlet whose triangles have no area, for which meshoptimizer gives no sphere and a cone that culls it.
					mesh.meshletBounds.push_back(bounds.radius == 0.0f ? Meshes::EncloseMeshlet(mesh, mesh.meshlets.back()) : Meshes::MeshletBounds{
						{ bounds.center[0], bounds.center[1], bounds.center[2] }, bounds.radius,
						{ bounds.cone_axis[0], bounds.cone_axis[1], bounds.cone_axis[2] }, bounds.cone_cutoff });
				}
			}

			const std::filesystem::path m_sourceRoot;
			std::string m_source;
			std::string m_folder;	// Asset path of the folder of the glTF file, empty for the root.
			std::string m_stem;		// Asset path of the glTF file without its extension.
			Json::Value m_root;

			std::vector<uint32_t> m_parents;	// Of each node, c_noNode for none.
			std::vector<std::optional<Math::Matrix4x4>> m_globals;	// Of each node of the default scene.
			std::vector<MeshNode> m_meshNodes;	// In the order of the walk.
			std::vector<uint32_t> m_jointOfSkinJoint;	// The skeleton joint of each joint of the skin.
			std::map<uint32_t, uint32_t> m_jointOfNode;	// The skeleton joint of each joint node.
			uint64_t m_keyCount = 0;	// Of the animation being read.

			std::map<uint32_t, std::vector<char>> m_buffers;	// By index.
			uint64_t m_bufferBytes = 0;
			std::vector<Group> m_groups;
			std::map<int64_t, size_t> m_groupOfMaterial;
			uint32_t m_triangleCount = 0;
			ConvertedMesh m_result;
		};
	}

	ConvertedMesh ConvertGltf(const std::filesystem::path& sourceRoot, std::string_view gltfAssetPath)
	{
		return Converter(sourceRoot, gltfAssetPath).Convert();
	}

	std::string MeshAssetPath(std::string_view gltfAssetPath)
	{
		return std::string(gltfAssetPath.substr(0, gltfAssetPath.size() - c_gltfExtension.size())) + std::string(c_meshExtension);
	}

	namespace
	{
		// Writes the file through a temporary one, so that it is either whole or as it was; `kind` names it in the error.
		void WriteWhole(const std::filesystem::path& target, std::span<const std::byte> data, std::string_view kind)
		{
			std::filesystem::path temporary = target;
			temporary += ".partial";
			std::filesystem::create_directories(target.parent_path());
			{
				std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
				file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
				file.close();
				if (!file)
				{
					throw std::runtime_error(std::format("Cannot write the {} file {}.", kind, Utf8(temporary)));
				}
			}
			std::filesystem::rename(temporary, target);
		}
	}

	void WriteConverted(const ConvertedMesh& converted, const std::filesystem::path& outputRoot, std::string_view meshAssetPath)
	{
		const std::vector<std::byte> data = Meshes::SaveMesh(converted.mesh);
		std::vector<std::vector<std::byte>> textures;
		for (const ConvertedMesh::Texture& texture : converted.textures)
		{
			textures.push_back(Textures::SaveTexture(texture.data));
		}
		std::vector<std::vector<std::byte>> clips;
		for (const ConvertedMesh::Clip& clip : converted.clips)
		{
			clips.push_back(Animation::SaveSkeletonClip(clip.data));
		}
		for (size_t i = 0; i < textures.size(); i++)
		{
			WriteWhole(Scene::AssetFilePath(outputRoot, converted.textures[i].assetPath), textures[i], "texture");
		}
		for (size_t i = 0; i < clips.size(); i++)
		{
			WriteWhole(Scene::AssetFilePath(outputRoot, converted.clips[i].assetPath), clips[i], "clip");
		}
		WriteWhole(Scene::AssetFilePath(outputRoot, meshAssetPath), data, "mesh");
	}
}
