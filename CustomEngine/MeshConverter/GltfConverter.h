#pragma once

#include "..\Animation\SkeletonClipFile.h"
#include "..\Meshes\MeshFile.h"
#include "..\Textures\TextureFile.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace MeshConverter
{
	// What one glTF file converts to: the mesh, the textures that its submeshes name and a clip for each animation.
	struct ConvertedMesh
	{
		struct Texture
		{
			std::filesystem::path source;	// The PNG file that a relative URI in the glTF file names.
			// The asset path of the image with .color.texture for the base color and emissive, .data.texture for the metallic-roughness
			// and occlusion or .normal.texture for the normals instead of .png, like "Meshes/Fox/Texture.color.texture".
			std::string assetPath;
			Textures::TextureData data;
		};

		struct Clip
		{
			// The asset path of the glTF file with the name of the animation before the extension .clip instead of .gltf, like
			// "Meshes/Fox/Fox.Walk.clip" for the animation "Walk" of "Meshes/Fox/Fox.gltf".
			std::string assetPath;
			Animation::SkeletonClipData data;
		};

		Meshes::MeshData mesh;
		std::vector<Texture> textures;	// Each image once for each of the three uses that it has.
		std::vector<Clip> clips;	// In the order of the animations.
		std::vector<std::filesystem::path> buffers;	// The buffer files that the conversion read, each once.
	};

	// A glTF file loads at most this many bytes of buffers, the ones that its default scene uses, so that an untrusted file takes
	// bounded memory.
	constexpr uint64_t c_maxBufferBytes = uint64_t{ 1 } << 30;

	// Converts the default scene of a glTF 2.0 file, whose asset path below sourceRoot is gltfAssetPath, into one mesh in the space
	// of the scene, or a skinned mesh with its skeleton and the animations of its joints; what it keeps and what it rejects is in
	// GltfConverter.cpp. Treats the file, its buffers and its images as untrusted. Throws std::runtime_error, naming the glTF file
	// and where in it, for a file that is not a .gltf file, cannot be read, is not glTF 2.0, needs what is not supported, breaks a
	// rule of the specification that the conversion relies on, or makes a mesh or a clip that Meshes::SaveMesh or
	// Animation::SaveSkeletonClip would reject. COM has to be initialized on the thread, for the images.
	ConvertedMesh ConvertGltf(const std::filesystem::path& sourceRoot, std::string_view gltfAssetPath);

	// The asset path of the mesh file of a glTF file that ConvertGltf accepts: the same with the extension .mesh.
	std::string MeshAssetPath(std::string_view gltfAssetPath);

	// Writes the texture and clip files below outputRoot at their asset paths, then the mesh file at meshAssetPath below it, each
	// through a temporary file, so that each file is either whole or as it was and a mesh file is newer than its textures and clips.
	// Throws std::runtime_error if a file cannot be written.
	void WriteConverted(const ConvertedMesh& converted, const std::filesystem::path& outputRoot, std::string_view meshAssetPath);
}
