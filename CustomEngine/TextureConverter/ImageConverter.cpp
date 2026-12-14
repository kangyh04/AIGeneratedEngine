#include "ImageConverter.h"

#include "..\Scene\AssetPath.h"
#include "..\Sprites\Png.h"
#include "..\Sprites\SpriteSheet.h"
#include "..\Textures\TextureBuilder.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

namespace TextureConverter
{
	namespace
	{
		using Sprites::SpriteFrame;

		constexpr size_t c_pixelBytes = 4;

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		// Columns and rows, each at least 1.
		std::pair<uint32_t, uint32_t> ParseGrid(std::string_view grid)
		{
			const char* const end = grid.data() + grid.size();
			uint32_t columns = 0;
			uint32_t rows = 0;
			const std::from_chars_result first = std::from_chars(grid.data(), end, columns);
			if (first.ec == std::errc() && first.ptr != end && *first.ptr == 'x')
			{
				const std::from_chars_result second = std::from_chars(first.ptr + 1, end, rows);
				if (second.ec == std::errc() && second.ptr == end && columns > 0 && rows > 0)
				{
					return { columns, rows };
				}
			}
			throw std::runtime_error(std::format("The grid \"{}\" is not <columns>x<rows>, like 4x2.", grid));
		}

		void CheckFrameCount(uint64_t count, std::string_view source)
		{
			if (count == 0 || count > RHI::c_maxTextureSlices)
			{
				throw std::runtime_error(std::format("{} has {} frames, but a texture has from 1 to {} slices.", source, count,
					RHI::c_maxTextureSlices));
			}
		}

		std::vector<SpriteFrame> GridFrames(const Sprites::Image& image, std::string_view grid)
		{
			const auto [columns, rows] = ParseGrid(grid);
			CheckFrameCount(uint64_t{ columns } * rows, std::format("The grid {}", grid));
			if (image.width % columns != 0 || image.height % rows != 0)
			{
				throw std::runtime_error(std::format("The grid {} does not divide the image of {} x {} pixels into cells of whole pixels.", grid,
					image.width, image.height));
			}
			const uint32_t width = image.width / columns;
			const uint32_t height = image.height / rows;
			std::vector<SpriteFrame> frames;
			for (uint32_t i = 0; i < columns * rows; i++)
			{
				frames.push_back({ i % columns * width, i / columns * height, width, height, {}, i });
			}
			return frames;
		}

		std::vector<SpriteFrame> SheetFrames(const Sprites::Image& image, const Sprites::SpriteSheet& sheet)
		{
			sheet.CheckImageSize(image.width, image.height);
			std::vector<SpriteFrame> frames(sheet.GetFrames().size());
			for (const auto& [name, frame] : sheet.GetFrames())
			{
				frames[frame.index] = frame;
			}
			return frames;
		}

		// The frame in the top left corner of an image of the size, its pixels at the right and the bottom edge repeated over the rest.
		Sprites::Image CutFrame(const Sprites::Image& image, const SpriteFrame& frame, uint32_t width, uint32_t height)
		{
			Sprites::Image cut = { width, height, std::vector<std::byte>(size_t{ width } * height * c_pixelBytes) };
			for (uint32_t y = 0; y < height; y++)
			{
				for (uint32_t x = 0; x < width; x++)
				{
					const size_t sourceX = frame.x + std::min(x, frame.width - 1);
					const size_t sourceY = frame.y + std::min(y, frame.height - 1);
					std::memcpy(&cut.pixels[(size_t{ y } * width + x) * c_pixelBytes],
						&image.pixels[(sourceY * image.width + sourceX) * c_pixelBytes], c_pixelBytes);
				}
			}
			return cut;
		}
	}

	std::string TextureAssetPath(std::string_view imageAssetPath)
	{
		return std::string(imageAssetPath.substr(0, imageAssetPath.rfind('.'))) + ".texture";
	}

	Textures::TextureData ConvertImage(const std::filesystem::path& sourceRoot, std::string_view imageAssetPath, std::string_view grid,
		const std::filesystem::path& sheetFile)
	{
		if (!grid.empty() && !sheetFile.empty())
		{
			throw std::runtime_error(std::format("It has the grid {} and the sprite sheet {}, but only one can say which frames it has.", grid,
				Utf8(sheetFile)));
		}
		const Sprites::Image image = Sprites::LoadPngFile(Scene::AssetFilePath(sourceRoot, imageAssetPath), RHI::c_maxTextureSize,
			Sprites::PngAlpha::Premultiplied);
		std::vector<SpriteFrame> frames = { { 0, 0, image.width, image.height, {}, 0 } };
		Sprites::ImageSize size = { image.width, image.height };
		if (!grid.empty())
		{
			frames = GridFrames(image, grid);
			size = { frames[0].width, frames[0].height };
		}
		else if (!sheetFile.empty())
		{
			const Sprites::SpriteSheet sheet = Sprites::SpriteSheet::LoadFile(sheetFile);
			const std::string texture = TextureAssetPath(imageAssetPath);
			if (sheet.GetImage() != texture)
			{
				throw std::runtime_error(std::format("The sprite sheet {} draws the image \"{}\", not \"{}\", which this image becomes.",
					Utf8(sheetFile), sheet.GetImage(), texture));
			}
			if (sheet.GetFilter() == Sprites::SpriteFilter::Point)
			{
				throw std::runtime_error(std::format("The sprite sheet {} has the point filter, which reads no mips; let it draw a PNG file.",
					Utf8(sheetFile)));
			}
			CheckFrameCount(sheet.GetFrames().size(), std::format("The sprite sheet {}", Utf8(sheetFile)));
			frames = SheetFrames(image, sheet);
			size = sheet.GetSliceSize();
		}

		std::vector<Sprites::Image> slices;
		for (const SpriteFrame& frame : frames)
		{
			slices.push_back(CutFrame(image, frame, size.width, size.height));
		}
		return Textures::BuildTexture(slices, Textures::TextureUse::Color);
	}
}
