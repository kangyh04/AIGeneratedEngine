#pragma once

#include "..\Math\Vector.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace Sprites
{
	enum class SpriteFilter
	{
		Point,
		Linear,
	};

	// A rectangle of the image in pixels from its top left corner, and the point of it that a sprite places, from (0, 0) at the
	// top left to (1, 1) at the bottom right.
	struct SpriteFrame
	{
		uint32_t x;
		uint32_t y;
		uint32_t width;
		uint32_t height;
		Math::Vector2 pivot;
		uint32_t index;	// In the data, which is the slice of the frame in a texture file made from the sheet.
	};

	struct ImageSize
	{
		uint32_t width;
		uint32_t height;
	};

	// Named frames of one image. Its data is UTF-8 JSON text (format in SpriteSheet.cpp), which people and tools write, and which
	// Load treats as untrusted.
	class SpriteSheet
	{
	public:
		// Throws std::runtime_error, naming the data and where in it, for data that is not JSON, is not a sprite sheet of this
		// format and version, lacks a member or has one of another kind or out of range, or has two frames of the same name.
		static SpriteSheet Load(std::span<const std::byte> data);

		// Load from a file, whose path the errors name. Also throws std::runtime_error if the file cannot be read.
		static SpriteSheet LoadFile(const std::filesystem::path& path);

		// A sheet of the image, linearly filtered, with one frame of the name over all of its width x height pixels, its pivot at
		// the top left corner: for an image that the game makes while it runs.
		static SpriteSheet WholeImage(std::string image, uint32_t width, uint32_t height, std::string frame);

		const std::string& GetImage() const { return m_image; }		// Asset path.
		SpriteFilter GetFilter() const { return m_filter; }

		// nullptr if there is no frame of that name.
		const SpriteFrame* FindFrame(std::string_view name) const;
		const std::map<std::string, SpriteFrame, std::less<>>& GetFrames() const { return m_frames; }	// By name.

		// Of each slice in a texture file made from the sheet (Textures\TextureConversion.props), which has a slice for each frame with
		// the frame in its top left corner: the largest width and the largest height of the frames, up to the multiple of 4 that block
		// compression needs.
		ImageSize GetSliceSize() const;

		// Throws std::runtime_error, naming the data and the frame, if a frame reaches past an image of this size in pixels.
		void CheckImageSize(uint32_t width, uint32_t height) const;

	private:
		static SpriteSheet Load(std::span<const std::byte> data, std::string source);

		std::string m_source;
		std::string m_image;
		SpriteFilter m_filter = SpriteFilter::Point;
		std::map<std::string, SpriteFrame, std::less<>> m_frames;
	};
}
