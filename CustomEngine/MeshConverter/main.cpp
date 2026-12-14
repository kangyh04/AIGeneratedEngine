// Converts a glTF file below the source asset root into a mesh file at the same asset path with the extension .mesh below the
// output asset root, and writes a texture file for each image that it uses and a clip file for each animation next to it
// (GltfConverter.h).
// Before it writes them it writes two lists for the incremental build (Meshes\MeshConversion.props): the files that it read
// besides the glTF file, and the files that it writes.
// Errors are printed as "file : error : message" so that MSBuild lists them and stops the build.
// Usage: MeshConverter <source asset root> <glTF file> <output asset root> <dependency list> <output list>

#include "GltfConverter.h"

#include "..\Scene\AssetPath.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
	constexpr int c_argumentCount = 6;

	std::string Utf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	// The asset path of the file below the root, with '/' between names.
	std::string AssetPathBelow(const std::filesystem::path& root, const std::filesystem::path& file)
	{
		const std::filesystem::path relative = file.lexically_normal().lexically_relative(root.lexically_normal());
		if (relative.empty() || *relative.begin() == "..")
		{
			throw std::runtime_error(std::format("It is not below the asset root {}.", Utf8(root)));
		}
		const std::u8string text = relative.generic_u8string();
		return std::string(text.begin(), text.end());
	}

	// The full paths of the files, one per line in UTF-8, as ReadLinesFromFile reads them.
	void WriteList(const std::filesystem::path& path, const std::vector<std::filesystem::path>& files)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream list(path, std::ios::binary | std::ios::trunc);
		for (const std::filesystem::path& file : files)
		{
			list << Utf8(file.lexically_normal()) << '\n';
		}
		list.close();
		if (!list)
		{
			throw std::runtime_error(std::format("Cannot write the list {}.", Utf8(path)));
		}
	}
}

int wmain(int argumentCount, wchar_t* arguments[])
{
	if (argumentCount != c_argumentCount)
	{
		std::printf("MeshConverter : error : usage: MeshConverter <source asset root> <glTF file> <output asset root> <dependency list> "
			"<output list>\n");
		return 1;
	}

	// WIC, which reads the images, needs COM on the thread.
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		std::printf("MeshConverter : error : COM does not initialize.\n");
		return 1;
	}
	int result = 0;
	const std::filesystem::path gltfArgument = arguments[2];
	try
	{
		const std::filesystem::path gltfFile = std::filesystem::absolute(gltfArgument);
		const std::filesystem::path sourceRoot = std::filesystem::absolute(arguments[1]);
		const std::filesystem::path outputRoot = std::filesystem::absolute(arguments[3]);
		const std::string assetPath = AssetPathBelow(sourceRoot, gltfFile);
		const std::string meshAssetPath = MeshConverter::MeshAssetPath(assetPath);
		const MeshConverter::ConvertedMesh converted = MeshConverter::ConvertGltf(sourceRoot, assetPath);

		// The files that the conversion read, and the paths at which WriteConverted writes.
		std::vector<std::filesystem::path> dependencies = converted.buffers;
		std::vector<std::filesystem::path> outputs = { Scene::AssetFilePath(outputRoot, meshAssetPath) };
		for (const MeshConverter::ConvertedMesh::Texture& texture : converted.textures)
		{
			if (std::ranges::find(dependencies, texture.source) == dependencies.end())
			{
				dependencies.push_back(texture.source);
			}
			outputs.push_back(Scene::AssetFilePath(outputRoot, texture.assetPath));
		}
		for (const MeshConverter::ConvertedMesh::Clip& clip : converted.clips)
		{
			outputs.push_back(Scene::AssetFilePath(outputRoot, clip.assetPath));
		}
		// The lists go first, so that a mesh file that the build takes as up to date always has the lists of its conversion.
		WriteList(std::filesystem::absolute(arguments[4]), dependencies);
		WriteList(std::filesystem::absolute(arguments[5]), outputs);
		MeshConverter::WriteConverted(converted, outputRoot, meshAssetPath);
	}
	catch (const std::exception& exception)
	{
		// MSBuild takes one line as one error.
		std::string message = exception.what();
		std::ranges::replace(message, '\n', ' ');
		std::printf("%s : error : %s\n", Utf8(gltfArgument).c_str(), message.c_str());
		result = 1;
	}
	CoUninitialize();
	return result;
}
