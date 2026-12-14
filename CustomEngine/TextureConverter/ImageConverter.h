#pragma once

#include "..\Textures\TextureFile.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace TextureConverter
{
	// The asset path of the texture file that an image becomes: with the extension .texture instead of its own.
	std::string TextureAssetPath(std::string_view imageAssetPath);

	// The texture of a PNG file of colors below the folder sourceRoot, with premultiplied alpha and the mips down to 1 x 1, for sprites
	// and particles to draw from. It has a slice for each frame, so that no mip mixes the colors of two frames:
	// - With a sprite sheet file, those of the sheet in the order of its data, each in the top left corner of a slice of
	//   SpriteSheet::GetSliceSize, whose rest repeats the pixels at the right and the bottom edge of the frame.
	// - With a grid "<columns>x<rows>", like "4x2", its cells row by row from the top left, as a particle effect numbers them. A slice
	//   is as large as a cell, also when that is no multiple of 4, which leaves the texture without block compression.
	// - With neither (both empty), the whole image.
	// Throws std::runtime_error for both a grid and a sheet, for a grid that is not of that form or does not divide the image, for a
	// sheet that does not load, draws another image than this texture, has the point filter or a frame past the image, and for no
	// frames or more than RHI::c_maxTextureSlices. COM has to be initialized on the thread.
	Textures::TextureData ConvertImage(const std::filesystem::path& sourceRoot, std::string_view imageAssetPath, std::string_view grid,
		const std::filesystem::path& sheetFile);
}
