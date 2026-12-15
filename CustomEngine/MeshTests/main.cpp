// Tests meshes without a GPU: mesh file data and files, the conversion of glTF files with what it rejects, how it places nodes,
// makes indices, splits meshlets and groups materials, skinned meshes with their skeletons, joint matrices and the clips of
// animations, the conversion of the Fox of the source assets, and levels with mesh paths. Prints every failed check and returns 1 if
// there is one.

#include "..\Json\Json.h"
#include "..\MeshConverter\GltfConverter.h"
#include "..\Meshes\MeshFile.h"
#include "..\RHI\Types.h"
#include "..\Scene\GameObject.h"
#include "..\Scene\Level.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\World.h"
#include "..\Sprites\Png.h"
#include "..\Textures\TextureFile.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <process.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	using MeshConverter::ConvertedMesh;
	using Meshes::MeshData;

	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	// The function throws std::runtime_error with the fragment in its message.
	template <typename TFunction>
	void CheckThrowsWith(TFunction function, std::string_view fragment, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		std::string message;
		try
		{
			function();
		}
		catch (const std::runtime_error& exception)
		{
			thrown = true;
			message = exception.what();
		}
		Check(thrown && message.find(fragment) != std::string::npos, std::format("{}: the message is \"{}\" instead of one with \"{}\"",
			expectation, thrown ? message : "(nothing thrown)", fragment), location);
	}

	template <size_t N>
	std::span<const std::byte> Bytes(const uint8_t (&data)[N])
	{
		return std::as_bytes(std::span(data));
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("MeshTests-{}", _getpid()))
		{
			std::filesystem::create_directories(path);
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		const std::filesystem::path path;
	};

	void WriteFile(const std::filesystem::path& path, std::span<const std::byte> data)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	void WriteText(const std::filesystem::path& path, std::string_view text)
	{
		WriteFile(path, std::as_bytes(std::span(text)));
	}

	std::vector<std::byte> ReadFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		const std::vector<char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		const std::span<const std::byte> bytes = std::as_bytes(std::span(data));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}

	// The text with its one occurrence of `from` replaced; a test that names text that is not there once is wrong.
	std::string Replace(std::string text, std::string_view from, std::string_view to)
	{
		const size_t at = text.find(from);
		if (at == std::string::npos || text.find(from, at + 1) != std::string::npos)
		{
			throw std::logic_error(std::format("The test text does not have \"{}\" once.", from));
		}
		return text.replace(at, from.size(), to);
	}

	template <typename T>
	void Append(std::vector<std::byte>& data, std::span<const T> values)
	{
		const std::span<const std::byte> bytes = std::as_bytes(values);
		data.insert(data.end(), bytes.begin(), bytes.end());
	}

	// Data that every corruption test changes this many times, at random places with random bytes, with the same seed in every run.
	constexpr int c_corruptions = 5000;
	constexpr int c_maxChangedBytes = 4;
	constexpr unsigned c_seed = 12345;

	std::vector<std::byte> Corrupt(std::span<const std::byte> data, std::mt19937& random)
	{
		std::uniform_int_distribution<size_t> position(0, data.size() - 1);
		std::uniform_int_distribution<int> byteValue(0, std::numeric_limits<uint8_t>::max());
		std::uniform_int_distribution<int> changedBytes(1, c_maxChangedBytes);
		std::vector<std::byte> corrupted(data.begin(), data.end());
		for (int changed = changedBytes(random); changed > 0; changed--)
		{
			corrupted[position(random)] = static_cast<std::byte>(byteValue(random));
		}
		return corrupted;
	}

	constexpr float c_tolerance = 1e-5f;

	bool Near(const Math::Vector3& a, const Math::Vector3& b)
	{
		return std::abs(a.x - b.x) <= c_tolerance && std::abs(a.y - b.y) <= c_tolerance && std::abs(a.z - b.z) <= c_tolerance;
	}

	bool Equal(const Math::Vector4& a, const Math::Vector4& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
	}

	using Triangle = std::array<uint32_t, Meshes::c_cornersPerTriangle>;

	// The same triangle turned so that its smallest index comes first, keeping the order in which its corners turn.
	Triangle Normalized(const Triangle& triangle)
	{
		const size_t first = static_cast<size_t>(std::ranges::min_element(triangle) - triangle.begin());
		return { triangle[first], triangle[(first + 1) % 3], triangle[(first + 2) % 3] };
	}

	// Every triangle of the mesh by its indices into MeshData::vertices, normalized and sorted.
	std::vector<Triangle> TrianglesOf(const MeshData& mesh)
	{
		std::vector<Triangle> triangles;
		for (const Meshes::Meshlet& meshlet : mesh.meshlets)
		{
			for (uint32_t t = 0; t < meshlet.triangleCount; t++)
			{
				const uint32_t packed = mesh.triangles[meshlet.firstTriangle + t];
				Triangle triangle;
				for (uint32_t corner = 0; corner < Meshes::c_cornersPerTriangle; corner++)
				{
					const uint32_t local = (packed >> (corner * Meshes::c_triangleIndexBits)) & Meshes::c_triangleIndexMask;
					triangle[corner] = mesh.meshletVertices[meshlet.firstVertex + local];
				}
				triangles.push_back(Normalized(triangle));
			}
		}
		std::ranges::sort(triangles);
		return triangles;
	}

	// The z of the normal of a triangle whose corners turn counterclockwise seen from +z is positive.
	float NormalZ(const MeshData& mesh, const Triangle& triangle)
	{
		const Math::Vector3& a = mesh.vertices[triangle[0]].position;
		const Math::Vector3& b = mesh.vertices[triangle[1]].position;
		const Math::Vector3& c = mesh.vertices[triangle[2]].position;
		return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
	}

	uint32_t TriangleCount(const MeshData& mesh, const Meshes::Submesh& submesh)
	{
		uint32_t count = 0;
		for (uint32_t i = 0; i < submesh.meshletCount; i++)
		{
			count += mesh.meshlets[submesh.firstMeshlet + i].triangleCount;
		}
		return count;
	}

	// ---------------------------------------------------------------------------------------------------------------- Mesh files

	// A quad of two triangles in one meshlet with a texture.
	MeshData SmallMesh()
	{
		MeshData mesh;
		const Math::Vector3 normal = { 0.0f, 0.0f, 1.0f };
		const Math::Vector4 tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
		mesh.vertices = { { { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f }, normal, tangent }, { { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f }, normal, tangent },
			{ { 1.0f, 1.0f, 0.0f }, { 1.0f, 0.0f }, normal, tangent }, { { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f }, normal, tangent } };
		mesh.meshletVertices = { 0, 1, 2, 3 };
		mesh.triangles = { Meshes::PackTriangle(0, 2, 1), Meshes::PackTriangle(0, 3, 2) };
		mesh.meshlets = { { 0, 4, 0, 2 } };
		mesh.meshletBounds = { Meshes::EncloseMeshlet(mesh, mesh.meshlets[0]) };
		mesh.submeshes = { { .firstMeshlet = 0, .meshletCount = 1, .baseColor = { 1.0f, 0.5f, 0.25f, 1.0f }, .texture = "Meshes/Small.png",
			.metallic = 0.25f, .roughness = 0.75f, .metallicRoughnessTexture = "Meshes/SmallMetallicRoughness.png",
			.normalTexture = "Meshes/SmallNormal.png", .normalScale = -2.0f, .occlusionTexture = "Meshes/SmallOcclusion.png",
			.occlusionStrength = 0.5f, .emissive = { 0.125f, 0.25f, 1.0f }, .emissiveTexture = "Meshes/SmallEmissive.png" } };
		return mesh;
	}

	bool HasWraps(const Meshes::TextureWraps& wraps, RHI::TextureWrap u, RHI::TextureWrap v)
	{
		return wraps.u == u && wraps.v == v;
	}

	void TestMeshRoundTrip()
	{
		const MeshData mesh = SmallMesh();
		const std::vector<std::byte> data = Meshes::SaveMesh(mesh);
		const MeshData loaded = Meshes::LoadMesh(data);
		Check(Meshes::SaveMesh(loaded) == data, "a mesh saves and loads the same");
		Check(loaded.vertices.size() == 4 && loaded.vertices[2].position.y == 1.0f && loaded.vertices[1].uv.x == 1.0f &&
			loaded.meshletVertices == mesh.meshletVertices && loaded.triangles == mesh.triangles && loaded.meshlets.size() == 1 &&
			loaded.meshlets[0].vertexCount == 4 && loaded.meshlets[0].triangleCount == 2 && loaded.submeshes.size() == 1 &&
			Equal(loaded.submeshes[0].baseColor, mesh.submeshes[0].baseColor) && loaded.submeshes[0].texture == "Meshes/Small.png",
			"every part of a mesh loads");

		const Meshes::Submesh& material = loaded.submeshes[0];
		Check(Near(loaded.vertices[3].normal, { 0.0f, 0.0f, 1.0f }) && Equal(loaded.vertices[3].tangent, { 1.0f, 0.0f, 0.0f, 1.0f }) &&
			material.metallic == 0.25f && material.roughness == 0.75f && material.metallicRoughnessTexture == "Meshes/SmallMetallicRoughness.png" &&
			material.normalTexture == "Meshes/SmallNormal.png" && material.normalScale == -2.0f && material.occlusionTexture == "Meshes/SmallOcclusion.png" &&
			material.occlusionStrength == 0.5f && Near(material.emissive, { 0.125f, 0.25f, 1.0f }) && material.emissiveTexture == "Meshes/SmallEmissive.png",
			"the normals, the tangents and every part of a material load");

		// Each texture with its own wraps, so that none takes those of another.
		using RHI::TextureWrap;
		MeshData wrapped = mesh;
		Meshes::Submesh& wraps = wrapped.submeshes[0];
		wraps.textureWraps = { TextureWrap::Clamp, TextureWrap::Mirror };
		wraps.metallicRoughnessWraps = { TextureWrap::Mirror, TextureWrap::Repeat };
		wraps.normalWraps = { TextureWrap::Repeat, TextureWrap::Clamp };
		wraps.occlusionWraps = { TextureWrap::Clamp, TextureWrap::Clamp };
		wraps.emissiveWraps = { TextureWrap::Mirror, TextureWrap::Mirror };
		const Meshes::Submesh loadedWraps = Meshes::LoadMesh(Meshes::SaveMesh(wrapped)).submeshes[0];
		Check(HasWraps(loadedWraps.textureWraps, TextureWrap::Clamp, TextureWrap::Mirror) &&
			HasWraps(loadedWraps.metallicRoughnessWraps, TextureWrap::Mirror, TextureWrap::Repeat) &&
			HasWraps(loadedWraps.normalWraps, TextureWrap::Repeat, TextureWrap::Clamp) &&
			HasWraps(loadedWraps.occlusionWraps, TextureWrap::Clamp, TextureWrap::Clamp) &&
			HasWraps(loadedWraps.emissiveWraps, TextureWrap::Mirror, TextureWrap::Mirror), "each texture keeps its wraps");

		MeshData untextured = mesh;
		untextured.submeshes[0].texture.clear();
		Check(Meshes::LoadMesh(Meshes::SaveMesh(untextured)).submeshes[0].texture.empty(), "a submesh without a texture loads without one");
		for (Meshes::Submesh& submesh : untextured.submeshes)
		{
			submesh.metallicRoughnessTexture.clear();
			submesh.normalTexture.clear();
			submesh.occlusionTexture.clear();
			submesh.emissiveTexture.clear();
		}
		const Meshes::Submesh plain = Meshes::LoadMesh(Meshes::SaveMesh(untextured)).submeshes[0];
		Check(plain.metallicRoughnessTexture.empty() && plain.normalTexture.empty() && plain.occlusionTexture.empty() && plain.emissiveTexture.empty(),
			"a submesh without any texture loads without them");
	}

	void TestMeshDamage()
	{
		const std::vector<std::byte> data = Meshes::SaveMesh(SmallMesh());
		const std::span<const std::byte> bytes = data;
		size_t truncationsLoaded = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			try
			{
				Meshes::LoadMesh(bytes.first(size));
				truncationsLoaded++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(truncationsLoaded == 0, std::format("{} of the {} shortened meshes load", truncationsLoaded, data.size()));

		std::vector<std::byte> longer = data;
		longer.push_back(std::byte{ 0 });
		CheckThrowsWith([&] { Meshes::LoadMesh(longer); }, "Mesh data: 1 bytes follow the last submesh", "a longer mesh");

		std::mt19937 random(c_seed);
		int loaded = 0;
		int rejected = 0;
		int invalid = 0;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			try
			{
				const MeshData mesh = Meshes::LoadMesh(Corrupt(data, random));
				loaded++;
				// Saving checks every rule of MeshData again.
				try
				{
					Meshes::SaveMesh(mesh);
				}
				catch (const std::runtime_error&)
				{
					invalid++;
				}
			}
			catch (const std::runtime_error&)
			{
				rejected++;
			}
		}
		Check(loaded + rejected == c_corruptions && rejected > 0, std::format("corrupted meshes load ({}) or are rejected ({})", loaded, rejected));
		Check(invalid == 0, std::format("{} corrupted meshes load that break a rule", invalid));
	}

	// The saved small mesh with a 32-bit value at the byte offset.
	std::vector<std::byte> WithValue(size_t offset, uint32_t value)
	{
		std::vector<std::byte> data = Meshes::SaveMesh(SmallMesh());
		std::memcpy(data.data() + offset, &value, sizeof(value));
		return data;
	}

	void TestMeshHeader()
	{
		constexpr size_t c_versionOffset = 4;
		constexpr size_t c_vertexCountOffset = 8;
		std::vector<std::byte> data = Meshes::SaveMesh(SmallMesh());
		data[0] = std::byte{ 'X' };
		CheckThrowsWith([&] { Meshes::LoadMesh(data); }, "Mesh data: it does not start with \"CEMS\"", "another magic");
		CheckThrowsWith([] { Meshes::LoadMesh(WithValue(c_versionOffset, 1)); }, "the version is 1 instead of 4", "another version");
		CheckThrowsWith([] { Meshes::LoadMesh(WithValue(c_vertexCountOffset, 0)); }, "it has no vertices", "no vertices");
		CheckThrowsWith([] { Meshes::LoadMesh(WithValue(c_vertexCountOffset, UINT32_MAX)); }, "more than the limit of 4194304",
			"a vertex count above the limit is rejected before anything is allocated");
		CheckThrowsWith([] { Meshes::LoadMesh(WithValue(c_vertexCountOffset, 1000)); }, "it is cut short in the vertices",
			"more vertices than the data has");
	}

	// SaveMesh rejects a mesh that the change breaks.
	template <typename TChange>
	void CheckRejected(TChange change, std::string_view fragment, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		MeshData mesh = SmallMesh();
		change(mesh);
		CheckThrowsWith([&] { Meshes::SaveMesh(mesh); }, fragment, expectation, location);
	}

	void TestMeshRules()
	{
		CheckRejected([](MeshData& mesh) { mesh.vertices.clear(); }, "Mesh to save: it has no vertices", "no vertices");
		CheckRejected([](MeshData& mesh) { mesh.vertices[1].position.y = std::numeric_limits<float>::quiet_NaN(); },
			"vertices[1]: the position is not finite", "a position that is not a number");
		CheckRejected([](MeshData& mesh) { mesh.vertices[1].position.x = std::numeric_limits<float>::infinity(); },
			"vertices[1]: the position is not finite", "an infinite position");
		MeshData repeated = SmallMesh();
		repeated.vertices[2].uv.x = 1.5f;
		repeated.vertices[0].uv.y = -0.25f;
		const MeshData loadedRepeated = Meshes::LoadMesh(Meshes::SaveMesh(repeated));
		Check(loadedRepeated.vertices[2].uv.x == 1.5f && loadedRepeated.vertices[0].uv.y == -0.25f, "texture coordinates outside 0 to 1 save and load");
		CheckRejected([](MeshData& mesh) { mesh.vertices[2].uv.x = std::numeric_limits<float>::infinity(); },
			"vertices[2]: the texture coordinates are not finite", "an infinite texture coordinate");
		CheckRejected([](MeshData& mesh) { mesh.vertices[0].uv.y = std::numeric_limits<float>::quiet_NaN(); },
			"vertices[0]: the texture coordinates are not finite", "a texture coordinate that is not a number");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].normalWraps.v = RHI::TextureWrap{ RHI::c_textureWrapCount }; },
			"submeshes[0]: the normal texture has the wraps 0 and 3 instead of 0 to 2", "a wrap along v that is not there");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].emissiveWraps.u = RHI::TextureWrap{ RHI::c_textureWrapCount }; },
			"submeshes[0]: the emissive texture has the wraps 3 and 0 instead of 0 to 2", "a wrap along u that is not there");
		CheckRejected([](MeshData& mesh) { mesh.meshletVertices[3] = 4; }, "meshlet vertex indices[3]: the index 4 is not below the 4 vertices",
			"a meshlet vertex outside the vertices");
		CheckRejected([](MeshData& mesh) { mesh.meshlets[0].triangleCount = Meshes::c_maxMeshletTriangles + 1; },
			"meshlets[0]: it has 4 vertices and 127 triangles, more than the limits of 64 and 126", "a meshlet with too many triangles");
		CheckRejected([](MeshData& mesh) { mesh.triangles[1] = Meshes::PackTriangle(0, 4, 2); }, "meshlets[0]: its triangle 1",
			"a triangle with an index outside its meshlet");
		CheckRejected([](MeshData& mesh) { mesh.triangles[0] |= 1u << (3 * Meshes::c_triangleIndexBits); }, "has an index outside its",
			"a triangle whose top byte is not 0");
		CheckRejected([](MeshData& mesh) { mesh.meshlets[0].firstVertex = 1; mesh.meshlets[0].vertexCount = 3; }, "start at 1 instead of 0",
			"a gap before a meshlet");
		CheckRejected([](MeshData& mesh) { mesh.meshletVertices.push_back(0); }, "leave meshlet vertex indices or triangles at the end unused",
			"meshlet vertices that no meshlet uses");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].meshletCount = 0; }, "submeshes[0]: its meshlets are none", "a submesh without meshlets");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].meshletCount = 2; }, "reach past the last meshlet", "a submesh past the meshlets");
		CheckRejected([](MeshData& mesh) { mesh.submeshes.push_back(mesh.submeshes[0]); }, "submeshes[1]", "two submeshes of one meshlet");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].baseColor.z = 1.5f; }, "submeshes[0]: the base color (1, 0.5, 1.5, 1)",
			"a color above 1");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].texture = "../Small.png"; }, "the texture path \"../Small.png\" has the name",
			"a texture path that leaves the asset root");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].texture = "C:/Small.png"; }, "the texture path \"C:/Small.png\" has ':'",
			"an absolute texture path");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].texture = "/Small.png"; }, "starts with '/'", "a texture path from the drive root");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].texture = std::string(Meshes::c_maxTexturePathBytes + 1, 'a'); },
			"the texture path has 1025 bytes, more than the limit of 1024", "a long texture path");

		// Normals, tangents and materials.
		CheckRejected([](MeshData& mesh) { mesh.vertices[1].normal.x = std::numeric_limits<float>::quiet_NaN(); }, "vertices[1]: the normal",
			"a normal that is not a number");
		CheckRejected([](MeshData& mesh) { mesh.vertices[2].normal.z = 0.99f; }, "vertices[2]: the normal (0, 0, 0.99) does not have the length 1",
			"a normal shorter than 1");
		CheckRejected([](MeshData& mesh) { mesh.vertices[0].tangent.w = 0.5f; },
			"vertices[0]: the tangent (1, 0, 0, 0.5) does not have x, y, z of the length 1 and w 1 or -1", "a tangent w that is not a sign");
		CheckRejected([](MeshData& mesh) { mesh.vertices[3].tangent.x = 2.0f; }, "vertices[3]: the tangent (2, 0, 0, 1)", "a tangent longer than 1");
		CheckRejected([](MeshData& mesh) { mesh.vertices[3].tangent.y = std::numeric_limits<float>::infinity(); }, "vertices[3]: the tangent",
			"an infinite tangent");
		MeshData withinTolerance = SmallMesh();
		withinTolerance.vertices[0].normal.z = 1.0f + Meshes::c_unitLengthTolerance / 2.0f;
		withinTolerance.vertices[1].tangent = { 0.0f, -1.0f, 0.0f, -1.0f };
		Check(Meshes::LoadMesh(Meshes::SaveMesh(withinTolerance)).vertices[1].tangent.w == -1.0f,
			"a normal within the tolerance of the length 1 and a tangent w of -1 save and load");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].metallic = 1.5f; },
			"submeshes[0]: the metallic 1.5, roughness 0.75 or occlusion strength 0.5 is not from 0 to 1", "a metallic factor above 1");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].roughness = -0.25f; }, "roughness -0.25", "a roughness factor below 0");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].occlusionStrength = std::numeric_limits<float>::quiet_NaN(); }, "occlusion strength nan",
			"an occlusion strength that is not a number");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].normalScale = std::numeric_limits<float>::infinity(); },
			"submeshes[0]: the normal scale inf is not finite", "an infinite normal scale");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].emissive.z = 1.5f; }, "submeshes[0]: the emissive color (0.125, 0.25, 1.5) is not from 0 to 1",
			"an emissive color above 1");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].metallicRoughnessTexture = std::string(Meshes::c_maxTexturePathBytes + 1, 'a'); },
			"the metallic-roughness texture path has 1025 bytes", "a long metallic-roughness texture path");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].normalTexture = "../Normal.png"; }, "the normal texture path \"../Normal.png\" has the name",
			"a normal texture path that leaves the asset root");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].occlusionTexture = "C:/Occlusion.png"; }, "the occlusion texture path \"C:/Occlusion.png\" has ':'",
			"an absolute occlusion texture path");
		CheckRejected([](MeshData& mesh) { mesh.submeshes[0].emissiveTexture = "/Emissive.png"; }, "the emissive texture path \"/Emissive.png\" starts with '/'",
			"an emissive texture path from the drive root");
	}

	// Meshlet bounds save and load as they are, and only finite ones of a radius from 0 and a cutoff from 0 to 1, whose axis has the
	// length 1 unless the cutoff is 1.
	void TestMeshletBoundsFile()
	{
		const Meshes::MeshletBounds enclosing = SmallMesh().meshletBounds[0];
		Check(Near(enclosing.center, { 0.5f, 0.5f, 0.0f }) && std::abs(enclosing.radius - std::sqrt(0.5f)) <= c_tolerance &&
			enclosing.coneCutoff == 1.0f, "EncloseMeshlet gives the sphere around the middle of the box of the vertices and a cone that culls nothing");

		MeshData mesh = SmallMesh();
		mesh.meshletBounds[0] = { { 1.0f, -2.0f, 3.0f }, 4.0f, { 0.0f, 0.6f, -0.8f }, 0.25f };
		const Meshes::MeshletBounds loaded = Meshes::LoadMesh(Meshes::SaveMesh(mesh)).meshletBounds.at(0);
		Check(loaded.center.x == 1.0f && loaded.center.y == -2.0f && loaded.center.z == 3.0f && loaded.radius == 4.0f && loaded.coneAxis.x == 0.0f &&
			loaded.coneAxis.y == 0.6f && loaded.coneAxis.z == -0.8f && loaded.coneCutoff == 0.25f, "meshlet bounds save and load");
		mesh.meshletBounds[0] = { { 0.0f, 0.0f, 0.0f }, 0.0f, { 0.0f, 0.0f, 0.0f }, 1.0f };
		Check(Meshes::LoadMesh(Meshes::SaveMesh(mesh)).meshletBounds.at(0).coneCutoff == 1.0f,
			"a radius of 0 and a cone of the cutoff 1 without an axis save and load");

		constexpr float c_nan = std::numeric_limits<float>::quiet_NaN();
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		CheckRejected([](MeshData& mesh) { mesh.meshletBounds.clear(); }, "it has 0 meshlet bounds for 1 meshlets", "no bounds for a meshlet");
		CheckRejected([](MeshData& mesh) { mesh.meshletBounds.push_back(mesh.meshletBounds[0]); }, "it has 2 meshlet bounds for 1 meshlets",
			"bounds without a meshlet");
		CheckRejected([&](MeshData& mesh) { mesh.meshletBounds[0].center.y = c_nan; }, "meshlet bounds[0]: the center is not finite",
			"a center that is not a number");
		CheckRejected([](MeshData& mesh) { mesh.meshletBounds[0].radius = -0.5f; }, "the radius -0.5 is not from 0", "a negative radius");
		CheckRejected([&](MeshData& mesh) { mesh.meshletBounds[0].radius = c_infinity; }, "the radius inf is not from 0", "an infinite radius");
		CheckRejected([](MeshData& mesh) { mesh.meshletBounds[0].coneCutoff = 1.5f; }, "meshlet bounds[0]: the cone cutoff 1.5 is not from 0 to 1",
			"a cutoff above 1");
		CheckRejected([](MeshData& mesh) { mesh.meshletBounds[0] = { { 0.0f, 0.0f, 0.0f }, 1.0f, { 0.0f, 0.0f, 1.0f }, -0.25f }; },
			"the cone cutoff -0.25", "a negative cutoff");
		CheckRejected([&](MeshData& mesh) { mesh.meshletBounds[0].coneAxis.x = c_nan; }, "or the axis (nan, 0, 0) is not finite",
			"an axis that is not a number, also with the cutoff 1");
		CheckRejected([](MeshData& mesh) { mesh.meshletBounds[0] = { { 0.0f, 0.0f, 0.0f }, 1.0f, { 0.0f, 0.0f, 0.5f }, 0.5f }; },
			"the axis (0, 0, 0.5) is not finite or does not have the length 1", "a short axis below the cutoff 1");
		CheckRejected([](MeshData& mesh) { mesh.meshletBounds[0] = { { 0.0f, 0.0f, 0.0f }, 1.0f, { 0.0f, 0.0f, 0.0f }, 0.0f }; },
			"the axis (0, 0, 0)", "no axis below the cutoff 1");
	}

	void TestMeshFiles()
	{
		const TemporaryFolder folder;
		const std::filesystem::path path = folder.path / "Small.mesh";
		const std::vector<std::byte> data = Meshes::SaveMesh(SmallMesh());
		WriteFile(path, data);
		Check(Meshes::SaveMesh(Meshes::LoadMeshFile(path)) == data, "a mesh file loads");

		CheckThrowsWith([&] { Meshes::LoadMeshFile(folder.path / "Missing.mesh"); }, "Missing.mesh: cannot read it", "a missing file");
		std::vector<std::byte> damaged = data;
		damaged[0] = std::byte{ 'X' };
		WriteFile(path, damaged);
		CheckThrowsWith([&] { Meshes::LoadMeshFile(path); }, "Small.mesh: it does not start with \"CEMS\"", "a damaged file");
		try
		{
			Meshes::LoadMeshFile(path);
		}
		catch (const std::runtime_error& exception)
		{
			Check(std::string_view(exception.what()).starts_with("Mesh file "), "the errors of a file name it");
		}
	}

	// ---------------------------------------------------------------------------------------------------------------- glTF

	// Made by a script with zlib; every chunk has its CRC. 2 x 2 RGBA, opaque.
	constexpr uint8_t c_texturePng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
		0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xB6, 0x0D, 0x24, 0x00, 0x00, 0x00, 0x12, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0xF8, 0xCF, 0xC0, 0xF0,
		0x1F, 0x0C, 0x81, 0x34, 0x18, 0x00, 0x00, 0x49, 0xC8, 0x09, 0xF7, 0x03, 0xD9, 0x64, 0xF1, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE,
		0x42, 0x60, 0x82,
	};

	// 4097 x 1 RGBA, one pixel wider than a texture can be.
	static_assert(RHI::c_maxTextureSize == 4096);
	constexpr uint8_t c_widePng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x10, 0x01, 0x00, 0x00, 0x00, 0x01,
		0x08, 0x06, 0x00, 0x00, 0x00, 0xB1, 0xE3, 0x00, 0x42, 0x00, 0x00, 0x00, 0x27, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0xED, 0xC1, 0x31, 0x01, 0x00,
		0x00, 0x00, 0xC2, 0xA0, 0xF5, 0x4F, 0x6D, 0x0D, 0x0F, 0xA0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x80, 0x0B, 0x03, 0x40, 0x05, 0x00, 0x01, 0x7D, 0x99, 0x7A, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
	};

	// 2 x 2 RGBA, all (200, 100, 50), with the alpha 128 in the left column and 0 in the right one.
	constexpr uint8_t c_fadedPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
		0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xB6, 0x0D, 0x24, 0x00, 0x00, 0x00, 0x12, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0x38, 0x91, 0x62, 0xD4,
		0x00, 0xC4, 0x0C, 0x0C, 0x30, 0x06, 0x00, 0x3F, 0xDE, 0x06, 0x79, 0x65, 0x72, 0x9D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE,
		0x42, 0x60, 0x82,
	};

	// The buffer of c_quadGltf: a unit quad in the xy plane whose triangles turn counterclockwise seen from +z, as glTF front faces do.
	struct QuadBuffer
	{
		std::array<float, 12> positions = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };
		std::array<float, 8> uvs = { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f };
		std::array<uint16_t, 6> indices = { 0, 1, 2, 0, 2, 3 };

		std::vector<std::byte> Bytes() const
		{
			std::vector<std::byte> data;
			Append(data, std::span<const float>(positions));
			Append(data, std::span<const float>(uvs));
			Append(data, std::span<const uint16_t>(indices));
			return data;
		}
	};

	constexpr std::string_view c_quadGltf = R"({
	"asset": { "version": "2.0" },
	"scene": 0,
	"scenes": [ { "nodes": [ 0 ] } ],
	"nodes": [ { "mesh": 0 } ],
	"meshes": [ { "primitives": [ { "attributes": { "POSITION": 0, "TEXCOORD_0": 1 }, "indices": 2, "material": 0 } ] } ],
	"materials": [ { "pbrMetallicRoughness": { "baseColorFactor": [ 1, 0.5, 0.25, 1 ], "baseColorTexture": { "index": 0 } } } ],
	"textures": [ { "source": 0 } ],
	"images": [ { "uri": "Texture.png" } ],
	"accessors": [
		{ "bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3" },
		{ "bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC2" },
		{ "bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR" }
	],
	"bufferViews": [
		{ "buffer": 0, "byteOffset": 0, "byteLength": 48 },
		{ "buffer": 0, "byteOffset": 48, "byteLength": 32 },
		{ "buffer": 0, "byteOffset": 80, "byteLength": 12 }
	],
	"buffers": [ { "uri": "Quad.bin", "byteLength": 92 } ]
})";

	// Writes the glTF text as Models/Quad.gltf with the buffer and the images that the tests use next to it, and converts it.
	ConvertedMesh ConvertQuad(const TemporaryFolder& folder, std::string_view text, std::span<const std::byte> buffer)
	{
		const std::filesystem::path models = folder.path / "Models";
		WriteText(models / "Quad.gltf", text);
		WriteFile(models / "Quad.bin", buffer);
		WriteFile(models / "Texture.png", Bytes(c_texturePng));
		WriteFile(models / "Wide.png", Bytes(c_widePng));
		WriteFile(models / "Faded.png", Bytes(c_fadedPng));
		WriteText(models / "Text.png", "not a PNG file");
		return MeshConverter::ConvertGltf(folder.path, "Models/Quad.gltf");
	}

	ConvertedMesh ConvertQuad(const TemporaryFolder& folder, std::string_view text)
	{
		return ConvertQuad(folder, text, QuadBuffer().Bytes());
	}

	// The quad with one replacement in its text is rejected.
	void CheckQuadRejected(const TemporaryFolder& folder, std::string_view from, std::string_view to, std::string_view fragment,
		const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		const std::string text = Replace(std::string(c_quadGltf), from, to);
		CheckThrowsWith([&] { ConvertQuad(folder, text); }, fragment, expectation, location);
	}

	void TestConvertQuad()
	{
		const TemporaryFolder folder;
		const ConvertedMesh converted = ConvertQuad(folder, c_quadGltf);
		const MeshData& mesh = converted.mesh;
		const QuadBuffer quad;
		bool sameVertices = mesh.vertices.size() == 4;
		for (size_t i = 0; sameVertices && i < mesh.vertices.size(); i++)
		{
			sameVertices = Near(mesh.vertices[i].position, { quad.positions[3 * i], quad.positions[3 * i + 1], quad.positions[3 * i + 2] }) &&
				mesh.vertices[i].uv.x == quad.uvs[2 * i] && mesh.vertices[i].uv.y == quad.uvs[2 * i + 1];
		}
		Check(sameVertices, "an indexed primitive keeps its vertices, positions and texture coordinates as they are");
		Check(mesh.triangles.size() == 2 && mesh.meshlets.size() == 1 && mesh.submeshes.size() == 1 && mesh.submeshes[0].meshletCount == 1,
			"two triangles make one meshlet of one submesh");
		Check(mesh.submeshes.size() == 1 && Equal(mesh.submeshes[0].baseColor, { 1.0f, 0.5f, 0.25f, 1.0f }) &&
			mesh.submeshes[0].texture == "Models/Texture.color.texture", "the submesh has the base color and the texture of the material");
		Check(converted.textures.size() == 1 && converted.textures[0].assetPath == "Models/Texture.color.texture" &&
			std::filesystem::equivalent(converted.textures[0].source, folder.path / "Models" / "Texture.png"),
			"the texture file is named below the folder of the glTF file");
		Check(converted.buffers.size() == 1 && std::filesystem::equivalent(converted.buffers[0], folder.path / "Models" / "Quad.bin"),
			"the buffer file is listed");

		const std::vector<Triangle> triangles = TrianglesOf(mesh);
		Check(triangles == std::vector<Triangle>{ { 0, 2, 1 }, { 0, 3, 2 } }, "the triangles are reversed");
		Check(std::ranges::all_of(triangles, [&](const Triangle& triangle) { return NormalZ(mesh, triangle) < 0.0f; }),
			"front faces toward +z turn clockwise");
		Check(MeshConverter::MeshAssetPath("Models/Quad.gltf") == "Models/Quad.mesh", "the mesh file takes the name of the glTF file");

		// The build takes the texture file as an output, which has to be newer than its source.
		const std::filesystem::path source = folder.path / "Models" / "Texture.png";
		std::filesystem::last_write_time(source, std::filesystem::last_write_time(source) - std::chrono::hours(1));
		const std::filesystem::path output = folder.path / "Output";
		MeshConverter::WriteConverted(converted, output, "Models/Quad.mesh");
		const std::filesystem::path textureFile = output / "Models" / "Texture.color.texture";
		Check(std::filesystem::last_write_time(textureFile) > std::filesystem::last_write_time(source), "the texture file is newer than its source");
		Check(Meshes::SaveMesh(Meshes::LoadMeshFile(output / "Models" / "Quad.mesh")) == Meshes::SaveMesh(mesh), "the mesh file is written");
		// The image of 2 x 2 pixels is too small for blocks, so the file has its pixels and the mip of 1 x 1.
		const Textures::TextureData texture = Textures::LoadTextureFile(textureFile);
		const Sprites::Image image = Sprites::LoadPngFile(source, RHI::c_maxTextureSize, Sprites::PngAlpha::Straight);
		Check(texture.format == RHI::Format::R8G8B8A8Srgb && texture.width == 2 && texture.height == 2 && texture.sliceCount == 1 &&
			texture.mipCount == 2 && std::ranges::equal(std::span(texture.texels).first(image.pixels.size()), image.pixels),
			"the texture file has the pixels of the image and its mips");
		size_t files = 0;
		for ([[maybe_unused]] const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(output / "Models"))
		{
			files++;
		}
		Check(files == 2, "no temporary file stays");

		// Percent-encoded URIs name files whose names have the decoded characters.
		WriteFile(folder.path / "Models" / "Quad Data.bin", QuadBuffer().Bytes());
		Check(ConvertQuad(folder, Replace(std::string(c_quadGltf), R"("uri": "Quad.bin")", R"("uri": "Quad%20Data.bin")")).mesh.vertices.size() == 4,
			"a percent-encoded URI is decoded");
	}

	void TestWinding()
	{
		const TemporaryFolder folder;
		const ConvertedMesh mirrored = ConvertQuad(folder, Replace(std::string(c_quadGltf), R"("nodes": [ { "mesh": 0 } ])",
			R"("nodes": [ { "mesh": 0, "scale": [ -1, 1, 1 ] } ])"));
		const std::vector<Triangle> triangles = TrianglesOf(mirrored.mesh);
		Check(triangles == std::vector<Triangle>{ { 0, 1, 2 }, { 0, 2, 3 } }, "a mirroring transform keeps the order of the corners");
		Check(Near(mirrored.mesh.vertices[1].position, { -1.0f, 0.0f, 0.0f }), "a mirroring transform moves the vertices");
		Check(std::ranges::all_of(triangles, [&](const Triangle& triangle) { return NormalZ(mirrored.mesh, triangle) < 0.0f; }),
			"front faces toward +z turn clockwise also through a mirroring transform");
	}

	void TestNodes()
	{
		// nodes[0] moves 10 along x by a matrix; its child nodes[1] has the mesh, scaled by 2 and turned by 90 degrees about +y.
		// nodes[2] has the mesh again, 5 along z; nodes[3] is not in the scene.
		const TemporaryFolder folder;
		std::string text = Replace(std::string(c_quadGltf), R"("nodes": [ { "mesh": 0 } ])", R"("nodes": [
		{ "matrix": [ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 0, 0, 1 ], "children": [ 1 ] },
		{ "mesh": 0, "rotation": [ 0, 0.70710678, 0, 0.70710678 ], "scale": [ 2, 2, 2 ] },
		{ "mesh": 0, "translation": [ 0, 0, 5 ] },
		{ "mesh": 0, "translation": [ 0, 100, 0 ] }
	])");
		text = Replace(text, R"("scenes": [ { "nodes": [ 0 ] } ])", R"("scenes": [ { "nodes": [ 0, 2 ] } ])");
		const MeshData mesh = ConvertQuad(folder, text).mesh;
		// Turning by 90 degrees about +y takes +x to -z and +z to +x.
		const std::array<Math::Vector3, 8> expected = { {
			{ 10.0f, 0.0f, 0.0f }, { 10.0f, 0.0f, -2.0f }, { 10.0f, 2.0f, -2.0f }, { 10.0f, 2.0f, 0.0f },
			{ 0.0f, 0.0f, 5.0f }, { 1.0f, 0.0f, 5.0f }, { 1.0f, 1.0f, 5.0f }, { 0.0f, 1.0f, 5.0f } } };
		const bool allThere = std::ranges::all_of(expected, [&](const Math::Vector3& position)
		{
			return std::ranges::any_of(mesh.vertices, [&](const Meshes::MeshVertex& vertex) { return Near(vertex.position, position); });
		});
		Check(mesh.vertices.size() == expected.size() && allThere, "every node of the scene places its mesh through its ancestors, once for each node");
		Check(mesh.submeshes.size() == 1 && TriangleCount(mesh, mesh.submeshes[0]) == 4, "the nodes with one material share a submesh");
	}

	void TestIndexGeneration()
	{
		// Two triangles of a quad that share two corners, without indices.
		const TemporaryFolder folder;
		const std::array<float, 18> positions = { 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0 };
		std::vector<std::byte> buffer;
		Append(buffer, std::span<const float>(positions));
		WriteFile(folder.path / "Unindexed.bin", buffer);
		WriteText(folder.path / "Unindexed.gltf", R"({
	"asset": { "version": "2.0" },
	"scene": 0,
	"scenes": [ { "nodes": [ 0 ] } ],
	"nodes": [ { "mesh": 0 } ],
	"meshes": [ { "primitives": [ { "attributes": { "POSITION": 0 } } ] } ],
	"accessors": [ { "bufferView": 0, "componentType": 5126, "count": 6, "type": "VEC3" } ],
	"bufferViews": [ { "buffer": 0, "byteLength": 72 } ],
	"buffers": [ { "uri": "Unindexed.bin", "byteLength": 72 } ]
})");
		const MeshData mesh = MeshConverter::ConvertGltf(folder.path, "Unindexed.gltf").mesh;
		Check(mesh.vertices.size() == 4, "the shared corners become one vertex each");
		Check(mesh.submeshes.size() == 1 && Equal(mesh.submeshes[0].baseColor, { 1.0f, 1.0f, 1.0f, 1.0f }) && mesh.submeshes[0].texture.empty(),
			"a primitive without a material gets the white default material");
		Check(std::ranges::all_of(mesh.vertices, [](const Meshes::MeshVertex& vertex) { return vertex.uv.x == 0.0f && vertex.uv.y == 0.0f; }),
			"vertices without texture coordinates get 0");

		// Each triangle by its corner positions in the order they turn, from the smallest corner on.
		const auto positionsOf = [&](const Triangle& triangle)
		{
			std::array<std::array<float, 3>, 3> corners;
			for (size_t corner = 0; corner < 3; corner++)
			{
				const Math::Vector3& p = mesh.vertices[triangle[corner]].position;
				corners[corner] = { p.x, p.y, p.z };
			}
			std::ranges::rotate(corners, std::ranges::min_element(corners));
			return corners;
		};
		std::vector<std::array<std::array<float, 3>, 3>> triangles;
		for (const Triangle& triangle : TrianglesOf(mesh))
		{
			triangles.push_back(positionsOf(triangle));
		}
		std::ranges::sort(triangles);
		// The input triangles, reversed.
		const std::vector<std::array<std::array<float, 3>, 3>> expected = {
			{ { { 0, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 } } },
			{ { { 0, 0, 0 }, { 1, 1, 0 }, { 1, 0, 0 } } } };
		Check(triangles == expected, "the triangles stay with their corners, reversed");
	}

	void TestMeshlets()
	{
		// A grid of c_cells x c_cells quads, more triangles than one meshlet holds.
		constexpr uint32_t c_cells = 40;
		constexpr uint32_t c_side = c_cells + 1;
		const TemporaryFolder folder;
		std::vector<float> positions;
		for (uint32_t y = 0; y < c_side; y++)
		{
			for (uint32_t x = 0; x < c_side; x++)
			{
				positions.insert(positions.end(), { static_cast<float>(x), static_cast<float>(y), 0.0f });
			}
		}
		std::vector<uint16_t> indices;
		std::vector<Triangle> expected;
		for (uint32_t y = 0; y < c_cells; y++)
		{
			for (uint32_t x = 0; x < c_cells; x++)
			{
				const uint32_t a = y * c_side + x;
				const uint32_t b = a + 1;
				const uint32_t c = a + c_side + 1;
				const uint32_t d = a + c_side;
				for (const Triangle& triangle : { Triangle{ a, b, c }, Triangle{ a, c, d } })
				{
					indices.insert(indices.end(), { static_cast<uint16_t>(triangle[0]), static_cast<uint16_t>(triangle[1]),
						static_cast<uint16_t>(triangle[2]) });
					expected.push_back(Normalized({ triangle[0], triangle[2], triangle[1] }));
				}
			}
		}
		std::ranges::sort(expected);
		std::vector<std::byte> buffer;
		Append(buffer, std::span<const float>(positions));
		const size_t positionBytes = buffer.size();
		Append(buffer, std::span<const uint16_t>(indices));
		WriteFile(folder.path / "Grid.bin", buffer);
		WriteText(folder.path / "Grid.gltf", std::format(R"({{
	"asset": {{ "version": "2.0" }},
	"scene": 0,
	"scenes": [ {{ "nodes": [ 0 ] }} ],
	"nodes": [ {{ "mesh": 0 }} ],
	"meshes": [ {{ "primitives": [ {{ "attributes": {{ "POSITION": 0 }}, "indices": 1 }} ] }} ],
	"accessors": [
		{{ "bufferView": 0, "componentType": 5126, "count": {}, "type": "VEC3" }},
		{{ "bufferView": 1, "componentType": 5123, "count": {}, "type": "SCALAR" }}
	],
	"bufferViews": [ {{ "buffer": 0, "byteLength": {} }}, {{ "buffer": 0, "byteOffset": {}, "byteLength": {} }} ],
	"buffers": [ {{ "uri": "Grid.bin", "byteLength": {} }} ]
}})", c_side * c_side, indices.size(), positionBytes, positionBytes, buffer.size() - positionBytes, buffer.size()));
		const MeshData mesh = MeshConverter::ConvertGltf(folder.path, "Grid.gltf").mesh;

		bool withinLimits = mesh.meshlets.size() > 1;
		uint32_t nextVertex = 0;
		uint32_t nextTriangle = 0;
		for (const Meshes::Meshlet& meshlet : mesh.meshlets)
		{
			withinLimits = withinLimits && meshlet.vertexCount >= 1 && meshlet.vertexCount <= Meshes::c_maxMeshletVertices &&
				meshlet.triangleCount >= 1 && meshlet.triangleCount <= Meshes::c_maxMeshletTriangles && meshlet.firstVertex == nextVertex &&
				meshlet.firstTriangle == nextTriangle;
			for (uint32_t t = 0; withinLimits && t < meshlet.triangleCount; t++)
			{
				const uint32_t packed = mesh.triangles[meshlet.firstTriangle + t];
				withinLimits = (packed >> (3 * Meshes::c_triangleIndexBits)) == 0 &&
					(packed & Meshes::c_triangleIndexMask) < meshlet.vertexCount &&
					((packed >> Meshes::c_triangleIndexBits) & Meshes::c_triangleIndexMask) < meshlet.vertexCount &&
					((packed >> (2 * Meshes::c_triangleIndexBits)) & Meshes::c_triangleIndexMask) < meshlet.vertexCount;
			}
			nextVertex += meshlet.vertexCount;
			nextTriangle += meshlet.triangleCount;
		}
		Check(withinLimits && nextVertex == mesh.meshletVertices.size() && nextTriangle == mesh.triangles.size(),
			std::format("the {} meshlets follow one another within the limits", mesh.meshlets.size()));
		Check(TrianglesOf(mesh) == expected, "every triangle is in one meshlet, once, reversed");
		Check(mesh.submeshes.size() == 1 && mesh.submeshes[0].meshletCount == mesh.meshlets.size(), "one submesh has every meshlet");
		Check(Meshes::SaveMesh(Meshes::LoadMesh(Meshes::SaveMesh(mesh))) == Meshes::SaveMesh(mesh), "the converted mesh saves and loads the same");
	}

	void TestMaterials()
	{
		// Material 0 in both nodes, material 1, the default material and material 2, which has no base color; textures 0 and 1 show
		// the same image. The parts of materials that the conversion ignores do not reject the file.
		const TemporaryFolder folder;
		std::string text = Replace(std::string(c_quadGltf), R"("nodes": [ { "mesh": 0 } ])",
			R"("nodes": [ { "mesh": 0, "children": [ 1 ] }, { "mesh": 1, "translation": [ 0, 0, 1 ] } ])");
		text = Replace(text, R"("meshes": [ { "primitives": [ { "attributes": { "POSITION": 0, "TEXCOORD_0": 1 }, "indices": 2, "material": 0 } ] } ])",
			R"("meshes": [
		{ "primitives": [
			{ "attributes": { "POSITION": 0, "TEXCOORD_0": 1 }, "indices": 2, "material": 0 },
			{ "attributes": { "POSITION": 0, "TEXCOORD_0": 1, "COLOR_0": 0 }, "indices": 2, "material": 1 },
			{ "attributes": { "POSITION": 0 }, "indices": 2 } ] },
		{ "primitives": [
			{ "attributes": { "POSITION": 0, "TEXCOORD_0": 1 }, "indices": 2, "material": 0 },
			{ "attributes": { "POSITION": 0, "TEXCOORD_0": 1 }, "indices": 2, "material": 2 } ] }
	])");
		text = Replace(text, R"("materials": [ { "pbrMetallicRoughness": { "baseColorFactor": [ 1, 0.5, 0.25, 1 ], "baseColorTexture": { "index": 0 } } } ])",
			R"("materials": [
		{ "pbrMetallicRoughness": { "baseColorTexture": { "index": 0 } }, "emissiveFactor": [ 1, 1, 1 ], "alphaMode": "BLEND", "doubleSided": true },
		{ "pbrMetallicRoughness": { "baseColorFactor": [ 0.25, 0.5, 0.75, 0.5 ], "baseColorTexture": { "index": 1 }, "metallicFactor": 0 } },
		{ "name": "Plain", "normalTexture": { "index": 0 } }
	])");
		text = Replace(text, R"("textures": [ { "source": 0 } ])",
			R"("textures": [ { "source": 0, "sampler": 0 }, { "source": 0 } ], "samplers": [ { "wrapS": 10497, "minFilter": 9987 } ])");
		const ConvertedMesh converted = ConvertQuad(folder, text);
		const MeshData& mesh = converted.mesh;

		const auto find = [&](const Math::Vector4& color, std::string_view texture)
		{
			std::vector<const Meshes::Submesh*> found;
			for (const Meshes::Submesh& submesh : mesh.submeshes)
			{
				if (Equal(submesh.baseColor, color) && submesh.texture == texture)
				{
					found.push_back(&submesh);
				}
			}
			return found;
		};
		const auto textured = find({ 1.0f, 1.0f, 1.0f, 1.0f }, "Models/Texture.color.texture");
		const auto tinted = find({ 0.25f, 0.5f, 0.75f, 0.5f }, "Models/Texture.color.texture");
		const auto plain = find({ 1.0f, 1.0f, 1.0f, 1.0f }, "");
		Check(mesh.submeshes.size() == 4 && mesh.vertices.size() == 20, "each material makes one submesh; each primitive brings its vertices");
		Check(textured.size() == 1 && TriangleCount(mesh, *textured[0]) == 4, "the primitives of material 0 in both nodes share a submesh");
		Check(tinted.size() == 1 && TriangleCount(mesh, *tinted[0]) == 2, "material 1 keeps its base color with its alpha and its texture");
		Check(plain.size() == 2 && TriangleCount(mesh, *plain[0]) == 2 && TriangleCount(mesh, *plain[1]) == 2,
			"the default material and a material without a base color are white without a texture");
		Check(converted.textures.size() == 2 && converted.textures[0].assetPath == "Models/Texture.color.texture" &&
			converted.textures[1].assetPath == "Models/Texture.normal.texture", "an image that two textures show as a color makes one file of colors");
	}

	// The textures keep the wraps of their samplers, and repeat without a sampler and where it says nothing.
	void TestWraps()
	{
		using RHI::TextureWrap;
		const TemporaryFolder folder;
		std::string text = Replace(std::string(c_quadGltf),
			R"("materials": [ { "pbrMetallicRoughness": { "baseColorFactor": [ 1, 0.5, 0.25, 1 ], "baseColorTexture": { "index": 0 } } } ])",
			R"("materials": [ { "pbrMetallicRoughness": { "baseColorTexture": { "index": 0 }, "metallicRoughnessTexture": { "index": 1 } },
			"normalTexture": { "index": 2 }, "occlusionTexture": { "index": 3 }, "emissiveTexture": { "index": 4 } } ])");
		text = Replace(text, R"("textures": [ { "source": 0 } ])", R"("textures": [ { "source": 0 }, { "source": 0, "sampler": 0 }, { "source": 0, "sampler": 1 },
			{ "source": 0, "sampler": 2 }, { "source": 0, "sampler": 3 } ],
			"samplers": [ {}, { "wrapS": 33071 }, { "wrapS": 33648, "wrapT": 33071, "magFilter": 9728 }, { "wrapS": 10497, "wrapT": 33648 } ])");
		const ConvertedMesh converted = ConvertQuad(folder, text);
		const Meshes::Submesh& submesh = converted.mesh.submeshes[0];
		Check(HasWraps(submesh.textureWraps, TextureWrap::Repeat, TextureWrap::Repeat), "a texture without a sampler repeats");
		Check(HasWraps(submesh.metallicRoughnessWraps, TextureWrap::Repeat, TextureWrap::Repeat), "a sampler without wraps repeats");
		Check(HasWraps(submesh.normalWraps, TextureWrap::Clamp, TextureWrap::Repeat), "wrapS is the wrap along u");
		Check(HasWraps(submesh.occlusionWraps, TextureWrap::Mirror, TextureWrap::Clamp), "wrapT is the wrap along v");
		Check(HasWraps(submesh.emissiveWraps, TextureWrap::Repeat, TextureWrap::Mirror), "every wrap is read");
		Check(converted.textures.size() == 3, "textures of one image and use with different wraps share a file");
	}

	void TestTextureFiles()
	{
		const TemporaryFolder folder;
		const std::string_view material = R"("materials": [ { "pbrMetallicRoughness": { "baseColorFactor": [ 1, 0.5, 0.25, 1 ], "baseColorTexture": { "index": 0 } } } ])";
		const auto convert = [&](uint32_t width, uint32_t height)
		{
			const Sprites::Image image = { width, height, std::vector<std::byte>(size_t{ width } * height * 4, std::byte{ 128 }) };
			WriteFile(folder.path / "Models" / "Sized.png", Sprites::EncodeOpaquePng(image));
			std::string text = Replace(std::string(c_quadGltf), material, R"("materials": [ {
				"pbrMetallicRoughness": { "baseColorTexture": { "index": 0 }, "metallicRoughnessTexture": { "index": 0 } }, "normalTexture": { "index": 0 } } ])");
			return ConvertQuad(folder, Replace(text, R"("uri": "Texture.png")", R"("uri": "Sized.png")"));
		};
		ConvertQuad(folder, c_quadGltf);	// Makes the folder.
		const ConvertedMesh blocks = convert(8, 4);
		Check(blocks.textures.size() == 3 && blocks.textures[0].assetPath == "Models/Sized.color.texture" &&
			blocks.textures[0].data.format == RHI::Format::BC7Srgb && blocks.textures[1].assetPath == "Models/Sized.data.texture" &&
			blocks.textures[1].data.format == RHI::Format::BC7Unorm && blocks.textures[2].assetPath == "Models/Sized.normal.texture" &&
			blocks.textures[2].data.format == RHI::Format::BC5Unorm && blocks.textures[0].data.mipCount == 4 && blocks.textures[2].data.mipCount == 4,
			"an image whose sides are multiples of 4 becomes blocks in the format of each use, with every mip");
		const ConvertedMesh texels = convert(6, 4);
		Check(texels.textures.size() == 3 && texels.textures[0].data.format == RHI::Format::R8G8B8A8Srgb &&
			texels.textures[1].data.format == RHI::Format::R8G8B8A8Unorm && texels.textures[2].data.format == RHI::Format::R8G8B8A8Unorm &&
			texels.textures[0].data.mipCount == 3, "an image with another size stays uncompressed, with every mip");

		// Meshes are opaque, so the alpha becomes 1 and does not change how the colors average.
		const ConvertedMesh faded = ConvertQuad(folder, Replace(std::string(c_quadGltf), R"("uri": "Texture.png")", R"("uri": "Faded.png")"));
		const std::vector<std::byte>& pixels = faded.textures[0].data.texels;
		bool opaque = pixels.size() == 5 * 4;
		for (size_t i = 0; opaque && i < pixels.size(); i += 4)
		{
			opaque = pixels[i] == std::byte{ 200 } && pixels[i + 1] == std::byte{ 100 } && pixels[i + 2] == std::byte{ 50 } && pixels[i + 3] == std::byte{ 255 };
		}
		Check(opaque, "a transparent image becomes opaque with its colors in every mip");
	}

	// The quad with NORMAL (accessors[3]) and, if asked for, TANGENT (accessors[4]), the same for every vertex, after the data of
	// QuadBuffer.
	std::string WithNormals(std::string text, bool tangents)
	{
		text = Replace(text, R"("attributes": { "POSITION": 0, "TEXCOORD_0": 1 })",
			tangents ? R"("attributes": { "POSITION": 0, "TEXCOORD_0": 1, "NORMAL": 3, "TANGENT": 4 })" : R"("attributes": { "POSITION": 0, "TEXCOORD_0": 1, "NORMAL": 3 })");
		text = Replace(text, R"({ "bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR" })",
			R"({ "bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR" },
		{ "bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC3" },
		{ "bufferView": 4, "componentType": 5126, "count": 4, "type": "VEC4" })");
		text = Replace(text, R"({ "buffer": 0, "byteOffset": 80, "byteLength": 12 })", R"({ "buffer": 0, "byteOffset": 80, "byteLength": 12 },
		{ "buffer": 0, "byteOffset": 92, "byteLength": 48 },
		{ "buffer": 0, "byteOffset": 140, "byteLength": 64 })");
		return Replace(text, R"("byteLength": 92 })", R"("byteLength": 204 })");
	}

	std::vector<std::byte> WithNormals(const Math::Vector3& normal, const Math::Vector4& tangent)
	{
		std::vector<std::byte> data = QuadBuffer().Bytes();
		constexpr size_t c_quadVertices = 4;
		for (size_t i = 0; i < c_quadVertices; i++)
		{
			Append(data, std::span<const float>(&normal.x, 3));
		}
		for (size_t i = 0; i < c_quadVertices; i++)
		{
			Append(data, std::span<const float>(&tangent.x, 4));
		}
		return data;
	}

	bool Near(const Math::Vector4& a, const Math::Vector4& b)
	{
		return Near(Math::Vector3{ a.x, a.y, a.z }, { b.x, b.y, b.z }) && a.w == b.w;
	}

	bool AllVertices(const MeshData& mesh, const Math::Vector3& normal, const Math::Vector4& tangent)
	{
		return std::ranges::all_of(mesh.vertices, [&](const Meshes::MeshVertex& vertex) { return Near(vertex.normal, normal) && Near(vertex.tangent, tangent); });
	}

	void TestNormals()
	{
		const TemporaryFolder folder;
		const Math::Vector4 unusedTangent = { 1.0f, 0.0f, 0.0f, 1.0f };
		const MeshData flat = ConvertQuad(folder, c_quadGltf).mesh;
		Check(flat.vertices.size() == 4 && AllVertices(flat, { 0.0f, 0.0f, 1.0f }, unusedTangent),
			"without NORMAL a flat quad gets the normal of its triangles, toward +z where they turn counterclockwise, and no tangent");

		// The third corner 1 along +z bends the quad along its diagonal from corner 0 to corner 2.
		QuadBuffer bent;
		bent.positions[8] = 1.0f;
		const MeshData folded = ConvertQuad(folder, c_quadGltf, bent.Bytes()).mesh;
		const float half = std::sqrt(0.5f);
		const Math::Vector3 first = { 0.0f, -half, half };	// Of the triangle 0, 1, 2.
		const Math::Vector3 second = { -half, 0.0f, half };	// Of the triangle 0, 2, 3.
		const std::array<Math::Vector3, 6> positions = { { { 0, 0, 0 }, { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 1 }, { 1, 1, 1 }, { 0, 1, 0 } } };
		bool inOrder = folded.vertices.size() == positions.size();
		for (size_t i = 0; inOrder && i < positions.size(); i++)
		{
			inOrder = Near(folded.vertices[i].position, positions[i]);
		}
		Check(inOrder, "the corners that the two triangles share split into a copy for each normal, in the order of the vertices");
		const std::vector<Triangle> triangles = TrianglesOf(folded);
		Check(triangles.size() == 2 && std::ranges::all_of(triangles, [&](const Triangle& triangle)
		{
			const Math::Vector3& normal = folded.vertices[triangle[0]].normal;
			return (Near(normal, first) || Near(normal, second)) && Near(folded.vertices[triangle[1]].normal, normal) &&
				Near(folded.vertices[triangle[2]].normal, normal);
		}) && !Near(folded.vertices[triangles[0][0]].normal, folded.vertices[triangles[1][0]].normal), "each triangle has its own normal at its corners");

		// NORMAL and TANGENT, tilted toward +x, through a scale along x and through a mirror.
		const Math::Vector3 tilted = { half, 0.0f, half };
		const std::vector<std::byte> buffer = WithNormals(tilted, { 1.0f, 0.0f, 0.0f, 1.0f });
		const std::string text = WithNormals(std::string(c_quadGltf), true);
		const std::string_view node = R"("nodes": [ { "mesh": 0 } ])";
		const MeshData read = ConvertQuad(folder, text, buffer).mesh;
		Check(read.vertices.size() == 4 && AllVertices(read, tilted, { 1.0f, 0.0f, 0.0f, 1.0f }), "NORMAL and TANGENT are read");
		const float fifth = std::sqrt(0.2f);
		const MeshData scaled = ConvertQuad(folder, Replace(text, node, R"("nodes": [ { "mesh": 0, "scale": [ 2, 1, 1 ] } ])"), buffer).mesh;
		Check(AllVertices(scaled, { fifth, 0.0f, 2.0f * fifth }, { 1.0f, 0.0f, 0.0f, 1.0f }),
			"normals go through the inverse transpose of a scale, tangents through the scale");
		const MeshData mirrored = ConvertQuad(folder, Replace(text, node, R"("nodes": [ { "mesh": 0, "scale": [ -1, 1, 1 ] } ])"), buffer).mesh;
		Check(AllVertices(mirrored, { -half, 0.0f, half }, { -1.0f, 0.0f, 0.0f, -1.0f }), "a mirror turns the tangent w around");

		// Tangents without normals are ignored, so they are not read.
		Check(ConvertQuad(folder, Replace(std::string(c_quadGltf), R"("POSITION": 0, "TEXCOORD_0": 1)", R"("POSITION": 0, "TEXCOORD_0": 1, "TANGENT": 0)")).mesh.vertices.size() == 4,
			"TANGENT without NORMAL is ignored");
		CheckThrowsWith([&] { ConvertQuad(folder, text, WithNormals({ 0.0f, 0.0f, 0.5f }, { 1.0f, 0.0f, 0.0f, 1.0f })); },
			"attributes.NORMAL (accessors[3]): element 0 does not have the length 1", "a normal shorter than 1");
		CheckThrowsWith([&] { ConvertQuad(folder, text, WithNormals({ 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 0.0f })); },
			"attributes.TANGENT (accessors[4]): element 0 does not have x, y, z of the length 1 and w 1 or -1", "a tangent w of 0");
		Check(AllVertices(ConvertQuad(folder, WithNormals(std::string(c_quadGltf), false), WithNormals(tilted, { 0.0f, 1.0f, 0.0f, 1.0f })).mesh, tilted,
			unusedTangent), "NORMAL without TANGENT and without a normal texture leaves the tangent unused");
	}

	void TestMikkTSpace()
	{
		const TemporaryFolder folder;
		const std::string_view material = R"("baseColorTexture": { "index": 0 } } } ])";
		const std::string normalMapped = Replace(std::string(c_quadGltf), material, R"("baseColorTexture": { "index": 0 } }, "normalTexture": { "index": 0 } } ])");
		// The image is upright on the quad: u along +x and v down it, along -y. The bitangent points up the image, which is +y here,
		// and cross(normal, tangent) = cross(+z, +x) = +y, so w is 1.
		const MeshData flat = ConvertQuad(folder, normalMapped).mesh;
		Check(flat.vertices.size() == 4 && AllVertices(flat, { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }),
			"a normal texture without TANGENT gets the tangents of MikkTSpace along +u, also with flat normals");
		const std::vector<std::byte> normals = WithNormals({ 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f, 1.0f });
		const MeshData withNormals = ConvertQuad(folder, WithNormals(normalMapped, false), normals).mesh;
		Check(withNormals.vertices.size() == 4 && AllVertices(withNormals, { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }),
			"with NORMAL and without TANGENT MikkTSpace gives the same tangents");

		// The image mirrored along u: the tangent points along -x, and cross(+z, -x) = -y is the opposite of the bitangent.
		QuadBuffer mirroredUv;
		mirroredUv.uvs = { 1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };
		Check(AllVertices(ConvertQuad(folder, normalMapped, mirroredUv.Bytes()).mesh, { 0.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 0.0f, -1.0f }),
			"texture coordinates that mirror the image turn the tangent w around");

		// Through a mirroring node MikkTSpace gives the tangents that TANGENT gives through it.
		const std::string_view node = R"("nodes": [ { "mesh": 0 } ])";
		const std::string_view mirror = R"("nodes": [ { "mesh": 0, "scale": [ -1, 1, 1 ] } ])";
		const MeshData computed = ConvertQuad(folder, Replace(normalMapped, node, mirror)).mesh;
		const MeshData given = ConvertQuad(folder, Replace(WithNormals(normalMapped, true), node, mirror), WithNormals({ 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f })).mesh;
		Check(AllVertices(computed, { 0.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 0.0f, -1.0f }) && AllVertices(given, { 0.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 0.0f, -1.0f }),
			"through a mirror MikkTSpace and TANGENT agree");
		Check(Meshes::SaveMesh(Meshes::LoadMesh(Meshes::SaveMesh(computed))) == Meshes::SaveMesh(computed), "a mesh with computed tangents saves and loads");
	}

	void TestMaterialFactors()
	{
		const TemporaryFolder folder;
		const std::string_view material = R"("materials": [ { "pbrMetallicRoughness": { "baseColorFactor": [ 1, 0.5, 0.25, 1 ], "baseColorTexture": { "index": 0 } } } ])";
		const ConvertedMesh converted = ConvertQuad(folder, Replace(std::string(c_quadGltf), material, R"("materials": [ {
			"pbrMetallicRoughness": { "baseColorTexture": { "index": 0 }, "metallicFactor": 0.25, "roughnessFactor": 0.5,
				"metallicRoughnessTexture": { "index": 0 } },
			"normalTexture": { "index": 0, "scale": -0.5 }, "occlusionTexture": { "index": 0, "strength": 0.75 },
			"emissiveFactor": [ 0.5, 0.25, 0 ], "emissiveTexture": { "index": 0 } } ])"));
		const Meshes::Submesh& submesh = converted.mesh.submeshes[0];
		Check(submesh.metallic == 0.25f && submesh.roughness == 0.5f && submesh.normalScale == -0.5f && submesh.occlusionStrength == 0.75f &&
			Near(submesh.emissive, { 0.5f, 0.25f, 0.0f }), "the factors of the material are read");
		Check(submesh.texture == "Models/Texture.color.texture" && submesh.metallicRoughnessTexture == "Models/Texture.data.texture" &&
			submesh.normalTexture == "Models/Texture.normal.texture" && submesh.occlusionTexture == "Models/Texture.data.texture" &&
			submesh.emissiveTexture == "Models/Texture.color.texture" && converted.textures.size() == 3,
			"every texture of the material names the file for its use of its image, each of which is made once");

		const Meshes::Submesh plain = ConvertQuad(folder, Replace(std::string(c_quadGltf), R"(, "material": 0 })", " }")).mesh.submeshes[0];
		Check(Equal(plain.baseColor, { 1.0f, 1.0f, 1.0f, 1.0f }) && plain.metallic == 1.0f && plain.roughness == 1.0f && plain.normalScale == 1.0f &&
			plain.occlusionStrength == 1.0f && Near(plain.emissive, { 0.0f, 0.0f, 0.0f }) && plain.texture.empty() && plain.normalTexture.empty(),
			"the default material has the defaults of glTF");

		const std::string_view texture = R"("baseColorTexture": { "index": 0 })";
		CheckQuadRejected(folder, texture, R"("baseColorTexture": { "index": 0 }, "metallicFactor": 1.5)",
			"materials[0].pbrMetallicRoughness.metallicFactor: it is not a number from 0 to 1", "a metallic factor above 1");
		CheckQuadRejected(folder, texture, R"("baseColorTexture": { "index": 0 }, "roughnessFactor": -0.25)",
			"pbrMetallicRoughness.roughnessFactor: it is not a number from 0 to 1", "a roughness factor below 0");
		CheckQuadRejected(folder, texture, R"("baseColorTexture": { "index": 0 }, "metallicFactor": "1")",
			"metallicFactor: it is not a number from 0 to 1", "a metallic factor that is not a number");
		CheckQuadRejected(folder, R"("materials": [ {)", R"("materials": [ { "emissiveFactor": [ 2, 0, 0 ],)",
			"materials[0].emissiveFactor: it is not three numbers from 0 to 1", "an emissive factor above 1");
		CheckQuadRejected(folder, R"("materials": [ {)", R"("materials": [ { "occlusionTexture": { "index": 0, "strength": 1.5 },)",
			"materials[0].occlusionTexture.strength: it is not a number from 0 to 1", "an occlusion strength above 1");
		CheckQuadRejected(folder, R"("materials": [ {)", R"("materials": [ { "normalTexture": { "index": 0, "scale": [ 1 ] },)",
			"materials[0].normalTexture.scale: it is not a number that a float holds", "a normal scale that is not a number");
		CheckQuadRejected(folder, R"("materials": [ {)", R"("materials": [ { "normalTexture": { "index": 0, "texCoord": 1 },)",
			"materials[0].normalTexture.texCoord: only TEXCOORD_0 is supported", "a normal texture of another texture coordinate set");
		CheckQuadRejected(folder, R"("materials": [ {)", R"("materials": [ { "emissiveTexture": { "index": 5 },)",
			"materials[0].emissiveTexture.index: it is 5, but there are 1 textures", "an emissive texture that is not there");
		const std::string withoutUvs = Replace(Replace(std::string(c_quadGltf), material, R"("materials": [ { "normalTexture": { "index": 0 } } ])"),
			R"("POSITION": 0, "TEXCOORD_0": 1)", R"("POSITION": 0)");
		CheckThrowsWith([&] { ConvertQuad(folder, withoutUvs); }, "its material has a normal texture, but it has no TEXCOORD_0",
			"a normal texture without texture coordinates");
	}

	void TestRejectedFiles()
	{
		const TemporaryFolder folder;
		ConvertQuad(folder, c_quadGltf);
		CheckThrowsWith([&] { MeshConverter::ConvertGltf(folder.path, "Models/Quad.glb"); }, "GLB files are not supported", "a GLB file");
		CheckThrowsWith([&] { MeshConverter::ConvertGltf(folder.path, "Models/Quad.bin"); }, "it does not have the extension .gltf",
			"a file that is not a .gltf file");
		CheckThrowsWith([&] { MeshConverter::ConvertGltf(folder.path, "Models/Missing.gltf"); }, "cannot read the file", "a missing file");
		CheckThrowsWith([&] { MeshConverter::ConvertGltf(folder.path, "../Quad.gltf"); }, "the asset path has the name", "a path out of the root");

		WriteText(folder.path / "Text.gltf", "not JSON");
		CheckThrowsWith([&] { MeshConverter::ConvertGltf(folder.path, "Text.gltf"); }, "Text.gltf", "a file that is not JSON names itself");
		WriteText(folder.path / "Large.gltf", std::string(Json::c_maxTextBytes + 1, ' '));
		CheckThrowsWith([&] { MeshConverter::ConvertGltf(folder.path, "Large.gltf"); }, "more than the limit of 8388608",
			"a file larger than JSON text can be");
	}

	void TestRejectedGltf()
	{
		const TemporaryFolder folder;
		// The file.
		CheckQuadRejected(folder, R"("version": "2.0")", R"("version": "1.0")", "asset.version: it is \"1.0\", but only glTF 2.0 is supported",
			"another version");
		CheckQuadRejected(folder, R"("version": "2.0")", R"("version": "2.0", "minVersion": "2.1")", "asset.minVersion", "a newer minimum version");
		CheckQuadRejected(folder, R"("scene": 0,)", R"("extensionsRequired": [ "KHR_draco_mesh_compression" ], "scene": 0,)",
			"needs the extension KHR_draco_mesh_compression", "a required extension");
		CheckQuadRejected(folder, R"("scene": 0,)", "", "scene: the file has no default scene", "no default scene");
		CheckQuadRejected(folder, R"("scenes": [ { "nodes": [ 0 ] } ])", R"("scenes": [ { "nodes": [] } ])", "scenes[0]: it has no triangles",
			"an empty scene");
		CheckQuadRejected(folder, R"("attributes": { "POSITION": 0, "TEXCOORD_0": 1 })", R"("attributes": { "TEXCOORD_0": 1 })",
			"scenes[0]: it has no triangles", "a primitive without positions is not drawn");

		// Nodes.
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])", R"("nodes": [ { "mesh": 0, "skin": 0 } ])", "nodes[0].skin: it is 0, but there are 0 skins", "a skin that is not there");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])", R"("nodes": [ { "mesh": 0, "children": [ 2 ] }, { "children": [ 2 ] }, {} ])",
			"nodes[2] is its own child or has another parent", "a node with two parents");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])", R"("nodes": [ { "mesh": 0, "children": [ 0 ] } ])",
			"nodes[0] is its own child or has another parent", "a node that is its own child");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])", R"("nodes": [ { "mesh": 0, "children": [ 1 ] }, { "children": [ 0 ] } ])",
			"nodes[0] is not a root node", "a cycle of nodes");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])", R"("nodes": [ { "mesh": 0, "children": [ 5 ] } ])",
			"it is 5, but there are 1 nodes", "a child that is not there");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])",
			R"("nodes": [ { "mesh": 0, "matrix": [ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 ], "scale": [ 1, 1, 1 ] } ])",
			"it has both a matrix and translation, rotation or scale", "a matrix with translation, rotation or scale");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])",
			R"("nodes": [ { "mesh": 0, "matrix": [ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 2 ] } ])", "its fourth row is not 0, 0, 0, 1",
			"a projective matrix");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])", R"("nodes": [ { "mesh": 0, "rotation": [ 0, 0, 0, 0 ] } ])",
			"nodes[0].rotation: it is not a rotation", "a rotation of length 0");
		CheckQuadRejected(folder, R"("nodes": [ { "mesh": 0 } ])",
			R"("nodes": [ { "mesh": 0, "translation": [ 3e38, 0, 0 ], "scale": [ 3e38, 1, 1 ] } ])", "is not finite in the space of the scene",
			"a position that the transform takes past the float range");

		// Primitives and materials.
		CheckQuadRejected(folder, R"("indices": 2, "material": 0 })", R"("indices": 2, "material": 0, "mode": 1 })",
			"the mode is 1, but only triangles (4) are supported", "lines");
		CheckQuadRejected(folder, R"("POSITION": 0, "TEXCOORD_0": 1)", R"("POSITION": 0)",
			"its material has a base color texture, but it has no TEXCOORD_0", "a texture without texture coordinates");
		CheckQuadRejected(folder, R"("indices": 2, )", "", "without indices it has 4 vertices, which is not a multiple of 3",
			"vertices without indices that do not make triangles");
		CheckQuadRejected(folder, R"("POSITION": 0, )", R"("POSITION": 9, )", "it is 9, but there are 3 accessors", "an accessor that is not there");
		CheckQuadRejected(folder, R"("indices": 2, "material": 0 })", R"("indices": 2, "material": 1 })", "it is 1, but there are 1 materials",
			"a material that is not there");
		CheckQuadRejected(folder, R"("baseColorTexture": { "index": 0 })", R"("baseColorTexture": { "index": 0, "texCoord": 1 })",
			"texCoord: only TEXCOORD_0 is supported", "another texture coordinate set");
		CheckQuadRejected(folder, R"([ 1, 0.5, 0.25, 1 ])", R"([ 1.5, 0.5, 0.25, 1 ])", "baseColorFactor: it is not four numbers from 0 to 1",
			"a base color above 1");
		CheckQuadRejected(folder, R"("textures": [ { "source": 0 } ])", R"("textures": [ {} ])", "textures[0]: it has no source image",
			"a texture without an image");

		// Images.
		CheckQuadRejected(folder, R"({ "uri": "Texture.png" })", R"({ "uri": "Texture.png", "mimeType": "image/jpeg" })",
			"the mimeType is \"image/jpeg\", but only PNG images are supported", "a JPEG image");
		CheckQuadRejected(folder, R"({ "uri": "Texture.png" })", R"({ "bufferView": 0, "mimeType": "image/png" })",
			"images in buffer views, as in GLB files, are not supported", "an image in a buffer view");
		CheckQuadRejected(folder, R"("uri": "Texture.png")", R"("uri": "Wide.png")", "the image is 4097 x 1 pixels",
			"an image wider than a texture can be");
		CheckQuadRejected(folder, R"("uri": "Texture.png")", R"("uri": "Text.png")", "images[0]: ", "a file that is not a PNG image");
		CheckQuadRejected(folder, R"("uri": "Texture.png")", R"("uri": "Missing.png")", "Missing.png: cannot read it", "a missing image");
		CheckQuadRejected(folder, R"("uri": "Texture.png")", R"("uri": "Texture.image")", "images[0]: \"Models/Texture.image\" does not have the extension .png",
			"an image with another extension");

		// Samplers.
		const std::string_view texture = R"("textures": [ { "source": 0 } ])";
		CheckQuadRejected(folder, texture, R"("textures": [ { "source": 0, "sampler": 1 } ], "samplers": [ {} ])", "it is 1, but there are 1 samplers",
			"a sampler that is not there");
		CheckQuadRejected(folder, texture, R"("textures": [ { "source": 0, "sampler": 0 } ], "samplers": [ { "wrapS": 33069 } ])",
			"samplers[0].wrapS: it is 33069 instead of 33071 (CLAMP_TO_EDGE), 33648 (MIRRORED_REPEAT) or 10497 (REPEAT)", "an unknown wrap along u");
		CheckQuadRejected(folder, texture, R"("textures": [ { "source": 0, "sampler": 0 } ], "samplers": [ { "wrapT": "REPEAT" } ])",
			"samplers[0].wrapT: it is not an integer", "a wrap along v that is not a number");

		// Buffers and URIs.
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "data:application/octet-stream;base64,AAAA")", "data URIs are not supported",
			"a data URI");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "C:/Quad.bin")", "is not a relative path", "an absolute path");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "https://example.com/Quad.bin")", "is not a relative path", "a URL");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "../Quad.bin")", "names the asset path \"Models/../Quad.bin\"",
			"a path out of the folder");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "/Quad.bin")", "names the asset path", "a path from the root");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "Quad\\.bin")", "names the asset path", "a backslash");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "%2E%2E/Quad.bin")", "names the asset path \"Models/../Quad.bin\"",
			"an encoded path out of the folder");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "Quad.bin?v=1")", "has a query or a fragment", "a query");
		CheckQuadRejected(folder, R"("uri": "Quad.bin")", R"("uri": "Quad%2.bin")", "has a '%' without two hexadecimal digits after it",
			"a broken percent encoding");
		CheckQuadRejected(folder, R"({ "uri": "Quad.bin", "byteLength": 92 })", R"({ "byteLength": 92 })", "it has no uri", "a GLB buffer");
		CheckQuadRejected(folder, R"("byteLength": 92 })", R"("byteLength": 1073741825 })", "more than the limit of 1073741824 bytes",
			"a buffer larger than the limit");

		// Accessors and buffer views.
		CheckQuadRejected(folder, R"("count": 4, "type": "VEC3" })", R"("count": 4, "type": "VEC3", "sparse": { "count": 1,
			"indices": { "bufferView": 2, "componentType": 5123 }, "values": { "bufferView": 0 } } })", "sparse accessors are not supported",
			"a sparse accessor");
		CheckQuadRejected(folder, R"("count": 4, "type": "VEC3")", R"("count": 5, "type": "VEC3")", "its 5 elements reach past the end of bufferViews[0]",
			"an accessor past its buffer view");
		CheckQuadRejected(folder, R"("count": 4, "type": "VEC3")", R"("count": 4194305, "type": "VEC3")", "it is not an integer from 1 to 4194304",
			"more vertices than a mesh can have");
		CheckQuadRejected(folder, R"("byteOffset": 80, "byteLength": 12 })", R"("byteOffset": 80, "byteLength": 16 })",
			"bufferViews[2]: it reaches past the end of buffers[0], which has 92 bytes", "a buffer view past its buffer");
		CheckQuadRejected(folder, R"({ "bufferView": 2, "componentType": 5123,)", R"({ "bufferView": 2, "byteOffset": 1, "componentType": 5123,)",
			"its data does not start at a multiple of 2 bytes", "misaligned indices");
		CheckQuadRejected(folder, R"({ "bufferView": 0, "componentType": 5126,)", R"({ "bufferView": 0, "byteOffset": 2, "componentType": 5126,)",
			"its data does not start at a multiple of 4 bytes", "a misaligned vertex attribute");
		CheckQuadRejected(folder, R"("byteOffset": 80, "byteLength": 12 })", R"("byteOffset": 80, "byteLength": 12, "byteStride": 4 })",
			"it has a byteStride, which only buffer views of vertex attributes can have", "a stride on indices");
		CheckQuadRejected(folder, R"("byteOffset": 0, "byteLength": 48 })", R"("byteOffset": 0, "byteLength": 48, "byteStride": 14 })",
			"the byteStride 14 is not a multiple of 4", "a stride that is not a multiple of 4");
		CheckQuadRejected(folder, R"("byteOffset": 0, "byteLength": 48 })", R"("byteOffset": 0, "byteLength": 48, "byteStride": 256 })",
			"it is not an integer from 4 to 252", "a stride above 252");
		CheckQuadRejected(folder, R"("count": 4, "type": "VEC3")", R"("count": 4, "type": "VEC2")", "the type is VEC2 instead of VEC3",
			"positions of another type");
		CheckQuadRejected(folder, R"("componentType": 5126, "count": 4, "type": "VEC2")", R"("componentType": 5121, "count": 4, "type": "VEC2")",
			"it is not normalized, which it has to be", "texture coordinates in bytes that are not normalized");
		CheckQuadRejected(folder, R"("componentType": 5123, "count": 6)", R"("componentType": 5123, "normalized": true, "count": 6)",
			"it is normalized, which it cannot be", "normalized indices");
		CheckQuadRejected(folder, R"("componentType": 5123, "count": 6)", R"("componentType": 5126, "count": 6)",
			"the componentType 5126 is not one that it can have", "indices that are floats");
		CheckQuadRejected(folder, R"("count": 6, "type": "SCALAR")", R"("count": 5, "type": "SCALAR")", "it has 5 indices, which is not a multiple of 3",
			"indices that do not make triangles");

		// Values in the buffer.
		const auto rejectBuffer = [&](const QuadBuffer& quad, std::string_view fragment, const std::string& expectation,
			const std::source_location& location = std::source_location::current())
		{
			CheckThrowsWith([&] { ConvertQuad(folder, c_quadGltf, quad.Bytes()); }, fragment, expectation, location);
		};
		QuadBuffer quad;
		quad.positions[3] = std::numeric_limits<float>::quiet_NaN();
		rejectBuffer(quad, "POSITION (accessors[0]): element 1 is not finite", "a position that is not a number");
		quad = {};
		quad.positions[5] = std::numeric_limits<float>::infinity();
		rejectBuffer(quad, "element 1 is not finite", "an infinite position");
		quad = {};
		quad.uvs[0] = 1.5f;
		quad.uvs[3] = -0.5f;
		const MeshData repeated = ConvertQuad(folder, c_quadGltf, quad.Bytes()).mesh;
		Check(repeated.vertices[0].uv.x == 1.5f && repeated.vertices[1].uv.y == -0.5f, "texture coordinates outside 0 to 1 stay as they are");
		quad = {};
		quad.uvs[0] = std::numeric_limits<float>::quiet_NaN();
		rejectBuffer(quad, "TEXCOORD_0 (accessors[1]): element 0 is not finite", "a texture coordinate that is not a number");
		quad = {};
		quad.uvs[3] = -std::numeric_limits<float>::infinity();
		rejectBuffer(quad, "TEXCOORD_0 (accessors[1]): element 1 is not finite", "an infinite texture coordinate");
		quad = {};
		quad.indices[5] = 4;
		rejectBuffer(quad, "indices (accessors[2]): element 5 is 4, which is not below the 4 vertices", "an index past the vertices");
		std::vector<std::byte> shortBuffer = QuadBuffer().Bytes();
		shortBuffer.pop_back();
		CheckThrowsWith([&] { ConvertQuad(folder, c_quadGltf, shortBuffer); }, "has 91 bytes, fewer than the 92 of byteLength", "a short buffer file");

		// 256 vertices at the origin from an accessor without a buffer view, so that the index 255 is one of them but also the largest
		// value of its type, which restarts strips in the graphics APIs and so cannot be an index.
		std::string restart = Replace(std::string(c_quadGltf), R"("attributes": { "POSITION": 0, "TEXCOORD_0": 1 }, "indices": 2, "material": 0)",
			R"("attributes": { "POSITION": 3 }, "indices": 4)");
		restart = Replace(restart, R"({ "bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR" })",
			R"({ "bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR" },
		{ "componentType": 5126, "count": 256, "type": "VEC3" },
		{ "bufferView": 3, "componentType": 5121, "count": 3, "type": "SCALAR" })");
		restart = Replace(restart, R"({ "buffer": 0, "byteOffset": 80, "byteLength": 12 })",
			R"({ "buffer": 0, "byteOffset": 80, "byteLength": 12 }, { "buffer": 0, "byteOffset": 80, "byteLength": 3 })");
		quad = {};
		quad.indices[0] = 1;
		quad.indices[1] = 2;
		Check(ConvertQuad(folder, restart, quad.Bytes()).mesh.vertices.size() == 256, "an accessor without a buffer view has its elements");
		quad.indices[0] = UINT8_MAX;
		CheckThrowsWith([&] { ConvertQuad(folder, restart, quad.Bytes()); }, "element 0 is 255, which is not below the 256 vertices or is the largest "
			"value of its type", "the restart index of bytes");
	}

	// ---------------------------------------------------------------------------------------------------------------- Skins

	constexpr Math::Matrix4x4 c_identity = { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f },
		{ 0.0f, 0.0f, 0.0f, 1.0f } } };
	constexpr Math::Quaternion c_noTurn = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr Math::Vector3 c_unitScale = { 1.0f, 1.0f, 1.0f };

	bool Equal(const Math::Vector3& a, const Math::Vector3& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z;
	}

	bool Near(const Math::Matrix4x4& a, const Math::Matrix4x4& b)
	{
		for (int row = 0; row < 4; row++)
		{
			for (int column = 0; column < 4; column++)
			{
				if (std::abs(a.m[row][column] - b.m[row][column]) > c_tolerance)
				{
					return false;
				}
			}
		}
		return true;
	}

	// The small quad with a skeleton of two joints, the second below the first, and the skin of each vertex.
	MeshData SkinnedMesh()
	{
		MeshData mesh = SmallMesh();
		mesh.skeleton.rootParent = Math::Translation({ 0.0f, 0.0f, 2.0f });
		mesh.skeleton.joints = {
			{ "Root", Meshes::c_noParent, { { 0.0f, 0.0f, 0.0f }, c_noTurn, c_unitScale }, c_identity },
			{ "Tip", 0, { { 0.0f, 1.0f, 0.0f }, c_noTurn, { 2.0f, 2.0f, 2.0f } }, Math::Translation({ 0.0f, -1.0f, -2.0f }) },
		};
		mesh.skin = {
			{ Meshes::PackJoints(0, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } },
			{ Meshes::PackJoints(0, 1, 0, 0), { 0.5f, 0.5f, 0.0f, 0.0f } },
			{ Meshes::PackJoints(1, 0, 0, 0), { 1.0f, 0.0f, 0.0f, 0.0f } },
			{ Meshes::PackJoints(1, 0, 1, 0), { 0.25f, 0.25f, 0.25f, 0.25f } },
		};
		return mesh;
	}

	void TestSkinnedMeshFile()
	{
		const MeshData mesh = SkinnedMesh();
		const std::vector<std::byte> data = Meshes::SaveMesh(mesh);
		const MeshData loaded = Meshes::LoadMesh(data);
		Check(Meshes::SaveMesh(loaded) == data, "a skinned mesh saves and loads the same");
		const std::vector<Meshes::Joint>& joints = loaded.skeleton.joints;
		Check(joints.size() == 2 && joints[0].name == "Root" && joints[0].parent == Meshes::c_noParent && joints[1].name == "Tip" &&
			joints[1].parent == 0 && Equal(joints[1].bind.translation, { 0.0f, 1.0f, 0.0f }) && Equal(joints[1].bind.scale, { 2.0f, 2.0f, 2.0f }) &&
			joints[1].bind.rotation.w == 1.0f && Near(joints[1].inverseBind, mesh.skeleton.joints[1].inverseBind) &&
			Near(loaded.skeleton.rootParent, mesh.skeleton.rootParent), "every part of a skeleton loads");
		Check(loaded.skin.size() == 4 && loaded.skin[3].joints == mesh.skin[3].joints && loaded.skin[1].weights == mesh.skin[1].weights,
			"the skin of every vertex loads");
		const MeshData staticMesh = Meshes::LoadMesh(Meshes::SaveMesh(SmallMesh()));
		Check(staticMesh.skeleton.joints.empty() && staticMesh.skin.empty(), "a static mesh loads without a skeleton and a skin");

		const std::span<const std::byte> bytes = data;
		size_t truncationsLoaded = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			try
			{
				Meshes::LoadMesh(bytes.first(size));
				truncationsLoaded++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(truncationsLoaded == 0, std::format("{} of the {} shortened skinned meshes load", truncationsLoaded, data.size()));
		std::vector<std::byte> longer = data;
		longer.push_back(std::byte{ 0 });
		CheckThrowsWith([&] { Meshes::LoadMesh(longer); }, "1 bytes follow the last submesh", "a longer skinned mesh");

		std::mt19937 random(c_seed);
		int loadedCount = 0;
		int rejected = 0;
		int invalid = 0;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			try
			{
				const MeshData corrupted = Meshes::LoadMesh(Corrupt(data, random));
				loadedCount++;
				try
				{
					Meshes::SaveMesh(corrupted);
				}
				catch (const std::runtime_error&)
				{
					invalid++;
				}
			}
			catch (const std::runtime_error&)
			{
				rejected++;
			}
		}
		Check(loadedCount + rejected == c_corruptions && rejected > 0,
			std::format("corrupted skinned meshes load ({}) or are rejected ({})", loadedCount, rejected));
		Check(invalid == 0, std::format("{} corrupted skinned meshes load that break a rule", invalid));
	}

	// SaveMesh rejects a skinned mesh that the change breaks.
	template <typename TChange>
	void CheckSkinRejected(TChange change, std::string_view fragment, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		MeshData mesh = SkinnedMesh();
		change(mesh);
		CheckThrowsWith([&] { Meshes::SaveMesh(mesh); }, fragment, expectation, location);
	}

	void TestSkinRules()
	{
		CheckSkinRejected([](MeshData& mesh) { mesh.skin[1].joints = Meshes::PackJoints(0, 2, 0, 0); },
			"skin vertices[1]: the joint 2 is not below the 2 joints", "a joint index outside the skeleton");
		CheckSkinRejected([](MeshData& mesh) { mesh.skin[2].weights = { 0.5f, 0.25f, 0.0f, 0.0f }; },
			"skin vertices[2]: the weights add up to 0.75 instead of 1", "weights that do not add up to 1");
		CheckSkinRejected([](MeshData& mesh) { mesh.skin[0].weights = { 1.5f, -0.5f, 0.0f, 0.0f }; }, "the weight 1.5 is not from 0 to 1",
			"a weight above 1");
		CheckSkinRejected([](MeshData& mesh) { mesh.skin[0].weights[3] = std::numeric_limits<float>::quiet_NaN(); }, "skin vertices[0]: the weight nan",
			"a weight that is not a number");
		CheckSkinRejected([](MeshData& mesh) { mesh.skin.pop_back(); }, "it has 3 skin vertices for 4 vertices and 2 joints",
			"fewer skin vertices than vertices");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints.clear(); }, "it has 4 skin vertices for 4 vertices and 0 joints",
			"a skin without joints");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints.resize(Meshes::c_maxJoints + 1, mesh.skeleton.joints[0]); },
			std::format("it has {} joints, more than the limit of {}", Meshes::c_maxJoints + 1, Meshes::c_maxJoints), "more joints than the limit");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[1].name = "Root"; }, "joints[1]: joints[0] has the name \"Root\" too",
			"two joints of one name");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[1].name.clear(); }, "joints[1]: the name has 0 bytes instead of 1 to 256",
			"a joint without a name");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[1].name = std::string(Meshes::c_maxJointNameBytes + 1, 'a'); },
			"the name has 257 bytes", "a long joint name");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[1].parent = 1; }, "joints[1]: the parent 1 is not a joint before it",
			"a joint that is its own parent");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[0].parent = 1; }, "joints[0]: the parent 1 is not a joint before it",
			"a parent after its child");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[1].bind.rotation = { 0.0f, 0.0f, 0.0f, 2.0f }; },
			"joints[1]: the bind pose is not finite or its rotation does not have the length 1", "a bind rotation that is not a rotation");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[0].bind.translation.y = std::numeric_limits<float>::infinity(); },
			"joints[0]: the bind pose is not finite", "an infinite bind translation");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.joints[1].inverseBind.m[2][3] = 1.0f; },
			"joints[1]: the fourth column of the inverse bind matrix is not 0, 0, 0, 1", "an inverse bind matrix with a projection");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.rootParent.m[3][3] = 0.0f; },
			"the skeleton: the fourth column of the root parent matrix is not 0, 0, 0, 1", "a root parent matrix with a projection");
		CheckSkinRejected([](MeshData& mesh) { mesh.skeleton.rootParent.m[1][1] = std::numeric_limits<float>::quiet_NaN(); },
			"the root parent matrix is not finite", "a root parent matrix that is not a number");

		std::vector<std::byte> data = Meshes::SaveMesh(SkinnedMesh());
		constexpr size_t c_jointCountOffset = 4 + 6 * sizeof(uint32_t);	// After the magic, the version and five counts.
		const uint32_t tooMany = Meshes::c_maxJoints + 1;
		std::memcpy(data.data() + c_jointCountOffset, &tooMany, sizeof(tooMany));
		CheckThrowsWith([&] { Meshes::LoadMesh(data); }, std::format("it has {} joints, more than the limit of {}", tooMany, Meshes::c_maxJoints),
			"a joint count above the limit in the data");
	}

	// The joint matrices of a skeleton in a pose, against values worked out by hand: a half turn about z maps (x, y, z) to
	// (-x, -y, z) in either handedness.
	void TestJointMatrices()
	{
		Meshes::Skeleton skeleton;
		skeleton.rootParent = Math::Translation({ 0.0f, 1.0f, 0.0f });
		skeleton.joints = {
			{ "Root", Meshes::c_noParent, {}, Math::Translation({ -1.0f, -1.0f, 0.0f }) },
			{ "Tip", 0, {}, c_identity },
		};
		const std::array<Meshes::JointPose, 2> poses = { {
			{ { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, c_unitScale },
			{ { 0.0f, 2.0f, 0.0f }, c_noTurn, { 2.0f, 2.0f, 2.0f } },
		} };
		std::array<Math::Matrix4x4, 2> matrices;
		Meshes::ComputeJointMatrices(skeleton, poses, matrices);

		// Root: the inverse bind moves by (-1, -1, 0), the half turn, the pose moves by (1, 0, 0) and the root parent by (0, 1, 0).
		Check(Near(Math::TransformPoint({ 0.0f, 0.0f, 0.0f }, matrices[0]), { 2.0f, 2.0f, 0.0f }) &&
			Near(Math::TransformPoint({ 1.0f, 0.0f, 3.0f }, matrices[0]), { 1.0f, 2.0f, 3.0f }), "the joint matrix of a root joint");
		// Tip: scaled by 2, moved by (0, 2, 0), then the global transform of Root: (1 - 2x, -1 - 2y, 2z).
		Check(Near(Math::TransformPoint({ 0.0f, 0.0f, 0.0f }, matrices[1]), { 1.0f, -1.0f, 0.0f }) &&
			Near(Math::TransformPoint({ 1.0f, 1.0f, 1.0f }, matrices[1]), { -1.0f, -3.0f, 2.0f }), "the joint matrix of a child joint");
		Check(Meshes::FindJoint(skeleton, "Tip") == 1u && !Meshes::FindJoint(skeleton, "Missing"), "a joint is found by its name");
	}

	// The buffer of c_skinnedGltf: the quad with indices and the skin of each vertex, two inverse bind matrices, keys, and the quad
	// without indices, two triangles of three vertices, with the skin of each of them.
	struct SkinBuffer
	{
		std::array<float, 12> positions = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };
		std::array<uint16_t, 6> indices = { 0, 1, 2, 0, 2, 3 };
		std::array<uint8_t, 16> joints = { 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0 };
		std::array<float, 16> weights = { 1.0f, 0.0f, 0.0f, 0.0f, 2.0f, 2.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.25f, 0.75f, 0.0f, 0.0f };
		// Column by column: Child moves by (-1, -1, -5) and Root by (-1, 0, -5).
		std::array<float, 32> inverseBinds = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, -1.0f, -1.0f, -5.0f, 1.0f,
			1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, -1.0f, 0.0f, -5.0f, 1.0f };
		std::array<float, 2> times = { 0.0f, 2.0f };
		std::array<float, 6> translations = { 1.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f };
		std::array<float, 8> rotations = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };
		std::array<float, 18> cubic = { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f };
		std::array<float, 18> unindexedPositions = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f,
			0.0f, 1.0f, 0.0f };
		std::array<uint8_t, 24> unindexedJoints = { 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0 };
		std::array<float, 24> unindexedWeights = { 1.0f, 0.0f, 0.0f, 0.0f, 2.0f, 2.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
			1.0f, 0.0f, 0.0f, 0.0f, 0.25f, 0.75f, 0.0f, 0.0f };

		std::vector<std::byte> Bytes() const
		{
			std::vector<std::byte> data;
			Append(data, std::span<const float>(positions));
			Append(data, std::span<const uint16_t>(indices));
			Append(data, std::span<const uint8_t>(joints));
			Append(data, std::span<const float>(weights));
			Append(data, std::span<const float>(inverseBinds));
			Append(data, std::span<const float>(times));
			Append(data, std::span<const float>(translations));
			Append(data, std::span<const float>(rotations));
			Append(data, std::span<const float>(cubic));
			Append(data, std::span<const float>(unindexedPositions));
			Append(data, std::span<const uint8_t>(unindexedJoints));
			Append(data, std::span<const float>(unindexedWeights));
			return data;
		}
	};

	// The skin lists Child before its parent Root, Root hangs from the node Armature, which is not a joint, and the transform of
	// the node of the mesh is ignored.
	constexpr std::string_view c_skinnedGltf = R"({
	"asset": { "version": "2.0" },
	"scene": 0,
	"scenes": [ { "nodes": [ 0, 1 ] } ],
	"nodes": [
		{ "name": "Armature", "translation": [ 0, 0, 5 ], "children": [ 3 ] },
		{ "name": "Body", "mesh": 0, "skin": 0, "translation": [ 100, 0, 0 ] },
		{ "name": "Child", "translation": [ 0, 1, 0 ] },
		{ "name": "Root", "translation": [ 1, 0, 0 ], "children": [ 2 ] }
	],
	"meshes": [ { "primitives": [ { "attributes": { "POSITION": 0, "JOINTS_0": 2, "WEIGHTS_0": 3 }, "indices": 1 } ] } ],
	"skins": [ { "joints": [ 2, 3 ], "inverseBindMatrices": 4 } ],
	"animations": [
		{
			"name": "Move",
			"channels": [ { "sampler": 0, "target": { "node": 3, "path": "translation" } }, { "sampler": 1, "target": { "node": 2, "path": "rotation" } } ],
			"samplers": [ { "input": 5, "output": 6 }, { "input": 5, "output": 7, "interpolation": "STEP" } ]
		},
		{
			"name": "Spline",
			"channels": [ { "sampler": 0, "target": { "node": 2, "path": "translation" } } ],
			"samplers": [ { "input": 5, "output": 8, "interpolation": "CUBICSPLINE" } ]
		}
	],
	"accessors": [
		{ "bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3" },
		{ "bufferView": 1, "componentType": 5123, "count": 6, "type": "SCALAR" },
		{ "bufferView": 2, "componentType": 5121, "count": 4, "type": "VEC4" },
		{ "bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC4" },
		{ "bufferView": 4, "componentType": 5126, "count": 2, "type": "MAT4" },
		{ "bufferView": 5, "componentType": 5126, "count": 2, "type": "SCALAR" },
		{ "bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC3" },
		{ "bufferView": 7, "componentType": 5126, "count": 2, "type": "VEC4" },
		{ "bufferView": 8, "componentType": 5126, "count": 6, "type": "VEC3" },
		{ "bufferView": 9, "componentType": 5126, "count": 6, "type": "VEC3" },
		{ "bufferView": 10, "componentType": 5121, "count": 6, "type": "VEC4" },
		{ "bufferView": 11, "componentType": 5126, "count": 6, "type": "VEC4" }
	],
	"bufferViews": [
		{ "buffer": 0, "byteOffset": 0, "byteLength": 48 },
		{ "buffer": 0, "byteOffset": 48, "byteLength": 12 },
		{ "buffer": 0, "byteOffset": 60, "byteLength": 16 },
		{ "buffer": 0, "byteOffset": 76, "byteLength": 64 },
		{ "buffer": 0, "byteOffset": 140, "byteLength": 128 },
		{ "buffer": 0, "byteOffset": 268, "byteLength": 8 },
		{ "buffer": 0, "byteOffset": 276, "byteLength": 24 },
		{ "buffer": 0, "byteOffset": 300, "byteLength": 32 },
		{ "buffer": 0, "byteOffset": 332, "byteLength": 72 },
		{ "buffer": 0, "byteOffset": 404, "byteLength": 72 },
		{ "buffer": 0, "byteOffset": 476, "byteLength": 24 },
		{ "buffer": 0, "byteOffset": 500, "byteLength": 96 }
	],
	"buffers": [ { "uri": "Skinned.bin", "byteLength": 596 } ]
})";

	ConvertedMesh ConvertSkinned(const TemporaryFolder& folder, std::string_view text, const SkinBuffer& buffer = {})
	{
		const std::filesystem::path models = folder.path / "Models";
		WriteText(models / "Skinned.gltf", text);
		WriteFile(models / "Skinned.bin", buffer.Bytes());
		return MeshConverter::ConvertGltf(folder.path, "Models/Skinned.gltf");
	}

	// The skinned file with one replacement in its text (none if `from` is empty) and the buffer is rejected.
	void CheckSkinnedRejected(const TemporaryFolder& folder, std::string_view from, std::string_view to, std::string_view fragment,
		const std::string& expectation, const SkinBuffer& buffer = {}, const std::source_location& location = std::source_location::current())
	{
		const std::string text = from.empty() ? std::string(c_skinnedGltf) : Replace(std::string(c_skinnedGltf), from, to);
		CheckThrowsWith([&] { ConvertSkinned(folder, text, buffer); }, fragment, expectation, location);
	}

	bool SkinIs(const Meshes::SkinVertex& skin, uint32_t joints, const std::array<float, Meshes::c_jointsPerVertex>& weights)
	{
		return skin.joints == joints && skin.weights == weights;
	}

	void TestConvertSkin()
	{
		const TemporaryFolder folder;
		const ConvertedMesh converted = ConvertSkinned(folder, c_skinnedGltf);
		const MeshData& mesh = converted.mesh;
		const SkinBuffer buffer;
		bool sameVertices = mesh.vertices.size() == 4;
		for (size_t i = 0; sameVertices && i < mesh.vertices.size(); i++)
		{
			sameVertices = Near(mesh.vertices[i].position, { buffer.positions[3 * i], buffer.positions[3 * i + 1], buffer.positions[3 * i + 2] });
		}
		Check(sameVertices, "a skinned mesh stays in its own space, without the transform of its node");
		Check(TrianglesOf(mesh) == std::vector<Triangle>{ { 0, 2, 1 }, { 0, 3, 2 } }, "the triangles of a skinned mesh are reversed");

		const Meshes::Skeleton& skeleton = mesh.skeleton;
		Check(skeleton.joints.size() == 2 && skeleton.joints[0].name == "Root" && skeleton.joints[0].parent == Meshes::c_noParent &&
			skeleton.joints[1].name == "Child" && skeleton.joints[1].parent == 0, "the joints are sorted with parents first");
		Check(skeleton.joints.size() == 2 && Equal(skeleton.joints[0].bind.translation, { 1.0f, 0.0f, 0.0f }) &&
			Equal(skeleton.joints[1].bind.translation, { 0.0f, 1.0f, 0.0f }) && Equal(skeleton.joints[1].bind.scale, c_unitScale) &&
			skeleton.joints[1].bind.rotation.w == 1.0f, "each joint has the translation, rotation and scale of its node");
		Check(skeleton.joints.size() == 2 && Near(skeleton.joints[0].inverseBind, Math::Translation({ -1.0f, 0.0f, -5.0f })) &&
			Near(skeleton.joints[1].inverseBind, Math::Translation({ -1.0f, -1.0f, -5.0f })), "the inverse bind matrices go with their joints");
		Check(Near(skeleton.rootParent, Math::Translation({ 0.0f, 0.0f, 5.0f })), "the node above the root joint is the root parent");
		if (skeleton.joints.size() == 2)
		{
			const std::array<Meshes::JointPose, 2> bind = { skeleton.joints[0].bind, skeleton.joints[1].bind };
			std::array<Math::Matrix4x4, 2> matrices;
			Meshes::ComputeJointMatrices(skeleton, bind, matrices);
			Check(Near(matrices[0], c_identity) && Near(matrices[1], c_identity),
				"the joint matrices of the bind pose are identity, with the transform of the node above the joints");
		}

		Check(mesh.skin.size() == 4 && SkinIs(mesh.skin[0], Meshes::PackJoints(1, 1, 1, 1), { 1.0f, 0.0f, 0.0f, 0.0f }) &&
			SkinIs(mesh.skin[1], Meshes::PackJoints(0, 1, 1, 1), { 0.5f, 0.5f, 0.0f, 0.0f }) &&
			SkinIs(mesh.skin[3], Meshes::PackJoints(1, 0, 1, 1), { 0.25f, 0.75f, 0.0f, 0.0f }),
			"the joints of each vertex are in the order of the skeleton and the weights add up to 1");

		Check(converted.clips.size() == 2 && converted.clips[0].assetPath == "Models/Skinned.Move.clip" &&
			converted.clips[1].assetPath == "Models/Skinned.Spline.clip", "each animation becomes a clip named after the file and the animation");
		if (converted.clips.size() == 2)
		{
			const Animation::SkeletonClipData& move = converted.clips[0].data;
			Check(move.length == 2.0f && move.looping && move.curves.size() == 2, "a clip is as long as its last key and loops");
			Check(move.curves.size() == 2 && move.curves[0].joint == "Root" && move.curves[0].channel == Animation::TransformChannel::Position &&
				move.curves[0].interpolation == Animation::Interpolation::Linear && move.curves[0].times == std::vector<float>{ 0.0f, 2.0f } &&
				move.curves[0].values == std::vector<float>(buffer.translations.begin(), buffer.translations.end()),
				"the keys of a translation stay as they are");
			Check(move.curves.size() == 2 && move.curves[1].joint == "Child" && move.curves[1].channel == Animation::TransformChannel::Rotation &&
				move.curves[1].interpolation == Animation::Interpolation::Step &&
				move.curves[1].values == std::vector<float>(buffer.rotations.begin(), buffer.rotations.end()), "and so do those of a rotation, stepped");
			const Animation::SkeletonClipData& spline = converted.clips[1].data;
			Check(spline.curves.size() == 1 && spline.curves[0].interpolation == Animation::Interpolation::CubicSpline &&
				spline.curves[0].values == std::vector<float>(buffer.cubic.begin(), buffer.cubic.end()), "a cubic spline keeps its tangents");
		}

		const std::filesystem::path output = folder.path / "Output";
		MeshConverter::WriteConverted(converted, output, "Models/Skinned.mesh");
		Check(Meshes::SaveMesh(Meshes::LoadMeshFile(output / "Models" / "Skinned.mesh")) == Meshes::SaveMesh(mesh), "the skinned mesh file is written");
		Check(converted.clips.size() == 2 && ReadFile(output / "Models" / "Skinned.Move.clip") == Animation::SaveSkeletonClip(converted.clips[0].data),
			"the clip files are written");
		size_t files = 0;
		for ([[maybe_unused]] const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(output / "Models"))
		{
			files++;
		}
		Check(files == 3, "no temporary clip file stays");

		const std::string unindexed = Replace(std::string(c_skinnedGltf), R"("attributes": { "POSITION": 0, "JOINTS_0": 2, "WEIGHTS_0": 3 }, "indices": 1)",
			R"("attributes": { "POSITION": 9, "JOINTS_0": 10, "WEIGHTS_0": 11 })");
		const MeshData shared = ConvertSkinned(folder, unindexed).mesh;
		Check(shared.vertices.size() == 4 && shared.skin.size() == 4, "copies of a vertex without indices go when their skin is the same");
		SkinBuffer apart;
		apart.unindexedWeights[12] = 0.5f;
		apart.unindexedWeights[13] = 0.5f;
		const MeshData separate = ConvertSkinned(folder, unindexed, apart).mesh;
		Check(separate.vertices.size() == 5 && separate.skin.size() == 5, "and stay when their skin differs");
		Check(ConvertSkinned(folder, Replace(std::string(c_skinnedGltf), R"({ "node": 2, "path": "rotation" })", R"({ "path": "rotation" })"))
			.clips[0].data.curves.size() == 1, "a channel without a node is ignored");
	}

	void TestRejectedSkins()
	{
		const TemporaryFolder folder;
		const std::string_view root = R"({ "name": "Root", "translation": [ 1, 0, 0 ], "children": [ 2 ] })";
		const std::string withQuad = Replace(std::string(c_skinnedGltf), root, std::string(root) + R"(, { "mesh": 0 })");
		CheckThrowsWith([&] { ConvertSkinned(folder, Replace(withQuad, R"("nodes": [ 0, 1 ])", R"("nodes": [ 0, 1, 4 ])")); },
			"it has a skin, so it has to be the only node of the scene with a mesh, but there are 2", "a skinned mesh with another mesh");
		CheckSkinnedRejected(folder, R"({ "name": "Armature", "translation")", R"({ "name": "Armature", "skin": 0, "translation")",
			"nodes[0]: it has a skin but no mesh", "a skin without a mesh");
		CheckSkinnedRejected(folder, R"("skin": 0, "translation")", R"("skin": 1, "translation")", "nodes[1].skin: it is 1, but there are 1 skins",
			"a skin that is not there");
		CheckSkinnedRejected(folder, R"("nodes": [ 0, 1 ])", R"("nodes": [ 1 ])", "skins[0].joints[0]: nodes[2] is not in the default scene",
			"a joint outside the scene");
		CheckSkinnedRejected(folder, R"("joints": [ 2, 3 ])", R"("joints": [ 2, 2 ])", "skins[0].joints[1]: nodes[2] is a joint already",
			"a node that is a joint twice");
		CheckSkinnedRejected(folder, R"("joints": [ 2, 3 ])", R"("joints": [ ])", "skins[0]: it has no joints", "a skin without joints");
		std::string manyJoints = R"("joints": [ 2)";
		for (uint32_t i = 1; i <= Meshes::c_maxJoints; i++)
		{
			manyJoints += ", 3";
		}
		CheckSkinnedRejected(folder, R"("joints": [ 2, 3 ])", manyJoints + " ]",
			std::format("skins[0].joints: it has {} joints, more than the limit of {}", Meshes::c_maxJoints + 1, Meshes::c_maxJoints),
			"more joints than the limit");
		const std::string apart = Replace(Replace(std::string(c_skinnedGltf), R"("translation": [ 1, 0, 0 ], "children": [ 2 ])", R"("translation": [ 1, 0, 0 ])"),
			R"("skin": 0, "translation": [ 100, 0, 0 ])", R"("skin": 0, "translation": [ 100, 0, 0 ], "children": [ 2 ])");
		CheckThrowsWith([&] { ConvertSkinned(folder, apart); }, "but they have different parents, so the joints are not one tree",
			"joints that hang from different nodes");
		CheckSkinnedRejected(folder, R"({ "name": "Child", )", "{ ", "nodes[2]: it is a joint, which needs a name", "a joint without a name");
		CheckSkinnedRejected(folder, R"("name": "Child")", R"("name": "Root")", "nodes[2]: it is a joint, whose name \"Root\" another joint has",
			"two joints of one name");
		CheckSkinnedRejected(folder, R"({ "name": "Child", "translation": [ 0, 1, 0 ] })",
			R"({ "name": "Child", "matrix": [ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1 ] })", "nodes[2]: it is a joint with a matrix",
			"a joint with a matrix");
		CheckSkinnedRejected(folder, R"({ "bufferView": 4, "componentType": 5126, "count": 2, "type": "MAT4" })",
			R"({ "bufferView": 4, "componentType": 5126, "count": 1, "type": "MAT4" })", "it has 1 matrices for 2 joints",
			"fewer inverse bind matrices than joints");
		SkinBuffer projection;
		projection.inverseBinds[19] = 1.0f;
		CheckSkinnedRejected(folder, "", "", "element 1 has a fourth row that is not 0, 0, 0, 1", "an inverse bind matrix with a projection", projection);

		// The skin of the vertices.
		CheckSkinnedRejected(folder, R"("JOINTS_0": 2, "WEIGHTS_0": 3 }, "indices": 1)", R"("JOINTS_0": 2 }, "indices": 1)",
			"the mesh has a skin, but it does not have both JOINTS_0 and WEIGHTS_0", "a skinned primitive without weights");
		CheckSkinnedRejected(folder, R"("WEIGHTS_0": 3 }, "indices": 1)", R"("WEIGHTS_0": 3, "JOINTS_1": 2, "WEIGHTS_1": 3 }, "indices": 1)",
			"only 4 joints per vertex are supported", "more joints per vertex");
		CheckSkinnedRejected(folder, R"({ "bufferView": 2, "componentType": 5121, "count": 4, "type": "VEC4" })",
			R"({ "bufferView": 2, "componentType": 5121, "count": 4, "type": "VEC4", "normalized": true })", "it is normalized, which it cannot be",
			"normalized joint indices");
		CheckSkinnedRejected(folder, R"({ "bufferView": 2, "componentType": 5121, "count": 4, "type": "VEC4" })",
			R"({ "bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC4" })", "the componentType 5126 is not one that it can have",
			"joint indices of floats");
		CheckSkinnedRejected(folder, R"({ "bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC4" })",
			R"({ "bufferView": 3, "componentType": 5121, "count": 4, "type": "VEC4" })", "it is not normalized, which it has to be",
			"weights of bytes that are not normalized");
		CheckSkinnedRejected(folder, R"({ "bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC4" })",
			R"({ "bufferView": 3, "componentType": 5126, "count": 3, "type": "VEC4" })", "WEIGHTS_0 3 for 4 positions",
			"fewer weights than positions");
		SkinBuffer outside;
		outside.joints[4] = 2;
		CheckSkinnedRejected(folder, "", "", "element 1 has the joint 2, which is not below the 2 joints of the skin", "a joint index outside the skin",
			outside);
		SkinBuffer zero;
		zero.weights[8] = 0.0f;
		CheckSkinnedRejected(folder, "", "", "the weights of element 2 are all 0", "weights that are all 0", zero);
		SkinBuffer negative;
		negative.weights[1] = -0.5f;
		CheckSkinnedRejected(folder, "", "", "element 0 has the weight -0.5, which is not a finite number from 0", "a negative weight", negative);
		SkinBuffer infinite;
		infinite.weights[1] = std::numeric_limits<float>::infinity();
		CheckSkinnedRejected(folder, "", "", "element 0 has the weight inf", "an infinite weight", infinite);
	}

	void TestRejectedAnimations()
	{
		const TemporaryFolder folder;
		CheckSkinnedRejected(folder, R"({ "node": 2, "path": "rotation" })", R"({ "node": 2, "path": "weights" })",
			"it animates the weights of morph targets, which are not supported", "an animation of morph target weights");
		CheckSkinnedRejected(folder, R"({ "node": 2, "path": "rotation" })", R"({ "node": 2, "path": "pointer" })",
			"the path \"pointer\" is not translation, rotation, scale or weights", "a path that glTF does not have");
		CheckSkinnedRejected(folder, R"({ "node": 3, "path": "translation" })", R"({ "node": 0, "path": "translation" })",
			"animations[0].channels[0].target: nodes[0] is not a joint of the skin, but clips animate only joints",
			"an animation of a node that is not a joint");
		CheckSkinnedRejected(folder, R"({ "node": 2, "path": "rotation" })", R"({ "node": 3, "path": "translation" })",
			"nodes[3] has another channel of translation in this animation", "two channels of one target");
		CheckSkinnedRejected(folder, R"({ "sampler": 1, "target")", R"({ "sampler": 5, "target")",
			"animations[0].samplers[5]: the animation does not have this sampler", "a sampler that is not there");
		CheckSkinnedRejected(folder, R"("channels": [ { "sampler": 0, "target": { "node": 2, "path": "translation" } } ])", R"("channels": [ ])",
			"animations[1]: it has no channels", "an animation without channels");
		CheckSkinnedRejected(folder, R"("name": "Move",)", "", "animations[0]: it needs a name without '/'", "an animation without a name");
		CheckSkinnedRejected(folder, R"("name": "Move",)", R"("name": "Mo/ve",)", "animations[0]: it needs a name without '/'",
			"an animation name with '/'");
		CheckSkinnedRejected(folder, R"("name": "Move",)", R"("name": "Mo.ve",)", "animations[0]: it needs a name without '/' or '.'",
			"an animation name with '.', which could make the clip file of another glTF file");
		CheckSkinnedRejected(folder, R"("name": "Move",)", R"("name": "Mo:ve",)", "the path of its clip file Models/Skinned.Mo:ve.clip",
			"an animation name that is not a file name");
		CheckSkinnedRejected(folder, R"("name": "Spline",)", R"("name": "MOVE",)",
			"animations[1]: its clip file Models/Skinned.MOVE.clip is the one of an earlier animation, apart from letter case",
			"two animations of one name");
		CheckSkinnedRejected(folder, R"("interpolation": "STEP")", R"("interpolation": "SMOOTH")",
			"the interpolation \"SMOOTH\" is not STEP, LINEAR or CUBICSPLINE", "an interpolation that glTF does not have");
		CheckSkinnedRejected(folder, R"({ "input": 5, "output": 8, "interpolation": "CUBICSPLINE" })",
			R"({ "input": 5, "output": 6, "interpolation": "CUBICSPLINE" })", "it has 2 elements for 2 keys instead of 6",
			"a cubic spline without its tangents");
		CheckSkinnedRejected(folder, R"({ "bufferView": 7, "componentType": 5126, "count": 2, "type": "VEC4" })",
			R"({ "bufferView": 7, "componentType": 5121, "count": 2, "type": "VEC4", "normalized": true })",
			"the componentType 5121 is not one that it can have", "rotation keys of normalized integers are not supported");
		CheckSkinnedRejected(folder, R"({ "input": 5, "output": 6 })", R"({ "input": 5, "output": 7 })", "the type is VEC4 instead of VEC3",
			"rotations for a translation");
		SkinBuffer still;
		still.times = { 0.0f, 0.0f };
		CheckSkinnedRejected(folder, "", "", "element 1 is 0, which is not a finite time from 0 after the one before", "times that do not increase",
			still);
		SkinBuffer early;
		early.times = { -1.0f, 2.0f };
		CheckSkinnedRejected(folder, "", "", "element 0 is -1, which is not a finite time from 0", "a time below 0", early);
		SkinBuffer endless;
		endless.times = { 0.0f, std::numeric_limits<float>::infinity() };
		CheckSkinnedRejected(folder, "", "", "element 1 is inf", "an infinite time", endless);
		SkinBuffer stretched;
		stretched.rotations[3] = 2.0f;
		CheckSkinnedRejected(folder, "", "", "element 0 has the squared length 4, which is not 1, so it is not a rotation",
			"a rotation key that is not a rotation", stretched);

		// An animation in a file without a skin has no joints to animate.
		CheckQuadRejected(folder, R"("scene": 0,)",
			R"("animations": [ { "name": "Spin", "channels": [ { "sampler": 0, "target": { "node": 0, "path": "translation" } } ], )"
			R"("samplers": [ { "input": 2, "output": 0 } ] } ], "scene": 0,)",
			"nodes[0] is not a joint of the skin", "an animation of a static mesh");
	}

	// The folder of the source assets, TechDemo\Assets two folders above the test program in x64\<configuration>.
	std::filesystem::path SourceAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path().parent_path().parent_path() / "TechDemo" / "Assets";
	}

	// The Fox of the glTF sample assets, as the build converts it, against what its file says.
	void TestFox()
	{
		const std::filesystem::path assets = SourceAssets();
		const std::filesystem::path gltf = assets / "Meshes" / "Fox" / "Fox.gltf";
		if (!std::filesystem::exists(gltf))
		{
			Check(false, std::format("the Fox is at {}", gltf.string()));
			return;
		}
		const ConvertedMesh converted = MeshConverter::ConvertGltf(assets, "Meshes/Fox/Fox.gltf");
		Check(converted.mesh.skeleton.joints.size() == 24 && converted.mesh.skin.size() == converted.mesh.vertices.size(),
			std::format("the Fox has 24 joints ({}) and the skin of each vertex", converted.mesh.skeleton.joints.size()));
		const std::vector<std::byte> meshData = Meshes::SaveMesh(converted.mesh);
		Check(Meshes::SaveMesh(Meshes::LoadMesh(meshData)) == meshData, "the mesh of the Fox saves and loads");

		const std::vector<std::byte> text = ReadFile(gltf);
		const Json::Value root = Json::Parse(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), "Fox.gltf");
		const Json::Array& animations = *root.Find("animations")->AsArray();
		const Json::Array& accessors = *root.Find("accessors")->AsArray();
		const std::array<std::string_view, 3> names = { "Survey", "Walk", "Run" };
		Check(converted.clips.size() == names.size() && animations.size() == names.size(), "the Fox has three clips, one for each animation");
		for (size_t i = 0; i < std::min({ converted.clips.size(), animations.size(), names.size() }); i++)
		{
			const ConvertedMesh::Clip& clip = converted.clips[i];
			// The last key of an animation is at the largest "max" of the accessors of the times of its samplers.
			float lastKey = 0.0f;
			for (const Json::Value& sampler : *animations[i].Find("samplers")->AsArray())
			{
				const size_t input = *sampler.Find("input")->AsNumber<size_t>();
				lastKey = std::max(lastKey, *(*accessors[input].Find("max")->AsArray())[0].AsNumber<float>());
			}
			Check(clip.assetPath == std::format("Meshes/Fox/Fox.{}.clip", names[i]), std::format("the clip {} is {}", i, clip.assetPath));
			Check(clip.data.length == lastKey && clip.data.looping, std::format("the clip {} is {} s long like its last key at {} s", names[i],
				clip.data.length, lastKey));
			Check(clip.data.curves.size() == animations[i].Find("channels")->AsArray()->size(),
				std::format("the clip {} has a curve for each channel", names[i]));
			const std::vector<std::byte> clipData = Animation::SaveSkeletonClip(clip.data);
			Check(Animation::SaveSkeletonClip(Animation::LoadSkeletonClip(clipData, "Fox clip")) == clipData,
				std::format("the clip {} saves and loads", names[i]));
		}
	}

	// The converter bounds each meshlet with a sphere that holds its vertices and a cone of the front normals of its triangles, which
	// the engine turns clockwise: a normal makes at most the angle whose sine is the cutoff with the axis. A flat tile and a ball.
	void TestConvertedMeshletBounds()
	{
		constexpr float c_distanceTolerance = 1e-5f;
		constexpr float c_cosineTolerance = 1e-4f;
		for (const std::string_view asset : { "Meshes/TileFloor.gltf", "Meshes/Hill/Ball.gltf" })
		{
			const MeshData mesh = MeshConverter::ConvertGltf(SourceAssets(), asset).mesh;
			size_t outside = 0;
			size_t outsideCone = 0;
			size_t cones = 0;
			for (size_t i = 0; i < mesh.meshlets.size(); i++)
			{
				const Meshes::Meshlet& meshlet = mesh.meshlets[i];
				const Meshes::MeshletBounds& bounds = mesh.meshletBounds[i];
				for (uint32_t v = 0; v < meshlet.vertexCount; v++)
				{
					const Math::Vector3& position = mesh.vertices[mesh.meshletVertices[meshlet.firstVertex + v]].position;
					outside += Math::Length(position - bounds.center) > bounds.radius * (1.0f + c_distanceTolerance) + c_distanceTolerance;
				}
				if (bounds.coneCutoff == 1.0f)
				{
					continue;
				}
				cones++;
				const float leastCosine = std::sqrt(1.0f - bounds.coneCutoff * bounds.coneCutoff);
				for (uint32_t t = 0; t < meshlet.triangleCount; t++)
				{
					const uint32_t packed = mesh.triangles[meshlet.firstTriangle + t];
					std::array<Math::Vector3, Meshes::c_cornersPerTriangle> corners;
					for (uint32_t corner = 0; corner < Meshes::c_cornersPerTriangle; corner++)
					{
						const uint32_t local = (packed >> (corner * Meshes::c_triangleIndexBits)) & Meshes::c_triangleIndexMask;
						corners[corner] = mesh.vertices[mesh.meshletVertices[meshlet.firstVertex + local]].position;
					}
					const Math::Vector3 front = Math::Normalize(Math::Cross(corners[2] - corners[0], corners[1] - corners[0]));
					outsideCone += Math::Dot(front, bounds.coneAxis) < leastCosine - c_cosineTolerance;
				}
			}
			Check(outside == 0, std::format("{}: the spheres of the {} meshlets hold their vertices ({} outside)", asset, mesh.meshlets.size(), outside));
			Check(cones > 0 && outsideCone == 0, std::format("{}: the cones of {} meshlets hold the front normals of their triangles ({} outside)",
				asset, cones, outsideCone));
		}
	}

	// ---------------------------------------------------------------------------------------------------------------- Levels

	void TestLevelRoundTrip()
	{
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		level.CreateGameObject("Pedestal")->AddComponent<Scene::MeshRenderer>()->mesh = "Meshes/Pedestal.mesh";
		level.CreateGameObject("Cube")->AddComponent<Scene::MeshRenderer>();

		const std::vector<std::byte> data = Scene::LevelFile::Save(level);
		const Scene::Level& loaded = Scene::LevelFile::Load(world, data);
		Check(Scene::LevelFile::Save(loaded) == data, "a level with meshes saves and loads the same");
		const Scene::MeshRenderer* const pedestal = loaded.GetGameObjects()[0]->GetComponent<Scene::MeshRenderer>();
		const Scene::MeshRenderer* const cube = loaded.GetGameObjects()[1]->GetComponent<Scene::MeshRenderer>();
		Check(pedestal != nullptr && pedestal->mesh == "Meshes/Pedestal.mesh" && cube != nullptr && cube->mesh.empty(),
			"the mesh path loads, also when it is empty");
	}
}

int main()
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

	// WIC needs COM on the thread.
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		std::printf("FAILED: COM does not initialize\n");
		return 1;
	}
	int result = 1;
	try
	{
		TestMeshRoundTrip();
		TestMeshDamage();
		TestMeshHeader();
		TestMeshRules();
		TestMeshletBoundsFile();
		TestMeshFiles();
		TestConvertQuad();
		TestWinding();
		TestNodes();
		TestIndexGeneration();
		TestMeshlets();
		TestMaterials();
		TestWraps();
		TestTextureFiles();
		TestNormals();
		TestMikkTSpace();
		TestMaterialFactors();
		TestRejectedFiles();
		TestRejectedGltf();
		TestSkinnedMeshFile();
		TestSkinRules();
		TestJointMatrices();
		TestConvertSkin();
		TestRejectedSkins();
		TestRejectedAnimations();
		TestFox();
		TestConvertedMeshletBounds();
		TestLevelRoundTrip();
		std::printf("%d checks, %d failed\n", g_checks, g_failures);
		result = g_failures == 0 ? 0 : 1;
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED: %s\n", exception.what());
	}
	CoUninitialize();
	return result;
}
