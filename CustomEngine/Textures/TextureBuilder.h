#pragma once

#include "TextureFile.h"

#include "..\Sprites\Png.h"

#include <span>
#include <vector>

// Makes textures with their mips from images. For converters and tests, which link ThirdParty\bc7enc; the app reads the files.
namespace Textures
{
	// What the texels of an image are, which decides how the mips average them and the format that stores them.
	enum class TextureUse
	{
		// Colors in sRGB and alpha, for R8G8B8A8Srgb or BC7Srgb. Averaged as the linear light that they stand for. An image with
		// transparent pixels has to be premultiplied (Sprites::PngAlpha::Premultiplied), so that the color of pixels that do not show
		// stays out of the average.
		Color,
		// Numbers, like the roughness, for R8G8B8A8Unorm or BC7Unorm. Averaged as they are.
		Data,
		// Normals in tangent space [glTF 2.0 §3.9.3], x, y and z from -1 to 1 in red, green and blue from 0 to 1, for R8G8B8A8Unorm or
		// BC5Unorm, which has no z: shaders take it from x and y. Averaged as vectors and then scaled to the length 1, mip 0 too.
		// glTF has only normals with z above 0. One whose z is below 0 gets z 0, and one without a length, also one whose average
		// has none, becomes the normal of the surface, (0, 0, 1).
		Normal,
	};

	// The image and its mips down to 1 x 1, each texel the average of the part of the mip before that it covers: 2 x 2 texels, or,
	// along a side with an odd number, up to 4, of which the outer ones count as far as they are covered. Mip 0 of a Color or Data
	// image stays as it is, and the alpha of a Normal image becomes 255.
	std::vector<Sprites::Image> BuildMips(const Sprites::Image& image, TextureUse use);

	// A texture with a slice for each image, all of one size, with the mips of BuildMips. Its format is compressed if width and height
	// are multiples of 4, as Device::CreateTextureArray requires, and not compressed otherwise. Throws std::invalid_argument without
	// images, for images of different sizes and for one whose pixels are not width * height * 4 bytes.
	TextureData BuildTexture(std::span<const Sprites::Image> images, TextureUse use);
}
