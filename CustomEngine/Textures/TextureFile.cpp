#include "TextureFile.h"

#include "..\RHI\TextureLayout.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

// Format, little-endian, with no padding:
//   char[4] magic "CETX", uint32 version, uint64 bytes of the whole file,
//   uint32 format (an index into c_formats), uint32 width, uint32 height, uint32 sliceCount, uint32 mipCount,
//   byte texels[RHI::TextureBytes(format, width, height, sliceCount, mipCount)]
// The texels are those of TextureData, slice after slice and in each slice mip after mip from mip 0.

namespace Textures
{
	namespace
	{
		constexpr std::array<char, 4> c_magic = { 'C', 'E', 'T', 'X' };
		constexpr uint32_t c_version = 1;

		// The file stores the index, so new formats go at the end.
		constexpr std::array c_formats = { RHI::Format::R8G8B8A8Srgb, RHI::Format::R8G8B8A8Unorm, RHI::Format::BC7Srgb, RHI::Format::BC7Unorm,
			RHI::Format::BC5Unorm };

		struct Header
		{
			std::array<char, 4> magic;
			uint32_t version;
			uint64_t fileBytes;
			uint32_t format;
			uint32_t width;
			uint32_t height;
			uint32_t sliceCount;
			uint32_t mipCount;
			uint32_t unused;	// Only of the struct, whose size is a multiple of 8.
		};
		constexpr size_t c_headerBytes = offsetof(Header, unused);
		static_assert(c_headerBytes == sizeof(c_magic) + sizeof(uint64_t) + 6 * sizeof(uint32_t), "The header has no padding.");

		constexpr std::string_view c_dataSource = "Texture data";
		constexpr std::string_view c_saveSource = "Texture to save";

		[[noreturn]] void Fail(std::string_view source, std::string_view message)
		{
			throw std::runtime_error(std::format("{}: {}.", source, message));
		}

		// Returns the bytes of the texels.
		uint64_t CheckSizes(RHI::Format format, uint32_t width, uint32_t height, uint32_t sliceCount, uint32_t mipCount, std::string_view source)
		{
			if (width == 0 || width > RHI::c_maxTextureSize || height == 0 || height > RHI::c_maxTextureSize)
			{
				Fail(source, std::format("the size is {} x {} instead of 1 x 1 to {} x {}", width, height, RHI::c_maxTextureSize, RHI::c_maxTextureSize));
			}
			if (const uint32_t blockSize = RHI::GetTexelBlock(format).size; width % blockSize != 0 || height % blockSize != 0)
			{
				Fail(source, std::format("the size is {} x {}, not a multiple of the {} x {} blocks of its format", width, height, blockSize, blockSize));
			}
			if (sliceCount == 0 || sliceCount > RHI::c_maxTextureSlices)
			{
				Fail(source, std::format("it has {} slices instead of 1 to {}", sliceCount, RHI::c_maxTextureSlices));
			}
			if (const uint32_t fullChain = RHI::FullMipCount(width, height); mipCount == 0 || mipCount > fullChain)
			{
				Fail(source, std::format("it has {} mips instead of 1 to {}", mipCount, fullChain));
			}
			// The sizes within their limits keep the product far below 64 bits.
			const uint64_t texelBytes = RHI::TextureBytes(format, width, height, sliceCount, mipCount);
			if (texelBytes > c_maxTexelBytes)
			{
				Fail(source, std::format("its texels have {} bytes, more than the limit of {}", texelBytes, c_maxTexelBytes));
			}
			return texelBytes;
		}

		// The texture that the header describes, with room for its texels. `fileBytes` is what the file really has.
		TextureData ReadHeader(std::span<const std::byte> data, uint64_t fileBytes, std::string_view source)
		{
			if (fileBytes < c_headerBytes)
			{
				Fail(source, std::format("it has {} bytes, fewer than the {} of the header", fileBytes, c_headerBytes));
			}
			Header header = {};
			std::memcpy(&header, data.data(), c_headerBytes);
			if (header.magic != c_magic)
			{
				Fail(source, "it does not start with \"CETX\", so it is not a texture file");
			}
			if (header.version != c_version)
			{
				Fail(source, std::format("its version is {} instead of {}", header.version, c_version));
			}
			if (header.format >= c_formats.size())
			{
				Fail(source, std::format("its format is {} instead of 0 to {}", header.format, c_formats.size() - 1));
			}
			const RHI::Format format = c_formats[header.format];
			const uint64_t texelBytes = CheckSizes(format, header.width, header.height, header.sliceCount, header.mipCount, source);
			const uint64_t expected = c_headerBytes + texelBytes;
			if (header.fileBytes != expected || fileBytes != expected)
			{
				Fail(source, std::format("it has {} bytes and says {} instead of the {} of its sizes", fileBytes, header.fileBytes, expected));
			}
			return { format, header.width, header.height, header.sliceCount, header.mipCount, std::vector<std::byte>(static_cast<size_t>(texelBytes)) };
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	std::vector<std::byte> SaveTexture(const TextureData& texture)
	{
		const auto format = std::ranges::find(c_formats, texture.format);
		if (format == c_formats.end())
		{
			Fail(c_saveSource, "its format is not one of a texture file");
		}
		const uint64_t texelBytes = CheckSizes(texture.format, texture.width, texture.height, texture.sliceCount, texture.mipCount, c_saveSource);
		if (texture.texels.size() != texelBytes)
		{
			Fail(c_saveSource, std::format("its texels have {} bytes instead of the {} of its sizes", texture.texels.size(), texelBytes));
		}
		const Header header = { c_magic, c_version, c_headerBytes + texelBytes, static_cast<uint32_t>(format - c_formats.begin()), texture.width,
			texture.height, texture.sliceCount, texture.mipCount, 0 };
		std::vector<std::byte> data(c_headerBytes + texture.texels.size());
		std::memcpy(data.data(), &header, c_headerBytes);
		std::memcpy(data.data() + c_headerBytes, texture.texels.data(), texture.texels.size());
		return data;
	}

	TextureData LoadTexture(std::span<const std::byte> data)
	{
		TextureData texture = ReadHeader(data, data.size(), c_dataSource);
		std::memcpy(texture.texels.data(), data.data() + c_headerBytes, texture.texels.size());
		return texture;
	}

	TextureData LoadTextureFile(const std::filesystem::path& path)
	{
		const std::string source = std::format("Texture file {}", Utf8(path));
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		file.seekg(0);
		std::array<std::byte, c_headerBytes> header = {};
		file.read(reinterpret_cast<char*>(header.data()), std::clamp<std::streamoff>(size, 0, c_headerBytes));
		if (!file)
		{
			Fail(source, "cannot read it");
		}
		TextureData texture = ReadHeader(header, static_cast<uint64_t>(size), source);
		file.read(reinterpret_cast<char*>(texture.texels.data()), static_cast<std::streamsize>(texture.texels.size()));
		if (!file)
		{
			Fail(source, "cannot read it");
		}
		return texture;
	}
}
